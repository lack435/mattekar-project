#include "AcRuntimeSkeletalCacheDomain.h"

#include "AcAheadAllowance.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcHoldPacing.h"
#include "AcPresentationFrame.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcTeleportGate.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcRuntimeTexture.h"

#include "Animation/Skeleton.h"
#include "Async/Async.h"
#include "Containers/Queue.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	// Preparation lanes and their byte pool, as the static cache (#4507).
	constexpr int32 SkeletalMaxConcurrentRequests = 2;
	constexpr int32 SkeletalMaxQueuedRequests = 4096;
	constexpr int32 SkeletalMaxFailedRequests = 4096;
	// Shallow, so the priority alternation (TakeNextRequest) still decides what prepares next.
	constexpr int32 SkeletalReadyRequestDepth = 16;
	// Commits per tick are bounded by time, at least one a tick: one commit is indivisible.
	constexpr double SkeletalMaxCommitBudgetMs = 2.0;

	uint64 SkeletalPreparationPoolCapacity(uint64 ItemBudget)
	{
		return ItemBudget > MAX_uint64 / SkeletalMaxConcurrentRequests
			? MAX_uint64 : ItemBudget * SkeletalMaxConcurrentRequests;
	}
	constexpr uint64 SkeletalObjectChargeBytes = 8192;

	struct FPreparedSkeletal
	{
		uint64 Key = 0;
		uint64 ChargeBytes = 0;
		FAcRuntimeSkeletalAssembly Assembly;
		/** Assembly.Textures, copied on the worker into the form the game thread creates them from. */
		TArray<FAcRuntimeTextureUpload> TextureUploads;
		FString Error;
		uint64 RejectedBudgetBytes = 0;
		/** The preparation-pool bytes this item holds until the game thread has handled it (#4507). */
		uint64 ReservedBytes = 0;
		bool bCancelled = false;
		bool bBudgetRejected = false;
		bool bPreparedSetup = true;
	};

	uint64 SkeletalAddCharge(uint64 Left, uint64 Right)
	{
		return Left > MAX_uint64 - Right ? MAX_uint64 : Left + Right;
	}

	uint64 MeasureSequenceCharge(UAcRuntimeAnimSequence* Sequence)
	{
		return Sequence == nullptr ? 0 : static_cast<uint64>(
			Sequence->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal));
	}

	// The shared per-Setup assets (mesh + skeleton + base textures/materials). Charged ONCE per Setup
	// now, not once per motion -- this is the crowd-memory fix: a Setup's textures no longer multiply
	// by its resident motion count.
	uint64 MeasureSetupAssetsCharge(FAcRuntimeSkeletalSetupAssets& Assets)
	{
		uint64 Charge = Assets.Mesh == nullptr ? 0 : static_cast<uint64>(
			Assets.Mesh->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal));
		if (Assets.Skeleton != nullptr)
		{
			Charge = SkeletalAddCharge(Charge, static_cast<uint64>(
				Assets.Skeleton->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal)));
		}
		// A2b section materials/textures. The mesh references them, but USkeletalMesh resource sizing
		// does not recurse into material/texture resources, so measure them here (as the static
		// bound-mesh cache does) or a textured rig's residency is undercounted against the budget.
		for (const TObjectPtr<UTexture2D>& Texture : Assets.Textures)
		{
			if (Texture != nullptr)
			{
				Charge = SkeletalAddCharge(Charge, static_cast<uint64>(
					Texture->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal)));
			}
		}
		for (const TObjectPtr<UMaterialInstanceDynamic>& Material : Assets.Materials)
		{
			if (Material != nullptr)
			{
				Charge = SkeletalAddCharge(Charge, static_cast<uint64>(
					Material->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal)));
			}
		}
		return Charge;
	}

	void PrepareSkeletal(
		const TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe>& Archive,
		const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Cancellation,
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe>& PreparedBudget,
		uint64 Key, bool bPrepareSetup, FPreparedSkeletal& Out)
	{
		Out.Key = Key;
		Out.bPreparedSetup = bPrepareSetup;
		const double StartSeconds = FPlatformTime::Seconds();
		const uint32 SetupId = static_cast<uint32>(Key >> 32);
		const uint32 MotionKey = static_cast<uint32>(Key);
		const uint64 LiveBudget = PreparedBudget->Load();
		// Let the assembler fail closed before it allocates the mesh or the (up to 512 MiB) pose
		// stream past the budget, and poll cancellation between records/keys. Reserve the fixed
		// object overhead so overhead + data still fits the live budget. Drop the decoded
		// animation: the cache plays the built sequence and never needs the evaluator.
		FAcSkeletalAssembleControl Control;
		Control.MaxBytes = LiveBudget > SkeletalObjectChargeBytes
			? static_cast<int64>(FMath::Min<uint64>(
				LiveBudget - SkeletalObjectChargeBytes, static_cast<uint64>(MAX_int64)))
			: 0;
		Control.Cancellation = &Cancellation.Get();
		Control.bRetainAnimation = false;
		Control.bPrepareSetup = bPrepareSetup;
		const EAcSkeletalAssembleResult Result = AcRuntimeSkeletalAssembly::Assemble(
			*Archive, SetupId, MotionKey, Out.Assembly, Out.Error, Control);
		switch (Result)
		{
		case EAcSkeletalAssembleResult::Cancelled:
			Out.bCancelled = true;
			return;
		case EAcSkeletalAssembleResult::BudgetRejected:
			Out.RejectedBudgetBytes = LiveBudget;
			Out.bBudgetRejected = true;
			return;
		case EAcSkeletalAssembleResult::Error:
			return;
		case EAcSkeletalAssembleResult::Success:
			break;
		}
		// The assembler enforced data <= (budget - overhead), so overhead + data fits the budget.
		uint64 Charge = SkeletalObjectChargeBytes;
		Charge = SkeletalAddCharge(Charge,
			static_cast<uint64>(Out.Assembly.MeshData.Vertices.GetAllocatedSize()));
		Charge = SkeletalAddCharge(Charge,
			static_cast<uint64>(Out.Assembly.MeshData.Indices.GetAllocatedSize()));
		Charge = SkeletalAddCharge(Charge,
			static_cast<uint64>(Out.Assembly.MeshData.Bones.GetAllocatedSize()));
		// The pose stream is budgeted against its logical size, so charge that (not the
		// allocator capacity) to keep the charge at or below the budget the assembler enforced.
		Charge = SkeletalAddCharge(Charge, static_cast<uint64>(Out.Assembly.PoseStream.Num()));
		// A2b: the decoded section textures dominate the rig's new resident memory, so charge their
		// mip bytes too. The assembler already bounded their cumulative stored size against the same
		// budget, so this stays at or below what it enforced.
		for (const FAcRuntimeTextureData& Texture : Out.Assembly.Textures)
		{
			for (const FAcRuntimeTextureMipData& Mip : Texture.Mips)
			{
				Charge = SkeletalAddCharge(Charge, static_cast<uint64>(Mip.Bytes.GetAllocatedSize()));
			}
		}
		Out.ChargeBytes = Charge;
		// A texture that fails here degrades its own slot when the setup is built.
		FString TextureError;
		FAcRuntimeTexture::PrepareUploads(Out.Assembly.Textures, false, Out.TextureUploads, TextureError);
		UE_LOG(LogAcRuntimeContent, Verbose,
			TEXT("skeletal preparation key=0x%016llX setup=%d payload_bytes=%llu charge=%llu ms=%.3f"),
			Key, bPrepareSetup, Out.Assembly.PayloadBytesRead, Charge,
			(FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	}
}

struct UAcRuntimeSkeletalCacheDomain::FAsyncState
{
	mutable FCriticalSection Mutex;
	TQueue<TUniquePtr<FPreparedSkeletal>, EQueueMode::Mpsc> Completed;
	uint64 PreparedBytes = 0;
	uint64 MaximumPreparedBytes = 0;
	uint64 DispatchedCount = 0;
	uint64 FinishedWorkerCount = 0;
	uint64 EnqueuedCount = 0;
	uint64 DequeuedCount = 0;
	int32 CompletedCount = 0;
	int32 MaximumCompletedCount = 0;
	// Preparation lanes (#4507), guarded by Mutex: see the static cache's FAsyncState.
	struct FReadyRequest
	{
		uint64 Key = 0;
		bool bPrepareSetup = true;
	};
	TArray<FReadyRequest> Ready;
	uint64 ReservedBytes = 0;
	uint64 MaximumReservedBytes = 0;
	int32 ActiveLanes = 0;
};

uint64 UAcRuntimeSkeletalCacheDomain::MakeKey(uint32 SetupId, uint32 MotionKey)
{
	return (static_cast<uint64>(SetupId) << 32) | MotionKey;
}

void UAcRuntimeSkeletalCacheDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	// Registered after the caches; only read for its hold, a frame late (ADR 0010 backward read).
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	bShuttingDown = false;
	AsyncState = MakeShared<FAsyncState, ESPMode::ThreadSafe>();
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);
}

