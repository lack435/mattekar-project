#include "AcRetailCameraDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcCinematicCameraDomain.h"
#include "AcPresentationFrame.h"
#include "Util/AcRetailCameraMath.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "UnrealClient.h"

static TAutoConsoleVariable<int32> CVarCineMatchRetail(TEXT("ac.Cine.MatchRetail"), 1,
	TEXT("While the cinematic camera owns the view, send its pose to the hidden retail client so ")
	TEXT("Original View frames the same picture (1, the default) or leave the retail camera alone (0)."));

static TAutoConsoleVariable<float> CVarCineRetailLeadMs(TEXT("ac.Cine.RetailLeadMs"), 0.0f,
	TEXT("Capture: move a follow move's retail camera pose this many ms of the character's motion ahead, ")
	TEXT("so a running character sits where Remastered frames it in Original View (0, the default, is off)."));

static const TCHAR* RetailCameraStateName(uint32 State)
{
	switch (State)
	{
	case AC_RETAIL_CAMERA_STATE_IDLE:
		return TEXT("idle");
	case AC_RETAIL_CAMERA_STATE_HOLDING:
		return TEXT("holding");
	case AC_RETAIL_CAMERA_STATE_REFUSED_POSE:
		return TEXT("refused_pose");
	case AC_RETAIL_CAMERA_STATE_REFUSED_INDOOR:
		return TEXT("refused_indoor");
	case AC_RETAIL_CAMERA_STATE_UNAVAILABLE:
		return TEXT("unavailable");
	default:
		return TEXT("unknown");
	}
}

static void RunCineRetailCamera(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcRetailCameraDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailCameraDomain>() : nullptr;
	if (!Domain)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE_RETAIL refused: no bridge in this world (start PIE)"));
		return;
	}
	Output.Log(Domain->DescribeStatus());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineRetailCameraCommand(
	TEXT("ac.Cine.RetailCamera"),
	TEXT("Print the retail camera match: AC_CINE_RETAIL publishing=0|1 state=idle|holding|refused_pose|")
	TEXT("refused_indoor|unavailable request_seq=.. held_frames=.. cell=.. origin=.."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineRetailCamera));

// The game viewport's size, which the camera renders at.
static FIntPoint GameViewportSize()
{
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		return GEngine->GameViewport->Viewport->GetSizeXY();
	}
	return FIntPoint::ZeroValue;
}

// The local player's aspect-ratio axis constraint (the engine's MaintainYFOV unless configured).
static EAspectRatioAxisConstraint PlayerAspectRatioAxisConstraint(const UWorld& World)
{
	const ULocalPlayer* Player = World.GetFirstLocalPlayerFromController();
	return (Player ? Player : GetDefault<ULocalPlayer>())->AspectRatioAxisConstraint;
}

void UAcRetailCameraDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Cinematic = Owner.GetDomain<UAcCinematicCameraDomain>();
	Camera = Owner.GetDomain<UAcCameraDomain>();
}

void UAcRetailCameraDomain::Deinitialize()
{
	Withdraw();
	Camera = nullptr;
	Cinematic = nullptr;
	Subsystem = nullptr;
}

void UAcRetailCameraDomain::OnBridgeLost()
{
	// The bridge lets go of its own accord once the requests stop.
	bPublishing = false;
}

void UAcRetailCameraDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	if (Ctx.bInWorld && Frame.bHavePlayerPose)
	{
		PlayerVelocity.Add(Frame.SourceFrameIndex, Frame.SourceObservationTimeSeconds, Frame.PlayerUeLocation);
	}
	else
	{
		PlayerVelocity.Reset();
	}
	FAcCinematicPose CinematicPose;
	// Indoors too: the bridge resolves the pose's EnvCell from the player's (protocol v143).
	const bool bWanted = CVarCineMatchRetail.GetValueOnGameThread() != 0 && Ctx.bInWorld && Ctx.World &&
		Cinematic && Cinematic->GetViewPose(CinematicPose);
	if (!bWanted)
	{
		Withdraw();
		return;
	}
	// A missed renewal leaves the last pose on the bridge's existing lease.
	Publish(Ctx);
}

void UAcRetailCameraDomain::Publish(const FAcFrameContextV2& Ctx)
{
	const ACameraActor* CameraActor = Camera ? Cast<ACameraActor>(Camera->GetCameraActor()) : nullptr;
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!CameraActor || !Input)
	{
		return;
	}
	const UCameraComponent* CameraComponent = CameraActor->GetCameraComponent();
	const float VerticalFov = CameraComponent ? AcUtil::UeRenderedVerticalFovRadians(*CameraComponent,
		PlayerAspectRatioAxisConstraint(*Ctx.World), GameViewportSize()) : 0.0f;
	FAcRetailCameraPose Pose;
	FVector AbsoluteCm = CameraActor->GetActorLocation() + FVector(Ctx.World->OriginLocation);
	const float LeadMs = FMath::Max(0.0f, CVarCineRetailLeadMs.GetValueOnGameThread());
	if (LeadMs > 0.0f && Cinematic && Cinematic->IsFollowingPlayer())
	{
		AbsoluteCm += PlayerVelocity.GetVelocity() * (LeadMs / 1000.0);
	}
	if (!AcUtil::UeCameraToRetail(AbsoluteCm, CameraActor->GetActorRotation(), VerticalFov, Pose))
	{
		return;
	}
	const float Origin[3] = {static_cast<float>(Pose.Origin.X), static_cast<float>(Pose.Origin.Y),
		static_cast<float>(Pose.Origin.Z)};
	const float Rotation[4] = {static_cast<float>(Pose.Rotation.W), static_cast<float>(Pose.Rotation.X),
		static_cast<float>(Pose.Rotation.Y), static_cast<float>(Pose.Rotation.Z)};
	if (!Input->PublishRetailCameraRequest(true, Pose.CellId, Origin, Rotation, Pose.VerticalFovRadians))
	{
		return;
	}
	if (!bPublishing)
	{
		UE_LOG(LogAcCamera, Log, TEXT("retail camera match on at cell 0x%08X"), Pose.CellId);
	}
	bPublishing = true;
	LastCellId = Pose.CellId;
	LastOrigin = Pose.Origin;
}

void UAcRetailCameraDomain::Withdraw()
{
	if (!bPublishing)
	{
		return;
	}
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		const float Origin[3] = {0.0f, 0.0f, 0.0f};
		const float Rotation[4] = {1.0f, 0.0f, 0.0f, 0.0f};
		if (!Input->PublishRetailCameraRequest(false, 0u, Origin, Rotation, 0.0f))
		{
			// Keep the withdrawal pending while the input mailbox is busy.
			return;
		}
	}
	bPublishing = false;
	UE_LOG(LogAcCamera, Log, TEXT("retail camera match off"));
}

FString UAcRetailCameraDomain::DescribeStatus() const
{
	uint32 State = AC_RETAIL_CAMERA_STATE_IDLE;
	uint32 RequestSeq = 0;
	uint32 HeldFrames = 0;
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	const bool bHaveStatus = Writer && Writer->ReadRetailCameraStatus(State, RequestSeq, HeldFrames);
	return FString::Printf(TEXT("AC_CINE_RETAIL publishing=%d state=%s request_seq=%u held_frames=%u cell=0x%08X origin=%.2f,%.2f,%.2f"),
		bPublishing ? 1 : 0, bHaveStatus ? RetailCameraStateName(State) : TEXT("unread"), RequestSeq, HeldFrames,
		LastCellId, LastOrigin.X, LastOrigin.Y, LastOrigin.Z);
}
