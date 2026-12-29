#include "AcRuntimeContentCacheDomain.h"

#include "AcAheadAllowance.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDomainProfile.h"
#include "AcHoldPacing.h"
#include "AcPresentationFrame.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheMeshRep.h"
#include "AcRuntimeContentCachePrepare.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeStaticMesh.h"
#include "AcRuntimeTexture.h"
#include "AcTeleportGate.h"

#include "MattekarMeshRepresentation.h"

#include "Async/Async.h"
#include "Containers/Queue.h"
#include "DistanceFieldAtlas.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "HAL/ThreadingBase.h"
#include "MeshCardBuild.h"
#include "StaticMeshResources.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	// Preparation lanes (#4507). Each prepares ready requests back to back on a worker; the pool of
	// MaximumConcurrentRequests x budget bytes bounds what they and the commit queue hold.
	constexpr int32 MaximumConcurrentRequests = 2;
	constexpr int32 MaximumQueuedRequests = 4096;
	// Requests handed to the lanes ahead of them (in queue order); the rest stay in RequestQueue.
	constexpr int32 ReadyRequestDepth = 64;
	// Commits per tick are bounded by time, at least one a tick: one commit is indivisible.
	constexpr double MaximumCommitBudgetMilliseconds = 2.0;

	// The preparation pool (#4507): MaximumConcurrentRequests full per-item budgets, the bound the
	// stress gate holds preparation pressure to.
	uint64 PreparationPoolCapacity(uint64 ItemBudget)
	{
		return ItemBudget > MAX_uint64 / MaximumConcurrentRequests
			? MAX_uint64 : ItemBudget * MaximumConcurrentRequests;
	}

	using AcRuntimeContentCachePrivate::AddCharge;
	using AcRuntimeContentCachePrivate::AttachMeshRepresentation;
	using AcRuntimeContentCachePrivate::BuildMeshRepresentation;
	using AcRuntimeContentCachePrivate::FMeshRepPayload;

	// The payload-preparation record types, worker bodies and the fixed texture accounting floor
	// moved to AcRuntimeContentCachePrepare.h; brought back into file scope here so the domain
	// methods below refer to them unqualified, matching the mesh-rep helpers above.
	using AcRuntimeContentCachePrivate::EUnsupportedStaticMeshReason;
	using AcRuntimeContentCachePrivate::EUnsupportedStaticMeshRecord;
	using AcRuntimeContentCachePrivate::FPreparedMaterial;
	using AcRuntimeContentCachePrivate::FPreparedBoundMesh;
	using AcRuntimeContentCachePrivate::ReadUnsupportedStaticMesh;
	using AcRuntimeContentCachePrivate::PrepareBoundMesh;
	using AcRuntimeContentCachePrivate::PrepareStandaloneTexture;
	using AcRuntimeContentCachePrivate::MeshObjectChargeBytes;
	using AcRuntimeContentCachePrivate::TextureObjectChargeBytes;

	// MeshBytes was measured on the worker: asking the mesh itself makes the engine write its whole collision body into
	// memory to count it (outside the editor), 17 ms on the game thread for one structure (#9328).
	uint64 MeasureResidentCharge(FAcRuntimeContentResidentMesh& Entry, uint64 MeshBytes)
	{
		uint64 Charge = MeshBytes;
		for (UMaterialInstanceDynamic* Material : Entry.Materials)
		{
			if (Material != nullptr)
			{
				Charge = AddCharge(Charge, static_cast<uint64>(
					Material->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal)));
			}
		}
		for (UTexture2D* Texture : Entry.Textures)
		{
			if (Texture != nullptr)
			{
				Charge = AddCharge(Charge, static_cast<uint64>(
					Texture->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal)));
			}
		}
		return Charge;
	}

}

struct UAcRuntimeContentCacheDomain::FAsyncState
{
	mutable FCriticalSection Mutex;
	TQueue<TUniquePtr<FPreparedBoundMesh>, EQueueMode::Mpsc> Completed;
	uint64 PreparedBytes = 0;
	uint64 MaximumPreparedBytes = 0;
	uint64 DispatchedCount = 0;
	uint64 FinishedWorkerCount = 0;
	uint64 EnqueuedCount = 0;
	uint64 DequeuedCount = 0;
	int32 CompletedCount = 0;
	int32 MaximumCompletedCount = 0;

	// Preparation lanes (#4507), guarded by Mutex. The game thread fills Ready (in RequestQueue order,
	// with the per-request inputs it owns resolved); lanes take from it. A lane reserves one full
	// per-item budget before it prepares an item and keeps that reservation, shrunk to the item's
	// charge once prepared, until the game thread has handled the item, so ReservedBytes bounds
	// what lanes and the commit queue hold together.
	struct FReadyRequest
	{
		uint64 Key = 0;
		bool bTextureOnly = false;
		bool bTextureForUI = true;
		bool bBuildingSource = false;
		bool bUseFullPrecisionUVs = false;
		TArray<FVector3f> LightPositions;
		FAcMeshRepSolidShell SolidShell;
#if WITH_DEV_AUTOMATION_TESTS
		TFunction<void(const TAtomic<bool>&)> HoldUploads;
#endif
	};
	TArray<FReadyRequest> Ready;
	uint64 ReservedBytes = 0;
	uint64 MaximumReservedBytes = 0;
	int32 ActiveLanes = 0;

	// Issue #1009 prereq 3: runtime distance-field generation must not run on the streamer's
	// prepare workers -- a multi-second embree build there holds a MaximumConcurrentRequests slot
	// and starves content streaming. The decode worker instead hands the build to the shared,
	// bounded, below-normal-priority representation pool (MattekarMeshRepresentation, issue
	// #1181: one pool for every builder, terrain included) and returns its slot immediately.
	// The outstanding futures are tracked so CancelAndWait can drain them before teardown.
	// Guard everything below with Mutex.
	TArray<TFuture<void>> DistanceFieldTasks;
	// Issue #1181: finished representation builds, produced by the pool tasks above and consumed
	// by the game-thread drain (DrainMeshRepresentations). Enqueue/dequeue under Mutex like
	// Completed; MeshRepInFlight counts dispatched-but-unfinished builds for the stats.
	TQueue<TUniquePtr<FMeshRepPayload>, EQueueMode::Mpsc> MeshRepCompleted;
	int32 MeshRepInFlight = 0;
	// The owning cache's count of builds that finished after it cancelled them (#5679). Shared with the
	// cache, so a detached build still reports to it after this state is replaced.
	TSharedPtr<TAtomic<uint64>, ESPMode::ThreadSafe> LateMeshRepDropped;
	// Game-thread only: builds that finished BEFORE their mesh committed (a disk-cache hit is
	// milliseconds, a commit waits its turn in the per-tick commit slice), keyed by request key
	// and attached during that commit -- before any scene proxy exists, so no recreate is needed.
	TMap<uint64, TUniquePtr<FMeshRepPayload>> HeldMeshReps;
};

