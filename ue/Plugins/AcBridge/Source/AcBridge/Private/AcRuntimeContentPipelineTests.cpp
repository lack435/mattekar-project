// The runtime content cache's preparation pipeline (#4507): worker lanes prepare requests back to
// back without waiting for a game tick, within a byte pool of two full per-item budgets, and the
// game thread commits them within a per-tick time slice.

#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeTexture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Templates/Atomic.h"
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
	// A lane publishes its item before it returns, so wait for the lanes as well as the items (#9348).
	const double PrepareDeadline = FPlatformTime::Seconds() + 10.0;
	FAcRuntimeContentCacheStats Prepared = Cache->GetStats();
	while ((Prepared.PreparedCount + static_cast<int32>(AcHandledCount(*Cache)) < 3 || Prepared.ActiveTasks > 0) &&
		FPlatformTime::Seconds() < PrepareDeadline)
	{
		FPlatformProcess::SleepNoStats(0.001f);
		Prepared = Cache->GetStats();
	}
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

// #9328: a worker copies an item's textures into the form they are created from, and frees the originals. Content dropped
// while a worker still holds it, or once it waits for the game thread, is freed there and creates nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentPipelineDropTest,
	"Mattekar.RuntimeContent.Pipeline.DroppedUploadsAreFreed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentPipelineDropTest::RunTest(const FString&)
{
	constexpr uint64 Budget = 64ull * 1024ull * 1024ull;
	for (const bool bHeldByWorker : {true, false})
	{
		TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
		Cache->InitializeStandalone();
		// Held: the workers keep the uploads they prepared until the remount below has cancelled the cache.
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		TAtomic<int32> Held{0};
		TAtomic<int32> CancelledWhileHeld{0};
		if (bHeldByWorker)
		{
			Cache->HoldUploadsForTesting = [&Held, &CancelledWhileHeld, Deadline](const TAtomic<bool>& Cancellation)
			{
				++Held;
				while (!Cancellation.Load() && FPlatformTime::Seconds() < Deadline) { FPlatformProcess::SleepNoStats(0.001f); }
				if (Cancellation.Load()) { ++CancelledWhileHeld; }
			};
		}
		FString Error;
		if (!TestTrue(TEXT("fixture archive mounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error)))
		{
			AddError(Error);
			Cache->Deinitialize();
			return false;
		}
		AcRequestFixtureTextures(*Cache);
		Cache->Pump();
		const uint64 Committed = AcHandledCount(*Cache);
		const auto IsReady = [&Cache, &Held, bHeldByWorker, Committed]()
		{
			return bHeldByWorker ? Held.Load() > 0 : Cache->GetStats().PreparedCount + static_cast<int32>(Committed) >= 3;
		};
		while (!IsReady() && FPlatformTime::Seconds() < Deadline) { FPlatformProcess::SleepNoStats(0.001f); }
		TestTrue(bHeldByWorker ? TEXT("a worker holds a prepared upload") : TEXT("the prepared uploads wait for the game thread"),
			IsReady());
		// Remounting drops everything in flight and waits for the workers.
		TestTrue(TEXT("the cache remounts"), Cache->ConfigureArchive(AcPipelineFixture(), Budget, Error));
		TestTrue(TEXT("every held upload was dropped by the remount"), CancelledWhileHeld.Load() == Held.Load());
		TestTrue(TEXT("nothing dropped is left behind"), Cache->GetStats().bLastDrainComplete);
		TestEqual(TEXT("nothing dropped is committed"), Cache->GetStats().PreparedCount, 0);
		TestNull(TEXT("and no texture of it is resident"), Cache->FindRuntimeTexture(0x06000001, 0x84000003));
		Cache->Deinitialize();
	}
	// An upload nobody creates a texture from frees its mips, on whichever thread drops it.
	TArray<FAcRuntimeTextureData> Textures;
	FAcRuntimeTextureData& Data = Textures.AddDefaulted_GetRef();
	Data.Width = 1;
	Data.Height = 1;
	FAcRuntimeTextureMipData& Mip = Data.Mips.AddDefaulted_GetRef();
	Mip.Width = 1;
	Mip.Height = 1;
	Mip.Bytes.SetNumZeroed(4);
	const bool bPrepared = Async(EAsyncExecution::ThreadPool, [Textures = MoveTemp(Textures)]() mutable
	{
		TArray<FAcRuntimeTextureUpload> Uploads;
		FString Error;
		FAcRuntimeTexture::PrepareUploads(Textures, false, Uploads, Error);
		return Uploads.Num() == 1 && Uploads[0].GetFirstMipBytes() > 0 && Error.IsEmpty();
	}).Get();
	TestTrue(TEXT("a worker prepares and drops an upload"), bPrepared);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeContentInUseLimitTest,
	"Mattekar.RuntimeContent.InUseLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeContentInUseLimitTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	FString Error;
	if (!TestTrue(TEXT("fixture archive mounts"), Cache->ConfigureArchive(AcPipelineFixture(), 100, Error)))
	{
		Cache->Deinitialize();
		return false;
	}
	const auto Add = [&Cache](uint32 Id, bool bUnclaimed)
	{
		FAcRuntimeContentResidentMesh Entry;
		Entry.ChargeBytes = 40;
		Entry.LastUse = ++Cache->UseSerial;
		Entry.UnclaimedUntilSeconds = bUnclaimed ? FPlatformTime::Seconds() + 1000.0 : 0.0;
		Cache->Resident.Add(Cache->MakeKey(Id, 0), MoveTemp(Entry));
		Cache->ResidentBytes += 40;
	};
	const auto Has = [&Cache](uint32 Id) { return Cache->Resident.Contains(Cache->MakeKey(Id, 0)); };
	Add(1, false);
	Add(2, false);
	Cache->AcquireBoundStaticMesh(1);
	Cache->AcquireBoundStaticMesh(2);
	TestFalse(TEXT("models in use refuse another past the budget"), Cache->MakeRoom(40));

	Cache->SetInUseLimitBytes(200);
	TestTrue(TEXT("with a limit above it they do not"), Cache->MakeRoom(40));
	Add(3, true);
	TestTrue(TEXT("nor does a mesh whose requester is on its way"), Cache->MakeRoom(40));
	TestTrue(TEXT("which stays"), Has(3));
	Add(4, false);
	TestTrue(TEXT("a model no longer in use makes room"), Cache->MakeRoom(40));
	TestTrue(TEXT("and only that one"), !Has(4) && Has(1) && Has(2) && Has(3));
	TestTrue(TEXT("at the limit an unclaimed mesh goes too"), Cache->MakeRoom(100) && !Has(3));
	TestFalse(TEXT("nothing is larger than the budget"), Cache->MakeRoom(101));
	Cache->ReleaseBoundStaticMesh(1);
	Cache->ReleaseBoundStaticMesh(2);
	TestTrue(TEXT("what is not in use is evicted down to the budget"), Cache->MakeRoom(40) && Cache->ResidentBytes == 40);

	// A refusal lifted before its requester looked must not leave the request lost.
	constexpr uint32 SourceId = 0x01000001;
	EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
	Cache->RecordFailure(Cache->MakeKey(SourceId, 0), TEXT("full"), false, true);
	TestFalse(TEXT("a current refusal is final"), Cache->AwaitBoundStaticMesh(SourceId, 0, Failure, Error));
	TestTrue(TEXT("and names the full cache"), Failure == EAcRuntimeContentRequestFailure::BudgetPressure);
	++Cache->PinGeneration;
	TestTrue(TEXT("a lifted one is asked for again"), Cache->AwaitBoundStaticMesh(SourceId, 0, Failure, Error));
	TestTrue(TEXT("so the mesh is on its way"), Cache->IsRequestPending(SourceId));
	Cache->Deinitialize();
	return true;
}

#endif