void UAcRuntimeSkeletalCacheDomain::Deinitialize()
{
	bShuttingDown = true;
	CancelAndWait();
	ResetState();
	TeleportGate = nullptr;
}

void UAcRuntimeSkeletalCacheDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	CommitBudgetScale = AcHoldPacing::GetCacheCommitScale(Ctx.bStreamsCovered, TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	Pump(Dt);
	CommitBudgetScale = 1.0;
}

bool UAcRuntimeSkeletalCacheDomain::ConfigureArchive(
	const FString& ArchivePath, uint64 InBudgetBytes, FString& OutError)
{
	check(IsInGameThread());
	OutError.Reset();
	if (InBudgetBytes == 0)
	{
		OutError = TEXT("runtime content cache budget must be nonzero");
		return false;
	}
	for (const TPair<uint64, FAcRuntimeSkeletalResident>& Pair : Resident)
	{
		if (Pair.Value.PinCount != 0)
		{
			OutError = TEXT("runtime content cache cannot reconfigure while entries are pinned");
			LastError = OutError;
			return false;
		}
	}
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> NewArchive =
		FAcRuntimeContentArchive::Load(ArchivePath, OutError);
	if (!NewArchive)
	{
		LastError = OutError;
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("runtime content archive rejected: %s"), *LastError);
		return false;
	}
	CancelAndWait();
	ResetState();
	bShuttingDown = false;
	AsyncState = MakeShared<FAsyncState, ESPMode::ThreadSafe>();
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	Archive = MoveTemp(NewArchive);
	BudgetBytes = InBudgetBytes;
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);
	return true;
}

bool UAcRuntimeSkeletalCacheDomain::ContainsSkeletalRig(uint32 SetupId) const
{
	if (!Archive || SetupId == 0)
	{
		return false;
	}
	// A rig is present iff the archive carries the Setup's ACRG Skeleton record; GetPayloadBytes is an
	// index lookup that reports the stored size without reading the payload.
	uint64 StoredBytes = 0;
	FString Error;
	return Archive->GetPayloadBytes(
		EAcRuntimeContentKind::Skeleton, SetupId, 0, StoredBytes, Error);
}

TArray<uint32> UAcRuntimeSkeletalCacheDomain::EnumerateRawClips(uint32 SetupId) const
{
	TArray<uint32> Variants, Clips;
	if (Archive && SetupId != 0)
	{
		Archive->EnumerateVariants(EAcRuntimeContentKind::Animation, SetupId, Variants);
	}
	// Motion keys (stance<<16|cmd) and the default key share the record family; keep the raw
	// animation DIDs, which bind as authoritative full clips.
	for (const uint32 Variant : Variants)
	{
		if ((Variant >> 24) == 0x03) { Clips.Add(Variant); }
	}
	return Clips;
}

bool UAcRuntimeSkeletalCacheDomain::ContainsMotion(uint32 SetupId, uint32 MotionKey) const
{
	if (!Archive || SetupId == 0)
	{
		return false;
	}
	// A motion is present iff the archive carries the (Setup, MotionKey) ACAN cycle-descriptor record,
	// keyed like every other record by (Kind, SourceId, Variant) = (Animation, SetupId, MotionKey).
	uint64 StoredBytes = 0;
	FString Error;
	return Archive->GetPayloadBytes(
		EAcRuntimeContentKind::Animation, SetupId, MotionKey, StoredBytes, Error);
}

bool UAcRuntimeSkeletalCacheDomain::RequestBoundSkeletalMesh(
	uint32 SetupId, uint32 MotionKey, bool bPrioritize)
{
	check(IsInGameThread());
	if (bShuttingDown || !Archive || SetupId == 0)
	{
		LastError = bShuttingDown
			? TEXT("runtime content cache is shutting down")
			: SetupId == 0
			? TEXT("runtime content source id must be nonzero")
			: TEXT("runtime content cache is not configured");
		++RequestErrors;
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("runtime content request rejected: %s"), *LastError);
		return false;
	}
	const uint64 Key = MakeKey(SetupId, MotionKey);
	if (const FAcRuntimeContentFailureRecord* Failure = FailedRequests.Find(Key))
	{
		if (IsFailureCurrent(*Failure))
		{
			LastError = Failure->Error;
			return false;
		}
		FailedRequests.Remove(Key);
	}
	if (FAcRuntimeSkeletalResident* Existing = Resident.Find(Key))
	{
		Existing->LastUse = ++UseSerial;
		++Hits;
		return true;
	}
	if (PendingKeys.Contains(Key))
	{
		// Promote queued work without duplicating or restarting an active preparation: still in the
		// queue, it joins the priority class; already handed to the lanes but not started, it moves to
		// the front of the ready queue.
		if (bPrioritize && RequestQueue.Contains(Key))
		{
			PriorityRequests.Add(Key);
		}
		else if (bPrioritize && AsyncState)
		{
			FScopeLock Lock(&AsyncState->Mutex);
			const int32 ReadyIndex = AsyncState->Ready.IndexOfByPredicate(
				[Key](const FAsyncState::FReadyRequest& Ready) { return Ready.Key == Key; });
			if (ReadyIndex > 0)
			{
				const FAsyncState::FReadyRequest Promoted = AsyncState->Ready[ReadyIndex];
				AsyncState->Ready.RemoveAt(ReadyIndex, 1, EAllowShrinking::No);
				AsyncState->Ready.Insert(Promoted, 0);
			}
		}
		++CoalescedRequests;
		return true;
	}
	if (RequestQueue.Num() >= SkeletalMaxQueuedRequests)
	{
		LastError = TEXT("runtime content cache request queue is full");
		++RequestErrors;
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("runtime content request rejected: %s"), *LastError);
		return false;
	}
	PendingKeys.Add(Key);
	RequestQueue.Add(Key);
	if (bPrioritize)
	{
		PriorityRequests.Add(Key);
	}
	MaximumQueuedCount = FMath::Max(MaximumQueuedCount, RequestQueue.Num());
	++Misses;
	return true;
}