void UAcRuntimeContentCacheDomain::AddBuildingSource(
	uint32 SourceId, const FAcMeshRepSolidShell& Shell)
{
	check(IsInGameThread());
	if (BuildingSources.Contains(SourceId))
	{
		return;
	}
	BuildingSources.Add(SourceId, Shell);
	UE_LOG(LogAcRuntimeContent, Verbose,
		TEXT("runtime meshrep solid shell 0x%08X: %.0fcm centred=%d bothSides=%d (resident=%d pending=%d)"),
		SourceId, Shell.Cm, Shell.bCentred ? 1 : 0, Shell.bCardsBothSides ? 1 : 0,
		Resident.Contains(MakeKey(SourceId, 0)) ? 1 : 0,
		PendingKeys.Contains(MakeKey(SourceId, 0)) ? 1 : 0);
}

uint64 UAcRuntimeContentCacheDomain::MakeKey(uint32 SourceId, uint32 Variant)
{
	return (static_cast<uint64>(SourceId) << 32) | Variant;
}

void UAcRuntimeContentCacheDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	InitializeStandalone();
	// Registered after the caches; only read for its hold, a frame late (ADR 0010 backward read).
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
}

void UAcRuntimeContentCacheDomain::InitializeStandalone()
{
	// The cache core never uses the bridge owner (the Initialize override ignores it). This bridge-
	// independent init lets a game-instance-scoped owner (the pre-world art subsystem, alive during
	// character creation before any Game world exists) run the same cache; it drives Pump() itself.
	bShuttingDown = false;
	AsyncState = MakeShared<FAsyncState, ESPMode::ThreadSafe>();
	AsyncState->LateMeshRepDropped = LateMeshRepDropped;
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);
}

void UAcRuntimeContentCacheDomain::Deinitialize()
{
	bShuttingDown = true;
	CancelAndWait();
	ResetState();
	TeleportGate = nullptr;
}

void UAcRuntimeContentCacheDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	CommitBudgetScale = AcHoldPacing::GetCacheCommitScale(Ctx.bStreamsCovered, TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	Pump(Dt);
	CommitBudgetScale = 1.0;
	// ac.domains.Profile: what this cache still owes (a streamer waiting on meshes waits here), while it owes any.
	if (AcDomainProfile::IsEnabled() && AsyncState)
	{
		int32 CompletedCount = 0;
		int32 ReadyCount = 0;
		int32 ActiveLanes = 0;
		uint64 ReservedBytes = 0;
		{
			FScopeLock Lock(&AsyncState->Mutex);
			CompletedCount = AsyncState->CompletedCount;
			ReadyCount = AsyncState->Ready.Num();
			ActiveLanes = AsyncState->ActiveLanes;
			ReservedBytes = AsyncState->ReservedBytes;
		}
		if (!RequestQueue.IsEmpty() || ReadyCount > 0 || ActiveLanes > 0 || CompletedCount > 0 ||
			CommitCount != ProfileCommitCount)
		{
			UE_LOG(LogAcRuntimeContent, Log,
				TEXT("[cache-prof] %s queued %d | ready %d | lanes %d | awaiting commit %d | reserved %llu | committed %llu"),
				*GetName(), RequestQueue.Num(), ReadyCount, ActiveLanes, CompletedCount, ReservedBytes,
				CommitCount - ProfileCommitCount);
		}
		ProfileCommitCount = CommitCount;
	}
}

bool UAcRuntimeContentCacheDomain::ConfigureArchive(
	const FString& ArchivePath, uint64 InBudgetBytes, FString& OutError, bool bInUseFullPrecisionMeshUVs)
{
	return ConfigureLayeredArchive({ArchivePath}, InBudgetBytes, OutError, bInUseFullPrecisionMeshUVs);
}

bool UAcRuntimeContentCacheDomain::ConfigureLayeredArchive(
	const TArray<FString>& ArchivePaths, uint64 InBudgetBytes, FString& OutError, bool bInUseFullPrecisionMeshUVs)
{
	check(IsInGameThread());
	OutError.Reset();
	if (InBudgetBytes == 0)
	{
		OutError = TEXT("runtime content cache budget must be nonzero");
		return false;
	}
	for (const TPair<uint64, FAcRuntimeContentResidentMesh>& Pair : Resident)
	{
		if (Pair.Value.PinCount != 0)
		{
			OutError = TEXT("runtime content cache cannot reconfigure while entries are pinned");
			LastError = OutError;
			return false;
		}
	}
	TArray<TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>> Loaded;
	for (const FString& ArchivePath : ArchivePaths)
	{
		Loaded.Add(FAcRuntimeContentArchive::Load(ArchivePath, OutError));
		if (!Loaded.Last())
		{
			break;
		}
	}
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> NewArchive;
	if (Loaded.Num() == 1 && Loaded[0])
	{
		NewArchive = Loaded[0];
	}
	else if (!Loaded.IsEmpty() && Loaded.Last())
	{
		NewArchive = FAcRuntimeContentArchive::Layer(Loaded, OutError);
	}
	else if (Loaded.IsEmpty())
	{
		OutError = TEXT("runtime content cache needs an archive");
	}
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
	AsyncState->LateMeshRepDropped = LateMeshRepDropped;
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	Archive = MoveTemp(NewArchive);
	BudgetBytes = InBudgetBytes;
	bUseFullPrecisionMeshUVs = bInUseFullPrecisionMeshUVs;
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);
	return true;
}

bool UAcRuntimeContentCacheDomain::RequestBoundStaticMesh(uint32 SourceId, uint32 Variant)
{
	return EnqueueRequest(SourceId, Variant, /*bTextureOnly*/ false);
}

bool UAcRuntimeContentCacheDomain::ContainsBoundStaticMesh(uint32 SourceId, uint32 Variant) const
{
	check(IsInGameThread());
	return Archive.IsValid() &&
		Archive->Contains(EAcRuntimeContentKind::StaticMesh, SourceId, Variant);
}

bool UAcRuntimeContentCacheDomain::IsStaticMeshEmptyByDesign(uint32 SourceId, uint32 Variant) const
{
	check(IsInGameThread());
	const uint64 Key = MakeKey(SourceId, Variant);
	if (const bool* Known = EmptyByDesignCache.Find(Key))
	{
		return *Known;
	}
	FString Reason;
	EUnsupportedStaticMeshReason ReasonCode = EUnsupportedStaticMeshReason::None;
	const bool bEmpty = ReadUnsupportedStaticMesh(Archive, SourceId, Variant, Reason, &ReasonCode) ==
			EUnsupportedStaticMeshRecord::Valid &&
		ReasonCode == EUnsupportedStaticMeshReason::NoDrawableTriangles;
	EmptyByDesignCache.Add(Key, bEmpty);
	return bEmpty;
}

bool UAcRuntimeContentCacheDomain::RequestRuntimeTexture(uint32 SourceId, uint32 Variant, bool bForUI)
{
	return EnqueueRequest(SourceId, Variant, /*bTextureOnly*/ true, bForUI);
}

bool UAcRuntimeContentCacheDomain::IsRequestPending(uint32 SourceId, uint32 Variant) const
{
	check(IsInGameThread());
	return PendingKeys.Contains(MakeKey(SourceId, Variant));
}

bool UAcRuntimeContentCacheDomain::IsRequestRouteAvailable() const
{
	check(IsInGameThread());
	return !bShuttingDown && Archive.IsValid();
}

