#include "AcHoldPacing.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoldPacingBudgetScaleTest,
	"Mattekar.Streaming.Portal.HoldPacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoldPacingBudgetScaleTest::RunTest(const FString&)
{
	IConsoleVariable* const Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.hold.FrameTimeBudgets"));
	if (!TestNotNull(TEXT("ac.hold.FrameTimeBudgets exists"), Enabled))
	{
		return false;
	}
	const int32 OriginalEnabled = Enabled->GetInt();
	ON_SCOPE_EXIT
	{
		Enabled->Set(OriginalEnabled, ECVF_SetByCode);
	};
	Enabled->Set(1, ECVF_SetByCode);

	using AcHoldPacing::GetBudgetScaleForFrameRateLimit;
	TestEqual(TEXT("no limit keeps the per-frame budgets"), GetBudgetScaleForFrameRateLimit(0.0f), 1.0);
	TestEqual(TEXT("a limit above the reference rate keeps them"), GetBudgetScaleForFrameRateLimit(144.0f), 1.0);
	TestEqual(TEXT("the reference rate keeps them"), GetBudgetScaleForFrameRateLimit(60.0f), 1.0);
	TestEqual(TEXT("30 fps does two reference frames of work a frame"), GetBudgetScaleForFrameRateLimit(30.0f), 2.0);
	// The developer setup that showed #4480.
	TestEqual(TEXT("10 fps does six"), GetBudgetScaleForFrameRateLimit(10.0f), 6.0);
	TestEqual(TEXT("a very low limit is bounded"), GetBudgetScaleForFrameRateLimit(3.0f),
		AcHoldPacing::MaximumBudgetScale);

	TestEqual(TEXT("a 2 ms slice at 10 fps is 12 ms"), AcHoldPacing::ScaleSeconds(0.002, 6.0), 0.012, 1e-12);
	TestEqual(TEXT("an unbounded (0) budget stays unbounded"), AcHoldPacing::ScaleSeconds(0.0, 6.0), 0.0);
	TestEqual(TEXT("two builds a frame at 10 fps is twelve"), AcHoldPacing::ScaleCount(2, 6.0), 12);
	TestEqual(TEXT("a fractional scale rounds down"), AcHoldPacing::ScaleCount(1, 1.9), 1);
	TestEqual(TEXT("a scale below 1 never shrinks a cap"), AcHoldPacing::ScaleCount(4, 0.25), 4);

	Enabled->Set(0, ECVF_SetByCode);
	TestEqual(TEXT("switched off, a limit keeps the per-frame budgets"), GetBudgetScaleForFrameRateLimit(10.0f), 1.0);
	return true;
}

#endif
