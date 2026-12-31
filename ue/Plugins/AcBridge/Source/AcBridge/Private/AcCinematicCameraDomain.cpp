#include "AcCinematicCameraDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "MattekarCursorSubsystem.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// Free camera flight (ac.Cine.Free): world-scale speeds (the wheel scales them, Shift multiplies).
static constexpr double CineFreeSpeedCmPerSecond = 800.0;
static constexpr double CineFreeFastMultiplier = 4.0;
static constexpr int32 CineFreeSpeedMessageKey = 0x43494E45; // "CINE": one on-screen line, replaced in place

// The look rate is per unit of the player input's mouse axis, which carries the legacy 0.07 axis scale (the
// follow camera's look turns 0.7 a unit). A console variable so whoever frames shots can tune the feel live.
static TAutoConsoleVariable<float> CVarCineFreeLookRate(TEXT("ac.Cine.FreeLookRate"), 1.5f,
	TEXT("Free camera (ac.Cine.Free) right-drag look, degrees per mouse-axis unit."));

// The clean feed hides the cursor above gameplay and review leases but below the Settings shell (1000).
static const FName CineCursorLeaseOwner(TEXT("cinematic"));
static constexpr int32 CineCursorLeasePriority = 950;
// While the free camera looks, the cursor is hidden and held in place, as the follow camera's look does.
static const FName CineFreeLookCursorLeaseOwner(TEXT("cinematic.freelook"));

// Unreal's warning overlay is process-wide, including editor worlds sharing one process.
static int32 CineScreenMessageSuppressors = 0;
static bool bCineScreenMessagesWereEnabled = true;

/** What the clean feed changed, so ac.Cine.CleanFeed 0 can put each piece back exactly. */
struct FAcCinematicCleanFeed
{
	int32 Mode = 0;
	FAcConsoleVariableOverride Nameplates;
	FAcConsoleVariableOverride SelectionIndicator;
	FAcConsoleVariableOverride FloatingCombatText;
	TWeakObjectPtr<AHUD> Hud;
	bool bOriginalShowHud = true;
	TWeakObjectPtr<UMattekarCursorSubsystem> Cursor;
};

// The mirrored character's frame in absolute world cm: x is the character's front, y right, z up.
// AC objects face their local +Y and the mirror negates Y, so the actor faces its -Y (the same
// convention as ac_object_shot).
static FTransform CinePlayerFrameFromActor(const AActor& Player, const FVector& WorldOrigin)
{
	const double FacingYaw = (-Player.GetActorRightVector()).Rotation().Yaw;
	return FTransform(FRotator(0.0, FacingYaw, 0.0), Player.GetActorLocation() + WorldOrigin);
}

static bool CineLoadPathFile(const FString& File, FAcCinematicPath& OutPath, FString& OutError)
{
	if (File.IsEmpty() || FPaths::IsRelative(File))
	{
		OutError = FString::Printf(TEXT("path file must be an absolute path: '%s'"), *File);
		return false;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *File))
	{
		OutError = FString::Printf(TEXT("cannot read path file '%s'"), *File);
		return false;
	}
	FString ParseError;
	if (!FAcCinematicPath::Parse(Json, OutPath, ParseError))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(File), *ParseError);
		return false;
	}
	return true;
}

static const TCHAR* CineMoveName(EAcCinematicMove Move)
{
	switch (Move)
	{
	case EAcCinematicMove::Orbit:
		return TEXT("orbit");
	case EAcCinematicMove::Follow:
		return TEXT("follow");
	case EAcCinematicMove::Keyframes:
	default:
		return TEXT("keyframes");
	}
}

static TArray<TSharedPtr<FJsonValue>> CineJsonVector(double X, double Y, double Z)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Add(MakeShared<FJsonValueNumber>(X));
	Values.Add(MakeShared<FJsonValueNumber>(Y));
	Values.Add(MakeShared<FJsonValueNumber>(Z));
	return Values;
}

static UAcCinematicCameraDomain* FindCinematicCameraDomain(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcCinematicCameraDomain>() : nullptr;
}