USkeletalMesh* UAcRuntimeSkeletalCacheDomain::FindBoundSkeletalMesh(
	uint32 SetupId, uint32 MotionKey)
{
	check(IsInGameThread());
	FAcRuntimeSkeletalResident* Entry = Resident.Find(MakeKey(SetupId, MotionKey));
	if (Entry == nullptr)
	{
		return nullptr;
	}
	Entry->LastUse = ++UseSerial;
	const FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(SetupId);
	return Assets != nullptr ? Assets->Mesh : nullptr;
}

UAcRuntimeAnimSequence* UAcRuntimeSkeletalCacheDomain::FindBoundSkeletalSequence(
	uint32 SetupId, uint32 MotionKey)
{
	check(IsInGameThread());
	FAcRuntimeSkeletalResident* Entry = Resident.Find(MakeKey(SetupId, MotionKey));
	if (Entry == nullptr)
	{
		return nullptr;
	}
	Entry->LastUse = ++UseSerial;
	return Entry->Sequence;
}

const FAcRuntimeSkeletalCompose* UAcRuntimeSkeletalCacheDomain::FindCompose(
	uint32 SetupId, uint32 MotionKey) const
{
	check(IsInGameThread());
	const FAcRuntimeSkeletalResident* Entry = Resident.Find(MakeKey(SetupId, MotionKey));
	if (Entry == nullptr)
	{
		return nullptr;
	}
	const FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(SetupId);
	return Assets != nullptr ? Assets->Compose.Get() : nullptr;
}

const FAcRuntimeSkeletalCompose* UAcRuntimeSkeletalCacheDomain::FindSetupCompose(
	uint32 SetupId, const USkeletalMesh* Mesh) const
{
	check(IsInGameThread());
	const FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(SetupId);
	return Assets && Assets->Mesh && (!Mesh || Assets->Mesh == Mesh) ? Assets->Compose.Get() : nullptr;
}

const FAcRuntimeSkeletalBoundsBasis* UAcRuntimeSkeletalCacheDomain::FindBoundsBasis(
	const USkeletalMesh& Mesh) const
{
	check(IsInGameThread());
	// A scan: one per picked skinned object, over the resident setups (tens, not thousands).
	for (const TPair<uint32, FAcRuntimeSkeletalSetupAssets>& Pair : SetupAssets)
	{
		if (Pair.Value.Mesh == &Mesh)
		{
			return Pair.Value.BoundsBasis.Get();
		}
	}
	return nullptr;
}

USkeletalMesh* UAcRuntimeSkeletalCacheDomain::AcquireBoundSkeletalMesh(
	uint32 SetupId, uint32 MotionKey)
{
	check(IsInGameThread());
	FAcRuntimeSkeletalResident* Entry = Resident.Find(MakeKey(SetupId, MotionKey));
	if (Entry == nullptr || Entry->PinCount == MAX_uint32)
	{
		return nullptr;
	}
	++Entry->PinCount;
	Entry->LastUse = ++UseSerial;
	const FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(SetupId);
	return Assets != nullptr ? Assets->Mesh : nullptr;
}

bool UAcRuntimeSkeletalCacheDomain::ReleaseBoundSkeletalMesh(uint32 SetupId, uint32 MotionKey)
{
	check(IsInGameThread());
	FAcRuntimeSkeletalResident* Entry = Resident.Find(MakeKey(SetupId, MotionKey));
	if (Entry == nullptr || Entry->PinCount == 0)
	{
		return false;
	}
	--Entry->PinCount;
	if (Entry->PinCount == 0)
	{
		++PinGeneration;
	}
	return true;
}

bool UAcRuntimeSkeletalCacheDomain::GetRequestError(
	uint32 SetupId, uint32 MotionKey, FString& OutError) const
{
	check(IsInGameThread());
	if (const FAcRuntimeContentFailureRecord* Failure =
			FailedRequests.Find(MakeKey(SetupId, MotionKey));
		Failure != nullptr && IsFailureCurrent(*Failure))
	{
		OutError = Failure->Error;
		return true;
	}
	OutError.Reset();
	return false;
}

bool UAcRuntimeSkeletalCacheDomain::GetRequestFailure(
	uint32 SetupId,
	uint32 MotionKey,
	EAcRuntimeContentRequestFailure& OutFailure,
	FString& OutError) const
{
	check(IsInGameThread());
	if (const FAcRuntimeContentFailureRecord* Failure =
			FailedRequests.Find(MakeKey(SetupId, MotionKey));
		Failure != nullptr && IsFailureCurrent(*Failure))
	{
		OutFailure = Failure->Failure;
		OutError = Failure->Error;
		return true;
	}
	OutFailure = EAcRuntimeContentRequestFailure::None;
	OutError.Reset();
	return false;
}

bool UAcRuntimeSkeletalCacheDomain::SetBudgetBytes(uint64 InBudgetBytes)
{
	check(IsInGameThread());
	if (InBudgetBytes == 0)
	{
		LastError = TEXT("runtime content cache budget must be nonzero");
		return false;
	}
	uint64 PinnedBytes = 0;
	TSet<uint32> PinnedSetups;
	for (const TPair<uint64, FAcRuntimeSkeletalResident>& Pair : Resident)
	{
		if (Pair.Value.PinCount != 0)
		{
			PinnedBytes = SkeletalAddCharge(PinnedBytes, Pair.Value.ChargeBytes);
			PinnedSetups.Add(Pair.Value.SetupId);
		}
	}
	// A pinned motion holds its Setup's shared assets resident too, so they count against the budget.
	for (const uint32 PinnedSetupId : PinnedSetups)
	{
		if (const FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(PinnedSetupId))
		{
			PinnedBytes = SkeletalAddCharge(PinnedBytes, Assets->ChargeBytes);
		}
	}
	if (PinnedBytes > InBudgetBytes)
	{
		LastError = TEXT("pinned runtime content exceeds the requested cache budget");
		return false;
	}
	BudgetBytes = InBudgetBytes;
	if (PreparedBudget)
	{
		PreparedBudget->Store(BudgetBytes);
	}
	++BudgetGeneration;
	while (ResidentBytes > BudgetBytes && EvictLeastRecentlyUsed())
	{
	}
	checkf(ResidentBytes <= BudgetBytes,
		TEXT("runtime content cache accounting drifted below pinned charge"));
	return true;
}

