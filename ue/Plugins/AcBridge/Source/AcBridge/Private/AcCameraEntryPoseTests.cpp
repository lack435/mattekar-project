#include "AcCameraDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcDepthOfField.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLegacyViewDomain.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"

// #7142: Original View's entry frame is drawn after the camera has ticked with the Remastered view applied. The
// entry puts Original View's resolved pose (and lens) on the camera for that frame, and an entry that does not
// show this frame puts the Remastered pose back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCameraEntryPoseTest, "Mattekar.Camera.OriginalView.EntryPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCameraEntryPoseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Fixture;
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	UAcCameraDomain* Camera = NewObject<UAcCameraDomain>(Bridge);
	Camera->Subsystem = Bridge;
	APlayerController* Controller = Fixture.World->SpawnActor<APlayerController>();
	if (Controller && Fixture.World->GetFirstPlayerController() != Controller)
	{
		// A world not begun for play lists no controller on its own.
		Fixture.World->AddController(Controller);
	}
	if (!TestNotNull(TEXT("the world has a player"), Controller) ||
		!TestTrue(TEXT("and it is the first player"), Fixture.World->GetFirstPlayerController() == Controller))
	{
		return false;
	}

	const FRotator FollowRotation(-20.0, 30.0, 0.0);
	Camera->UpdateCamera(FVector(0.0, 0.0, 200.0), FollowRotation, false, 90.0f, EAcDepthOfFieldShot::Off, 0.0f);
	const ACameraActor* Actor = Cast<ACameraActor>(Camera->GetCameraActor());
	if (!TestNotNull(TEXT("the camera has its actor"), Actor))
	{
		return false;
	}
	TestTrue(TEXT("no entry pose: none is applied"), Camera->GetOriginalViewEntryPose() ==
		UAcCameraDomain::EOriginalViewEntryPose::None && !Camera->ApplyOriginalViewEntryPose());

	Camera->bResolvedOriginalViewEntryPose = true;
	TestTrue(TEXT("a viewer that has not answered keeps the entry waiting"), Camera->GetOriginalViewEntryPose() ==
		UAcCameraDomain::EOriginalViewEntryPose::Waiting && !Camera->ApplyOriginalViewEntryPose());

	// #7157: a viewer that never answers cannot hold the entry: it shows from the camera it has after a short wait.
	UAcLegacyViewDomain* Legacy = NewObject<UAcLegacyViewDomain>(Bridge);
	Legacy->EmulationEntryRequestFrame = GFrameCounter;
	TestFalse(TEXT("requested this frame, the entry waits for a viewer that has not answered"),
		Legacy->ApplyEntryCameraPose(*Camera, 99.0));
	Legacy->EmulationEntryRequestFrame = 0;
	TestFalse(TEXT("the entry waits for the viewer"), Legacy->ApplyEntryCameraPose(*Camera, 100.0));
	TestFalse(TEXT("for a few frames"), Legacy->ApplyEntryCameraPose(*Camera, 100.1));
	TestTrue(TEXT("and no longer"), Legacy->ApplyEntryCameraPose(*Camera, 101.0));
	TestTrue(TEXT("nor on the frames after"), Legacy->ApplyEntryCameraPose(*Camera, 101.1));
	TestFalse(TEXT("having applied no pose"), Legacy->bEntryCameraPoseApplied);

	const FRotator OriginalRotation(-2.0, 30.0, 0.0);
	Camera->OriginalViewEntryPose = UAcCameraDomain::FAppliedPose{FVector(-300.0, 0.0, 180.0), OriginalRotation, false,
		70.0f, EAcDepthOfFieldShot::Off, 0.0f, true};
	TestTrue(TEXT("the viewer's pose is ready"), Camera->GetOriginalViewEntryPose() ==
		UAcCameraDomain::EOriginalViewEntryPose::Ready);
	// #7449: the portal covers the world through a teleport or logoff hold, so a pending entry goes ahead in it (waiting
	// the hold out outlived the entry's deadline). #6113: a pose held through the hold may predate the move: none is put on.
	Legacy->bEntryCameraPoseApplied = false;
	TestTrue(TEXT("a pending entry goes ahead in a teleport hold"), Legacy->ApplyEntryCameraPose(*Camera, 101.5, true));
	TestFalse(TEXT("applying no pose"), Legacy->bEntryCameraPoseApplied);
	Camera->bResolvedOriginalViewEntryPose = true;
	Camera->OriginalViewEntryPose.Reset();
	TestTrue(TEXT("nor waiting for a viewer that has not answered"), Legacy->ApplyEntryCameraPose(*Camera, 105.0, true));
	Camera->OriginalViewEntryPose = UAcCameraDomain::FAppliedPose{FVector(-300.0, 0.0, 180.0), OriginalRotation, false,
		70.0f, EAcDepthOfFieldShot::Off, 0.0f, true};

	// #6113: a warm viewer has the pose before the entry is requested, so the request frame itself is the entry frame.
	Legacy->EmulationEntryRequestFrame = GFrameCounter;
	TestTrue(TEXT("a warm viewer's pose is applied on the frame the entry is requested"),
		Legacy->ApplyEntryCameraPose(*Camera, 102.0) && Legacy->bEntryCameraPoseApplied);
	TestTrue(TEXT("the entry applies it"), Camera->ApplyOriginalViewEntryPose());
	TestTrue(TEXT("the entry frame looks along Original View's pitch, not the follow camera's"),
		Actor->GetActorRotation().Equals(OriginalRotation, 0.001));
	TestEqual(TEXT("through Original View's lens"), Actor->GetCameraComponent()->FieldOfView, 70.0f);

	Camera->RestorePresentedPose();
	TestTrue(TEXT("an entry that did not show puts the follow pose back"),
		Actor->GetActorRotation().Equals(FollowRotation, 0.001));
	TestEqual(TEXT("and its lens"), Actor->GetCameraComponent()->FieldOfView, 90.0f);
	TestFalse(TEXT("with no Original View aspect constraint"), Actor->GetCameraComponent()->bOverrideAspectRatioAxisConstraint);
	Controller->Destroy();
	return true;
}

#endif
