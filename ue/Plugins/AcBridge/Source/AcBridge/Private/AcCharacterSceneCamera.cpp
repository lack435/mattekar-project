#include "AcCharacterSceneCamera.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterSceneSpots.h"
#include "AcFarTerrainDomain.h"
#include "AcGroundWindow.h"
#include "AcWorldStreamer.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

ACameraActor* AcCharacterSceneCamera::Spawn(UWorld& World)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	ACameraActor* Camera = World.SpawnActor<ACameraActor>(Params);
	if (!Camera)
	{
		return nullptr;
	}
	// The lighting controller's volume grades and exposes every view, this one too.
	UCameraComponent& Eye = *Camera->GetCameraComponent();
	Eye.SetConstraintAspectRatio(false);
	// The angle is a 16:9 screen's, and every screen keeps its height.
	Eye.SetAspectRatio(16.0f / 9.0f);
	Eye.bOverrideAspectRatioAxisConstraint = true;
	Eye.AspectRatioAxisConstraint = AspectRatio_MaintainYFOV;
	// No depth of field: the clouds are drawn after it, with a hard edge round everything it blurs against the sky.
	return Camera;
}

double AcCharacterSceneCamera::FindAspectRatio(const UWorld& World)
{
	FVector2D Size = FVector2D::ZeroVector;
	if (const UGameViewportClient* Viewport = World.GetGameViewport())
	{
		Viewport->GetViewportSize(Size);
	}
	return Size.X > 0.0 && Size.Y > 0.0 ? Size.X / Size.Y : 16.0 / 9.0;
}

void AcCharacterSceneCamera::HideOtherGround(APlayerController& Controller, uint32 Landblock, UAcBridgeSubsystem& Bridge)
{
	Controller.HiddenPrimitiveComponents.Reset();
	const int32 Radius = AcGroundWindow::GetVisibleRadius();
	if (const UAcWorldStreamer* Streamer = Bridge.GetDomain<UAcWorldStreamer>())
	{
		Streamer->AppendTerrainBeyond(Landblock, Radius, Controller.HiddenPrimitiveComponents);
	}
	if (const UAcFarTerrainDomain* FarGround = Bridge.GetDomain<UAcFarTerrainDomain>())
	{
		FarGround->AppendTilesBeyond(Landblock, Radius, Controller.HiddenPrimitiveComponents);
	}
}

/** How far beside the figure the camera stands, in centimetres, for the figure to be at FigureFraction across the screen. */
static double FindSideStep(const UWorld& World, const FAcCharacterSceneView& View, float FigureFraction)
{
	const double HalfWidth = AcCharacterSceneFraming::FindHalfHeight(View) * AcCharacterSceneCamera::FindAspectRatio(World);
	return (1.0 - 2.0 * FigureFraction) * HalfWidth * View.Distance;
}

void AcCharacterSceneCamera::Place(ACameraActor& Camera, const FVector& Feet, double Yaw, const FAcCharacterSceneView& View,
	float FigureFraction, double Sway)
{
	/** The camera is never quite still: how far it wanders to each side, in centimetres, the figure held in place. */
	static constexpr double DriftRightCm = 6.0;
	static constexpr double DriftUpCm = 1.6;
	const UWorld& World = *Camera.GetWorld();
	// Two slow swings each way that do not repeat together, less of them the closer the camera is.
	const double Now = World.GetTimeSeconds();
	const double DriftRight = Sway * DriftRightCm * (0.65 * FMath::Sin(Now * 0.21) + 0.35 * FMath::Sin(Now * 0.47));
	const double DriftUp = Sway * DriftUpCm * FMath::Sin(Now * 0.33);
	const FRotator Look(View.Pitch - FMath::RadiansToDegrees(DriftUp / View.Distance),
		Yaw - FMath::RadiansToDegrees(DriftRight / View.Distance), 0.0);
	const FRotationMatrix Level(FRotator(0.0, Yaw, 0.0));
	// The camera steps to the figure's side rather than turning, so the figure stands clear of the panels.
	const FVector Location = Feet - Level.GetUnitAxis(EAxis::X) * View.Distance +
		Level.GetUnitAxis(EAxis::Y) * (FindSideStep(World, View, FigureFraction) + DriftRight) +
		FVector(0.0, 0.0, View.Height + DriftUp);
	Camera.GetCameraComponent()->SetFieldOfView(static_cast<float>(View.FieldOfView));
	Camera.SetActorLocationAndRotation(Location, Look);
}

void AcCharacterSceneCamera::KeepOverGround(FAcCharacterSceneFrame& Frame, const FAcCharacterSceneSpot& Spot,
	float FigureGroundCm, float FigureFraction, const UWorld& World, const UAcWorldStreamer& Streamer)
{
	/** Over what lies on the ground too: snow, stones. */
	static constexpr double LeastOverGround = 20.0;
	const FRotationMatrix Level(FRotator(0.0, Spot.CameraYaw, 0.0));
	const FVector Eye = AcCharacterSceneSpots::FindScenePlace(Spot).FigureCm - Level.GetUnitAxis(EAxis::X) * Frame.Distance +
		Level.GetUnitAxis(EAxis::Y) * FindSideStep(World, AcCharacterSceneFraming::FindView(Frame), FigureFraction);
	float Ground = 0.0f;
	// The world's north is Unreal's -Y.
	if (Streamer.GetTerrainHeightAtAcCm(Eye.X, -Eye.Y, Ground))
	{
		Frame.Height = FMath::Max(Frame.Height, Ground - FigureGroundCm + LeastOverGround);
	}
}

void AcCharacterSceneCamera::Retire(ACameraActor& Camera, AActor* PreviousView)
{
	const UWorld* World = Camera.GetWorld();
	if (APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr)
	{
		Controller->HiddenPrimitiveComponents.Reset();
		if (Controller->GetViewTarget() == &Camera)
		{
			Controller->SetViewTarget(PreviousView ? PreviousView : Controller);
		}
	}
	Camera.Destroy();
}
