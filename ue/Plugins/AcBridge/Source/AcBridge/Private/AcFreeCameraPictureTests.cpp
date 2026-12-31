#include "AcCinematicCameraDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "ac_bridge_protocol.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcDepthOfField.h"
#include "AcHudLayoutTestViewport.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/TargetPoint.h"
#include "GameFramework/PlayerController.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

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

#endif
