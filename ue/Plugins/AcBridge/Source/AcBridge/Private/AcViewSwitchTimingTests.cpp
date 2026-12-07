#include "AcViewSwitchTiming.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcViewSwitchTimingNoBackbufferTest,
	"Mattekar.UI.OriginalView.SwitchTiming.NoBackbuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcViewSwitchTimingNoBackbufferTest::RunTest(const FString&)
{
	FSlateRenderer* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr;
	if (!TestNotNull(TEXT("Slate has a renderer"), Renderer))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("AC_VIEW_SWITCH request=1 target=original outcome=timeout first_ms=-1.000"));
	AddExpectedMessagePlain(TEXT("AC_VIEW_SWITCH request=2 target=original outcome=canceled first_ms=-1.000"));
	AddExpectedMessagePlain(TEXT("AC_VIEW_SWITCH request=3 target=remastered outcome=canceled first_ms=-1.000"));
	// The window is never registered with Slate, so no backbuffer callback can finish a request.
	const TSharedRef<SWindow> Window = SNew(SWindow);
	{
		FAcViewSwitchTiming Timing(*Renderer, Window);
		const double Now = FPlatformTime::Seconds();
		Timing.Begin(Now - 16.0, true);
		Timing.Submit(false, true, FAcViewSwitchReadiness{});
		TestFalse(TEXT("The tick queues a timeout even without a backbuffer"), Timing.HasPendingRequest());
		Timing.Begin(Now, true);
		Timing.Submit(false, true, FAcViewSwitchReadiness{});
		Timing.Begin(Now, false);
	}
	FlushRenderingCommands();
	return true;
}

#endif