bool UAcRuntimeContentCacheDomain::EnqueueRequest(
	uint32 SourceId, uint32 Variant, bool bTextureOnly, bool bTextureForUI)
{
	check(IsInGameThread());
	if (bShuttingDown || !Archive || SourceId == 0)
	{
		LastError = bShuttingDown
			? TEXT("runtime content cache is shutting down")
			: SourceId == 0
			? TEXT("runtime content source id must be nonzero")
			: TEXT("runtime content cache is not configured");
		++RequestErrors;
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("runtime content request rejected: %s"), *LastError);
		return false;
	}
	const uint64 Key = MakeKey(SourceId, Variant);
	if (const FAcRuntimeContentFailureRecord* Failure = FailedRequests.Find(Key))
	{
		if (IsFailureCurrent(*Failure))
		{
			LastError = Failure->Error;
			return false;
		}
		FailedRequests.Remove(Key);
	}
	if (!bTextureOnly)
	{
		FString UnsupportedReason;
		const EUnsupportedStaticMeshRecord UnsupportedRecord =
			ReadUnsupportedStaticMesh(Archive, SourceId, Variant, UnsupportedReason);
		if (UnsupportedRecord != EUnsupportedStaticMeshRecord::Absent)
		{
			LastError = UnsupportedReason;
			const bool bValidUnsupported =
				UnsupportedRecord == EUnsupportedStaticMeshRecord::Valid;
			RecordFailure(Key, LastError, false, false, bValidUnsupported
				? EAcRuntimeContentRequestFailure::Unsupported
				: EAcRuntimeContentRequestFailure::Construction);
			if (bValidUnsupported)
			{
				// Per-object classification result; expected for every non-drawable
				// setup (portals, triggers), so routine at scale. Verbose.
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime content 0x%016llX classified unsupported: %s"),
					Key, *LastError);
			}
			else
			{
				UE_LOG(LogAcRuntimeContent, Warning,
					TEXT("runtime content 0x%016llX has malformed unsupported-source metadata: %s"),
					Key, *LastError);
			}
			return false;
		}
	}
	if (FAcRuntimeContentResidentMesh* Existing = Resident.Find(Key))
	{
		Existing->LastUse = ++UseSerial;
		++Hits;
		return true;
	}
	if (PendingKeys.Contains(Key))
	{
		++CoalescedRequests;
		return true;
	}
	if (RequestQueue.Num() >= MaximumQueuedRequests)
	{
		LastError = TEXT("runtime content cache request queue is full");
		++RequestErrors;
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("runtime content request rejected: %s"), *LastError);
		return false;
	}
	PendingKeys.Add(Key);
	RequestQueue.Add(FAcRuntimeContentRequest{Key, bTextureOnly, bTextureForUI});
	MaximumQueuedCount = FMath::Max(MaximumQueuedCount, RequestQueue.Num());
	++Misses;
	return true;
}

UStaticMesh* UAcRuntimeContentCacheDomain::FindBoundStaticMesh(uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr)
	{
		return nullptr;
	}
	Entry->LastUse = ++UseSerial;
	return Entry->Mesh;
}

const FAcRuntimeStaticMeshCompose* UAcRuntimeContentCacheDomain::FindBoundStaticMeshCompose(
	uint32 SourceId, uint32 Variant) const
{
	check(IsInGameThread());
	const FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	return Entry != nullptr ? Entry->Compose.Get() : nullptr;
}

UTexture2D* UAcRuntimeContentCacheDomain::FindBoundStaticMeshPrimaryTexture(
	uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr || Entry->Textures.Num() == 0)
	{
		return nullptr;
	}
	Entry->LastUse = ++UseSerial;
	return Entry->Textures[0];
}

bool UAcRuntimeContentCacheDomain::FindBoundStaticMeshSurface(uint32 SourceId, int32 Slot,
	FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, uint32 Variant)
{
	check(IsInGameThread());
	OutBinding = {};
	OutTexture = nullptr;
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (!Entry || !Entry->Compose || !Entry->Compose->Slots.IsValidIndex(Slot))
	{
		return false;
	}
	const FAcRuntimeSkeletalMaterialSlot& Source = Entry->Compose->Slots[Slot];
	if (!Source.bHasBinding)
	{
		return false;
	}
	OutBinding = Source.Binding;
	if (Source.TextureIndex != INDEX_NONE)
	{
		if (!Entry->Textures.IsValidIndex(Source.TextureIndex))
		{
			return false;
		}
		OutTexture = Entry->Textures[Source.TextureIndex];
	}
	Entry->LastUse = ++UseSerial;
	return true;
}

UStaticMesh* UAcRuntimeContentCacheDomain::AcquireBoundStaticMesh(
	uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr || Entry->PinCount == MAX_uint32)
	{
		return nullptr;
	}
	++Entry->PinCount;
	Entry->UnclaimedUntilSeconds = 0.0;
	Entry->LastUse = ++UseSerial;
	return Entry->Mesh;
}

bool UAcRuntimeContentCacheDomain::ReleaseBoundStaticMesh(uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr || Entry->PinCount == 0)
	{
		return false;
	}
	--Entry->PinCount;
	if (Entry->PinCount == 0)
	{
		++PinGeneration;
		++ResidentRevision;   // pin failures are no longer current: refused requests are retriable
	}
	return true;
}

UTexture2D* UAcRuntimeContentCacheDomain::FindRuntimeTexture(uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr || Entry->Textures.Num() == 0)
	{
		return nullptr;
	}
	Entry->LastUse = ++UseSerial;
	return Entry->Textures[0];
}

UMaterialInstanceDynamic* UAcRuntimeContentCacheDomain::FindRuntimeSurfaceMaterial(
	uint32 SurfaceId, bool bPreferStandardDetail, bool bRequireOriginalViewTexture)
{
	check(IsInGameThread());
	constexpr uint32 OriginalViewTextureVariant = 1u << 30;
	const uint32 Standard = bPreferStandardDetail ? FAcRuntimeMaterialBinding::StandardObjectTextureVariant : 0u;
	const uint32 Original = bRequireOriginalViewTexture ? OriginalViewTextureVariant : 0u;
	const uint64 Key = MakeKey(SurfaceId, Standard | Original);
	if (const TObjectPtr<UMaterialInstanceDynamic>* Cached = SurfaceMaterialCache.Find(Key))
	{
		return Cached->Get();   // may be null: a previously checked-absent surface
	}
	// Bound the cache like the decode caches above -- each entry roots a MID and (through the MID's
	// texture parameter) its transient texture, so an unbounded cache of every distinct tileset surface
	// would grow without end. Drop it wholesale on overflow; the MIDs re-build from the still-mounted
	// archive on the next lookup. A MID already applied to a spawned mesh is kept alive by that
	// component, so clearing the cache never destroys an in-use material -- only its memo.
	if (SurfaceMaterialCache.Num() >= 8192)
	{
		SurfaceMaterialCache.Reset();
	}
	UMaterialInstanceDynamic* Material = nullptr;
	if (Archive.IsValid())
	{
		TArray<uint8> Payload;
		FString Error;
		FAcRuntimeMaterialBindingData Binding;
		FAcRuntimeMaterialInstance Instance;
		// The ACMB record is keyed by the 0x08 Surface DID (variant 0); CreateTransient reads its ACTX
		// texture by (TextureSourceId, TextureVariant) from the same corpus and builds the MID on this
		// thread -- the exact bound closure the datpipe emits one deduped ACTX per binding for. Verify the
		// decoded payload's own SurfaceId matches the key before building (the bound-mesh prepare asserts
		// the same): a record keyed A whose payload identifies B must not build B's material under A.
		if (Archive->Read(EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0, Payload, Error) &&
			FAcRuntimeMaterialBinding::Decode(Payload, Binding, Error) &&
			Binding.SurfaceId == SurfaceId)
		{
			if (bPreferStandardDetail && !Archive->Contains(EAcRuntimeContentKind::Texture2D,
				Binding.TextureSourceId, Binding.TextureVariant | Standard))
			{
				Material = FindRuntimeSurfaceMaterial(SurfaceId, false, bRequireOriginalViewTexture);
			}
			else
			{
				// These bits mirror the EnvCell ACTX variants emitted by datpipe.
				Binding.TextureVariant |= Standard | Original;
				if ((!bRequireOriginalViewTexture || Archive->Contains(EAcRuntimeContentKind::Texture2D,
					Binding.TextureSourceId, Binding.TextureVariant)) &&
					FAcRuntimeMaterialBinding::CreateTransient(Archive.ToSharedRef(), Binding, Instance, Error))
				{
					Material = Instance.Material;
				}
				else if (bPreferStandardDetail && !bRequireOriginalViewTexture)
				{
					Material = FindRuntimeSurfaceMaterial(SurfaceId);
				}
			}
		}
	}
	SurfaceMaterialCache.Add(Key, Material);   // cache even absence (null) so a miss is not re-read
	return Material;
}