int32 UAcRuntimeSkeletalCacheDomain::FlushForHibernation()
{
	check(IsInGameThread());
	if (bShuttingDown)
	{
		return 0;
	}
	CancelAndWait();
	AsyncState = MakeShared<FAsyncState, ESPMode::ThreadSafe>();
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);

	int32 EvictedCount = 0;
	for (auto It = Resident.CreateIterator(); It; ++It)
	{
		if (It.Value().PinCount == 0)
		{
			const uint32 SetupId = It.Value().SetupId;
			ResidentBytes = ResidentBytes >= It.Value().ChargeBytes
				? ResidentBytes - It.Value().ChargeBytes : 0;
			It.RemoveCurrent();
			ReleaseSetupAssetsRef(SetupId);
			++Evictions;
			++EvictedCount;
		}
	}
	FailedRequests.Reset();
	FailureRing.Reset();
	NextFailureSlot = 0;
	++BudgetGeneration;
	++ResidentRevision;
	return EvictedCount;
}

void UAcRuntimeSkeletalCacheDomain::Pump(float)
{
	check(IsInGameThread());
	if (bShuttingDown || !Archive)
	{
		return;
	}
	WorkerTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	StartQueuedWork();
	DrainCompletions();
	StartQueuedWork();
}

FAcRuntimeContentCacheStats UAcRuntimeSkeletalCacheDomain::GetStats() const
{
	check(IsInGameThread());
	FAcRuntimeContentCacheStats Stats;
	Stats.BudgetBytes = BudgetBytes;
	Stats.ResidentBytes = ResidentBytes;
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		Stats.PreparedBytes = AsyncState->PreparedBytes;
		Stats.MaximumPreparedBytes = FMath::Max(
			MaximumPreparedBytes, AsyncState->MaximumPreparedBytes);
		Stats.PreparedCount = AsyncState->CompletedCount;
		Stats.MaximumPreparedCount = FMath::Max(
			MaximumPreparedCount, AsyncState->MaximumCompletedCount);
		Stats.QueuedCount = AsyncState->Ready.Num();
		Stats.ActiveTasks = AsyncState->ActiveLanes;
		Stats.MaximumPreparationPressureBytes = AsyncState->MaximumReservedBytes;
	}
	Stats.Hits = Hits;
	Stats.CoalescedRequests = CoalescedRequests;
	Stats.Misses = Misses;
	Stats.Evictions = Evictions;
	Stats.Rejections = Rejections;
	Stats.RequestErrors = RequestErrors;
	Stats.LoadFailures = LoadFailures;
	Stats.Cancellations = Cancellations;
	Stats.CancelDrainCount = CancelDrainCount;
	Stats.CommitCount = CommitCount;
	Stats.MaximumCommitMilliseconds = MaximumCommitMilliseconds;
	Stats.MaximumDrainMilliseconds = MaximumDrainMilliseconds;
	Stats.MaximumResidentBytes = MaximumResidentBytes;
	Stats.ResidentCount = Resident.Num();
	Stats.QueuedCount += RequestQueue.Num();
	Stats.MaximumQueuedCount = MaximumQueuedCount;
	Stats.MaximumActiveTasks = MaximumActiveTasks;
	Stats.MaximumPreparedBytes = FMath::Max(Stats.MaximumPreparedBytes, MaximumPreparedBytes);
	Stats.MaximumPreparationPressureBytes = FMath::Max(
		Stats.MaximumPreparationPressureBytes, MaximumPreparationPressureBytes);
	Stats.MaximumPreparedCount = FMath::Max(Stats.MaximumPreparedCount, MaximumPreparedCount);
	Stats.LastDrainRequestCount = LastDrainRequestCount;
	Stats.bLastDrainComplete = bLastDrainComplete;
	return Stats;
}

void UAcRuntimeSkeletalCacheDomain::ResetState()
{
	Resident.Reset();
	SetupAssets.Reset();
	++ResidentRevision;
	RequestQueue.Reset();
	PriorityRequests.Reset();
	bLastRequestWasPriority = false;
	PendingKeys.Reset();
	FullPreparationKeys.Reset();
	FailedRequests.Reset();
	FailureRing.Reset();
	NextFailureSlot = 0;
	FailureSequence = 0;
	BudgetGeneration = 0;
	PinGeneration = 0;
	WorkerTasks.Reset();
	Archive.Reset();
	AsyncState.Reset();
	Cancellation.Reset();
	PreparedBudget.Reset();
	ResidentBytes = 0;
	UseSerial = 0;
	LastError.Reset();
}

void UAcRuntimeSkeletalCacheDomain::CancelAndWait()
{
	LastDrainRequestCount = PendingKeys.Num();
	Cancellations += LastDrainRequestCount;
	bLastDrainComplete = false;
	if (Cancellation)
	{
		Cancellation->Store(true);
	}
	RequestQueue.Reset();
	PriorityRequests.Reset();
	bLastRequestWasPriority = false;
	if (AsyncState)
	{
		// Lanes stop at their next item: nothing ready, and the shared cancellation flag is set.
		FScopeLock Lock(&AsyncState->Mutex);
		AsyncState->Ready.Reset();
	}
	for (TFuture<void>& Task : WorkerTasks)
	{
		Task.Wait();
	}
	WorkerTasks.Reset();
	bool bAllWorkersCompleted = true;
	bool bAllCompletionsDiscarded = true;
	if (AsyncState)
	{
		{
			FScopeLock Lock(&AsyncState->Mutex);
			MaximumPreparedBytes = FMath::Max(
				MaximumPreparedBytes, AsyncState->MaximumPreparedBytes);
			MaximumPreparedCount = FMath::Max(
				MaximumPreparedCount, AsyncState->MaximumCompletedCount);
		}
		{
			FScopeLock Lock(&AsyncState->Mutex);
			TUniquePtr<FPreparedSkeletal> Discard;
			int32 DrainedCompletions = 0;
			const int32 ExpectedCompletions = AsyncState->CompletedCount;
			while (AsyncState->Completed.Dequeue(Discard))
			{
				Discard.Reset();
				++DrainedCompletions;
				++AsyncState->DequeuedCount;
			}
			bAllWorkersCompleted = AsyncState->FinishedWorkerCount ==
				AsyncState->DispatchedCount;
			bAllCompletionsDiscarded = DrainedCompletions == ExpectedCompletions &&
				AsyncState->DequeuedCount == AsyncState->EnqueuedCount &&
				AsyncState->Completed.IsEmpty();
			AsyncState->PreparedBytes = 0;
			AsyncState->CompletedCount = 0;
			// Every lane has returned and every completion is discarded: nothing holds pool bytes.
			MaximumPreparationPressureBytes = FMath::Max(
				MaximumPreparationPressureBytes, AsyncState->MaximumReservedBytes);
			bAllWorkersCompleted = bAllWorkersCompleted && AsyncState->ActiveLanes == 0;
			AsyncState->ReservedBytes = 0;
		}
	}
	PendingKeys.Reset();
	FullPreparationKeys.Reset();
	bLastDrainComplete = bAllWorkersCompleted && bAllCompletionsDiscarded;
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		bLastDrainComplete = bLastDrainComplete && AsyncState->CompletedCount == 0 &&
			AsyncState->PreparedBytes == 0 && AsyncState->Completed.IsEmpty();
	}
	bLastDrainComplete = bLastDrainComplete && RequestQueue.IsEmpty() && PendingKeys.IsEmpty();
	++CancelDrainCount;
}

