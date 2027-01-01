#include "AcCinematicCameraDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "ac_bridge_protocol.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcDepthOfField.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLobbyDomain.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/TargetPoint.h"
#include "GameFramework/PlayerController.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	class FFreeCameraTestFrames final : public IAcPresentationFrameProvider
	{
	public:
		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override
		{
			return Frame;
		}
		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override
		{
			return World;
		}

	private:
		TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
		TSharedPtr<FWorldPresentationContextV1, ESPMode::ThreadSafe> World =
			MakeShared<FWorldPresentationContextV1, ESPMode::ThreadSafe>();
	};
}

// #10484: the free camera (F8 during Play in the editor) is the player's own picture from another place: the same
// pose and field of view, and no lens of its own, where a playing path keeps the cinematic one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFreeCameraPictureTest, "Mattekar.Camera.Cinematic.FreeCameraPicture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFreeCameraPictureTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Bridge = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcCinematicCameraDomain* Cinematic = Bridge ? Bridge->GetDomain<UAcCinematicCameraDomain>() : nullptr;
	UAcCameraDomain* Camera = Bridge ? Bridge->GetDomain<UAcCameraDomain>() : nullptr;
	APlayerController* Controller = Fixture.World->SpawnActor<APlayerController>();
	if (Controller && Fixture.World->GetFirstPlayerController() != Controller)
	{
		Fixture.World->AddController(Controller);
	}
	if (!TestNotNull(TEXT("the cinematic camera"), Cinematic) || !TestNotNull(TEXT("the camera"), Camera) ||
		!TestNotNull(TEXT("the player"), Controller))
	{
		return false;
	}

	FString Error;
	TestFalse(TEXT("out of world the toggle does nothing"), Cinematic->ToggleFreeCamera(Error));
	Cinematic->bInWorld = true;
	TestFalse(TEXT("nor before there is a camera"), Cinematic->ToggleFreeCamera(Error));

	const TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	const FFreeCameraTestFrames Frames;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.World = Fixture.World;
	Context.bInWorld = true;
	Context.PresentationProvider.Provider = &Frames;

	const FVector FollowLocation(120.0, -40.0, 200.0);
	const FRotator FollowRotation(-20.0, 30.0, 0.0);
	Camera->UpdateCamera(FollowLocation, FollowRotation, false, 105.0f, EAcDepthOfFieldShot::Gameplay, 450.0f);
	const ACameraActor* Actor = Cast<ACameraActor>(Camera->GetCameraActor());
	if (!TestNotNull(TEXT("the camera has its actor"), Actor))
	{
		return false;
	}
	const UCameraComponent& Lens = *Actor->GetCameraComponent();
	const UAcBridgeInput* Input = Bridge->GetInputSource();
	for (int32 Flight = 0; Flight < 10; ++Flight)
	{
		TestTrue(TEXT("the toggle takes off"), Cinematic->ToggleFreeCamera(Error) && Cinematic->IsFreeCamera());
		if (Input)
		{
			TestTrue(TEXT("gameplay input stands aside"), Input->IsGameplayInputSuppressed());
		}
		Cinematic->TickFreeCamera(Context, 0.016f);
		Camera->TickDomain(Context, 0.016f);
		TestTrue(TEXT("from where the view was"), Actor->GetActorLocation().Equals(FollowLocation, 0.01) &&
			Actor->GetActorRotation().Equals(FollowRotation, 0.01));
		TestEqual(TEXT("with its field of view"), Lens.FieldOfView, 105.0f);
		TestEqual(TEXT("no lens focus"), Lens.PostProcessSettings.DepthOfFieldFocalDistance, 0.0f);
		TestEqual(TEXT("no distance blur"), Lens.PostProcessSettings.DepthOfFieldDepthBlurRadius, 0.0f);
		TestTrue(TEXT("and lands"), Cinematic->ToggleFreeCamera(Error) && !Cinematic->IsFreeCamera());
		if (Input)
		{
			TestFalse(TEXT("gameplay input is back"), Input->IsGameplayInputSuppressed());
		}
	}

	// Original View's lens holds the picture's width; the free camera keeps it.
	Camera->UpdateCamera(FollowLocation, FollowRotation, false, 70.0f, EAcDepthOfFieldShot::Off, 0.0f, true);
	Cinematic->ToggleFreeCamera(Error);
	Cinematic->TickFreeCamera(Context, 0.016f);
	Camera->TickDomain(Context, 0.016f);
	TestTrue(TEXT("a flight from Original View keeps its lens"), Lens.bOverrideAspectRatioAxisConstraint);
	Cinematic->ToggleFreeCamera(Error);

	// #10564: a view switch in flight keeps the place, the direction and the lens, both ways, as often as wanted. Original
	// View's own pose is warm before every switch; the flight's pose must win on the entry frame and on the exit frame.
	for (const bool bFromOriginalView : { false, true })
	{
		Camera->UpdateCamera(FollowLocation, FollowRotation, false, 90.0f, EAcDepthOfFieldShot::Off, 0.0f, bFromOriginalView);
		Cinematic->ToggleFreeCamera(Error);
		for (int32 Switch = 0; Switch < 6; ++Switch)
		{
			const FVector Place = FollowLocation + FVector(100.0 * Switch, 50.0, 10.0);
			const FRotator Direction(-5.0 * Switch, 40.0 + 20.0 * Switch, 0.0);
			Cinematic->FreePoseAbsolute.Location = Place + FVector(Fixture.World->OriginLocation);
			Cinematic->FreePoseAbsolute.Rotation = Direction;
			Camera->OriginalViewEntryPose = UAcCameraDomain::FAppliedPose{FVector(1.0, 2.0, 3.0), FRotator(-60.0, 0.0, 0.0),
				false, 70.0f, EAcDepthOfFieldShot::Off, 0.0f, true};
			Camera->NativeViewerMode = EAcCameraView::Follow;
			Cinematic->TickFreeCamera(Context, 0.016f);
			Camera->TickDomain(Context, 0.016f);
			TestFalse(TEXT("the entry has no pose of its own in flight"), Camera->ApplyOriginalViewEntryPose());
			Camera->RefreshForPresentation(Context);
			TestTrue(TEXT("the switch keeps the place"), Actor->GetActorLocation().Equals(Place, 0.01));
			TestTrue(TEXT("and the direction"), Actor->GetActorRotation().Equals(Direction, 0.01));
			TestEqual(TEXT("and the field of view"), Lens.FieldOfView, 90.0f);
			TestEqual(TEXT("and what it holds"), static_cast<bool>(Lens.bOverrideAspectRatioAxisConstraint), bFromOriginalView);
		}
		Cinematic->ToggleFreeCamera(Error);
	}

	// A portal landing zooms and drops the view; taking off in the middle of one keeps the picture and not the landing.
	AcCameraArrival::FImpulse Landing;
	Landing.DropCm = 30.0f;
	Landing.FovDeltaDeg = 8.0f;
	Landing.RollDeg = 5.0f;
	Camera->UpdateCamera(FollowLocation, FollowRotation, false, 105.0f, EAcDepthOfFieldShot::Gameplay, 450.0f);
	Cinematic->ToggleFreeCamera(Error);
	AcCameraArrival::SetImpulse(Fixture.World, Landing.FovDeltaDeg, Landing.RollDeg, Landing.DropCm, 0.0f);
	Cinematic->TickFreeCamera(Context, 0.016f);
	Camera->TickDomain(Context, 0.016f);
	Cinematic->ToggleFreeCamera(Error);
	TestEqual(TEXT("a landing zooms the view"), Lens.FieldOfView, 113.0f);
	TestEqual(TEXT("and tilts it"), Actor->GetActorRotation().Roll, 5.0, 0.01);
	Cinematic->ToggleFreeCamera(Error);
	AcCameraArrival::SetImpulse(Fixture.World, Landing.FovDeltaDeg, Landing.RollDeg, Landing.DropCm, 0.0f);
	Cinematic->TickFreeCamera(Context, 0.016f);
	Camera->TickDomain(Context, 0.016f);
	TestTrue(TEXT("a flight from it does not drop twice"), Actor->GetActorLocation().Equals(FollowLocation - FVector(0.0, 0.0, 30.0), 0.01));
	TestEqual(TEXT("nor zoom twice"), Lens.FieldOfView, 113.0f);
	TestEqual(TEXT("and keeps the tilt while the landing lasts"), Actor->GetActorRotation().Roll, 5.0, 0.01);
	Cinematic->TickFreeCamera(Context, 0.016f);
	Camera->TickDomain(Context, 0.016f);
	TestTrue(TEXT("and ends where the view was"), Actor->GetActorLocation().Equals(FollowLocation, 0.01));
	TestEqual(TEXT("level again"), Actor->GetActorRotation().Roll, 0.0, 0.01);
	TestEqual(TEXT("with its field of view"), Lens.FieldOfView, 105.0f);
	Cinematic->ToggleFreeCamera(Error);

	// #10532: the character stays solid however near the free camera comes. Only a take-off from first person starts
	// inside its head, which stays hidden until the camera has left it once.
	UAcObjectMirror* Mirror = Bridge->GetDomain<UAcObjectMirror>();
	AActor* Player = Fixture.World->SpawnActor<ATargetPoint>();
	if (!TestNotNull(TEXT("the objects"), Mirror) || !TestNotNull(TEXT("the character"), Player))
	{
		return false;
	}
	Context.PlayerGuid = 0x50000001;
	Mirror->Actors.Add(Context.PlayerGuid, Player);
	Camera->bHavePivotHeight = true;
	Camera->PivotHeightCm = 160.0f;
	const FVector Head = Player->GetActorLocation() + FVector(0.0, 0.0, 160.0);
	const auto Fly = [&](const FVector& Location)
	{
		Cinematic->ViewPose.Location = Location;
		Cinematic->bHaveViewPose = true;
		Camera->TickDomain(Context, 0.016f);
	};
	for (const bool bFromFirstPerson : { false, true })
	{
		Camera->UpdateCamera(Head, FollowRotation, false, 105.0f, EAcDepthOfFieldShot::Off, 0.0f);
		Camera->bFirstPersonView = bFromFirstPerson;
		Camera->UpdatePlayerFade(Context.PlayerGuid, bFromFirstPerson ? 1.0f : 0.9f, 0.0f);
		Cinematic->ToggleFreeCamera(Error);
		Fly(Head + FVector(18.0, 0.0, 0.0));
		TestEqual(TEXT("inside the head only a first-person take-off hides it"), Camera->PlayerDissolve, bFromFirstPerson ? 1.0f : 0.0f);
		TestEqual(TEXT("and only that is a first-person view"), Camera->IsFirstPersonView(), bFromFirstPerson);
		Fly(Head + FVector(45.0, 0.0, 0.0));
		TestEqual(TEXT("solid once the camera is out"), Camera->PlayerDissolve, 0.0f);
		Fly(Head);
		TestEqual(TEXT("and solid when it passes through again"), Camera->PlayerDissolve, 0.0f);
		TestFalse(TEXT("which is no first-person view"), Camera->IsFirstPersonView());
		Cinematic->ToggleFreeCamera(Error);
	}
	Mirror->Actors.Remove(Context.PlayerGuid);
	Player->Destroy();

	// A path's pose: the same seam, the cinematic lens.
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const bool bPlayerDepthOfField = PlayerSettings->GetDepthOfFieldEnabled();
	PlayerSettings->SetDepthOfFieldEnabled(true);
	ON_SCOPE_EXIT { PlayerSettings->SetDepthOfFieldEnabled(bPlayerDepthOfField); };
	Cinematic->ViewPose.FovDeg = 60.0f;
	Cinematic->bHaveViewPose = true;
	Camera->TickDomain(Context, 0.016f);
	TestTrue(TEXT("a path keeps its depth of field"), Lens.PostProcessSettings.DepthOfFieldDepthBlurRadius > 0.0f);
	Cinematic->bHaveViewPose = false;
	Cinematic->bInWorld = false;
	Controller->Destroy();
	return true;
}