// ExecConsole splits on spaces, so rejoin the arguments and drop surrounding quotes.
static FString CineJoinArguments(const TArray<FString>& Arguments)
{
	return FString::Join(Arguments, TEXT(" ")).TrimStartAndEnd().TrimQuotes();
}

// Refusals log at Error so the editor's ExecConsole tool reports the call as failed.
static void RunCineCheck(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	const FString File = CineJoinArguments(Arguments);
	FAcCinematicPath Loaded;
	FString Error;
	if (!CineLoadPathFile(File, Loaded, Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE_CHECK refused: %s"), *Error);
		return;
	}
	Output.Logf(TEXT("AC_CINE_CHECK ok move=%s duration=%.2f keyframes=%d"),
		CineMoveName(Loaded.Move), Loaded.DurationSeconds, Loaded.Keyframes.Num());
}

static void RunCinePlay(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: no bridge in this world (start PIE)"));
		return;
	}
	FString Error;
	if (!Cinematic->Play(CineJoinArguments(Arguments), Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE refused: %s"), *Error);
		return;
	}
	Output.Log(Cinematic->DescribeStatus());
}

static void RunCineStop(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: no bridge in this world (start PIE)"));
		return;
	}
	Cinematic->Stop();
	Output.Log(Cinematic->DescribeStatus());
}

static void RunCineStatus(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: no bridge in this world (start PIE)"));
		return;
	}
	Output.Log(Cinematic->DescribeStatus());
}

static void RunCineBookmark(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE_BOOKMARK refused: no bridge in this world (start PIE)"));
		return;
	}
	FString Json;
	FString Error;
	if (!Cinematic->MakeBookmark(CineJoinArguments(Arguments), Json, Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE_BOOKMARK refused: %s"), *Error);
		return;
	}
	Output.Logf(TEXT("AC_CINE_BOOKMARK %s"), *Json);
}

static void RunCineFree(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: no bridge in this world (start PIE)"));
		return;
	}
	const FString Value = CineJoinArguments(Arguments);
	if (Value == TEXT("0"))
	{
		Cinematic->StopFreeCamera();
	}
	else if (Value == TEXT("1"))
	{
		FString Error;
		if (!Cinematic->StartFreeCamera(Error))
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE refused: %s"), *Error);
			return;
		}
	}
	else
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: usage ac.Cine.Free 0|1"));
		return;
	}
	Output.Log(Cinematic->DescribeStatus());
}