void UAcRuntimeSkeletalCacheDomain::RecordFailure(
	uint64 Key, const FString& Error, bool bBudgetFailure, bool bPinFailure)
{
	const uint64 Sequence = ++FailureSequence;
	FAcRuntimeContentFailureSlot Slot{Key, Sequence};
	if (FailureRing.Num() < SkeletalMaxFailedRequests)
	{
		FailureRing.Add(Slot);
	}
	else
	{
		const FAcRuntimeContentFailureSlot& Evicted = FailureRing[NextFailureSlot];
		if (const FAcRuntimeContentFailureRecord* Existing = FailedRequests.Find(Evicted.Key);
			Existing != nullptr && Existing->Sequence == Evicted.Sequence)
		{
			FailedRequests.Remove(Evicted.Key);
		}
		FailureRing[NextFailureSlot] = Slot;
		NextFailureSlot = (NextFailureSlot + 1) % SkeletalMaxFailedRequests;
	}
	FAcRuntimeContentFailureRecord Failure;
	Failure.Error = Error;
	Failure.Sequence = Sequence;
	Failure.BudgetGeneration = BudgetGeneration;
	Failure.PinGeneration = PinGeneration;
	Failure.bBudgetFailure = bBudgetFailure;
	Failure.bPinFailure = bPinFailure;
	Failure.Failure = bBudgetFailure || bPinFailure
		? EAcRuntimeContentRequestFailure::BudgetPressure
		: EAcRuntimeContentRequestFailure::Construction;
	FailedRequests.Add(Key, MoveTemp(Failure));
}

bool UAcRuntimeSkeletalCacheDomain::IsFailureCurrent(
	const FAcRuntimeContentFailureRecord& Failure) const
{
	return (!Failure.bBudgetFailure || Failure.BudgetGeneration == BudgetGeneration) &&
		(!Failure.bPinFailure ||
			(Failure.PinGeneration == PinGeneration &&
				Failure.BudgetGeneration == BudgetGeneration));
}

uint64 UAcRuntimeSkeletalCacheDomain::TakeNextRequest()
{
	check(!RequestQueue.IsEmpty());
	int32 RequestIndex = 0;
	for (int32 Index = 0; Index < RequestQueue.Num(); ++Index)
	{
		// Alternate when both classes have work. FIFO within each class preserves short
		// observed transitions, while a busy player cannot starve the surrounding crowd.
		if (PriorityRequests.Contains(RequestQueue[Index]) != bLastRequestWasPriority)
		{
			RequestIndex = Index;
			break;
		}
	}
	const uint64 Key = RequestQueue[RequestIndex];
	bLastRequestWasPriority = PriorityRequests.Remove(Key) != 0;
	RequestQueue.RemoveAt(RequestIndex, 1, EAllowShrinking::No);
	return Key;
}

void UAcRuntimeSkeletalCacheDomain::StartQueuedWork()
{
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State = AsyncState.ToSharedRef();
	int32 LanesToStart = 0;
	{
		FScopeLock Lock(&State->Mutex);
		// Hand the lanes the next requests in the alternating priority order, with the setup snapshot
		// only the game thread can take (workers receive a plain value).
		while (State->Ready.Num() < SkeletalReadyRequestDepth && RequestQueue.Num() > 0)
		{
			const uint64 Key = TakeNextRequest();
			FAsyncState::FReadyRequest& Ready = State->Ready.AddDefaulted_GetRef();
			Ready.Key = Key;
			Ready.bPrepareSetup = FullPreparationKeys.Remove(Key) != 0 ||
				!SetupAssets.Contains(static_cast<uint32>(Key >> 32));
		}
		// Start a lane while one is free, work is ready and the pool can hold its first item.
		const uint64 ItemBudget = PreparedBudget->Load();
		const uint64 Capacity = SkeletalPreparationPoolCapacity(ItemBudget);
		uint64 Planned = State->ReservedBytes;
		while (State->ActiveLanes < SkeletalMaxConcurrentRequests && State->Ready.Num() > LanesToStart &&
			ItemBudget <= Capacity - FMath::Min(Planned, Capacity))
		{
			++State->ActiveLanes;
			++LanesToStart;
			Planned += ItemBudget;
		}
	}
	for (int32 Lane = 0; Lane < LanesToStart; ++Lane)
	{
		WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
			[CurrentArchive = Archive.ToSharedRef(), State, CurrentCancellation = Cancellation.ToSharedRef(),
				CurrentPreparedBudget = PreparedBudget.ToSharedRef()]()
		{
			RunPreparationLane(CurrentArchive, State, CurrentCancellation, CurrentPreparedBudget);
		}));
	}
	MaximumActiveTasks = FMath::Max(MaximumActiveTasks, WorkerTasks.Num());
}

