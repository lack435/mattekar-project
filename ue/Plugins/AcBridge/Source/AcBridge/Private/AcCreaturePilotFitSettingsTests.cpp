#include "AcCreaturePilotFitSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotFitSettingsTest,
	"AcBridge.CreaturePilot.AuthoredFit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotFitSettingsTest::RunTest(const FString& Parameters)
{
	const FString Json = TEXT(R"({"format":"mattekar-authored-creature-fit-2","left_tilt_degrees":35,"left_hand_offset":[0,0,0],"right_hand_offset":[3.5,-2.3,-2.9],"left_elbow_degrees":0,"right_elbow_degrees":-20})");
	FAcCreaturePilotFitSettings Fit;
	FString Error;
	TestTrue(TEXT("authored constants accepted"), AcReadCreaturePilotFitSettings(Json, Fit, Error));
	TestEqual(TEXT("tilt preserved"), Fit.LeftTiltDegrees, 35.0);
	TestEqual(TEXT("elbow preserved"), Fit.ElbowSwivelDegrees[1], -20.0);
	TestTrue(TEXT("hand offset preserved"), Fit.HandOffset[1].Equals(FVector(3.5,-2.3,-2.9)));
	for (const FString& Invalid : {
		Json.Replace(TEXT("fit-2"), TEXT("fit-1")),
		Json.Replace(TEXT("\"format\""), TEXT("\"right_lift_reach\":0.1,\"format\"")),
		Json.Replace(TEXT(":35"), TEXT(":true")),
		Json.Replace(TEXT(":35"), TEXT(":181")),
		Json.Replace(TEXT("[3.5,-2.3,-2.9]"), TEXT("[51,0,0]")),
		Json.Replace(TEXT("[0,0,0]"), TEXT("[0,0]")),
		Json.Replace(TEXT("\"format\""), TEXT("\"pose\":[],\"format\""))})
	{
		TestFalse(TEXT("malformed or out-of-range fit rejected"), AcReadCreaturePilotFitSettings(Invalid, Fit, Error));
		TestEqual(TEXT("failed parse resets all defaults"), Fit.LeftTiltDegrees, 8.0);
		TestTrue(TEXT("no partial offset survives"), Fit.HandOffset[1].IsZero());
	}
	TestEqual(TEXT("fit-2 keeps the default hand pull-in"), Fit.HandPullIn, 0.12);
	const FString Fit3 = Json.Replace(TEXT("fit-2\""), TEXT("fit-3\",\"hand_pull_in\":0"));
	TestTrue(TEXT("fit-3 accepted"), AcReadCreaturePilotFitSettings(Fit3, Fit, Error));
	TestEqual(TEXT("fit-3 hand pull-in read"), Fit.HandPullIn, 0.0);
	for (const FString& Invalid : {Fit3.Replace(TEXT("\"hand_pull_in\":0"), TEXT("\"hand_pull_in\":0.31")),
		Fit3.Replace(TEXT("\"hand_pull_in\":0"), TEXT("\"hand_pull_in\":-0.1")),
		Fit3.Replace(TEXT(",\"hand_pull_in\":0"), TEXT("")),
		Json.Replace(TEXT("fit-2\""), TEXT("fit-2\",\"hand_pull_in\":0"))})
	{
		TestFalse(TEXT("out-of-range, missing or misplaced hand pull-in rejected"), AcReadCreaturePilotFitSettings(Invalid, Fit, Error));
	}
	TestTrue(TEXT("fit-3 accepted again"), AcReadCreaturePilotFitSettings(Fit3, Fit, Error));
	TestEqual(TEXT("fit-3 keeps the default left wrist limit"), Fit.WristLimitDegrees[0], 5.0);
	TestEqual(TEXT("fit-3 keeps the default right wrist limit"), Fit.WristLimitDegrees[1], 15.0);
	const FString Fit4 = Fit3.Replace(TEXT("fit-3\""), TEXT("fit-4\",\"left_wrist_limit_degrees\":10,\"right_wrist_limit_degrees\":90"));
	TestTrue(TEXT("fit-4 accepted"), AcReadCreaturePilotFitSettings(Fit4, Fit, Error));
	TestEqual(TEXT("fit-4 left wrist limit read"), Fit.WristLimitDegrees[0], 10.0);
	TestEqual(TEXT("fit-4 right wrist limit read"), Fit.WristLimitDegrees[1], 90.0);
	for (const FString& Invalid : {Fit4.Replace(TEXT("\"right_wrist_limit_degrees\":90"), TEXT("\"right_wrist_limit_degrees\":181")),
		Fit4.Replace(TEXT("\"right_wrist_limit_degrees\":90"), TEXT("\"right_wrist_limit_degrees\":0")),
		Fit4.Replace(TEXT(",\"left_wrist_limit_degrees\":10"), TEXT("")),
		Fit3.Replace(TEXT("fit-3\""), TEXT("fit-3\",\"right_wrist_limit_degrees\":90"))})
	{
		TestFalse(TEXT("out-of-range, missing or misplaced wrist limit rejected"), AcReadCreaturePilotFitSettings(Invalid, Fit, Error));
		TestEqual(TEXT("failed parse restores the default right wrist limit"), Fit.WristLimitDegrees[1], 15.0);
	}
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Directory, true);
	TestTrue(TEXT("missing optional file uses defaults"), AcLoadCreaturePilotFitSettings(Directory, Fit, Error));
	TestEqual(TEXT("default tilt unchanged"), Fit.LeftTiltDegrees, 8.0);
	const FString Path = FPaths::Combine(Directory, TEXT("fit.json"));
	TestTrue(TEXT("write fit fixture"), FFileHelper::SaveStringToFile(Json, *Path));
	TestTrue(TEXT("directory load reads authored fit"), AcLoadCreaturePilotFitSettings(Directory, Fit, Error));
	TestEqual(TEXT("directory load retains tilt"), Fit.LeftTiltDegrees, 35.0);
	FFileHelper::SaveStringToFile(TEXT("{}"), *Path);
	TestFalse(TEXT("present invalid file fails load"), AcLoadCreaturePilotFitSettings(Directory, Fit, Error));
	IFileManager::Get().Delete(*Path);
	IFileManager::Get().DeleteDirectory(*Directory);
	return true;
}
#endif
