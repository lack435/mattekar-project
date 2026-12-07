#include "AcBugSnapshot.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBugSnapshotOriginalViewBaseTest, "Mattekar.Camera.OriginalView.SnapshotBase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBugSnapshotOriginalViewBaseTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FAcOriginalViewCameraControls Source;
	Source.SetInHeadView();
	Source.SetAimPitch(26.565f);
	const FVector Eye = Source.GetOffset();
	const float Aim = Source.GetAimPitch();
	Source.ToggleMap();

	const TSharedRef<FJsonObject> Pose = MakeShared<FJsonObject>();
	AcBugSnapshot::WriteOriginalViewBase(*Pose, Source);
	FString Text;
	FJsonSerializer::Serialize(Pose, TJsonWriterFactory<>::Create(&Text));
	TSharedPtr<FJsonObject> Parsed;
	FAcOriginalViewViewpoint Base;
	if (!TestTrue(TEXT("Temporary camera base survives snapshot JSON"),
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Parsed) && Parsed &&
		AcBugSnapshot::ReadOriginalViewBase(*Parsed, Base)))
	{
		return false;
	}
	TestFalse(TEXT("Legacy camera fields need no base object"), AcBugSnapshot::ReadOriginalViewBase(FJsonObject{}, Base));

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	Input->RestoreCameraPose(EAcCameraView::Map, -15.0f, 37.0f, 0, &Base);
	TestTrue(TEXT("Restore starts in the saved temporary view"), Input->GetCameraView() == EAcCameraView::Map);
	const int32 Map = Access::AddBinding(*Input, TEXT("camera.map_view"), AcInputKeys::NumPadEnter);
	Access::Press(*Input, Map);
	Access::Release(*Input, Map);
	TestTrue(TEXT("Closing restored map returns in-head"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	TestEqual(TEXT("Restored eye offset is exact"), Input->GetOriginalViewCamera().GetOffset(), Eye);
	TestEqual(TEXT("Restored in-head aim retains its pitch"), Input->GetCameraPitchDeg(), Aim);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBugSnapshotTelelocTest,
	"Mattekar.UI.BugSnapshot.Teleloc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBugSnapshotTelelocTest::RunTest(const FString&)
{
	TestEqual(TEXT("ACE's @teleloc: cell, [x y z], then w x y z"),
		AcBugSnapshot::FormatTeleloc(0xC6A9001Eu, 90.5f, 140.25f, 41.875f, 1.0f, 0.0f, 0.0f, -0.5f),
		FString(TEXT("@teleloc 0xC6A9001E [90.500000 140.250000 41.875000] 1.000000 0.000000 0.000000 -0.500000")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBugSnapshotLogTailTest,
	"Mattekar.UI.BugSnapshot.LogTail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBugSnapshotLogTailTest::RunTest(const FString&)
{
	const FString Log = TEXT("one\nLogInit: Command Line: -a someone -v secret\ntwo\nthe password is x\n")
		TEXT("Native login for TestAccount01\nan auth token line\nthree\nfour\n");
	const TArray<FString> Tail = AcBugSnapshot::TailLogLines(Log, 3, TEXT("testaccount01"));
	TestEqual(TEXT("the last three safe lines, in order"), Tail, TArray<FString>{TEXT("two"), TEXT("three"), TEXT("four")});
	const TArray<FString> All = AcBugSnapshot::TailLogLines(Log, 50, FString());
	TestFalse(TEXT("the command line never appears"), All.ContainsByPredicate([](const FString& Line)
	{
		return Line.Contains(TEXT("secret"));
	}));
	return true;
}

#endif
