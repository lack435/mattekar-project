#include "AcFirstUseWaitRecorder.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "UObject/UObjectGlobals.h"

FORCENOINLINE static int32 WaitWhereTheTestSays()
{
	FPlatformProcess::SleepNoStats(0.05f);
	static volatile int32 Waits = 0; // something after the wait, or the compiler jumps to it and leaves no frame
	Waits = Waits + 1;
	return Waits;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaitsAreNamedTest,
	"Mattekar.Feedback.FirstUseWaits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaitsAreNamedTest::RunTest(const FString&)
{
	FCriticalSection LinesLock;
	TArray<FString> Lines;
	const auto Sink = [&LinesLock, &Lines](const FString& Line)
	{
		FScopeLock Lock(&LinesLock);
		Lines.Add(Line);
	};
	const TCHAR* Missing = TEXT("/Game/Mattekar/AcNoSuchPackage");
	{
		FAcFirstUseWaitRecorder Recorder(5.0, Sink);
		WaitWhereTheTestSays();
		Recorder.AddTimed(TEXT("write"), TEXT("long.json"), 30.0);
		Recorder.AddTimed(TEXT("write"), TEXT("short.json"), 1.0);
	}
	const auto Named = [&Lines](const TCHAR* Kind, const TCHAR* Text)
	{
		return Lines.ContainsByPredicate([Kind, Text](const FString& Line)
		{
			return Line.Contains(FString::Printf(TEXT("kind=%s "), Kind)) && Line.Contains(Text);
		});
	};
	TestTrue(TEXT("a wait names the function that waited"), Named(TEXT("wait"), TEXT("WaitWhereTheTestSays")));
	TestTrue(TEXT("a write names its file"), Named(TEXT("write"), TEXT("what=long.json")));
	TestFalse(TEXT("a short write is left out"), Named(TEXT("write"), TEXT("short.json")));
	Lines.Reset();
	{
		// A load is timed for real, so its limits are ones no machine crosses, however busy (#9803): a minute, then none.
		FAcFirstUseWaitRecorder Recorder(60000.0, Sink);
		LoadPackage(nullptr, Missing, LOAD_NoWarn | LOAD_Quiet);
	}
	TestFalse(TEXT("so is a short load"), Named(TEXT("load"), Missing));
	Lines.Reset();
	{
		FAcFirstUseWaitRecorder Recorder(0.0, Sink);
		LoadPackage(nullptr, Missing, LOAD_NoWarn | LOAD_Quiet);
	}
	TestTrue(TEXT("a load names its package"), Named(TEXT("load"), Missing));
	TestTrue(TEXT("and who asked for it"), Named(TEXT("load"), TEXT("FAcWaitsAreNamedTest::RunTest")));
	return true;
}

#endif