void UAcRuntimeSkeletalCacheDomain::RunPreparationLane(
	TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive,
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State, TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation,
	TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget)
{
	for (;;)
	{
		FAsyncState::FReadyRequest Request;
		uint64 ItemReservation = 0;
		{
			FScopeLock Lock(&State->Mutex);
			const uint64 ItemBudget = PreparedBudget->Load();
			const uint64 Capacity = SkeletalPreparationPoolCapacity(ItemBudget);
			if (Cancellation->Load() || State->Ready.IsEmpty() || ItemBudget > Capacity - FMath::Min(State->ReservedBytes, Capacity))
			{
				--State->ActiveLanes;
				return;
			}
			Request = State->Ready[0];
			State->Ready.RemoveAt(0, 1, EAllowShrinking::No);
			ItemReservation = ItemBudget;
			State->ReservedBytes += ItemReservation;
			State->MaximumReservedBytes = FMath::Max(State->MaximumReservedBytes, State->ReservedBytes);
			++State->DispatchedCount;
		}
		// The item prepares against the budget it reserved, not the live one (see the static cache).
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> ItemBudget =
			MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(ItemReservation);
		TUniquePtr<FPreparedSkeletal> Prepared = MakeUnique<FPreparedSkeletal>();
		PrepareSkeletal(Archive, Cancellation, ItemBudget, Request.Key, Request.bPrepareSetup, *Prepared);
		const uint64 PreparedChargeBytes = Prepared->ChargeBytes;
		// Keep only the item's own charge reserved until the game thread has handled it.
		Prepared->ReservedBytes = FMath::Min(PreparedChargeBytes, ItemReservation);
		FScopeLock Lock(&State->Mutex);
		State->ReservedBytes -= FMath::Min(State->ReservedBytes, ItemReservation - Prepared->ReservedBytes);
		State->Completed.Enqueue(MoveTemp(Prepared));
		State->PreparedBytes = SkeletalAddCharge(State->PreparedBytes, PreparedChargeBytes);
		++State->EnqueuedCount;
		++State->FinishedWorkerCount;
		++State->CompletedCount;
		State->MaximumPreparedBytes = FMath::Max(State->MaximumPreparedBytes, State->PreparedBytes);
		State->MaximumCompletedCount = FMath::Max(State->MaximumCompletedCount, State->CompletedCount);
	}
}