// #10564: the free camera stands gameplay input aside, but the Original View key still switches the view.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFreeCameraViewKeyTest, "Mattekar.Camera.Cinematic.FreeCameraViewKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFreeCameraViewKeyTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	static const FName Toggle(TEXT("original_view.toggle"));
	FHudLayoutTestViewport Fixture(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Bridge = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	APlayerController* Controller = Fixture.World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("the lobby"), Lobby) || !TestNotNull(TEXT("the player"), Controller))
	{
		return false;
	}
	ON_SCOPE_EXIT { Controller->Destroy(); };
	if (Fixture.World->GetFirstPlayerController() != Controller)
	{
		Fixture.World->AddController(Controller);
	}
	Controller->InitInputSystem();
	TStrongObjectPtr<UAcBridgeInput> Input(NewObject<UAcBridgeInput>());
	Input->SetWorld(Fixture.World);
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetBoundPlayerController(*Input, Controller);
	Access::SetBoundForKeyMatching(*Input, true);
#if WITH_EDITOR
	Input->SetDiagnosticPlatformFocusOverride(true);
#endif
	// As Bind does: the pad's default buttons are laid before a key is pressed, not on the tick after it.
	Access::FollowGamepadSwitch(*Input);
	const int32 ToggleBinding = Access::AddBinding(*Input, Toggle, EKeys::G);
	const int32 ForwardBinding = Access::AddBinding(*Input, TEXT("move.forward"), EKeys::W);

	Input->SetCinematicInputBlocked(true);
	for (int32 Switch = 0; Switch < 2; ++Switch)
	{
		Access::Press(*Input, ForwardBinding);
		Access::Press(*Input, ToggleBinding);
		Input->Tick();
		TestFalse(TEXT("flying forward does not walk the character"), Access::IsBindingActive(*Input, ForwardBinding));
		TestEqual(TEXT("no movement is held"), Access::HeldButtons(*Input), 0u);
		TestTrue(TEXT("the view key reaches the view"), Input->ConsumeActionPressed(Toggle));
		Access::Release(*Input, ToggleBinding);
		TestFalse(TEXT("and is not left held"), Access::IsBindingActive(*Input, ToggleBinding));
	}
	Input->SetReviewInputBlocked(true);
	Access::Press(*Input, ToggleBinding);
	TestFalse(TEXT("another owner of the keyboard still keeps the key"), Input->HasActionPressed(Toggle));
	Input->SetReviewInputBlocked(false);
	Input->SetCinematicInputBlocked(false);
	TestFalse(TEXT("nothing holds input back after the flight"), Input->IsGameplayInputSuppressed());
	return true;
}

#endif
