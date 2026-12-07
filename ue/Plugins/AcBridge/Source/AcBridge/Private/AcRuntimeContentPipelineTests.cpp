// The runtime content cache's preparation pipeline (#4507): worker lanes prepare requests back to
// back without waiting for a game tick, within a byte pool of two full per-item budgets, and the
// game thread commits them within a per-tick time slice.

#include "AcRuntimeContentCacheDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

static FString AcPipelineFixture()
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("runtime_content"),
		TEXT("fixtures"), TEXT("synthetic.accontent")));
}

// The fixture's three textures, which commit. (Its static mesh names content the fixture does not carry, so
// it fails to prepare: a handled item that releases its reservation without committing.)
static void AcRequestFixtureTextures(UAcRuntimeContentCacheDomain& Cache)
{
	Cache.RequestRuntimeTexture(0x06000001, 0);
	Cache.RequestRuntimeTexture(0x06000001, 0x04000003);
	Cache.RequestRuntimeTexture(0x06000001, 0x84000003);
}

// Items the game thread has finished with: committed, or failed to load.
static uint64 AcHandledCount(const UAcRuntimeContentCacheDomain& Cache)
{
	const FAcRuntimeContentCacheStats Stats = Cache.GetStats();
	return Stats.CommitCount + Stats.LoadFailures;
}

// Pump until Target items are handled or the deadline passes; true when they were.
static bool AcPumpUntilHandled(UAcRuntimeContentCacheDomain& Cache, uint64 Target)
{
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (AcHandledCount(Cache) < Target && FPlatformTime::Seconds() < Deadline)
	{
		Cache.Pump();
		FPlatformProcess::SleepNoStats(0.001f);
	}
	return AcHandledCount(Cache) >= Target;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentPipelineTest,
	"Mattekar.RuntimeContent.Pipeline.PreparesBetweenTicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentPipelineTest::RunTest(const FString&)
{
	constexpr uint64 Budget = 64ull * 1024ull * 1024ull;
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	FString Error;
	if (!TestTrue(TEXT("fixture archive mounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error)))
	{
		AddError(Error);
		Cache->Deinitialize();
		return false;
	}
	AcRequestFixtureTextures(*Cache);

	// One pump hands the requests to the lanes. With no further tick, the lanes keep preparing: every
	// item is prepared before the game thread pumps again. (With one start per slot per tick, at most
	// two could be.)
	Cache->Pump();
	const double PrepareDeadline = FPlatformTime::Seconds() + 10.0;
	while (Cache->GetStats().PreparedCount + static_cast<int32>(AcHandledCount(*Cache)) < 3 &&
		FPlatformTime::Seconds() < PrepareDeadline)
	{
		FPlatformProcess::SleepNoStats(0.001f);
	}
	const FAcRuntimeContentCacheStats Prepared = Cache->GetStats();
	TestEqual(TEXT("all three items prepare between ticks"),
		Prepared.PreparedCount + static_cast<int32>(AcHandledCount(*Cache)), 3);
	TestEqual(TEXT("the lanes have returned with nothing left to prepare"), Prepared.ActiveTasks, 0);

	TestTrue(TEXT("every prepared item commits"), AcPumpUntilHandled(*Cache, 3));
	TestEqual(TEXT("all three commit"), Cache->GetStats().CommitCount, 3ull);
	TestNotNull(TEXT("a texture is resident"), Cache->FindRuntimeTexture(0x06000001, 0x84000003));
	const FAcRuntimeContentCacheStats Committed = Cache->GetStats();
	TestTrue(TEXT("preparation pressure is measured"), Committed.MaximumPreparationPressureBytes > 0);
	TestTrue(TEXT("preparation pressure stays within two per-item budgets"),
		Committed.MaximumPreparationPressureBytes <= 2 * Budget);
	TestEqual(TEXT("nothing is left prepared"), Committed.PreparedCount, 0);
	Cache->Deinitialize();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentPipelineReleaseTest,
	"Mattekar.RuntimeContent.Pipeline.ReleasesPoolBytes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentPipelineReleaseTest::RunTest(const FString&)
{
	// A budget small enough that the pool (two per-item budgets) cannot hold two items' reservations
	// and a third: work that leaked its reservation would stall every later request.
	constexpr uint64 Budget = 1024ull * 1024ull;
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	FString Error;
	if (!TestTrue(TEXT("fixture archive mounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error)))
	{
		AddError(Error);
		Cache->Deinitialize();
		return false;
	}
	Cache->RequestRuntimeTexture(0x06000001, 0);
	Cache->RequestRuntimeTexture(0x06000001, 0x04000003);
	TestTrue(TEXT("a first pair commits"), AcPumpUntilHandled(*Cache, 2));
	// A failed item releases what it reserved too: the request after it still runs.
	Cache->RequestBoundStaticMesh(0x01000002, 7);
	TestTrue(TEXT("a failing item is handled"), AcPumpUntilHandled(*Cache, 3));
	TestEqual(TEXT("it failed rather than committed"), Cache->GetStats().LoadFailures, 1ull);
	Cache->RequestRuntimeTexture(0x06000001, 0x84000003);
	TestTrue(TEXT("later requests commit after earlier items released their bytes"), AcPumpUntilHandled(*Cache, 4));
	TestNotNull(TEXT("the last texture is resident"), Cache->FindRuntimeTexture(0x06000001, 0x84000003));
	TestTrue(TEXT("preparation pressure stays within two per-item budgets"),
		Cache->GetStats().MaximumPreparationPressureBytes <= 2 * Budget);

	// Reconfiguring mid-flight cancels the lanes and leaves nothing behind. A remount starts empty.
	TestTrue(TEXT("the cache remounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error));
	AcRequestFixtureTextures(*Cache);
	Cache->Pump();
	TestTrue(TEXT("a reconfigure mid-flight remounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error));
	TestTrue(TEXT("the cancelled lanes drained completely"), Cache->GetStats().bLastDrainComplete);
	const uint64 HandledBefore = AcHandledCount(*Cache);
	Cache->RequestRuntimeTexture(0x06000001, 0);
	TestTrue(TEXT("the remounted cache prepares again"), AcPumpUntilHandled(*Cache, HandledBefore + 1));
	TestNotNull(TEXT("its texture is resident"), Cache->FindRuntimeTexture(0x06000001));
	Cache->Deinitialize();
	return true;
}

#endif