void UAcRuntimeSkeletalCacheDomain::DrainCompletions()
{
	const double DrainStartSeconds = FPlatformTime::Seconds();
	// Bounded by time, not count (#4507), at least one a tick.
	for (int32 Count = 0; !FAcAheadAllowance::IsSpent(); ++Count)
	{
		if (Count > 0 &&
			(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0 >=
				AcHoldPacing::ScaleSeconds(SkeletalMaxCommitBudgetMs, CommitBudgetScale))
		{
			break;
		}
		// Released once this iteration has handled the item and its payload is gone (declared
		// before the payload, so it runs after it is freed), on every path.
		uint64 ItemReservation = 0;
		ON_SCOPE_EXIT
		{
			if (ItemReservation > 0)
			{
				FScopeLock Lock(&AsyncState->Mutex);
				AsyncState->ReservedBytes -= FMath::Min(AsyncState->ReservedBytes, ItemReservation);
			}
		};
		TUniquePtr<FPreparedSkeletal> Prepared;
		{
			FScopeLock Lock(&AsyncState->Mutex);
			if (!AsyncState->Completed.Dequeue(Prepared))
			{
				break;
			}
			ItemReservation = Prepared->ReservedBytes;
			AsyncState->PreparedBytes = Prepared->ChargeBytes > AsyncState->PreparedBytes
				? 0 : AsyncState->PreparedBytes - Prepared->ChargeBytes;
			AsyncState->CompletedCount = FMath::Max(0, AsyncState->CompletedCount - 1);
			++AsyncState->DequeuedCount;
		}
		const double CommitStartSeconds = FPlatformTime::Seconds();
		if (Prepared->bCancelled)
		{
			PendingKeys.Remove(Prepared->Key);
			++Cancellations;
			continue;
		}
		if (Prepared->bBudgetRejected && BudgetBytes > Prepared->RejectedBudgetBytes)
		{
			RequestQueue.Add(Prepared->Key);
			MaximumQueuedCount = FMath::Max(MaximumQueuedCount, RequestQueue.Num());
			continue;
		}
		if (!Prepared->bPreparedSetup && !Prepared->bBudgetRejected &&
			Prepared->Error.IsEmpty() && !SetupAssets.Contains(static_cast<uint32>(Prepared->Key >> 32)))
		{
			// Keep the key pending/coalesced. No setup pointer crossed the worker boundary;
			// the missing render data must be prepared before this result can be committed.
			FullPreparationKeys.Add(Prepared->Key);
			RequestQueue.Add(Prepared->Key);
			MaximumQueuedCount = FMath::Max(MaximumQueuedCount, RequestQueue.Num());
			continue;
		}
		PendingKeys.Remove(Prepared->Key);
		if (Prepared->bBudgetRejected)
		{
			LastError = Prepared->Error.IsEmpty()
				? TEXT("prepared runtime mesh exceeds the cache budget") : Prepared->Error;
			RecordFailure(Prepared->Key, LastError, true, false);
			++Rejections;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		if (!Prepared->Error.IsEmpty())
		{
			LastError = Prepared->Error;
			RecordFailure(Prepared->Key, LastError, false, false);
			++LoadFailures;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		const uint32 SetupId = static_cast<uint32>(Prepared->Key >> 32);
		// A Setup's shared render assets (mesh/skeleton/base textures+materials/compose) are IDENTICAL
		// across every motion of the Setup -- the assembler builds them from the rig, not the motion. So
		// the cache builds them ONCE (the first resident motion of the Setup) and shares them across the
		// Setup's motion entries; a later motion adds only its ~1 KB sequence. That is the crowd-memory
		// fix: a Setup's textures no longer multiply by its resident motion count.
		const bool bReuseAssets = SetupAssets.Contains(SetupId);
		const uint32 ReservedSetupId = bReuseAssets ? SetupId : 0;
		// A reuse adds only this motion's sequence, so the worker's full-rig estimate would over-reject.
		// Preflight it against the pose stream (the only genuinely new bytes) plus the fixed overhead.
		const uint64 PreflightBytes = bReuseAssets
			? SkeletalAddCharge(static_cast<uint64>(Prepared->Assembly.PoseStream.Num()),
				SkeletalObjectChargeBytes)
			: Prepared->ChargeBytes;
		if (!CanMakeRoom(PreflightBytes, ReservedSetupId))
		{
			const bool bBudgetFailure = ExceedsAdmissionBudget(PreflightBytes, ReservedSetupId);
			LastError = bBudgetFailure
				? TEXT("prepared runtime mesh exceeds the cache budget")
				: TEXT("pinned runtime content prevents cache admission");
			RecordFailure(Prepared->Key, LastError, bBudgetFailure, !bBudgetFailure);
			++Rejections;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		// Build (first motion) or reuse (later motions) the shared Setup assets, then build this motion's
		// sequence on the shared skeleton. Strong owners guard the construction window before commit.
		USkeleton* Skeleton = nullptr;
		FAcRuntimeSkeletalSetupAssets NewAssets;
		TArray<TStrongObjectPtr<UTexture2D>> TextureOwners;
		TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> MaterialOwners;
		TStrongObjectPtr<USkeletalMesh> MeshOwner;
		TStrongObjectPtr<USkeleton> SkeletonOwner;
		uint64 NewAssetsCharge = 0;
		if (bReuseAssets)
		{
			Skeleton = SetupAssets.FindChecked(SetupId).Skeleton;
		}
		else
		{
			// Build the section textures and materials on the game thread (the worker decoded their CPU
			// data). Failures degrade PER SLOT to the default material -- a single bad texture or material
			// must not drop the whole rig to a cube, so nothing here aborts the build. The objects are
			// retained on the Setup assets (rooting them + counting their resource sizes); the strong
			// owners additionally guard the pre-commit construction window.
			TArray<UTexture2D*> Textures;
			TArray<UMaterialInterface*> SlotMaterials;
			Textures.Reserve(Prepared->TextureUploads.Num());
			for (FAcRuntimeTextureUpload& TextureUpload : Prepared->TextureUploads)
			{
				FString TextureError;
				UTexture2D* Texture = FAcRuntimeTexture::Create(MoveTemp(TextureUpload), TextureError);
				Textures.Add(Texture);
				if (Texture != nullptr)
				{
					TextureOwners.Emplace(Texture);
					NewAssets.Textures.Add(Texture);
				}
			}
			SlotMaterials.Reserve(Prepared->Assembly.MaterialSlots.Num());
			for (const FAcRuntimeSkeletalMaterialSlot& Slot : Prepared->Assembly.MaterialSlots)
			{
				// Independent overrides still share the source surface's immutable default MID.
				if (Slot.SharedDefaultSlot != INDEX_NONE)
				{
					UMaterialInterface* Material = SlotMaterials[Slot.SharedDefaultSlot];
					SlotMaterials.Add(Material);
					continue;
				}
				UTexture2D* Texture = Slot.bHasBinding && Slot.TextureIndex != INDEX_NONE
					&& Textures.IsValidIndex(Slot.TextureIndex)
						? Textures[Slot.TextureIndex] : nullptr;
				if (!Slot.bHasBinding || (Slot.TextureIndex != INDEX_NONE && Texture == nullptr))
				{
					SlotMaterials.Add(nullptr);
					continue;
				}
				FString MaterialError;
				FAcRuntimeMaterialInstance Instance;
				if (!FAcRuntimeMaterialBinding::CreateTransientWithTexture(
						Slot.Binding, Texture, Instance, MaterialError))
				{
					SlotMaterials.Add(nullptr);
					continue;
				}
				MaterialOwners.Emplace(Instance.Material);
				NewAssets.Materials.Add(Instance.Material);
				SlotMaterials.Add(Instance.Material);
			}
			USkeletalMesh* Mesh = FAcRuntimeSkeletalMesh::Build(
				Prepared->Assembly.MeshData, SlotMaterials, Skeleton, LastError);
			if (Mesh == nullptr || Skeleton == nullptr)
			{
				RecordFailure(Prepared->Key, LastError, false, false);
				++LoadFailures;
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("runtime content 0x%016llX creation failed: %s"),
					Prepared->Key, *LastError);
				continue;
			}
			MeshOwner.Reset(Mesh);
			SkeletonOwner.Reset(Skeleton);
			NewAssets.Mesh = Mesh;
			NewAssets.Skeleton = Skeleton;
			// A2b-2b: retain the per-slot composition inputs + palette index buffers so the character
			// domain can apply live part-swap/override/palette deltas via per-instance component
			// overrides. Motion-independent, so held once per Setup.
			NewAssets.Compose = MakeShared<FAcRuntimeSkeletalCompose>();
			NewAssets.Compose->Slots = MoveTemp(Prepared->Assembly.MaterialSlots);
			NewAssets.Compose->IndexMaps = MoveTemp(Prepared->Assembly.PaletteIndexMaps);
			NewAssets.Compose->PartScales = MoveTemp(Prepared->Assembly.PartScales);
			NewAssets.Compose->PartGfx = MoveTemp(Prepared->Assembly.PartGfx);
			NewAssets.Compose->PartToSlots = MoveTemp(Prepared->Assembly.PartToSlots);
			NewAssets.Compose->LegacyPalettePartToSlots = MoveTemp(Prepared->Assembly.LegacyPalettePartToSlots);
			NewAssets.BoundsBasis = MakeShared<const FAcRuntimeSkeletalBoundsBasis>(
				FAcRuntimeSkeletalMesh::MakeBoundsBasis(Prepared->Assembly.MeshData));
			NewAssetsCharge = MeasureSetupAssetsCharge(NewAssets);
		}
		// Measured before the sequence takes the stream; applied to the shared mesh once admitted.
		const TSharedPtr<const FAcRuntimeSkeletalBoundsBasis>& BoundsBasis = bReuseAssets
			? SetupAssets.FindChecked(SetupId).BoundsBasis : NewAssets.BoundsBasis;
		const FBox PoseBounds = BoundsBasis
			? FAcRuntimeSkeletalMesh::MeasurePoseStream(*BoundsBasis, Prepared->Assembly.PoseStream,
				Prepared->Assembly.TrackCount, Prepared->Assembly.KeyCount)
			: FBox(ForceInit);
		UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
		UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
		TStrongObjectPtr<UAcRuntimeAnimSequence> SequenceOwner(Sequence);
		const int32 KeyCount = Prepared->Assembly.KeyCount;
		const FFrameRate FrameRate(
			FMath::Max(1, FMath::RoundToInt(
				(KeyCount - 1) /
					FMath::Max(Prepared->Assembly.Duration, KINDA_SMALL_NUMBER))), 1);
		if (!Sequence->BuildRuntime(
				Skeleton, Codec, MoveTemp(Prepared->Assembly.PoseStream),
				Prepared->Assembly.TrackCount, Prepared->Assembly.KeyCount, FrameRate,
				Prepared->Assembly.Duration, LastError))
		{
			RecordFailure(Prepared->Key, LastError, false, false);
			++LoadFailures;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX creation failed: %s"),
				Prepared->Key, *LastError);
			continue;
		}
		Sequence->SetStaticAngularVelocity(Prepared->Assembly.StaticAngularVelocity);
		Sequence->SetRawPartCount(Prepared->Assembly.RawPartCount);
		const uint64 SequenceCharge = MeasureSequenceCharge(Sequence);
		const uint64 AdmitCharge = SkeletalAddCharge(SequenceCharge, NewAssetsCharge);
		if (!CanMakeRoom(AdmitCharge, ReservedSetupId))
		{
			const bool bBudgetFailure = ExceedsAdmissionBudget(AdmitCharge, ReservedSetupId);
			LastError = bBudgetFailure
				? TEXT("created runtime content exceeds the cache budget")
				: TEXT("pinned runtime content prevents cache admission");
			RecordFailure(Prepared->Key, LastError, bBudgetFailure, !bBudgetFailure);
			++Rejections;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		const bool bMadeRoom = MakeRoom(AdmitCharge, ReservedSetupId);
		checkf(bMadeRoom, TEXT("runtime content admission changed after capacity preflight"));
		if (!bMadeRoom)
		{
			LastError = TEXT("runtime content admission changed after capacity preflight");
			RecordFailure(Prepared->Key, LastError, false, true);
			++Rejections;
			continue;
		}
		checkf(!Resident.Contains(Prepared->Key),
			TEXT("runtime content cache attempted to overwrite a resident key"));
		if (!bReuseAssets)
		{
			NewAssets.RefCount = 1;   // this motion is the Setup's first reference
			NewAssets.ChargeBytes = NewAssetsCharge;
			SetupAssets.Add(SetupId, MoveTemp(NewAssets));
			ResidentBytes = SkeletalAddCharge(ResidentBytes, NewAssetsCharge);
		}
		if (USkeletalMesh* SharedMesh = SetupAssets.FindChecked(SetupId).Mesh)
		{
			FAcRuntimeSkeletalMesh::IncludeBounds(*SharedMesh, PoseBounds);
		}
		FAcRuntimeSkeletalResident Entry;
		Entry.Sequence = Sequence;
		Entry.SetupId = SetupId;
		Entry.ChargeBytes = SequenceCharge;
		Entry.LastUse = ++UseSerial;
		ResidentBytes = SkeletalAddCharge(ResidentBytes, SequenceCharge);
		MaximumResidentBytes = FMath::Max(MaximumResidentBytes, ResidentBytes);
		Resident.Add(Prepared->Key, MoveTemp(Entry));
		++ResidentRevision;
		++CommitCount;
		MaximumCommitMilliseconds = FMath::Max(MaximumCommitMilliseconds,
			(FPlatformTime::Seconds() - CommitStartSeconds) * 1000.0);
	}
	MaximumDrainMilliseconds = FMath::Max(MaximumDrainMilliseconds,
		(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0);
}

bool UAcRuntimeSkeletalCacheDomain::ExceedsAdmissionBudget(
	uint64 RequiredBytes, uint32 ReservedSetupId) const
{
	// A reused rig must fit alongside the new sequence even when every old motion can evict.
	const FAcRuntimeSkeletalSetupAssets* ReservedAssets = SetupAssets.Find(ReservedSetupId);
	const uint64 ReservedBytes = ReservedAssets ? ReservedAssets->ChargeBytes : 0;
	return RequiredBytes > BudgetBytes || ReservedBytes > BudgetBytes - RequiredBytes;
}

bool UAcRuntimeSkeletalCacheDomain::CanMakeRoom(
	uint64 RequiredBytes, uint32 ReservedSetupId) const
{
	if (ExceedsAdmissionBudget(RequiredBytes, ReservedSetupId))
	{
		return false;
	}
	const uint64 TargetResidentBytes = BudgetBytes - RequiredBytes;
	if (ResidentBytes <= TargetResidentBytes)
	{
		return true;
	}
	uint64 EvictableBytes = 0;
	// A reserved Setup and Setups with pinned motions retain their shared assets during eviction.
	TSet<uint32> PinnedSetups;
	PinnedSetups.Add(ReservedSetupId);
	for (const TPair<uint64, FAcRuntimeSkeletalResident>& Pair : Resident)
	{
		if (Pair.Value.PinCount == 0)
		{
			EvictableBytes = SkeletalAddCharge(EvictableBytes, Pair.Value.ChargeBytes);
		}
		else
		{
			PinnedSetups.Add(Pair.Value.SetupId);
		}
	}
	// A Setup's shared assets become reclaimable once its last motion evicts, so count them unless a
	// pinned motion or the incoming motion's reservation holds the Setup resident.
	for (const TPair<uint32, FAcRuntimeSkeletalSetupAssets>& Pair : SetupAssets)
	{
		if (!PinnedSetups.Contains(Pair.Key))
		{
			EvictableBytes = SkeletalAddCharge(EvictableBytes, Pair.Value.ChargeBytes);
		}
	}
	return EvictableBytes >= ResidentBytes - TargetResidentBytes;
}

bool UAcRuntimeSkeletalCacheDomain::MakeRoom(uint64 RequiredBytes, uint32 ReservedSetupId)
{
	if (!CanMakeRoom(RequiredBytes, ReservedSetupId))
	{
		return false;
	}
	// Preflight and eviction protect the same shared assets. Reserve only after the nonmutating
	// check so an impossible replacement preserves the old motion and its rig. On success this
	// reference belongs to the incoming motion, including when the Setup's last old motion evicts.
	const bool bReserveAssets = SetupAssets.Contains(ReservedSetupId);
	if (bReserveAssets)
	{
		++SetupAssets.FindChecked(ReservedSetupId).RefCount;
	}
	while (ResidentBytes > BudgetBytes - RequiredBytes)
	{
		if (!EvictLeastRecentlyUsed())
		{
			if (bReserveAssets)
			{
				ReleaseSetupAssetsRef(ReservedSetupId);
			}
			return false;
		}
	}
	return true;
}

// Release one resident motion's reference to its Setup's shared assets. When the last reference
// goes (the Setup has no more resident motions), free the shared mesh/textures/materials and
// reclaim their one-per-Setup charge. This is how the big assets follow their motions out.
void UAcRuntimeSkeletalCacheDomain::ReleaseSetupAssetsRef(uint32 SetupId)
{
	FAcRuntimeSkeletalSetupAssets* Assets = SetupAssets.Find(SetupId);
	if (Assets == nullptr)
	{
		return;
	}
	checkf(Assets->RefCount > 0, TEXT("runtime skeletal setup-asset reference count underflow"));
	if (--Assets->RefCount == 0)
	{
		ResidentBytes = Assets->ChargeBytes > ResidentBytes ? 0 : ResidentBytes - Assets->ChargeBytes;
		SetupAssets.Remove(SetupId);
		++ResidentRevision;
	}
}

bool UAcRuntimeSkeletalCacheDomain::EvictLeastRecentlyUsed()
{
	uint64 OldestKey = 0;
	uint64 OldestUse = MAX_uint64;
	for (const TPair<uint64, FAcRuntimeSkeletalResident>& Pair : Resident)
	{
		if (Pair.Value.PinCount == 0 && Pair.Value.LastUse < OldestUse)
		{
			OldestKey = Pair.Key;
			OldestUse = Pair.Value.LastUse;
		}
	}
	if (OldestUse == MAX_uint64)
	{
		return false;
	}
	const FAcRuntimeSkeletalResident& Victim = Resident.FindChecked(OldestKey);
	const uint64 Charge = Victim.ChargeBytes;
	const uint32 VictimSetupId = Victim.SetupId;
	Resident.Remove(OldestKey);
	++ResidentRevision;
	ResidentBytes = Charge > ResidentBytes ? 0 : ResidentBytes - Charge;
	// Drop this motion's reference to its Setup's shared assets; they free when it was the last.
	ReleaseSetupAssetsRef(VictimSetupId);
	++Evictions;
	return true;
}