static void RunCineCleanFeed(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcCinematicCameraDomain* Cinematic = FindCinematicCameraDomain(World);
	if (!Cinematic)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_CINE refused: no bridge in this world (start PIE)"));
		return;
	}
	const FString Value = CineJoinArguments(Arguments);
	int32 Mode = -1;
	if (Value.Len() == 1 && FChar::IsDigit(Value[0]))
	{
		Mode = Value[0] - TEXT('0');
	}
	FString Error;
	if (!Cinematic->SetCleanFeed(Mode, Error))
	{
		Output.Logf(ELogVerbosity::Error, TEXT("AC_CINE refused: %s"), *Error);
		return;
	}
	Output.Log(Cinematic->DescribeStatus());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineCheckCommand(
	TEXT("ac.Cine.Check"),
	TEXT("Parse a cinematic camera path file without playing it: ac.Cine.Check <absolute path>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineCheck));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCinePlayCommand(
	TEXT("ac.Cine.Play"),
	TEXT("Play a cinematic camera path file on the follow camera: ac.Cine.Play <absolute path>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCinePlay));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineStopCommand(
	TEXT("ac.Cine.Stop"),
	TEXT("Stop the cinematic camera and hand the view back to the follow camera."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineStop));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineStatusCommand(
	TEXT("ac.Cine.Status"),
	TEXT("Print the cinematic camera state: AC_CINE state=idle|playing|done t=.. duration=.. progress=.."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineStatus));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineFreeCommand(
	TEXT("ac.Cine.Free"),
	TEXT("Fly the camera from its current pose: ac.Cine.Free 1 (WASD, Q/E down/up, right-drag look, wheel speed, Shift fast; ")
	TEXT("gameplay input stands aside); ac.Cine.Free 0 hands the view back."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineFree));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineCleanFeedCommand(
	TEXT("ac.Cine.CleanFeed"),
	TEXT("Clean feed for capture: ac.Cine.CleanFeed 1 hides HUD, nameplates, markers, damage numbers, plugin windows ")
	TEXT("and marks, the cursor and Original View's own client UI; 2 keeps damage numbers; 0 restores them."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineCleanFeed));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcCineBookmarkCommand(
	TEXT("ac.Cine.Bookmark"),
	TEXT("Print the current camera as AC_CINE_BOOKMARK {json}, ready to paste as a keyframe: ac.Cine.Bookmark [label]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunCineBookmark));

void UAcCinematicCameraDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
}

void UAcCinematicCameraDomain::Deinitialize()
{
	Stop();
	RestoreCleanFeed();
	bInWorld = false;
	bHavePlayerFrame = false;
	Mirror = nullptr;
	Subsystem = nullptr;
}

void UAcCinematicCameraDomain::OnBridgeLost()
{
	Stop();
	RestoreCleanFeed();
	bInWorld = false;
	bHavePlayerFrame = false;
}

double UAcCinematicCameraDomain::GetElapsedSeconds() const
{
	return State == EAcCinematicPlayState::Idle ? 0.0 : FPlatformTime::Seconds() - ClockStartSeconds;
}

bool UAcCinematicCameraDomain::ResolvePlayerFrame(const FAcFrameContextV2& Ctx, FTransform& OutFrame) const
{
	const FVector WorldOrigin(Ctx.World->OriginLocation);
	if (Mirror)
	{
		if (const AActor* Player = Mirror->FindMirroredActor(Ctx.PlayerGuid))
		{
			OutFrame = CinePlayerFrameFromActor(*Player, WorldOrigin);
			return true;
		}
	}
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	if (!Frame.bHavePlayerPose)
	{
		return false;
	}
	// The follow camera looks along PlayerUeYaw - 90 (its CamYawOffsetDeg): the character's front.
	OutFrame = FTransform(FRotator(0.0, Frame.PlayerUeYaw - 90.0f, 0.0), Frame.PlayerUeLocation + WorldOrigin);
	return true;
}

void UAcCinematicCameraDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	bHaveViewPose = false;
	if (!Ctx.bInWorld || !Ctx.World)
	{
		bInWorld = false;
		bHavePlayerFrame = false;
		if (State != EAcCinematicPlayState::Idle || bFreeCamera)
		{
			UE_LOG(LogAcCamera, Log, TEXT("cinematic camera stopped: left the world"));
			Stop();
		}
		if (CleanFeed && CleanFeed->Mode != 0)
		{
			UE_LOG(LogAcCamera, Log, TEXT("cinematic clean feed ended: left the world"));
			RestoreCleanFeed();
		}
		return;
	}
	bInWorld = true;
	PlayerGuid = Ctx.PlayerGuid;
	bHavePlayerFrame = ResolvePlayerFrame(Ctx, PlayerFrameAbsolute);
	if (CleanFeed && CleanFeed->Mode != 0)
	{
		ApplyCleanFeedPresentation();
	}
	if (bFreeCamera)
	{
		TickFreeCamera(Ctx, Dt);
		return;
	}
	if (State == EAcCinematicPlayState::Idle)
	{
		return;
	}

	// A path that needs the player waits (or holds its last pose) while the player is unavailable.
	if (State == EAcCinematicPlayState::Playing && (bHavePlayerFrame || !Path.NeedsPlayer()))
	{
		// Keyframe and orbit moves sample the anchor once; a follow tracks it every frame.
		if (!bAnchorSampled || Path.Move == EAcCinematicMove::Follow)
		{
			switch (Path.AnchorKind)
			{
			case EAcCinematicAnchorKind::Player:
				AnchorAbsolute = PlayerFrameAbsolute;
				break;
			case EAcCinematicAnchorKind::Point:
				AnchorAbsolute = FTransform(Path.AnchorPointAbsoluteCm);
				break;
			case EAcCinematicAnchorKind::World:
			default:
				AnchorAbsolute = FTransform::Identity;
				break;
			}
			bAnchorSampled = true;
		}
		FVector LookAt{FVector::ZeroVector};
		const FVector* LookAtAbsolute = nullptr;
		if (Path.bHasLookAt)
		{
			LookAt = Path.LookAtKind == EAcCinematicAnchorKind::Player
				? PlayerFrameAbsolute.TransformPosition(Path.LookAtOffsetCm) : Path.LookAtPointAbsoluteCm;
			LookAtAbsolute = &LookAt;
		}
		const double Elapsed = GetElapsedSeconds();
		FAcCinematicPose Pose = AcEvaluateCinematicPath(Path, Elapsed, AnchorAbsolute, LookAtAbsolute);
		if (Path.Move == EAcCinematicMove::Follow)
		{
			FollowLocationAbsolute = bHaveFollowLocation
				? AcCinematicFollowSmooth(FollowLocationAbsolute, Pose.Location, Path.Follow.LagSeconds, Dt)
				: Pose.Location;
			bHaveFollowLocation = true;
			Pose.Location = FollowLocationAbsolute;
			if (Pose.bHasLookTarget)
			{
				Pose.Rotation = AcCinematicLookRotation(Pose.Location, Pose.LookTarget);
			}
		}
		AbsolutePose = Pose;
		bHaveAbsolutePose = true;
		if (Path.IsFinishedAt(Elapsed))
		{
			// The end holds this pose until Stop.
			State = EAcCinematicPlayState::Done;
			UE_LOG(LogAcCamera, Log, TEXT("cinematic camera done: %s"), *PathFile);
		}
	}
	if (!bHaveAbsolutePose)
	{
		return;
	}
	// Absolute -> this frame's rebased world (the streamer has already applied any rebase).
	const FVector WorldOrigin(Ctx.World->OriginLocation);
	ViewPose = AbsolutePose;
	ViewPose.Location -= WorldOrigin;
	ViewPose.LookTarget -= WorldOrigin;
	bHaveViewPose = true;
}

bool UAcCinematicCameraDomain::GetViewPose(FAcCinematicPose& OutPose) const
{
	if (!bHaveViewPose)
	{
		return false;
	}
	OutPose = ViewPose;
	return true;
}

bool UAcCinematicCameraDomain::IsFollowingPlayer() const
{
	// Playing only: a finished path holds its last pose, which no longer moves with the character.
	return bHaveViewPose && !bFreeCamera && State == EAcCinematicPlayState::Playing &&
		Path.Move == EAcCinematicMove::Follow && Path.AnchorKind == EAcCinematicAnchorKind::Player;
}

bool UAcCinematicCameraDomain::Play(const FString& File, FString& OutError)
{
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	FAcCinematicPath Loaded;
	if (!CineLoadPathFile(File, Loaded, OutError))
	{
		return false;
	}
	Stop();
	Path = MoveTemp(Loaded);
	PathFile = File;
	State = EAcCinematicPlayState::Playing;
	ClockStartSeconds = FPlatformTime::Seconds();
	UE_LOG(LogAcCamera, Log, TEXT("cinematic camera playing %s (move=%s duration=%.2f)"),
		*PathFile, CineMoveName(Path.Move), Path.DurationSeconds);
	return true;
}

void UAcCinematicCameraDomain::Stop()
{
	StopPath();
	StopFreeCamera();
}

void UAcCinematicCameraDomain::StopPath()
{
	if (State != EAcCinematicPlayState::Idle)
	{
		UE_LOG(LogAcCamera, Log, TEXT("cinematic camera stopped: %s"), *PathFile);
	}
	State = EAcCinematicPlayState::Idle;
	Path = FAcCinematicPath();
	PathFile.Reset();
	ClockStartSeconds = 0.0;
	bAnchorSampled = false;
	AnchorAbsolute = FTransform::Identity;
	bHaveFollowLocation = false;
	bHaveAbsolutePose = false;
	bHaveViewPose = false;
}

bool UAcCinematicCameraDomain::IsCleanFeedActive() const
{
	return CleanFeed && CleanFeed->Mode != 0;
}

FString UAcCinematicCameraDomain::DescribeStatus() const
{
	const TCHAR* StateName = TEXT("idle");
	double Elapsed = 0.0;
	if (State == EAcCinematicPlayState::Playing)
	{
		StateName = TEXT("playing");
		Elapsed = GetElapsedSeconds();
		if (Path.DurationSeconds > 0.0)
		{
			Elapsed = FMath::Min(Elapsed, Path.DurationSeconds);
		}
	}
	else if (State == EAcCinematicPlayState::Done)
	{
		StateName = TEXT("done");
		Elapsed = Path.DurationSeconds;
	}
	else if (bFreeCamera)
	{
		StateName = TEXT("free");
	}
	const bool bIdle = State == EAcCinematicPlayState::Idle;
	return FString::Printf(TEXT("AC_CINE state=%s t=%.2f duration=%.2f progress=%.3f move=%s file=%s clean_feed=%d"),
		StateName, Elapsed, Path.DurationSeconds, bIdle ? 0.0 : Path.GetProgress(Elapsed),
		bIdle ? TEXT("none") : CineMoveName(Path.Move), bIdle ? TEXT("none") : *PathFile,
		CleanFeed ? CleanFeed->Mode : 0);
}

UWorld* UAcCinematicCameraDomain::GetBridgeWorld() const
{
	return Subsystem ? Subsystem->GetWorld() : nullptr;
}

bool UAcCinematicCameraDomain::StartFreeCamera(FString& OutError)
{
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	const UAcCameraDomain* CameraDomain = Subsystem ? Subsystem->GetDomain<UAcCameraDomain>() : nullptr;
	const ACameraActor* Camera = CameraDomain ? Cast<ACameraActor>(CameraDomain->GetCameraActor()) : nullptr;
	const UWorld* World = Camera ? Camera->GetWorld() : nullptr;
	if (!Camera || !World)
	{
		OutError = TEXT("no Mattekar camera yet (start PIE in world)");
		return false;
	}
	if (bFreeCamera)
	{
		return true;
	}
	StopPath();
	// Start exactly where the view is now, in absolute cm so an origin rebase mid-flight does not move it.
	FreePoseAbsolute = FAcCinematicPose();
	// A portal landing's drop, roll and zoom stay out: the camera adds them to the flight's own pose too.
	FVector Location = FVector::ZeroVector;
	CameraDomain->GetViewWithoutLanding(Location, FreePoseAbsolute.FovDeg);
	FreePoseAbsolute.Location = Location + FVector(World->OriginLocation);
	FreePoseAbsolute.Rotation = Camera->GetActorRotation().GetNormalized();
	FreePoseAbsolute.Rotation.Roll = 0.0;
	const UCameraComponent* CameraComponent = Camera->GetCameraComponent();
	bFreeOriginalViewLens = CameraComponent && CameraComponent->bOverrideAspectRatioAxisConstraint;
	bFreeCamera = true;
	if (UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		Input->SetCinematicInputBlocked(true);
		BlockedInput = Input;
	}
	UE_LOG(LogAcCamera, Log, TEXT("cinematic free camera on at %s"), *FreePoseAbsolute.Location.ToString());
	return true;
}

bool UAcCinematicCameraDomain::ToggleFreeCamera(FString& OutError)
{
	if (bFreeCamera)
	{
		StopFreeCamera();
		return true;
	}
	return StartFreeCamera(OutError);
}

void UAcCinematicCameraDomain::StopFreeCamera()
{
	if (bFreeCamera)
	{
		UE_LOG(LogAcCamera, Log, TEXT("cinematic free camera off"));
		bHaveViewPose = false;
	}
	bFreeCamera = false;
	EndFreeLook();
	ReleaseCinematicInput();
	// The speed readout is drawn outside the HUD the clean feed hides; a take always ends free flight first
	// (Play stops it), so clearing it here keeps it out of every capture.
	if (GEngine)
	{
		GEngine->RemoveOnScreenDebugMessage(CineFreeSpeedMessageKey);
	}
}

void UAcCinematicCameraDomain::BeginFreeLook(UWorld& World)
{
	bFreeLooking = true;
	if (UMattekarCursorSubsystem* Cursor = World.GetGameInstance()
		? World.GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
	{
		Cursor->SetVisibilityLease(CineFreeLookCursorLeaseOwner, false, CineCursorLeasePriority);
	}
	// Capture the viewport with raw (high-precision) mouse input so a drag is never stopped by the screen edge;
	// gameplay input stands aside in free flight, so its own look capture never runs.
	const UGameViewportClient* Viewport = World.GetGameViewport();
	const TSharedPtr<SViewport> Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
	FWidgetPath WidgetPath;
	if (!FSlateApplication::IsInitialized() || !Widget.IsValid() ||
		!FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget.ToSharedRef(), WidgetPath))
	{
		return;
	}
	FSlateApplication::Get().ProcessReply(WidgetPath, FReply::Handled().CaptureMouse(Widget.ToSharedRef())
		.UseHighPrecisionMouseMovement(Widget.ToSharedRef()).SetUserFocus(Widget.ToSharedRef()), nullptr, nullptr);
	FreeLookViewport = Widget;
}

void UAcCinematicCameraDomain::EndFreeLook()
{
	if (!bFreeLooking)
	{
		return;
	}
	bFreeLooking = false;
	if (const TSharedPtr<SViewport> Widget = FreeLookViewport.Pin();
		Widget.IsValid() && FSlateApplication::IsInitialized() && Widget->HasMouseCapture())
	{
		FWidgetPath WidgetPath;
		FSlateApplication::Get().GeneratePathToWidgetUnchecked(Widget.ToSharedRef(), WidgetPath, EVisibility::All);
		FSlateApplication::Get().ProcessReply(WidgetPath, FReply::Handled().ReleaseMouseCapture(), nullptr, nullptr);
	}
	FreeLookViewport.Reset();
	if (const UWorld* World = GetBridgeWorld())
	{
		if (UMattekarCursorSubsystem* Cursor = World->GetGameInstance()
			? World->GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
		{
			Cursor->ClearVisibilityLease(CineFreeLookCursorLeaseOwner);
		}
	}
}

void UAcCinematicCameraDomain::ReleaseCinematicInput()
{
	if (UAcBridgeInput* Input = BlockedInput.Get())
	{
		Input->SetCinematicInputBlocked(false);
	}
	BlockedInput.Reset();
}

void UAcCinematicCameraDomain::TickFreeCamera(const FAcFrameContextV2& Ctx, float Dt)
{
	if (const APlayerController* Controller = Ctx.World->GetFirstPlayerController())
	{
		// Right-drag looks, as the follow camera's look does; the keys fly along the new view.
		if (Controller->IsInputKeyDown(EKeys::RightMouseButton))
		{
			if (!bFreeLooking)
			{
				BeginFreeLook(*Ctx.World);
			}
			float MouseX = 0.0f;
			float MouseY = 0.0f;
			Controller->GetInputMouseDelta(MouseX, MouseY);
			FreePoseAbsolute.Rotation = AcCinematicFreeLook(FreePoseAbsolute.Rotation, FVector2D(MouseX, MouseY),
				CVarCineFreeLookRate.GetValueOnGameThread());
		}
		else if (bFreeLooking)
		{
			EndFreeLook();
		}
		const FVector Axes(
			static_cast<double>(Controller->IsInputKeyDown(EKeys::W)) - static_cast<double>(Controller->IsInputKeyDown(EKeys::S)),
			static_cast<double>(Controller->IsInputKeyDown(EKeys::D)) - static_cast<double>(Controller->IsInputKeyDown(EKeys::A)),
			static_cast<double>(Controller->IsInputKeyDown(EKeys::E)) - static_cast<double>(Controller->IsInputKeyDown(EKeys::Q)));
		// The wheel steps the flight speed, as the editor's own viewport camera does (gameplay zoom stands aside).
		const int32 WheelSteps = static_cast<int32>(Controller->WasInputKeyJustPressed(EKeys::MouseScrollUp)) -
			static_cast<int32>(Controller->WasInputKeyJustPressed(EKeys::MouseScrollDown));
		if (WheelSteps != 0)
		{
			FreeSpeedScale = AcCinematicFreeSpeedScale(FreeSpeedScale, WheelSteps);
			const double MetersPerSecond = CineFreeSpeedCmPerSecond * FreeSpeedScale / 100.0;
			UE_LOG(LogAcCamera, Log, TEXT("cinematic free camera speed x%.3g (%.3g m/s)"), FreeSpeedScale,
				MetersPerSecond);
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(CineFreeSpeedMessageKey, 1.5f, FColor::White, FString::Printf(
					TEXT("Free camera speed x%.3g (%.3g m/s, Shift x%.0f)"), FreeSpeedScale, MetersPerSecond,
					CineFreeFastMultiplier));
			}
		}
		const bool bFast = Controller->IsInputKeyDown(EKeys::LeftShift) || Controller->IsInputKeyDown(EKeys::RightShift);
		FreePoseAbsolute.Location = AcCinematicFreeFlyStep(FreePoseAbsolute.Location, FreePoseAbsolute.Rotation, Axes,
			CineFreeSpeedCmPerSecond * FreeSpeedScale * (bFast ? CineFreeFastMultiplier : 1.0), Dt);
	}
	// Absolute -> this frame's rebased world, as a path pose is.
	ViewPose = FreePoseAbsolute;
	ViewPose.Location -= FVector(Ctx.World->OriginLocation);
	bHaveViewPose = true;
}

bool UAcCinematicCameraDomain::SetCleanFeed(int32 Mode, FString& OutError)
{
	if (Mode < 0 || Mode > 2)
	{
		OutError = TEXT("usage ac.Cine.CleanFeed 0|1|2");
		return false;
	}
	if (Mode == 0)
	{
		RestoreCleanFeed();
		return true;
	}
	if (!bInWorld)
	{
		OutError = TEXT("not in world");
		return false;
	}
	if (!CleanFeed)
	{
		CleanFeed = MakePimpl<FAcCinematicCleanFeed>();
	}
	if (CleanFeed->Mode == 0)
	{
		if (CineScreenMessageSuppressors == 0)
		{
			bCineScreenMessagesWereEnabled = GAreScreenMessagesEnabled;
			GAreScreenMessagesEnabled = false;
		}
		++CineScreenMessageSuppressors;
	}
	CleanFeed->Mode = Mode;
	CleanFeed->Nameplates.Apply(TEXT("ac.Nameplates"), TEXT("0"));
	CleanFeed->SelectionIndicator.Apply(TEXT("ac.SelectionIndicator"), TEXT("0"));
	if (Mode == 2)
	{
		// Combat shots keep their damage numbers: the variable stays (or goes back to) the player's own.
		CleanFeed->FloatingCombatText.Restore();
	}
	else
	{
		CleanFeed->FloatingCombatText.Apply(TEXT("ac.FloatingCombatText"), TEXT("0"));
	}
	ApplyCleanFeedPresentation();
	UE_LOG(LogAcCamera, Log, TEXT("cinematic clean feed %d"), Mode);
	return true;
}

void UAcCinematicCameraDomain::ApplyCleanFeedPresentation()
{
	UWorld* World = GetBridgeWorld();
	if (!CleanFeed || !World)
	{
		return;
	}
	if (!CleanFeed->Hud.IsValid())
	{
		const APlayerController* Controller = World->GetFirstPlayerController();
		if (AHUD* Hud = Controller ? Controller->GetHUD() : nullptr)
		{
			// AcHudVisibility::ForWorld collapses every native HUD panel while bShowHUD is off.
			CleanFeed->Hud = Hud;
			CleanFeed->bOriginalShowHud = Hud->bShowHUD;
			Hud->bShowHUD = false;
		}
	}
	if (!CleanFeed->Cursor.IsValid())
	{
		const UGameInstance* GameInstance = World->GetGameInstance();
		if (UMattekarCursorSubsystem* Cursor = GameInstance ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
		{
			Cursor->SetVisibilityLease(CineCursorLeaseOwner, false, CineCursorLeasePriority);
			CleanFeed->Cursor = Cursor;
		}
	}
}

void UAcCinematicCameraDomain::RestoreCleanFeed()
{
	if (!CleanFeed)
	{
		return;
	}
	if (CleanFeed->Mode != 0)
	{
		if (--CineScreenMessageSuppressors == 0)
		{
			GAreScreenMessagesEnabled = bCineScreenMessagesWereEnabled;
		}
		UE_LOG(LogAcCamera, Log, TEXT("cinematic clean feed off"));
	}
	CleanFeed->Nameplates.Restore();
	CleanFeed->SelectionIndicator.Restore();
	CleanFeed->FloatingCombatText.Restore();
	if (AHUD* Hud = CleanFeed->Hud.Get())
	{
		Hud->bShowHUD = CleanFeed->bOriginalShowHud;
	}
	CleanFeed->Hud.Reset();
	if (UMattekarCursorSubsystem* Cursor = CleanFeed->Cursor.Get())
	{
		Cursor->ClearVisibilityLease(CineCursorLeaseOwner);
	}
	CleanFeed->Cursor.Reset();
	CleanFeed->Mode = 0;
}

bool UAcCinematicCameraDomain::MakeBookmark(const FString& Label, FString& OutJson, FString& OutError) const
{
	const UAcCameraDomain* CameraDomain = Subsystem ? Subsystem->GetDomain<UAcCameraDomain>() : nullptr;
	const ACameraActor* Camera = CameraDomain ? Cast<ACameraActor>(CameraDomain->GetCameraActor()) : nullptr;
	const UWorld* World = Camera ? Camera->GetWorld() : nullptr;
	if (!Camera || !World)
	{
		OutError = TEXT("no Mattekar camera yet (start PIE in world)");
		return false;
	}
	const FVector WorldOrigin(World->OriginLocation);
	const FVector CameraAbsolute = Camera->GetActorLocation() + WorldOrigin;
	const FRotator CameraRotation = Camera->GetActorRotation();
	const UCameraComponent* CameraComponent = Camera->GetCameraComponent();
	const float FovDeg = CameraComponent ? CameraComponent->FieldOfView : 90.0f;

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("name"), Label.IsEmpty() ? TEXT("bookmark") : Label);
	// A keyframe needs a time; 0 makes the bookmark a valid static framing as pasted.
	Root->SetNumberField(TEXT("t"), 0.0);
	Root->SetArrayField(TEXT("camera_absolute_cm"), CineJsonVector(CameraAbsolute.X, CameraAbsolute.Y, CameraAbsolute.Z));
	Root->SetArrayField(TEXT("rotation_pitch_yaw_roll"),
		CineJsonVector(CameraRotation.Pitch, CameraRotation.Yaw, CameraRotation.Roll));
	Root->SetNumberField(TEXT("fov_degrees"), FovDeg);
	Root->SetArrayField(TEXT("world_origin_cm"), CineJsonVector(WorldOrigin.X, WorldOrigin.Y, WorldOrigin.Z));

	// The same framing in the character frame, for a player-anchored keyframe.
	FTransform PlayerFrame = PlayerFrameAbsolute;
	bool bHavePlayer = bHavePlayerFrame;
	if (Mirror)
	{
		if (const AActor* Player = Mirror->FindMirroredActor(PlayerGuid))
		{
			PlayerFrame = CinePlayerFrameFromActor(*Player, WorldOrigin);
			bHavePlayer = true;
		}
	}
	if (bHavePlayer)
	{
		const FVector Offset = PlayerFrame.InverseTransformPosition(CameraAbsolute);
		const TSharedRef<FJsonObject> PlayerLocal = MakeShared<FJsonObject>();
		PlayerLocal->SetArrayField(TEXT("offset_cm"), CineJsonVector(Offset.X, Offset.Y, Offset.Z));
		PlayerLocal->SetNumberField(TEXT("yaw_deg"),
			FRotator::NormalizeAxis(CameraRotation.Yaw - PlayerFrame.Rotator().Yaw));
		PlayerLocal->SetNumberField(TEXT("pitch_deg"), CameraRotation.Pitch);
		Root->SetObjectField(TEXT("player_local"), PlayerLocal);
	}

	OutJson.Reset();
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutJson);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		OutError = TEXT("bookmark JSON serialization failed");
		return false;
	}
	return true;
}
