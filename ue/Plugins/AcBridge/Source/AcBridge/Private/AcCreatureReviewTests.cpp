#include "AcCreatureReviewSession.h"
#include "AcCreaturePilotComponent.h"
#include "AcBridgeInput.h"
#include "AcCharacterPresentationDomain.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "AcCreatureRegionMask.h"
#include "AcCreaturePilotFitSettings.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ImageCore.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewClipReadinessTest,
	"AcBridge.CreaturePilot.ReviewClipReadiness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewClipReadinessTest::RunTest(const FString& Parameters)
{
	UAcCharacterPresentationDomain::FAcReviewClip Clip;
	Clip.Frame = 4.5f;
	TestFalse(TEXT("first request starts pending"), Clip.IsRequestedFramePosed());
	Clip.PosedFrame = Clip.Frame;
	Clip.FrameCount = 30;
	TestTrue(TEXT("the applied fractional frame is ready"), Clip.IsRequestedFramePosed());
	Clip.Frame = 7.0f;
	TestFalse(TEXT("seek within a resident clip does not report the old pose ready"), Clip.IsRequestedFramePosed());
	TestEqual(TEXT("scrubbing still has the resident clip length"), Clip.FrameCount, 30.0f);
	Clip.PosedFrame = Clip.Frame;
	TestTrue(TEXT("the seek becomes ready once its frame is applied"), Clip.IsRequestedFramePosed());
	Clip.PosedFrame.Reset();
	TestFalse(TEXT("losing the pose clears readiness"), Clip.IsRequestedFramePosed());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewPlaybackTest,
	"AcBridge.CreaturePilot.ReviewPlayback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewPlaybackTest::RunTest(const FString& Parameters)
{
	FAcCreatureReviewPlayback Timeline;
	TestFalse(TEXT("empty seek refused"), Timeline.Seek(0));
	for (int32 Index = 0; Index < 610; ++Index)
	{
		FAcCreatureReviewSample Sample;
		Sample.Pose.Add(FTransform(FVector(Index, 0, 0)));
		Sample.World.SetTranslation(FVector(0, Index, 0));
		Sample.Time = Index * 0.05;
		FAcObjectAttachmentV1 Attachment;
		Attachment.ObjectId = 17;
		Attachment.PartRelative.SetTranslation(FVector(0, 0, Index));
		Sample.Attachments.Add(Attachment);
		Timeline.Record(MoveTemp(Sample));
	}
	TestEqual(TEXT("bounded recording"), Timeline.Num(), 600);
	Timeline.Seek(-100);
	TestEqual(TEXT("oldest retained pose"), Timeline.Selected()->Pose[0].GetTranslation().X, 10.0);
	TestEqual(TEXT("same sample attachment"), Timeline.Selected()->Attachments[0].PartRelative.GetTranslation().Z, 10.0);
	Timeline.Play();
	Timeline.Advance(0.11);
	TestEqual(TEXT("play follows sample timestamps"), Timeline.Index(), 2);
	Timeline.Advance(100);
	TestEqual(TEXT("play ends at last sample"), Timeline.Index(), 599);
	TestFalse(TEXT("play stops without dropping back into live"), Timeline.IsPlaying());
	Timeline.Live();
	TestNull(TEXT("live releases selected sample"), Timeline.Selected());

	auto Session = MakeShared<FAcCreatureReviewSession>();
	auto* Pilot = NewObject<UAcCreaturePilotComponent>();
	Session->Pilot = Pilot;
	Pilot->ReviewPlayback = Timeline;
	TestTrue(TEXT("MCP-equivalent pause works"), Session->Playback(TEXT("pause")));
	TestTrue(TEXT("pause holds pose"), Pilot->bReviewFrozen);
	TestEqual(TEXT("pause holds attachment"), Pilot->ReviewFrozenAttachments[0].ObjectId, uint32(17));
	Session->Playback(TEXT("step"), -3);
	TestEqual(TEXT("backward step"), Session->FrameIndex(), 596);
	Session->Playback(TEXT("seek"), 2);
	TestEqual(TEXT("seek presents matching pose"), Pilot->ReviewFrozenPose[0].GetTranslation().X, 12.0);
	TestEqual(TEXT("seek presents matching attachment"), Pilot->ReviewFrozenAttachments[0].PartRelative.GetTranslation().Z, 12.0);
	// Exercise the shared success/cancel/failure cleanup, without a GPU or disk writes.
	for (const FString Reason : {FString(TEXT("complete")), FString(TEXT("cancelled")), FString(TEXT("failed"))})
	{
		Session->bCapturing = true;
		Session->bCaptureWasFrozen = false;
		Session->CaptureViews = {{TEXT("front"), TEXT("completed.png"), TEXT("ok")}, {TEXT("back"), FString(), TEXT("pending")}};
		TestFalse(TEXT("pose edits refused during capture"), Session->SetValue(TEXT("grip_x"), 3));
		TestFalse(TEXT("seek refused during capture"), Session->Playback(TEXT("seek"), 0));
		Session->FinishCapture(Reason);
		TestFalse(TEXT("terminal capture releases freeze"), Pilot->bReviewFrozen);
		TestFalse(TEXT("terminal capture clears active state"), Session->IsCapturing());
		TestEqual(TEXT("completed path survives failure/cancel"), Session->CaptureViews[0].Path, FString(TEXT("completed.png")));
		TestTrue(TEXT("unwritten views never reported complete"), Session->CaptureViews[1].Result != TEXT("ok"));
	}
	Session->Playback(TEXT("live"));
	TestFalse(TEXT("live releases freeze"), Pilot->bReviewFrozen);
	TestTrue(TEXT("live releases attachment snapshot"), Pilot->ReviewFrozenAttachments.IsEmpty());
	Session->Playback(TEXT("seek"), 7);
	Session->CapturePreviousPose = *Pilot->ReviewPlayback.Selected();
	Session->bCapturing = true;
	Session->bCaptureWasFrozen = true;
	Pilot->ReviewFrozenPose.Reset();
	Pilot->ReviewFrozenAttachments.Reset();
	Session->CancelCapture();
	TestTrue(TEXT("cancel preserves preexisting pause"), Pilot->bReviewFrozen);
	TestEqual(TEXT("cancel restores paused pose"), Pilot->ReviewFrozenPose[0].GetTranslation().X, 17.0);
	TestEqual(TEXT("cancel restores paused attachment"), Pilot->ReviewFrozenAttachments[0].PartRelative.GetTranslation().Z, 17.0);
	TestEqual(TEXT("cancel preserves cursor"), Session->FrameIndex(), 7);
	Session->CaptureState = TEXT("complete");
	Session->CaptureDirectory = TEXT("old-directory");
	Session->CaptureViews = {{TEXT("front"), TEXT("old.png"), TEXT("ok")}};
	TestFalse(TEXT("capture without world refused"), Session->StartCapture(false));
	TestEqual(TEXT("refusal replaces stale success"), Session->CaptureState, FString(TEXT("rejected")));
	TestTrue(TEXT("refusal clears stale paths"), Session->CaptureViews.IsEmpty() && Session->CaptureDirectory.IsEmpty());
	Session->ReviewWorld = NewObject<UWorld>();
	Pilot->LastPose.Add(FTransform::Identity);
	Session->SetFrozen(false);
	Session->ClipId = 0x03000001;
	TestFalse(TEXT("capture refuses a pending clip rather than holding the previous pose"), Session->StartCapture(false));
	TestTrue(TEXT("pending clip refusal explains how to proceed"), Session->GetMessage().Contains(TEXT("clip pose is pending")));
	// Reach the equipment check with a deliberately frozen sample and a pending
	// clip, without rendering or writing any capture files in this unit test.
	Session->SetFrozen(true);
	Pilot->bReviewEquipmentChanged = true;
	Session->CaptureState = TEXT("complete");
	Session->CaptureDirectory = TEXT("old-directory");
	Session->CaptureViews = {{TEXT("front"), TEXT("old.png"), TEXT("ok")}};
	TestFalse(TEXT("changed equipment refused"), Session->StartCapture(false));
	TestTrue(TEXT("an explicit freeze bypasses the pending clip gate"), Session->GetMessage().Contains(TEXT("Equipment changed")));
	TestEqual(TEXT("equipment refusal replaces stale success"), Session->CaptureState, FString(TEXT("rejected")));
	TestTrue(TEXT("equipment refusal clears stale paths"), Session->CaptureViews.IsEmpty() && Session->CaptureDirectory.IsEmpty());
	Session->ClipId = 0;
	Session->bCapturing = true;
	Session->CaptureState = TEXT("capturing");
	Session->CaptureDirectory = TEXT("active-directory");
	Session->CaptureViews = {{TEXT("front"), FString(), TEXT("pending")}};
	TestFalse(TEXT("repeated capture click refused"), Session->StartCapture(false));
	TestEqual(TEXT("repeated click preserves active set"), Session->CaptureViews.Num(), 1);
	TestEqual(TEXT("repeated click preserves active directory"), Session->CaptureDirectory, FString(TEXT("active-directory")));
	Session->bCapturing = false;
	Session->Playback(TEXT("pause"));
	Session->bCapturing = true;
	Session->bCaptureWasFrozen = true;
	Session->Close();
	TestFalse(TEXT("close cancels capture"), Session->IsCapturing());
	TestFalse(TEXT("close restores live playback"), Pilot->bReviewFrozen);
	TestEqual(TEXT("close discards Local samples"), Pilot->ReviewPlayback.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewFacingTest,
	"AcBridge.CreaturePilot.ReviewFacing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
// A rigid creature's front/back views are labelled by its host's front, not by which way its Local rig was modelled
// (#4342), and a frozen pose keeps that front after the host turns away.
bool FAcCreatureReviewFacingTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	ASkeletalMeshActor* Host = World->SpawnActor<ASkeletalMeshActor>(FVector::ZeroVector, FRotator(0, 30, 0), Spawn);
	AActor* PilotHost = World->SpawnActor<AActor>(Spawn);
	if (!TestNotNull(TEXT("the host is placed"), Host) || !TestNotNull(TEXT("the pilot's actor is placed"), PilotHost))
	{
		return false;
	}
	USkeletalMeshComponent* Driver = Host->GetSkeletalMeshComponent();
	auto* Pilot = NewObject<UAcCreaturePilotComponent>(PilotHost, NAME_None, RF_Transient);
	PilotHost->SetRootComponent(Pilot);
	Pilot->RegisterComponent();
	Pilot->Fit.bRigid = true;
	Pilot->Source = Driver;
	Pilot->SetWorldTransform(Driver->GetComponentTransform());
	const auto Session = MakeShared<FAcCreatureReviewSession>();
	Session->Pilot = Pilot;
	// AC objects face local +Y, which the mirror negates: the host actor faces its -Y.
	const double HostFront = (-Host->GetActorRightVector()).Rotation().Yaw;
	TestEqual(TEXT("a rigid creature faces its host's front"),
		FRotator::NormalizeAxis(Session->GetFacingYaw() - HostFront), 0.0, 0.01);
	Host->SetActorRotation(FRotator(0, 120, 0));
	TestEqual(TEXT("a frozen pose keeps its front after the host turns"),
		FRotator::NormalizeAxis(Session->GetFacingYaw() - HostFront), 0.0, 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewEditsTest,
	"AcBridge.CreaturePilot.ReviewEdits", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewEditsTest::RunTest(const FString& Parameters)
{
	const auto Session = MakeShared<FAcCreatureReviewSession>();
	auto* Pilot = NewObject<UAcCreaturePilotComponent>();
	Pilot->Grips.Hand[1].SetTranslation(FVector(1,2,3));
	Pilot->FitSettings.WristLimitDegrees[1] = 180.0;
	Pilot->FitSettings.HandPullIn = 0.0;
	Session->Pilot = Pilot;
	Session->Baseline = {Pilot->Grips, Pilot->FitSettings};
	Session->Edit = Session->Baseline;
	auto* World = NewObject<UWorld>();
	Session->ReviewWorld = World;
	TestEqual(TEXT("world remains available without controller"), Session->GetWorld(), World);
	Session->BeginEdit();
	TestTrue(TEXT("accept numeric grip edit"), Session->SetValue(TEXT("grip_x"), 5));
	TestEqual(TEXT("edit applies to preview"), Pilot->Grips.Hand[1].GetTranslation().X, 5.0);
	TestEqual(TEXT("left hand untouched"), Pilot->Grips.Hand[0].GetTranslation().X, 0.0);
	Session->SetBaseline(true);
	TestEqual(TEXT("A restores starting grip"), Pilot->Grips.Hand[1].GetTranslation().X, 1.0);
	const int32 UndoCount = Session->UndoStack.Num();
	Session->Control(*World, TEXT("set"), FString(), TEXT("missing"), 0);
	TestTrue(TEXT("rejected MCP edit preserves A"), Session->IsBaseline());
	TestEqual(TEXT("rejected MCP edit preserves history"), Session->UndoStack.Num(), UndoCount);
	TestEqual(TEXT("rejected MCP edit preserves displayed grip"), Pilot->Grips.Hand[1].GetTranslation().X, 1.0);
	Session->SetBaseline(false);
	TestEqual(TEXT("B retains edit"), Pilot->Grips.Hand[1].GetTranslation().X, 5.0);
	Session->Undo();
	TestEqual(TEXT("undo restores one gesture"), Session->GetValue(TEXT("grip_x")), 1.0);
	Session->BeginEdit();
	Session->SetValue(TEXT("hand_z"), 900);
	TestEqual(TEXT("target offset bounded"), Pilot->FitSettings.HandOffset[1].Z, 50.0);
	TestFalse(TEXT("unknown property rejected"), Session->SetValue(TEXT("missing"), 0));
	Session->Reset();
	TestEqual(TEXT("reset restores target"), Pilot->FitSettings.HandOffset[1].Z, 0.0);
	Session->Undo();
	TestEqual(TEXT("reset can be undone"), Pilot->FitSettings.HandOffset[1].Z, 50.0);
	{
		// The copied fit block is a complete fit.json: pasting it keeps the payload's pull-in and wrist limits.
		TSharedPtr<FJsonObject> Copied;
		const TSharedPtr<FJsonObject>* CopiedFit = nullptr;
		TestTrue(TEXT("copy is JSON with a fit block"),
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Session->FormatEdits()), Copied) && Copied &&
			Copied->TryGetObjectField(TEXT("fit"), CopiedFit) && CopiedFit);
		if (CopiedFit)
		{
			FString FitText;
			FJsonSerializer::Serialize((*CopiedFit).ToSharedRef(), TJsonWriterFactory<>::Create(&FitText));
			FAcCreaturePilotFitSettings Read;
			FString Error;
			TestTrue(TEXT("copied fit reads as fit.json"), AcReadCreaturePilotFitSettings(FitText, Read, Error));
			TestEqual(TEXT("copied fit keeps the right wrist limit"), Read.WristLimitDegrees[1], 180.0);
			TestEqual(TEXT("copied fit keeps the hand pull-in"), Read.HandPullIn, 0.0);
			TestEqual(TEXT("copied fit keeps the edited target"), Read.HandOffset[1].Z, 50.0);
		}
	}
	Pilot->LastPose.Add(FTransform(FVector(10,20,30)));
	Session->SetFrozen(true);
	Pilot->LastPose[0].SetTranslation(FVector(40,50,60));
	TestEqual(TEXT("freeze holds independent pose snapshot"), Pilot->ReviewFrozenPose[0].GetTranslation(), FVector(10,20,30));
	auto* Input = NewObject<UAcBridgeInput>();
	Session->InputOwner = Input;
	Input->SetReviewInputBlocked(true);
	TestTrue(TEXT("review blocks input"), Input->bReviewInputBlocked);
	Session->FlyCamera(FVector(1,0,0), 0.1);
	TestEqual(TEXT("orbit camera does not fly"), Session->FreeCameraPosition, FVector::ZeroVector);
	Session->bFreeCamera = true;
	Session->FreeCameraRotation = FRotator(0,90,0);
	Session->FlyCamera(FVector(1,0,0), 0.1);
	TestTrue(TEXT("flight follows camera heading"), Session->FreeCameraPosition.Equals(FVector(0,10,0), 0.0001));
	Session->FreeCameraRotation.Pitch = 70;
	Session->FlyCamera(FVector(0,0,1), 0.1);
	TestTrue(TEXT("vertical flight stays world vertical"), Session->FreeCameraPosition.Equals(FVector(0,10,10), 0.0001));
	Session->FreeCameraRotation = FRotator::ZeroRotator;
	const FVector BeforeFlight = Session->FreeCameraPosition;
	Session->FlyCamera(FVector(1,1,1), 0.1);
	TestTrue(TEXT("diagonal flight does not accelerate"), FMath::IsNearlyEqual(FVector::Distance(BeforeFlight,Session->FreeCameraPosition),10.0,0.0001));
	Session->LookCamera(FVector2D(20,-1000));
	TestEqual(TEXT("mouse look clamps pitch"), Session->FreeCameraRotation.Pitch, 89.0);
	Session->SetValue(TEXT("camera_speed"), 3000);
	TestEqual(TEXT("flight speed bounded"), Session->GetValue(TEXT("camera_speed")), 2000.0);
	Session->Close();
	TestFalse(TEXT("close leaves free camera mode"), Session->IsFreeCamera());
	TestFalse(TEXT("close without controller releases review input"), Input->bReviewInputBlocked);
	TestEqual(TEXT("close restores fit"), Pilot->FitSettings.HandOffset[1].Z, 0.0);
	TestEqual(TEXT("close restores grip"), Pilot->Grips.Hand[1].GetTranslation().X, 1.0);
	TestFalse(TEXT("close releases freeze"), Pilot->bReviewFrozen);
	TestTrue(TEXT("close discards pose snapshot"), Pilot->ReviewFrozenPose.IsEmpty());
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewRebindTest,
	"AcBridge.CreaturePilot.ReviewRebind", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewRebindTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	const auto MakePilot = [World](uint32 ObjectId)
	{
		auto* Pilot = NewObject<UAcCreaturePilotComponent>(World->SpawnActor<AActor>(), NAME_None, RF_Transient);
		Pilot->TargetObjectId = ObjectId;
		Pilot->PartBones = {0};
		return Pilot;
	};
	UAcCreaturePilotComponent* First = MakePilot(42);
	First->Grips.Hand[1].SetTranslation(FVector(1, 2, 3));
	First->LastPose = {FTransform(FVector(10, 0, 0))};
	First->bReviewRecording = true;
	const auto Session = MakeShared<FAcCreatureReviewSession>();
	Session->Pilot = First;
	Session->TargetObjectId = 42;
	Session->Controller = Controller;
	Session->ReviewWorld = World;
	Session->Baseline = {First->Grips, First->FitSettings};
	Session->Edit = Session->Baseline;
	Session->BeginEdit();
	Session->SetValue(TEXT("grip_x"), 5);
	Session->SetFrozen(true);
	Session->Tick(0.1f);
	// Re-freeze at a later pose with no session tick before the pilot is replaced.
	Session->SetFrozen(false);
	First->LastPose = {FTransform(FVector(20, 0, 0))};
	Session->SetFrozen(true);
	First->DestroyComponent();
	MakePilot(43);
	UAcCreaturePilotComponent* Second = MakePilot(42);
	TestTrue(TEXT("review follows the lost pilot"), Session->Tick(0.1f));
	TestTrue(TEXT("rebound to the creature's replacement pilot"), Session->Pilot.Get() == Second);
	TestEqual(TEXT("replacement carries the edited grip"), Second->Grips.Hand[1].GetTranslation().X, 5.0);
	TestEqual(TEXT("undo history kept"), Session->UndoStack.Num(), 1);
	TestTrue(TEXT("replacement records the review"), Second->bReviewRecording);
	TestTrue(TEXT("replacement holds the latest frozen pose"), Second->bReviewFrozen && Second->ReviewFrozenPose.Num() == 1 &&
		Second->ReviewFrozenPose[0].GetTranslation().Equals(FVector(20, 0, 0)));
	Second->bFailed = true;
	TestTrue(TEXT("a failed pilot starts the grace period"), Session->Tick(1.0f) && Session->IsOpen());
	TestEqual(TEXT("failed pilot is given back its starting grip"), Second->Grips.Hand[1].GetTranslation().X, 1.0);
	TestFalse(TEXT("failed pilot stops recording"), Second->bReviewRecording);
	TestFalse(TEXT("no replacement within the grace period closes"), Session->Tick(5.0f));
	TestFalse(TEXT("closed after the grace period"), Session->IsOpen());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureReviewMaterialsTest,
	"AcBridge.CreaturePilot.ReviewMaterials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureReviewMaterialsTest::RunTest(const FString& Parameters)
{
	FAcCreatureReviewMaterials Materials;
	auto* Mesh = NewObject<UStaticMeshComponent>();
	auto* Original = UMaterial::GetDefaultMaterial(MD_Surface);
	auto* Asset = NewObject<UStaticMesh>();
	Asset->GetStaticMaterials().Add(FStaticMaterial(Original));
	Asset->GetStaticMaterials().Add(FStaticMaterial(Original));
	Mesh->SetStaticMesh(Asset);
	auto* Replacement = UMaterialInstanceDynamic::Create(Original, GetTransientPackage());
	Mesh->SetMaterial(0, Original);
	Mesh->SetMaterial(1, Original);
	TestTrue(TEXT("inspection master available"), Materials.IsAvailable());
	Materials.BeginFrame();
	Materials.Color(*Mesh, 0, FLinearColor::Red);
	Materials.Color(*Mesh, 1, FLinearColor::Green);
	Materials.EndFrame();
	TestTrue(TEXT("overrides both slots independently"), Mesh->GetMaterial(0) != Original && Mesh->GetMaterial(0) != Mesh->GetMaterial(1));
	Mesh->SetMaterial(0, Replacement);
	Materials.BeginFrame();
	Materials.Color(*Mesh, 0, FLinearColor::Blue);
	Materials.EndFrame();
	TestEqual(TEXT("departed slot restores"), Mesh->GetMaterial(1), static_cast<UMaterialInterface*>(Original));
	Materials.Restore();
	TestEqual(TEXT("restores newest runtime material"), Mesh->GetMaterial(0), static_cast<UMaterialInterface*>(Replacement));
	Materials.BeginFrame();
	Materials.Color(*Mesh, 0, FLinearColor::Red);
	Materials.EndFrame();
	Mesh->SetMaterial(0, Original);
	Materials.Restore();
	TestEqual(TEXT("close respects intervening runtime replacement"), Mesh->GetMaterial(0), static_cast<UMaterialInterface*>(Original));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureRegionMaskTest,
	"AcBridge.CreaturePilot.ReviewRegionMask", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureRegionMaskTest::RunTest(const FString& Parameters)
{
	FImage Image(4, 1, ERawImageFormat::BGRA8, EGammaSpace::Linear);
	Image.AsBGRA8()[0] = FColor(255,0,0,255);
	Image.AsBGRA8()[1] = FColor(0,255,0,255);
	Image.AsBGRA8()[2] = FColor(0,0,255,255);
	Image.AsBGRA8()[3] = FColor(0,0,0,255);
	FString Error;
	TestTrue(TEXT("all four family weights accepted"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(128,128,0,255);
	TestTrue(TEXT("blended boundary rounding accepted"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(255,255,0,255);
	TestFalse(TEXT("overlapping full coverage refused"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(0,0,0,0);
	TestTrue(TEXT("an untinted texel (alpha 0) accepted"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(255,255,255,255);
	TestTrue(TEXT("an eye (white) accepted"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(255,100,100,255);
	TestTrue(TEXT("an eye's soft edge accepted"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(255,255,100,255);
	TestFalse(TEXT("two full regions under an eye's edge refused"), AcValidateCreatureRegionMask(Image, Error));
	Image.AsBGRA8()[0] = FColor(255,255,0,0);
	TestFalse(TEXT("an untinted texel still keeps its weights within one"), AcValidateCreatureRegionMask(Image, Error));
	TestFalse(TEXT("missing optional mask has no guessed regions"), AcLoadCreatureRegionMask(FString(), Image, Error));
	TestEqual(TEXT("missing mask explained"), Error, FString(TEXT("No authored region mask for this creature.")));
	return true;
}
#endif
