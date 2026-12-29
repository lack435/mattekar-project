#include "AcHoldPacing.h"
#include "AcAheadAllowance.h"
#include "AcHoldAssetPacer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackagePath.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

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

	TestEqual(TEXT("in play the runtime caches keep the hold's scale"), AcHoldPacing::GetCacheCommitScale(false, 3.0), 3.0);
	TestTrue(TEXT("a covered scene gives them more of a frame"), AcHoldPacing::GetCacheCommitScale(true, 1.0) >= AcHoldPacing::CoveredCacheScale);

	Enabled->Set(0, ECVF_SetByCode);
	TestEqual(TEXT("switched off, a limit keeps the per-frame budgets"), GetBudgetScaleForFrameRateLimit(10.0f), 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoldAssetPacerTest,
	"Mattekar.Streaming.Portal.HoldAssetPacer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoldAssetPacerTest::RunTest(const FString&)
{
	// #9364: a dungeon's meshes arrived over two frames and froze the tunnel for 350 ms.
	TestEqual(TEXT("uploads fill the frame's budget and no more"), FAcHoldAssetPacer::GetMegabytesPerFrame(0.001, 1.0), 25.0, 1e-9);
	TestEqual(TEXT("very dear uploads still make progress"), FAcHoldAssetPacer::GetMegabytesPerFrame(1.0, 1.0), 8.0);
	TestEqual(TEXT("free uploads are still bounded"), FAcHoldAssetPacer::GetMegabytesPerFrame(0.0, 1.0), 48.0);
	TestEqual(TEXT("a 10 fps limit leaves room for more"), FAcHoldAssetPacer::GetMegabytesPerFrame(0.001, 6.0), 75.0, 1e-9);
	// #9552: a town made ready behind the one on show held its frame for 137 ms.
	TestEqual(TEXT("uploads in view of the player take less of a frame"), FAcHoldAssetPacer::GetMegabytesPerFrame(0.001, 1.0, true), 6.0, 1e-9);
	TestEqual(TEXT("dear ones too"), FAcHoldAssetPacer::GetMegabytesPerFrame(1.0, 6.0, true), 1.0);
	TestEqual(TEXT("and cheap ones are bounded sooner"), FAcHoldAssetPacer::GetMegabytesPerFrame(0.0, 6.0, true), 8.0);

	IConsoleVariable* const Slice = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingTimeLimit"));
	if (!TestNotNull(TEXT("the engine's loading slice exists"), Slice))
	{
		return false;
	}
	const float Original = Slice->GetFloat();
	{
		FAcHoldAssetPacer Unpaced(false);
		Unpaced.BeginHold();
		Unpaced.Tick(true, 1.0);
		TestEqual(TEXT("the engine keeps its slice where uploads are not paced"), Slice->GetFloat(), Original);
	}
	{
		FAcHoldAssetPacer Pacer(true);
		Pacer.Tick(false, 1.0);
		TestEqual(TEXT("the engine keeps its slice outside a hold"), Slice->GetFloat(), Original);
		Pacer.BeginHold();
		TestTrue(TEXT("a hold takes the slice over as it begins"), Slice->GetFloat() < Original);
		Pacer.Tick(true, 1.0);
		Pacer.Tick(false, 1.0);
		TestEqual(TEXT("the end of the hold returns it"), Slice->GetFloat(), Original);
		Pacer.Tick(true, 1.0);
	}
	TestEqual(TEXT("so does tearing down in a hold"), Slice->GetFloat(), Original);
	{
		// A scene's pacer begins before the gate's stops, or the other way round.
		FAcHoldAssetPacer Gate(true);
		FAcHoldAssetPacer Scene(true);
		Gate.Tick(true, 1.0, true);
		Scene.Tick(true, 1.0);
		Gate.Tick(false, 1.0);
		TestTrue(TEXT("the slice stays taken while either pacer loads"), Slice->GetFloat() < Original);
		Scene.Tick(false, 1.0);
		TestEqual(TEXT("the last to stop returns the engine's own"), Slice->GetFloat(), Original);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHoldUncookedLoadTest,
	"Mattekar.Streaming.Portal.HoldLoadsUncookedContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHoldUncookedLoadTest::RunTest(const FString&)
{
	// #10188: a hold left uncooked content to the engine's slice, and a slow editor lifted it on an empty town.
	// Nothing else loads during this test, so what finishes was loaded by the pacer.
	FlushAsyncLoading();
	FPackagePath Source;
	if (!TestTrue(TEXT("the source package is mounted"),
		FPackagePath::TryFromPackageName(TEXT("/Engine/BasicShapes/Cube"), Source)))
	{
		return false;
	}
	bool bLoaded = false;
	// A copy under its own name, so it is never in memory already.
	const FName Copy = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/AcHoldUncookedLoad"));
	LoadPackageAsync(Source, Copy, FLoadPackageAsyncDelegate::CreateLambda(
		[&bLoaded](const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
	{
		bLoaded = Package && Result == EAsyncLoadingResult::Succeeded;
	}));
	ON_SCOPE_EXIT
	{
		// The delegate points at this test's stack.
		FlushAsyncLoading();
	};

	FAcHoldAssetPacer Pacer(false);
	for (int32 Frame = 0; Frame < 20 && !bLoaded; ++Frame)
	{
		Pacer.Tick(true, 1.0, true);
	}
	TestFalse(TEXT("in view of the player the engine's own slice does the loading"), bLoaded);
	for (int32 Frame = 0; Frame < 200 && !bLoaded; ++Frame)
	{
		Pacer.Tick(true, 1.0);
		FPlatformProcess::Sleep(0.001f);
	}
	TestTrue(TEXT("behind a hold's cover the pacer loads as well"), bLoaded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAheadAllowanceTest,
	"Mattekar.CharacterScene.AheadAllowance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAheadAllowanceTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT
	{
		FAcAheadAllowance::StartFrame(false);
	};
	const auto Spend = [](double Seconds)
	{
		const FAcAheadAllowance::FSpend Outer;
		const FAcAheadAllowance::FSpend Inner;
		FPlatformProcess::Sleep(static_cast<float>(Seconds));
		return FAcAheadAllowance::GetSecondsLeft();
	};
	FAcAheadAllowance::StartFrame(false);
	Spend(0.002);
	TestTrue(TEXT("off, nothing is limited"), !FAcAheadAllowance::IsSpent() && FAcAheadAllowance::HasRoomForStep() &&
		FAcAheadAllowance::GetSecondsLeft() > 1000.0);

	FAcAheadAllowance::StartFrame(true, 10.0);
	TestTrue(TEXT("a new frame has room for everything"), FAcAheadAllowance::HasRoomForStep());
	const double During = Spend(0.02);
	const double After = FAcAheadAllowance::GetSecondsLeft();
	TestTrue(TEXT("work counts while it runs"), During < 9.985);
	TestTrue(TEXT("once, however deep"), After <= During && After > 2.0 * During - 10.0);
	FPlatformProcess::Sleep(0.002f);
	TestEqual(TEXT("time between pieces of work is not counted"), FAcAheadAllowance::GetSecondsLeft(), After);

	FAcAheadAllowance::StartFrame(true, 0.03);
	Spend(0.02);
	TestTrue(TEXT("past half, a long step waits"), !FAcAheadAllowance::HasRoomForStep());
	Spend(0.02);
	TestTrue(TEXT("and then everything does"), FAcAheadAllowance::IsSpent() && FAcAheadAllowance::GetSecondsLeft() == 0.0);
	FAcAheadAllowance::StartFrame(true, 0.03);
	TestTrue(TEXT("until the next frame"), !FAcAheadAllowance::IsSpent() && FAcAheadAllowance::HasRoomForStep());
	return true;
}

#endif
