#if WITH_DEV_AUTOMATION_TESTS

#include "AcRuntimeSkeletalAssembly.h"
#include "AcCharacterPresentationDomain.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalPreparationTest,
	"Mattekar.RuntimeContent.SkeletalCache.ReusePreparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSkeletalPreparationTest::RunTest(const FString& Parameters)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/runtime_content/fixtures/synthetic-skeletal.accontent")));
	constexpr uint32 Setup = 0x02000001;
	constexpr uint32 First = 0x03000001;
	constexpr uint32 Second = 0x03000002;
	constexpr uint32 Third = 0x03000003;
	constexpr uint64 Budget = 64ull * 1024 * 1024;
	FString Error;
	auto Archive = FAcRuntimeContentArchive::Load(Fixture, Error);
	if (!TestTrue(*Error, Archive.IsValid())) return false;
	FAcRuntimeSkeletalAssembly Full;
	FAcRuntimeSkeletalAssembly Motion;
	FAcSkeletalAssembleControl Control;
	Control.bRetainAnimation = false;
	TestEqual(TEXT("Full synthetic rig prepares"),
		AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, First, Full, Error, Control),
		EAcSkeletalAssembleResult::Success);
	Control.bPrepareSetup = false;
	TestEqual(TEXT("Motion-only prepares"),
		AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, First, Motion, Error, Control),
		EAcSkeletalAssembleResult::Success);
	TestTrue(TEXT("The full path built render geometry"), Full.MeshData.Vertices.Num() > 0);
	TestTrue(TEXT("The reused path has no render geometry"), Motion.MeshData.Vertices.IsEmpty());
	TestTrue(TEXT("The reused path has no material/composition allocation"),
		Motion.MaterialSlots.IsEmpty() && Motion.Textures.IsEmpty() &&
		Motion.PaletteIndexMaps.IsEmpty() && Motion.PartScales.IsEmpty() && Motion.PartToSlots.IsEmpty());
	TestTrue(TEXT("Pose bytes are identical"), Full.PoseStream == Motion.PoseStream);
	TestEqual(TEXT("Track metadata is identical"), Full.TrackCount, Motion.TrackCount);
	TestEqual(TEXT("Raw part metadata is identical"), Full.RawPartCount, Motion.RawPartCount);
	TestEqual(TEXT("Timing is identical"), Full.Duration, Motion.Duration);
	TestTrue(TEXT("Geometry records are not read again"), Motion.PayloadBytesRead < Full.PayloadBytesRead);
	Control.MaxBytes = 1;
	TestEqual(TEXT("Motion-only still enforces budget"),
		AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, First, Motion, Error, Control),
		EAcSkeletalAssembleResult::BudgetRejected);
	TestTrue(TEXT("Rejected result has no partial stream"), Motion.PoseStream.IsEmpty());
	TAtomic<bool> Cancel(true);
	Control.MaxBytes = MAX_int64;
	Control.Cancellation = &Cancel;
	TestEqual(TEXT("Motion-only observes cancellation"),
		AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, First, Motion, Error, Control),
		EAcSkeletalAssembleResult::Cancelled);

	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	ON_SCOPE_EXIT { Cache->Deinitialize(); };
	if (!TestTrue(TEXT("Configure synthetic archive"), Cache->ConfigureArchive(Fixture, Budget, Error)))
		return false;
	// Separate dispatch from commit to exercise the eviction race deterministically.
	const auto FinishWorkers = [&Cache]()
	{
		for (const TFuture<void>& Task : Cache->WorkerTasks) Task.Wait();
		Cache->WorkerTasks.Reset();
	};
	TestTrue(TEXT("Queue first clip"), Cache->RequestBoundSkeletalMesh(Setup, First));
	Cache->StartQueuedWork();
	FinishWorkers();
	Cache->DrainCompletions();
	USkeletalMesh* OriginalMesh = Cache->AcquireBoundSkeletalMesh(Setup, First);
	if (!TestNotNull(TEXT("First clip built the shared mesh"), OriginalMesh)) return false;
	const uint64 FullCharge = Cache->GetStats().MaximumPreparedBytes;
	TestTrue(TEXT("Queue next clip"), Cache->RequestBoundSkeletalMesh(Setup, Second));
	Cache->StartQueuedWork();
	FinishWorkers();
	TestTrue(TEXT("Reused worker retains fewer prepared bytes"), Cache->GetStats().PreparedBytes < FullCharge);
	Cache->DrainCompletions();
	TestEqual(TEXT("Next clip shares the exact resident mesh"),
		Cache->FindBoundSkeletalMesh(Setup, Second), OriginalMesh);
	TestNotNull(TEXT("Next clip owns its sequence"), Cache->FindBoundSkeletalSequence(Setup, Second));
	TestEqual(TEXT("Both clips own a setup reference"), Cache->SetupAssets.FindChecked(Setup).RefCount, 2u);
	TestTrue(TEXT("Release first clip"), Cache->ReleaseBoundSkeletalMesh(Setup, First));

	TestTrue(TEXT("Queue third clip while setup is resident"), Cache->RequestBoundSkeletalMesh(Setup, Third));
	Cache->StartQueuedWork();
	FinishWorkers();
	while (!Cache->Resident.IsEmpty())
	{
		if (!TestTrue(TEXT("Evict unpinned clip"), Cache->EvictLeastRecentlyUsed())) return false;
	}
	TestTrue(TEXT("Setup really disappeared before commit"), Cache->SetupAssets.IsEmpty());
	Cache->DrainCompletions();
	const uint64 ThirdKey = Cache->MakeKey(Setup, Third);
	TestTrue(TEXT("Missing setup keeps the clip pending"), Cache->PendingKeys.Contains(ThirdKey));
	TestTrue(TEXT("Missing setup schedules full preparation"), Cache->FullPreparationKeys.Contains(ThirdKey));
	TestEqual(TEXT("Only one retry is queued"), Cache->RequestQueue.Num(), 1);
	TestTrue(TEXT("Repeated demand coalesces during retry"), Cache->RequestBoundSkeletalMesh(Setup, Third));
	TestEqual(TEXT("Repeated demand does not duplicate retry"), Cache->RequestQueue.Num(), 1);
	TestEqual(TEXT("Eviction race is not a construction failure"), Cache->GetStats().LoadFailures, uint64(0));
	Cache->StartQueuedWork();
	FinishWorkers();
	Cache->DrainCompletions();
	TestNotNull(TEXT("Full retry installs a mesh"), Cache->FindBoundSkeletalMesh(Setup, Third));
	TestNotNull(TEXT("Full retry installs the requested sequence"), Cache->FindBoundSkeletalSequence(Setup, Third));
	TestTrue(TEXT("Successful retry clears pending and force-full state"),
		Cache->PendingKeys.IsEmpty() && Cache->FullPreparationKeys.IsEmpty());
	TestEqual(TEXT("Every admitted clip committed once"), Cache->GetStats().CommitCount, uint64(3));

	TestTrue(TEXT("Queue motion before cancellation"), Cache->RequestBoundSkeletalMesh(Setup, First));
	Cache->StartQueuedWork();
	Cache->CancelAndWait();
	TestTrue(TEXT("Cancellation drains all preparation state"),
		Cache->PendingKeys.IsEmpty() && Cache->FullPreparationKeys.IsEmpty() &&
		Cache->RequestQueue.IsEmpty() && Cache->GetStats().bLastDrainComplete);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalObservedDemandTest,
	"Mattekar.RuntimeContent.SkeletalCache.ObservedDemand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSkeletalObservedDemandTest::RunTest(const FString& Parameters)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/runtime_content/fixtures/synthetic-skeletal.accontent")));
	constexpr uint32 Setup = 0x02000001;
	constexpr uint32 First = 0x03000001;
	constexpr uint32 Second = 0x03000002;
	constexpr uint32 Third = 0x03000003;
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(NewObject<UAcRuntimeSkeletalCacheDomain>());
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	ON_SCOPE_EXIT { Cache->Deinitialize(); };
	FString Error;
	if (!TestTrue(TEXT("Configure observed-demand archive"),
		Cache->ConfigureArchive(Fixture, 64ull * 1024 * 1024, Error)))
	{
		AddError(Error);
		return false;
	}
	Domain->RuntimeSkeletalCache = Cache.Get();
	Domain->bRuntimeSkeletalReady = true;
	struct FObservedFrameProvider final : IAcPresentationFrameProvider
	{
		TSharedRef<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>
			GetPresentationFrame() const override { return Frame; }
		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe>
			GetWorldPresentationContext() const override { return nullptr; }
	};
	FObservedFrameProvider Provider;
	Provider.Frame->SourceEpoch = {1, 1, 0};
	Provider.Frame->SourceFrameIndex = 1;
	Provider.Frame->SourceObservationTimeSeconds = 1.0;
	FAcFrameContextV2 Context;
	Context.PresentationProvider.Provider = &Provider;
	Context.PresentationNowSeconds = 1.0;
	Context.CharacterInterpolationDelaySeconds = 0.06;
	FAcAnimatedObjectPresentationFrameV1 Published;
	Published.ObjectEpoch = 1;
	AcObject& Object = Published.Object;
	Object.object_id = 1;
	Object.setup_id = Setup;
	Object.flags = AC_OBJ_IS_PLAYER;
	Object.playback_anim_id = First;
	Object.playback_flags = AC_PLAYBACK_VALID;
	Object.playback_low_frame = 0;
	Object.playback_high_frame = 10;
	Object.playback_framerate = 30.0f;
	Domain->UpdateRuntimeAnimationCursor(Context, Published);
	TestEqual(TEXT("Visible source demand queues before binding"), Cache->RequestQueue.Num(), 1);

	// The next observed player node is needed soon, but its delayed display still shows First.
	Context.PlayerGuid = Object.object_id;
	Context.PresentationNowSeconds = 1.02;
	Provider.Frame->SourceObservationTimeSeconds = 1.02;
	Provider.Frame->SourceFrameIndex = 2;
	Object.playback_anim_id = Second;
	Object.playback_frame = 4.0f;
	FAcActorMirrorState& State = Domain->UpdateRuntimeAnimationCursor(Context, Published);
	TestEqual(TEXT("Observation does not advance the delayed displayed node"),
		State.DisplayAnimationCursor.Node.AnimationId, First);
	TestTrue(TEXT("New node prepares before its delayed display"),
		Cache->PendingKeys.Contains(Cache->MakeKey(Setup, Second)));
	TestEqual(TEXT("One preparation per observed clip"), Cache->RequestQueue.Num(), 2);
	Domain->UpdateRuntimeAnimationCursor(Context, Published);
	TestEqual(TEXT("Duplicate source frame cannot duplicate work"), Cache->RequestQueue.Num(), 2);

	// Promotion also works when ordinary demand queued the player's next clip first.
	Cache->RequestBoundSkeletalMesh(Setup, Third);
	Object.playback_anim_id = Third;
	Domain->PrepareObservedRuntimeAnimation(Object, true);
	TestEqual(TEXT("Priority promotion preserves one queued request"), Cache->RequestQueue.Num(), 3);
	TestEqual(TEXT("Player's first observed transition gets the next slot"),
		Cache->TakeNextRequest(), Cache->MakeKey(Setup, Second));
	Cache->RequestBoundSkeletalMesh(Setup, Second, true);
	TestEqual(TEXT("Demand for an active key never restarts preparation"), Cache->RequestQueue.Num(), 2);
	TestFalse(TEXT("Active work does not leave a stale queued priority"),
		Cache->PriorityRequests.Contains(Cache->MakeKey(Setup, Second)));
	TestEqual(TEXT("Ordinary visible work cannot starve behind player demand"),
		Cache->TakeNextRequest(), Cache->MakeKey(Setup, First));
	TestEqual(TEXT("Promoted transition retains its place within player demand"),
		Cache->TakeNextRequest(), Cache->MakeKey(Setup, Third));
	Cache->CancelAndWait();
	TestTrue(TEXT("Cancellation clears priorities"), Cache->PriorityRequests.IsEmpty());

	Object.playback_flags = 0;
	Domain->PrepareObservedRuntimeAnimation(Object, true);
	TestTrue(TEXT("Unavailable source node does not request a clip"), Cache->RequestQueue.IsEmpty());
	Object.playback_flags = AC_PLAYBACK_VALID | 0x80000000u;
	Domain->PrepareObservedRuntimeAnimation(Object, true);
	TestTrue(TEXT("Unknown playback flags do not request a clip"), Cache->RequestQueue.IsEmpty());
	Object.playback_flags = AC_PLAYBACK_VALID;
	Object.flags |= AC_OBJ_NODRAW;
	Domain->PrepareObservedRuntimeAnimation(Object, true);
	TestTrue(TEXT("Hidden source does not create demand"), Cache->RequestQueue.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSkeletalPreparationCorpusTest,
	"Mattekar.RuntimeContent.SkeletalPreparation.CorpusSample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)

bool FAcRuntimeSkeletalPreparationCorpusTest::RunTest(const FString& Parameters)
{
	// Explicit performance sample: requires the local exported corpus and is outside EngineFilter.
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(),
		TEXT("AcAssets/runtime-rig-corpus.accontent"));
	FString Error;
	auto Archive = FAcRuntimeContentArchive::Load(Path, Error);
	if (!TestTrue(*Error, Archive.IsValid())) return false;
	constexpr uint32 Setup = 0x0200004E;
	TArray<uint32> Keys;
	Archive->EnumerateVariants(EAcRuntimeContentKind::Animation, Setup, Keys);
	const auto PreparedBytes = [](const FAcRuntimeSkeletalAssembly& Assembly)
	{
		uint64 Bytes = Assembly.PoseStream.GetAllocatedSize() +
			Assembly.MeshData.Vertices.GetAllocatedSize() + Assembly.MeshData.Indices.GetAllocatedSize() +
			Assembly.MeshData.Bones.GetAllocatedSize() + Assembly.MeshData.Sections.GetAllocatedSize() +
			Assembly.MaterialSlots.GetAllocatedSize() + Assembly.PartScales.GetAllocatedSize();
		for (const auto& Texture : Assembly.Textures)
			for (const auto& Mip : Texture.Mips) Bytes += Mip.Bytes.GetAllocatedSize();
		for (const auto& Map : Assembly.PaletteIndexMaps) Bytes += Map.Indices.GetAllocatedSize();
		return Bytes;
	};
	int32 Samples = 0;
	for (uint32 Key : Keys)
	{
		if ((Key >> 24) != 0x03) continue;
		FAcRuntimeSkeletalAssembly Full;
		FAcRuntimeSkeletalAssembly Motion;
		FAcSkeletalAssembleControl Control;
		Control.bRetainAnimation = false;
		const double FullStart = FPlatformTime::Seconds();
		if (!TestEqual(TEXT("Corpus full preparation"),
			AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, Key, Full, Error, Control),
			EAcSkeletalAssembleResult::Success)) return false;
		const double FullMs = (FPlatformTime::Seconds() - FullStart) * 1000.0;
		Control.bPrepareSetup = false;
		const double MotionStart = FPlatformTime::Seconds();
		if (!TestEqual(TEXT("Corpus motion preparation"),
			AcRuntimeSkeletalAssembly::Assemble(*Archive, Setup, Key, Motion, Error, Control),
			EAcSkeletalAssembleResult::Success)) return false;
		const double MotionMs = (FPlatformTime::Seconds() - MotionStart) * 1000.0;
		TestTrue(TEXT("Corpus pose bytes unchanged"), Full.PoseStream == Motion.PoseStream);
		AddInfo(FString::Printf(
			TEXT("setup=0x%08X clip=0x%08X full_ms=%.3f reuse_ms=%.3f ")
			TEXT("full_payload=%llu reuse_payload=%llu full_retained=%llu reuse_retained=%llu"),
			Setup, Key, FullMs, MotionMs, Full.PayloadBytesRead, Motion.PayloadBytesRead,
			PreparedBytes(Full), PreparedBytes(Motion)));
		if (++Samples == 4) break;
	}
	TestEqual(TEXT("Sampled four raw clips on one setup"), Samples, 4);
	return true;
}

#endif