UTexture2D* UAcRuntimeContentCacheDomain::AcquireRuntimeTexture(uint32 SourceId, uint32 Variant)
{
	check(IsInGameThread());
	FAcRuntimeContentResidentMesh* Entry = Resident.Find(MakeKey(SourceId, Variant));
	if (Entry == nullptr || Entry->Textures.Num() == 0 || Entry->PinCount == MAX_uint32)
	{
		return nullptr;
	}
	++Entry->PinCount;
	Entry->UnclaimedUntilSeconds = 0.0;
	Entry->LastUse = ++UseSerial;
	return Entry->Textures[0];
}

bool UAcRuntimeContentCacheDomain::ReleaseRuntimeTexture(uint32 SourceId, uint32 Variant)
{
	return ReleaseBoundStaticMesh(SourceId, Variant);
}

bool UAcRuntimeContentCacheDomain::SetBudgetBytes(uint64 InBudgetBytes)
{
	check(IsInGameThread());
	if (InBudgetBytes == 0)
	{
		LastError = TEXT("runtime content cache budget must be nonzero");
		return false;
	}
	uint64 PinnedBytes = 0;
	for (const TPair<uint64, FAcRuntimeContentResidentMesh>& Pair : Resident)
	{
		if (Pair.Value.PinCount != 0)
		{
			PinnedBytes = AddCharge(PinnedBytes, Pair.Value.ChargeBytes);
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
	++ResidentRevision;   // budget failures are no longer current: refused requests are retriable
	while (ResidentBytes > BudgetBytes && EvictLeastRecentlyUsed())
	{
	}
	checkf(ResidentBytes <= BudgetBytes,
		TEXT("runtime content cache accounting drifted below pinned charge"));
	return true;
}

void UAcRuntimeContentCacheDomain::SetInUseLimitBytes(uint64 InInUseLimitBytes)
{
	check(IsInGameThread());
	InUseLimitBytes = InInUseLimitBytes;
	++BudgetGeneration;
	++ResidentRevision;   // refused requests are retriable
}

int32 UAcRuntimeContentCacheDomain::FlushForHibernation()
{
	check(IsInGameThread());
	if (bShuttingDown)
	{
		return 0;
	}
	CancelAndWait();
	AsyncState = MakeShared<FAsyncState, ESPMode::ThreadSafe>();
	AsyncState->LateMeshRepDropped = LateMeshRepDropped;
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	PreparedBudget = MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(BudgetBytes);

	int32 EvictedCount = 0;
	for (auto It = Resident.CreateIterator(); It; ++It)
	{
		if (It.Value().PinCount == 0)
		{
			ResidentBytes = ResidentBytes >= It.Value().ChargeBytes
				? ResidentBytes - It.Value().ChargeBytes : 0;
			It.RemoveCurrent();
			++Evictions;
			++EvictedCount;
		}
	}
	SurfaceMaterialCache.Reset();
	OverrideIndexMapCache.Reset();
	DefaultPaletteCache.Reset();
	FailedRequests.Reset();
	FailureRing.Reset();
	NextFailureSlot = 0;
	++BudgetGeneration;
	++ResidentRevision;
	return EvictedCount;
}

void UAcRuntimeContentCacheDomain::Pump(float)
{
	check(IsInGameThread());
	if (bShuttingDown || !Archive)
	{
		return;
	}
	WorkerTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	// Issue #1009 prereq 3: prune finished distance-field pool tasks so the tracking list does not
	// grow across a session (only populated while ac.RuntimeDistanceFields is on).
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		if (AsyncState->DistanceFieldTasks.Num() > 0)
		{
			AsyncState->DistanceFieldTasks.RemoveAll(
				[](const TFuture<void>& Task) { return Task.IsReady(); });
		}
	}
	StartQueuedWork();
	// Representations first: a build that finished in the same tick as its mesh's commit is then
	// held and attached AT that commit, before any proxy exists, instead of a tick later onto a
	// live mesh with a render-state recreate.
	DrainMeshRepresentations();
	DrainCompletions();
	StartQueuedWork();
}

TUniquePtr<FMeshRepPayload> UAcRuntimeContentCacheDomain::DequeueCompletedMeshRep()
{
	check(IsInGameThread());
	TUniquePtr<FMeshRepPayload> Payload;
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		AsyncState->MeshRepCompleted.Dequeue(Payload);
	}
	return Payload;
}

void UAcRuntimeContentCacheDomain::HoldMeshRep(TUniquePtr<FMeshRepPayload> Payload)
{
	check(IsInGameThread());
	if (AsyncState && Payload.IsValid())
	{
		AsyncState->HeldMeshReps.Add(Payload->Key, MoveTemp(Payload));
	}
}

FAcRuntimeContentCacheStats UAcRuntimeContentCacheDomain::GetStats() const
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
		Stats.MeshRepInFlightCount = AsyncState->MeshRepInFlight;
		Stats.MeshRepHeldCount = AsyncState->HeldMeshReps.Num();
		// Requests handed to the lanes are still queued, and a running lane is the active work (#4507).
		Stats.QueuedCount = AsyncState->Ready.Num();
		Stats.ActiveTasks = AsyncState->ActiveLanes;
		Stats.MaximumPreparationPressureBytes = AsyncState->MaximumReservedBytes;
	}
	Stats.MeshRepAttaches = MeshRepAttaches;
	Stats.MeshRepLateAttaches = MeshRepLateAttaches;
	Stats.MeshRepDropped = MeshRepDropped + LateMeshRepDropped->Load();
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

void UAcRuntimeContentCacheDomain::ResetState()
{
	Resident.Reset();
	++ResidentRevision;
	OverrideIndexMapCache.Reset();
	DefaultPaletteCache.Reset();
	PaletteReads.Reset();
	EmptyByDesignCache.Reset();
	SurfaceMaterialCache.Reset();
	RequestQueue.Reset();
	PendingKeys.Reset();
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

void UAcRuntimeContentCacheDomain::CancelAndWait()
{
	LastDrainRequestCount = PendingKeys.Num();
	Cancellations += LastDrainRequestCount;
	bLastDrainComplete = false;
	if (Cancellation)
	{
		Cancellation->Store(true);
	}
	RequestQueue.Reset();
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
	// Issue #1009 prereq 3: the decode workers above may have handed distance-field builds to the
	// dedicated pool and returned before those finished. Every such future was registered before
	// its decode worker completed, so once WorkerTasks are drained the list is complete. Those
	// builds wait on the shared representation pool behind every other cache's backlog and only see
	// the cancellation when they start, so waiting here held the game thread for minutes on a cold
	// cache (#5679). They capture only shared state; hand them to the module, which waits for them
	// at shutdown, and stop counting them here.
	if (AsyncState)
	{
		TArray<TFuture<void>> DistanceFieldTasks;
		{
			FScopeLock Lock(&AsyncState->Mutex);
			DistanceFieldTasks = MoveTemp(AsyncState->DistanceFieldTasks);
		}
		AcRuntimeContentCachePrivate::DetachMeshRepresentationBuilds(MoveTemp(DistanceFieldTasks));
		// Issue #1181: nothing will commit again under this state, so discard the finished and
		// held payloads. A detached build still running enqueues into this state, which it keeps
		// alive, and nothing reads it. The disk cache keeps whatever was generated; each discarded
		// build counts as dropped like any other whose mesh is gone.
		FScopeLock Lock(&AsyncState->Mutex);
		TUniquePtr<FMeshRepPayload> Discard;
		while (AsyncState->MeshRepCompleted.Dequeue(Discard))
		{
			if (Discard.IsValid() && Discard->HasAnyRepresentation())
			{
				++MeshRepDropped;
			}
		}
		MeshRepDropped += static_cast<uint64>(AsyncState->HeldMeshReps.Num());
		AsyncState->HeldMeshReps.Reset();
		AsyncState->MeshRepInFlight = 0;
	}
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
			TUniquePtr<FPreparedBoundMesh> Discard;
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

void UAcRuntimeContentCacheDomain::StartQueuedWork()
{
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State = AsyncState.ToSharedRef();
	int32 LanesToStart = 0;
	{
		FScopeLock Lock(&State->Mutex);
		// Hand the lanes the next requests in queue order, with the inputs only the game thread reads.
		while (State->Ready.Num() < ReadyRequestDepth && RequestQueue.Num() > 0)
		{
			const FAcRuntimeContentRequest Request = RequestQueue[0];
			if (RequestQueue.Num() >= MaximumQueuedRequests)
			{
				++ResidentRevision;   // a full queue refused requests; capacity frees with this dequeue
			}
			RequestQueue.RemoveAt(0, 1, EAllowShrinking::No);
			FAsyncState::FReadyRequest& Ready = State->Ready.AddDefaulted_GetRef();
			Ready.Key = Request.Key;
			Ready.bTextureOnly = Request.bTextureOnly;
			Ready.bTextureForUI = Request.bTextureForUI;
			Ready.bUseFullPrecisionUVs = bUseFullPrecisionMeshUVs;
			Ready.LightPositions = FixtureLights.FindRef(static_cast<uint32>(Request.Key >> 32));
			Ready.SolidShell = MeshRepSolidShell;
#if WITH_DEV_AUTOMATION_TESTS
			Ready.HoldUploads = HoldUploadsForTesting;
#endif
			if (const FAcMeshRepSolidShell* SourceShell = BuildingSources.Find(static_cast<uint32>(Request.Key >> 32)))
			{
				Ready.SolidShell = *SourceShell;
				Ready.bBuildingSource = true;
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime meshrep 0x%016llX: source solid shell %.0fcm applies"), Request.Key, Ready.SolidShell.Cm);
			}
		}
		// Start a lane while one is free, work is ready and the pool can hold its first item. A lane that
		// finds the pool full returns; StartQueuedWork starts it again once a commit releases bytes.
		const uint64 ItemBudget = PreparedBudget->Load();
		const uint64 Capacity = PreparationPoolCapacity(ItemBudget);
		uint64 Planned = State->ReservedBytes;
		while (State->ActiveLanes < MaximumConcurrentRequests && State->Ready.Num() > LanesToStart &&
			ItemBudget <= Capacity - FMath::Min(Planned, Capacity))
		{
			++State->ActiveLanes;
			++LanesToStart;
			Planned += ItemBudget;
		}
	}
	for (int32 Lane = 0; Lane < LanesToStart; ++Lane)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (bPrepareInlineForTesting)
		{
			RunPreparationLane(Archive.ToSharedRef(), State, Cancellation.ToSharedRef(),
				PreparedBudget.ToSharedRef(), /*bBuildMeshRepresentations=*/false);
			continue;
		}
#endif
		WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
			[CurrentArchive = Archive.ToSharedRef(), State, CurrentCancellation = Cancellation.ToSharedRef(),
				CurrentPreparedBudget = PreparedBudget.ToSharedRef()]()
		{
			RunPreparationLane(CurrentArchive, State, CurrentCancellation, CurrentPreparedBudget);
		}));
	}
	MaximumActiveTasks = FMath::Max(MaximumActiveTasks, WorkerTasks.Num());
}

void UAcRuntimeContentCacheDomain::RunPreparationLane(
	TSharedRef<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive,
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State, TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation,
	TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> PreparedBudget, bool bBuildMeshRepresentations)
{
	for (;;)
	{
		FAsyncState::FReadyRequest Request;
		uint64 ItemReservation = 0;
		{
			FScopeLock Lock(&State->Mutex);
			const uint64 ItemBudget = PreparedBudget->Load();
			const uint64 Capacity = PreparationPoolCapacity(ItemBudget);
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
		// The item prepares against the budget it reserved, not the live one: a budget raised meanwhile
		// must not let it outgrow its reservation (a later item could start beside it).
		const TSharedRef<TAtomic<uint64>, ESPMode::ThreadSafe> ItemBudget =
			MakeShared<TAtomic<uint64>, ESPMode::ThreadSafe>(ItemReservation);
		TUniquePtr<FPreparedBoundMesh> Prepared = MakeUnique<FPreparedBoundMesh>();
		if (Request.bTextureOnly)
		{
			PrepareStandaloneTexture(Archive, Cancellation,
				ItemBudget, Request.Key, *Prepared);
			Prepared->bTextureForUI = Request.bTextureForUI;
		}
		else
		{
			PrepareBoundMesh(Archive, Cancellation,
				ItemBudget, Request.Key, *Prepared);
			if (Prepared->Error.IsEmpty() && !Prepared->bCancelled)
			{
				AcRuntimeContentCachePrivate::ApplyBuildingSurfacePolicy(Request.bBuildingSource, *Prepared);
				AcRuntimeContentCachePrivate::ApplyOwnLightShadowPolicy(Request.LightPositions, *Prepared);
			}
		}
		// The completion-enqueue step, shared by both the immediate path and the deferred
		// distance-field path. Runs exactly once per dispatched item; this is where
		// FinishedWorkerCount catches up to DispatchedCount, so CancelAndWait's accounting
		// balances regardless of which path ran.
		auto EnqueuePrepared = [&State, &Request, &Cancellation, ItemReservation](TUniquePtr<FPreparedBoundMesh> Done)
		{
			// Copied and freed here: with every worker allocating, one mesh's textures held the game thread up for 17 ms (#9328).
			if (Done->Error.IsEmpty() && !Done->bCancelled)
			{
				FAcRuntimeTexture::PrepareUploads(
					Done->Textures, Done->bTextureOnly && Done->bTextureForUI, Done->TextureUploads, Done->Error);
			}
#if WITH_DEV_AUTOMATION_TESTS
			if (Request.HoldUploads && !Done->TextureUploads.IsEmpty()) { Request.HoldUploads(*Cancellation); }
#endif
			// Keep only the item's own bytes reserved until the game thread has handled it. Built render data
			// can outgrow the item's budget; it then holds the next item back for what it really takes.
			const uint64 HeldBytes = Done->BuiltBytes > 0 ? Done->BuiltBytes : FMath::Min(Done->ChargeBytes, ItemReservation);
			Done->ReservedBytes = HeldBytes;
			FScopeLock Lock(&State->Mutex);
			State->ReservedBytes = AddCharge(State->ReservedBytes - FMath::Min(State->ReservedBytes, ItemReservation), HeldBytes);
			State->MaximumReservedBytes = FMath::Max(State->MaximumReservedBytes, State->ReservedBytes);
			State->Completed.Enqueue(MoveTemp(Done));
			State->PreparedBytes = AddCharge(State->PreparedBytes, HeldBytes);
			++State->EnqueuedCount;
			++State->FinishedWorkerCount;
			++State->CompletedCount;
			State->MaximumPreparedBytes = FMath::Max(
				State->MaximumPreparedBytes, State->PreparedBytes);
			State->MaximumCompletedCount = FMath::Max(
				State->MaximumCompletedCount, State->CompletedCount);
		};

		// Issue #1009: when runtime distance-field and/or Lumen mesh-card generation is on, hand
		// the embree build to the dedicated pool (prereq 3) instead of running it on this
		// streamer prepare worker, and return this worker's slot immediately -- otherwise the
		// multi-second build starves content streaming.
		//
		// Issue #1181: the decoded geometry goes to the commit queue FIRST, so the mesh draws
		// as soon as the game thread commits it; the pool task builds the representations
		// from its own copy of the geometry (skipped if cancelled) and enqueues them on
		// MeshRepCompleted, where DrainMeshRepresentations attaches them to the resident mesh
		// with a render-state recreate -- or, when the build beats the commit, holds them for
		// the commit to attach before any proxy exists. Until then the mesh renders without
		// them, like a terrain block does (AcWorldStreamerTerrainMeshRep).
	const bool bMeshRepEnabled = bBuildMeshRepresentations &&
		(MattekarMeshRepresentation::IsRuntimeDistanceFieldGenerationEnabled() ||
			MattekarMeshRepresentation::IsRuntimeLumenCardGenerationEnabled());
		const bool bDeferMeshRep =
			!Request.bTextureOnly && Prepared->Error.IsEmpty() && !Prepared->bCancelled
			&& Prepared->Mesh.Vertices.Num() > 0 && Prepared->Mesh.Indices.Num() >= 3
			&& bMeshRepEnabled;

		const auto BuildRenderData = [&Prepared, &Request]()
		{
			if (Request.bTextureOnly || !Prepared->Error.IsEmpty() || Prepared->bCancelled)
			{
				return;
			}
			if (!FAcRuntimeStaticMesh::Prepare(Prepared->Mesh, Request.bUseFullPrecisionUVs, Prepared->RenderData))
			{
				Prepared->Error = TEXT("runtime static mesh data does not build");
			}
			const uint64 DecodedBytes = Prepared->Mesh.Vertices.GetAllocatedSize() + Prepared->Mesh.Indices.GetAllocatedSize();
			const uint64 RenderBytes = Prepared->RenderData.GetBytes();
			Prepared->BuiltBytes = AddCharge(Prepared->ChargeBytes - FMath::Min(Prepared->ChargeBytes, DecodedBytes), RenderBytes);
			Prepared->MeshBytes = AddCharge(MeshObjectChargeBytes, RenderBytes);
			Prepared->Mesh.Vertices.Empty();
			Prepared->Mesh.Indices.Empty();
		};
		if (!bDeferMeshRep)
		{
			BuildRenderData();
			EnqueuePrepared(MoveTemp(Prepared));
			continue;
		}

		TArray<FVector3f> Positions;
		Positions.Reserve(Prepared->Mesh.Vertices.Num());
		for (const FAcRuntimeStaticMeshVertex& Vertex : Prepared->Mesh.Vertices)
		{
			Positions.Add(Vertex.Position);
		}
		TArray<uint32> Indices = Prepared->Mesh.Indices;
		BuildRenderData();
		EnqueuePrepared(MoveTemp(Prepared));

		{
			FScopeLock Lock(&State->Mutex);
			++State->MeshRepInFlight;
		}
		TFuture<void> DfFuture = AsyncPool(
			MattekarMeshRepresentation::GetRepresentationBuildPool(),
			[State, Cancellation, Key = Request.Key, SolidShell = Request.SolidShell,
				Positions = MoveTemp(Positions), Indices = MoveTemp(Indices)]() mutable
		{
			const double StartSeconds = FPlatformTime::Seconds();
			TUniquePtr<FMeshRepPayload> Payload = MakeUnique<FMeshRepPayload>();
			Payload->Key = Key;
			if (!Cancellation->Load())
			{
				BuildMeshRepresentation(Key, Positions, Indices, SolidShell, *Payload);
			}
			Payload->BuildSeconds = FPlatformTime::Seconds() - StartSeconds;
			FScopeLock Lock(&State->Mutex);
			State->MeshRepInFlight = FMath::Max(0, State->MeshRepInFlight - 1);
			if (Cancellation->Load())
			{
				// CancelAndWait has drained, or will drain, only what was queued before it cancelled and
				// nothing commits under this state again. Count a finished build here, exactly once.
				if (Payload->HasAnyRepresentation() && State->LateMeshRepDropped)
				{
					++*State->LateMeshRepDropped;
				}
				return;
			}
			State->MeshRepCompleted.Enqueue(MoveTemp(Payload));
		});
		FScopeLock Lock(&State->Mutex);
		State->DistanceFieldTasks.Add(MoveTemp(DfFuture));
	}
}

void UAcRuntimeContentCacheDomain::DrainCompletions()
{
	const double DrainStartSeconds = FPlatformTime::Seconds();
	// Bounded by time, not count (#4507): most streamed meshes commit far under a millisecond, and one
	// commit is indivisible, so at least one goes ahead each tick.
	for (int32 Count = 0; !FAcAheadAllowance::IsSpent(); ++Count)
	{
		if (Count > 0 &&
			(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0 >=
				AcHoldPacing::ScaleSeconds(MaximumCommitBudgetMilliseconds, CommitBudgetScale))
		{
			break;
		}
		// The item's pool reservation is released once this iteration has handled it -- committed,
		// requeued, cancelled or failed -- and its payload is gone (the guard is declared before the
		// payload, so it runs after the payload is freed): the pool never frees bytes a live payload
		// still holds.
		uint64 ItemReservation = 0;
		ON_SCOPE_EXIT
		{
			if (ItemReservation > 0)
			{
				FScopeLock Lock(&AsyncState->Mutex);
				AsyncState->ReservedBytes -= FMath::Min(AsyncState->ReservedBytes, ItemReservation);
			}
		};
		TUniquePtr<FPreparedBoundMesh> Prepared;
		{
			FScopeLock Lock(&AsyncState->Mutex);
			if (!AsyncState->Completed.Dequeue(Prepared))
			{
				break;
			}
			ItemReservation = Prepared->ReservedBytes;
			AsyncState->PreparedBytes -= FMath::Min(AsyncState->PreparedBytes, ItemReservation);
			AsyncState->CompletedCount = FMath::Max(0, AsyncState->CompletedCount - 1);
			++AsyncState->DequeuedCount;
		}
		const double CommitStartSeconds = FPlatformTime::Seconds();
		if (Prepared->bCancelled)
		{
			PendingKeys.Remove(Prepared->Key);
			AsyncState->HeldMeshReps.Remove(Prepared->Key);
			++Cancellations;
			continue;
		}
		if (Prepared->bBudgetRejected && BudgetBytes > Prepared->RejectedBudgetBytes)
		{
			// Re-queued: the key stays pending, so a held representation stays held for the
			// retried commit.
			RequestQueue.Add(FAcRuntimeContentRequest{Prepared->Key, Prepared->bTextureOnly, Prepared->bTextureForUI});
			MaximumQueuedCount = FMath::Max(MaximumQueuedCount, RequestQueue.Num());
			continue;
		}
		PendingKeys.Remove(Prepared->Key);
		// Take any representation that finished before this commit (issue #1181). It attaches on
		// the success path below; every terminal-failure branch leaves the key neither pending
		// nor resident, so the payload is dropped with this local -- the disk cache keeps the build.
		TUniquePtr<FMeshRepPayload> HeldMeshRep;
		AsyncState->HeldMeshReps.RemoveAndCopyValue(Prepared->Key, HeldMeshRep);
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
		if (!CanMakeRoom(Prepared->ChargeBytes))
		{
			LastError = Prepared->ChargeBytes > BudgetBytes
				? TEXT("prepared runtime mesh exceeds the cache budget")
				: TEXT("pinned runtime content prevents cache admission");
			const bool bBudgetFailure = Prepared->ChargeBytes > BudgetBytes;
			RecordFailure(Prepared->Key, LastError, bBudgetFailure, !bBudgetFailure);
			++Rejections;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		FAcRuntimeContentResidentMesh Entry;
		TArray<UMaterialInterface*> MaterialInterfaces;
		TArray<TStrongObjectPtr<UMaterialInstanceDynamic>> MaterialOwners;
		TArray<TStrongObjectPtr<UTexture2D>> TextureOwners;
		Entry.Materials.Reserve(Prepared->Materials.Num());
		Entry.Textures.Reserve(Prepared->TextureUploads.Num());
		MaterialInterfaces.Reserve(Prepared->Materials.Num());
		MaterialOwners.Reserve(Prepared->Materials.Num());
		TextureOwners.Reserve(Prepared->TextureUploads.Num());
		bool bCreated = true;
		// Texture dependencies are shared within one resident entry. Cross-entry sharing is
		// deliberately deferred until packaged stress can define independent dependency charges
		// and eviction ownership without weakening the resident budget invariant.
		for (FAcRuntimeTextureUpload& PreparedTexture : Prepared->TextureUploads)
		{
			// A standalone texture is UI-facing (clamp, TEXTUREGROUP_UI); a bound-mesh texture keeps
			// the in-world sampling defaults. The decoded pixels are identical either way.
			UTexture2D* Texture = FAcRuntimeTexture::Create(MoveTemp(PreparedTexture), LastError);
			if (Texture == nullptr)
			{
				bCreated = false;
				break;
			}
			Entry.Textures.Add(Texture);
			TextureOwners.Emplace(Texture);
		}
		for (FPreparedMaterial& PreparedMaterial : Prepared->Materials)
		{
			if (!bCreated) break;
			if (PreparedMaterial.TextureIndex != INDEX_NONE &&
				!Entry.Textures.IsValidIndex(PreparedMaterial.TextureIndex))
			{
				LastError = TEXT("prepared runtime texture index is invalid");
				bCreated = false;
				break;
			}
			UTexture2D* Texture = PreparedMaterial.TextureIndex == INDEX_NONE
				? nullptr : Entry.Textures[PreparedMaterial.TextureIndex];
			FAcRuntimeMaterialInstance Instance;
			if (!FAcRuntimeMaterialBinding::CreateTransientWithTexture(
					PreparedMaterial.Binding, Texture, Instance, LastError))
			{
				bCreated = false;
				break;
			}
			Entry.Materials.Add(Instance.Material);
			MaterialOwners.Emplace(Instance.Material);
			MaterialInterfaces.Add(Instance.Material);
		}
		TStrongObjectPtr<UStaticMesh> MeshOwner;
		if (bCreated && Prepared->bTextureOnly)
		{
			// Texture-only entry: no mesh or material closure. The single built texture IS the entry;
			// FindRuntimeTexture returns its Textures[0]. Guard the shape the worker promised.
			if (Entry.Textures.Num() != 1 || Entry.Materials.Num() != 0)
			{
				LastError = TEXT("prepared runtime texture produced an unexpected entry shape");
				bCreated = false;
			}
		}
		else if (bCreated)
		{
			Entry.Mesh = FAcRuntimeStaticMesh::CreatePrepared(
				this, MoveTemp(Prepared->RenderData), Prepared->Mesh.Sections, MaterialInterfaces, LastError);
			bCreated = Entry.Mesh != nullptr;
			if (bCreated) MeshOwner.Reset(Entry.Mesh);
		}
		// Issue #1181: a representation build that finished before this commit (a disk-cache hit
		// is milliseconds) attaches here, before any scene proxy exists, so the first proxy already
		// registers the distance field and cards with the Lumen scene. Everything else arrives
		// later through DrainMeshRepresentations onto the live mesh. DistanceFieldData and
		// CardRepresentationData are raw owning pointers on the LOD, null on a fast-built mesh.
		// Its bytes join MeshBytes, which MeasureResidentCharge below charges.
		if (bCreated && !Prepared->bTextureOnly && HeldMeshRep.IsValid() &&
			HeldMeshRep->HasAnyRepresentation())
		{
			const bool bDistanceField = HeldMeshRep->DistanceField.IsValid();
			const bool bCards = HeldMeshRep->Cards.IsValid();
			const uint64 RepresentationBytes = HeldMeshRep->ResourceBytes();
			if (AttachMeshRepresentation(Entry.Mesh, *HeldMeshRep))
			{
				Prepared->MeshBytes = AddCharge(Prepared->MeshBytes, RepresentationBytes);
				++MeshRepAttaches;
				UE_LOG(LogAcRuntimeContent, Verbose,
					TEXT("runtime meshrep 0x%016llX: attached at commit df=%d cards=%d %.3fs disk(df=%d cards=%d)"),
					Prepared->Key, bDistanceField ? 1 : 0, bCards ? 1 : 0,
					HeldMeshRep->BuildSeconds, HeldMeshRep->bDistanceFieldFromDisk ? 1 : 0,
					HeldMeshRep->bCardsFromDisk ? 1 : 0);
			}
		}
		if (!bCreated)
		{
			RecordFailure(Prepared->Key, LastError, false, false);
			++LoadFailures;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX creation failed: %s"),
				Prepared->Key, *LastError);
			continue;
		}
		// Prepared->ChargeBytes reflects the full decoded mip chain the worker transiently held, which
		// is the right floor for a bound mesh (all its mips upload). A standalone UI texture uploads
		// only mip 0 (CreateTransientUI), so its resident floor is just that uploaded level -- charging
		// the discarded chain would inflate residency and evict prematurely at scale. The prepared-time
		// accounting still used the full-chain estimate, so peak-memory admission stays conservative.
		uint64 ResidentFloorBytes = Prepared->ChargeBytes;
		if (Prepared->bTextureOnly && Prepared->TextureUploads.Num() == 1)
		{
			ResidentFloorBytes = TextureObjectChargeBytes +
				Prepared->TextureUploads[0].GetFirstMipBytes();
		}
		// Retain every section binding: particle materials also need solid/unpaletted surfaces.
		if (!Prepared->bTextureOnly)
		{
			Entry.Compose = MakeShared<FAcRuntimeStaticMeshCompose>();
			Entry.Compose->IndexMaps = MoveTemp(Prepared->IndexMaps);
			Entry.Compose->Slots.Reserve(Prepared->Materials.Num());
			for (const FPreparedMaterial& PreparedMaterial : Prepared->Materials)
			{
				FAcRuntimeSkeletalMaterialSlot Slot;
				Slot.Binding = PreparedMaterial.Binding;
				Slot.bHasBinding = true;
				Slot.TextureIndex = PreparedMaterial.TextureIndex;
				Slot.PaletteIndexMap = PreparedMaterial.PaletteIndexMap;
				Slot.BorderClamp = PreparedMaterial.BorderClamp;
				Entry.Compose->Slots.Add(Slot);
			}
		}
		Entry.ChargeBytes = FMath::Max(ResidentFloorBytes, MeasureResidentCharge(Entry, Prepared->MeshBytes));
		if (!CanMakeRoom(Entry.ChargeBytes))
		{
			LastError = Entry.ChargeBytes > BudgetBytes
				? TEXT("created runtime content exceeds the cache budget")
				: TEXT("pinned runtime content prevents cache admission");
			const bool bBudgetFailure = Entry.ChargeBytes > BudgetBytes;
			RecordFailure(Prepared->Key, LastError, bBudgetFailure, !bBudgetFailure);
			++Rejections;
			UE_LOG(LogAcRuntimeContent, Warning,
				TEXT("runtime content 0x%016llX rejected: %s"), Prepared->Key, *LastError);
			continue;
		}
		const bool bMadeRoom = MakeRoom(Entry.ChargeBytes);
		checkf(bMadeRoom,
			TEXT("runtime content admission changed after capacity preflight"));
		if (!bMadeRoom)
		{
			LastError = TEXT("runtime content admission changed after capacity preflight");
			RecordFailure(Prepared->Key, LastError, false, true);
			++Rejections;
			continue;
		}
		checkf(!Resident.Contains(Prepared->Key),
			TEXT("runtime content cache attempted to overwrite a resident key"));
		constexpr double ClaimSeconds = 10.0;
		Entry.LastUse = ++UseSerial;
		Entry.UnclaimedUntilSeconds = FPlatformTime::Seconds() + ClaimSeconds;
		ResidentBytes += Entry.ChargeBytes;
		Resident.Add(Prepared->Key, MoveTemp(Entry));
		constexpr uint64 PeakLogStepBytes = 32ull * 1024ull * 1024ull;
		if (ResidentBytes / PeakLogStepBytes > MaximumResidentBytes / PeakLogStepBytes)
		{
			// Names the need of a dense place: only the pinned part cannot be evicted.
			uint64 PinnedBytes = 0;
			for (const TPair<uint64, FAcRuntimeContentResidentMesh>& Pair : Resident)
			{
				PinnedBytes += Pair.Value.PinCount > 0 ? Pair.Value.ChargeBytes : 0;
			}
			UE_LOG(LogAcRuntimeContent, Log, TEXT("%s peak: %llu MB resident, %llu MB in use, budget %llu MB, limit %llu MB"),
				*GetName(), ResidentBytes >> 20, PinnedBytes >> 20, BudgetBytes >> 20, GetLimitBytes() >> 20);
		}
		MaximumResidentBytes = FMath::Max(MaximumResidentBytes, ResidentBytes);
		++ResidentRevision;
		++CommitCount;
		MaximumCommitMilliseconds = FMath::Max(MaximumCommitMilliseconds,
			(FPlatformTime::Seconds() - CommitStartSeconds) * 1000.0);
	}
	MaximumDrainMilliseconds = FMath::Max(MaximumDrainMilliseconds,
		(FPlatformTime::Seconds() - DrainStartSeconds) * 1000.0);
}

bool UAcRuntimeContentCacheDomain::CanMakeRoom(uint64 RequiredBytes) const
{
	if (RequiredBytes > BudgetBytes)
	{
		return false;
	}
	const uint64 TargetResidentBytes = GetLimitBytes() - RequiredBytes;
	if (ResidentBytes <= TargetResidentBytes)
	{
		return true;
	}
	uint64 EvictableBytes = 0;
	for (const TPair<uint64, FAcRuntimeContentResidentMesh>& Pair : Resident)
	{
		if (Pair.Value.PinCount == 0)
		{
			EvictableBytes = AddCharge(EvictableBytes, Pair.Value.ChargeBytes);
		}
	}
	return EvictableBytes >= ResidentBytes - TargetResidentBytes;
}

bool UAcRuntimeContentCacheDomain::MakeRoom(uint64 RequiredBytes)
{
	if (!CanMakeRoom(RequiredBytes))
	{
		return false;
	}
	const bool bMayPassBudget = GetLimitBytes() > BudgetBytes;
	while (ResidentBytes > BudgetBytes - RequiredBytes && EvictLeastRecentlyUsed(bMayPassBudget))
	{
	}
	while (ResidentBytes > GetLimitBytes() - RequiredBytes)
	{
		if (!EvictLeastRecentlyUsed())
		{
			return false;
		}
	}
	return true;
}

bool UAcRuntimeContentCacheDomain::EvictLeastRecentlyUsed(bool bSpareUnclaimed)
{
	const double Now = FPlatformTime::Seconds();
	uint64 OldestKey = 0;
	uint64 OldestUse = MAX_uint64;
	for (const TPair<uint64, FAcRuntimeContentResidentMesh>& Pair : Resident)
	{
		if (Pair.Value.PinCount == 0 && Pair.Value.LastUse < OldestUse &&
			(!bSpareUnclaimed || Pair.Value.UnclaimedUntilSeconds <= Now))
		{
			OldestKey = Pair.Key;
			OldestUse = Pair.Value.LastUse;
		}
	}
	if (OldestUse == MAX_uint64)
	{
		return false;
	}
	const uint64 Charge = Resident.FindChecked(OldestKey).ChargeBytes;
	Resident.Remove(OldestKey);
	++ResidentRevision;
	ResidentBytes = Charge > ResidentBytes ? 0 : ResidentBytes - Charge;
	++Evictions;
	return true;
}
