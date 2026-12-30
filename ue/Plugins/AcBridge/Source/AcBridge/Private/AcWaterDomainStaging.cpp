// Async water-tile staging and dedicated-surface build/release pipeline.
// UAcWaterDomain is declared once in the public header and implemented across several
// translation units; this file carries the staging pipeline (stage/dispatch/drain, prepare/commit/release dedicated surfaces). Pure code motion split out of
// AcWaterDomain.cpp -- behavior is unchanged.

#include "AcWaterDomain.h"

#include "AcEnvironmentInteractionDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcWaterUnderwaterReviewed.h"
#include "AcSeaSurfaceMesh.h"
#include "AcWeatherDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "MattekarRenditionSubsystem.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Templates/Atomic.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Containers/Queue.h"
#include "Components/SceneComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeLock.h"
#include "UObject/SoftObjectPath.h"

#include "AcWaterBuild.h"
#include "AcWaterDomainInternal.h"
#include "AcUploadedMeshComponent.h"
#include "AcWaterTerrainGrid.h"
#include "Engine/Texture2D.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY(LogAcWaterDomain);

namespace
{
	constexpr int32 MaximumConcurrentWaterStages = 4;
	// Built meshes waiting for the game thread hold up to about 15 MB each.
	constexpr int32 MaximumPendingWaterStages = 8;
	// Game-thread time one pump spends installing built blocks, past the first (#9361).
	constexpr double MaximumInstallSecondsPerPump = 0.002;

	bool CopyWaterSpan(
		TConstArrayView<uint8> Source, uint64 Offset, uint64 Count,
		TArray<uint8>& OutBytes, FString& OutError)
	{
		if (Offset > static_cast<uint64>(Source.Num()) ||
			Count > static_cast<uint64>(Source.Num()) - Offset ||
			Count > static_cast<uint64>(MAX_int32 - OutBytes.Num()))
		{
			OutError = TEXT("water tile payload span exceeds the retained ACWT bytes");
			return false;
		}
		OutBytes.Append(Source.GetData() + static_cast<int32>(Offset), static_cast<int32>(Count));
		return true;
	}
}

void UAcWaterDomain::CollectResidentLandblocks(TSet<uint32>& OutLandblocks) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bUseTestResidentLandblocks)
	{
		OutLandblocks = TestResidentLandblocks;
		return;
	}
#endif
	if (Streamer)
	{
		OutLandblocks = Streamer->GetRealizedExteriorLandblocksCached();
	}
}

namespace
{
	bool AreWaterLandblockSetsEqual(const TSet<uint32>& A, const TSet<uint32>& B)
	{
		if (A.Num() != B.Num()) { return false; }
		for (const uint32 Word : A)
		{
			if (!B.Contains(Word)) { return false; }
		}
		return true;
	}
}

void UAcWaterDomain::PumpStaging(const TSet<uint32>& InResidentLandblocks, uint32 HoldFocusLandblock)
{
	PruneWorkerTasks();
	// Issue #1269: a stationary frame pumps the same resident set against the same streamer,
	// candidate and staged state as the previous pump. When that previous pump did nothing (no
	// eviction, commit, dispatch, derived stage or deferral) and every input it read is unchanged,
	// this one would do nothing too, so it is skipped. Anything asynchronous keeps the pump live:
	// in-flight worker tasks, pending dispatches, or a queued completion.
	const uint64 ResidencyRevision = Streamer ? Streamer->GetResidencyRevision() : 0;
	const uint64 OwnershipRevision = Streamer ? Streamer->GetWaterOwnershipRevision() : 0;
	const UWorld* RuntimeWorldPtr = RuntimeWorld;
	const bool bCompletionQueued = AsyncState.IsValid() && !AsyncState->Completed.IsEmpty();
	if (bLastPumpSteady && WorkerTasks.IsEmpty() && PendingLandblocks.IsEmpty() && !bCompletionQueued &&
		LastPumpResidencyRevision == ResidencyRevision &&
		LastPumpWaterOwnershipRevision == OwnershipRevision &&
		LastPumpCandidateGeneration == CandidateGeneration &&
		LastPumpCandidate == static_cast<const void*>(Candidate.Get()) &&
		LastPumpRuntimeWorld == static_cast<const void*>(RuntimeWorldPtr) &&
		LastPumpStagedCount == StagedLandblocks.Num() &&
		LastPumpFailedCount == FailedLandblocks.Num() &&
		AreWaterLandblockSetsEqual(ResidentLandblocks, InResidentLandblocks))
	{
		return;
	}
	if (!AreWaterLandblockSetsEqual(ResidentLandblocks, InResidentLandblocks))
	{
		ResidentLandblocks = InResidentLandblocks;
	}
	bool bDidWork = false;
	const uint64 StaleBindingsBefore = StaleOwnershipBindingCount;
	const int32 StagedBefore = StagedLandblocks.Num();
	const int32 PendingBefore = PendingLandblocks.Num();
	const int32 FailedBefore = FailedLandblocks.Num();
	// Deferral is a one-pump diagnostic, not a blacklist. Clear the prior
	// dispatch pass before draining so a defensive drain-time deferral survives.
	BudgetDeferredLandblocks.Reset();
	OwnershipBindingDeferredLandblocks.Reset();
	DrainCompletions();
	TArray<uint32> Evictions;
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		const bool bBindingCurrent = Pair.Value.IsValid() &&
			(!Pair.Value->bHasOwnershipBinding ||
			 (Streamer && Candidate && Streamer->IsWaterOwnershipBindingCurrent(
				 Pair.Value->OwnershipBinding, *Candidate->Artifacts, CandidateGeneration) &&
			  Streamer->HasWaterOwnershipResources(Pair.Value->OwnershipBinding)));
		if (ResidentLandblocks.Contains(Pair.Key) && bBindingCurrent && Pair.Value.IsValid() && Pair.Value->bHasOwnershipBinding &&
			!FailedLandblocks.Contains(Pair.Key) &&
			!Pair.Value->bDedicatedCommitted && Streamer && RuntimeWorld)
		{
			bDidWork = true;
			FString CommitError;
			if (!CommitDedicatedSurface(*Pair.Value, CommitError) &&
				!FailedLandblocks.Contains(Pair.Key))
			{
				FailedLandblocks.Add(Pair.Key, CommitError);
				UE_LOG(LogAcWaterDomain, Warning,
					TEXT("Water visible handoff retained TerrainClassic landblock=0x%08X: %s"),
					Pair.Key, *CommitError);
			}
		}
		if (!ResidentLandblocks.Contains(Pair.Key) || !bBindingCurrent)
		{
			if (ResidentLandblocks.Contains(Pair.Key) && !bBindingCurrent)
			{
				++StaleOwnershipBindingCount;
			}
			Evictions.Add(Pair.Key);
		}
	}
	for (uint32 Landblock : Evictions)
	{
		bDidWork = true;
		const TSharedPtr<FStagedLandblock>* Staged = StagedLandblocks.Find(Landblock);
		if (Staged && Staged->IsValid())
		{
			if (!ReleaseStagedLandblock(*(*Staged)))
			{
				continue;
			}
			ResidentBytes -= (*Staged)->PayloadBytes.Num();
		}
		StagedLandblocks.Remove(Landblock);
		++StagedSurfaceRevision;
	}
	// The remaining stages are the only work left; record the steady verdict on every exit.
	ON_SCOPE_EXIT
	{
		bLastPumpSteady = !bDidWork &&
			BudgetDeferredLandblocks.IsEmpty() && OwnershipBindingDeferredLandblocks.IsEmpty() &&
			StaleOwnershipBindingCount == StaleBindingsBefore &&
			StagedLandblocks.Num() == StagedBefore && PendingLandblocks.Num() == PendingBefore &&
			FailedLandblocks.Num() == FailedBefore;
		LastPumpResidencyRevision = ResidencyRevision;
		LastPumpWaterOwnershipRevision = OwnershipRevision;
		LastPumpCandidateGeneration = CandidateGeneration;
		LastPumpCandidate = static_cast<const void*>(Candidate.Get());
		LastPumpRuntimeWorld = static_cast<const void*>(RuntimeWorldPtr);
		LastPumpStagedCount = StagedLandblocks.Num();
		LastPumpFailedCount = FailedLandblocks.Num();
	};
	if (!Candidate)
	{
		return;
	}
	TArray<uint32> OrderedResident = ResidentLandblocks.Array();
	AcWaterDomainInternal::SortNearestFirst(OrderedResident, HoldFocusLandblock);
	for (uint32 Landblock : OrderedResident)
	{
		if (WorkerTasks.Num() >= MaximumConcurrentWaterStages ||
			PendingLandblocks.Num() >= MaximumPendingWaterStages)
		{
			break;
		}
		if (StagedLandblocks.Contains(Landblock) || PendingLandblocks.Contains(Landblock) ||
			BudgetDeferredLandblocks.Contains(Landblock) || FailedLandblocks.Contains(Landblock) ||
			OwnershipBindingDeferredLandblocks.Contains(Landblock))
		{
			continue;
		}
		// Issue #1164: a resident landblock the candidate has no ACWM region for still takes a
		// dedicated surface when its terrain record carries water (the open sea, standing fresh
		// water). Same visible transaction as an ACWT region; the producer is the terrain record.
		if (!Candidate->TilesByLandblock.Contains(Landblock) &&
			(!Streamer || !RuntimeWorld || !Streamer->HasTerrainDerivedWater(Landblock)))
		{
			continue;
		}
		bDidWork = true;
		DispatchLandblock(Landblock);
	}
}

// Hover guard input (ADR 0041 s5): AC water rests ON the terrain -- classic water
// IS terrain lying at the water plane, and real depressions run at most ~2 m deep,
// so a water vertex more than 4 m ABOVE the authored heightfield can only be a
// reconstruction artifact (an upstream tile meshed out over a bank, whose underside
// then juts from the hillside as black sawtooth ledges). Fail-open when the terrain
// record is unavailable.
static TArray<bool> FindHoverVertices(
	const UAcWorldStreamer& Streamer, const FAcWaterTileStagePlan& Plan, TConstArrayView<uint8> Acwt)
{
	TArray<bool> Hover;
	for (const FAcWaterTilePayload& Tile : Plan.Tiles)
	{
		for (uint32 Index = 0; Index < Tile.VertexCount; ++Index)
		{
			int32 PositionCm[4] = {}; // x, y, bed z, water z
			const uint64 Offset = Tile.VertexOffset + Index * 32ull + 8ull;
			if (Offset + sizeof(PositionCm) <= static_cast<uint64>(Acwt.Num()))
			{
				FMemory::Memcpy(PositionCm, Acwt.GetData() + Offset, sizeof(PositionCm));
			}
			float TerrainHeightCm = 0.0f;
			Hover.Add(Streamer.GetTerrainHeightAtAcCm(PositionCm[0], PositionCm[1], TerrainHeightCm) &&
				static_cast<float>(PositionCm[3]) > TerrainHeightCm + 400.0f);
		}
	}
	return Hover;
}

// Body class of a region (ADR 0031 section 6). Issue #1164: a terrain-derived region has no ACWB
// body; it takes the runtime sea class.
static uint8 FindBodyClass(const FAcWaterArtifactGroup& Artifacts, const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	if (Binding.bTerrainDerived)
	{
		return AcWaterDomainInternal::TerrainDerivedSeaBodyClass;
	}
	const FAcWaterOwnershipRegionV1* Region = Artifacts.GetIndexAndTiles().FindOwnershipRegion(Binding.RegionId);
	return Region ? Region->BodyClass : uint8{255};
}

void UAcWaterDomain::CopyWaterPayload(
	TConstArrayView<uint8> Acwt, const TAtomic<bool>& Cancelled, FCompletion& Completion)
{
	Completion.PayloadBytes.Reserve(static_cast<int32>(Completion.Plan.AsyncBytes));
	for (const FAcWaterTilePayload& Tile : Completion.Plan.Tiles)
	{
		if (Cancelled.Load())
		{
			Completion.bCancelled = true;
			Completion.PayloadBytes.Reset();
			return;
		}
		if (!CopyWaterSpan(Acwt, Tile.VertexOffset, Tile.VertexBytes, Completion.PayloadBytes, Completion.Error) ||
			!CopyWaterSpan(Acwt, Tile.TriangleOffset, Tile.TriangleBytes, Completion.PayloadBytes, Completion.Error) ||
			!CopyWaterSpan(Acwt, Tile.SeamOffset, Tile.SeamBytes, Completion.PayloadBytes, Completion.Error) ||
			!CopyWaterSpan(Acwt, Tile.FlowOffset, Tile.FlowBytes, Completion.PayloadBytes, Completion.Error))
		{
			Completion.PayloadBytes.Reset();
			return;
		}
	}
	if (static_cast<uint64>(Completion.PayloadBytes.Num()) != Completion.Plan.AsyncBytes)
	{
		Completion.Error = TEXT("staged water payload byte count does not match its plan");
		Completion.PayloadBytes.Reset();
	}
}

void UAcWaterDomain::BuildWaterBlock(const FAcWaterArtifactGroup& Artifacts,
	const AcWaterBuild::FTerrain& Terrain, TConstArrayView<bool> HoverVertices, FCompletion& Completion)
{
	FAcWaterTerrainOwnershipBindingV1& Binding = Completion.OwnershipBinding;
	FString PlaneError;
	if (!Binding.bTerrainDerived)
	{
		AcWaterBuild::AddRuntimeSeaCoverage(Terrain.View(), Binding);
	}
	Completion.bHasPlanes =
		(!Binding.bTerrainDerived || AcWaterBuild::FillTerrainDerivedCoverage(Terrain.View(), Binding)) &&
		AcWaterBuild::BuildPlanes(Terrain, Binding, Artifacts, Completion.Planes, PlaneError);
	if (!Completion.bHasPlanes)
	{
		return;
	}
	if (Binding.bTerrainDerived)
	{
		AcWaterBuild::BuildTerrainDerivedSurface(Terrain.View(), Binding, Completion.bSeaMesh,
			Completion.Planes.SurfProximity, Completion.Surface, Completion.SurfaceError);
	}
	else
	{
		AcWaterBuild::BuildTiledSurface(Terrain.View(), Completion.Plan, Completion.PayloadBytes, HoverVertices, Binding,
			Completion.bSeaMesh, Completion.Planes.SurfProximity, Completion.Surface, Completion.SurfaceError);
	}
	AcWaterBuild::PackSurface(Completion.Surface);
}

void UAcWaterDomain::DispatchLandblock(uint32 Landblock)
{
	check(Candidate && Cancellation && AsyncState);
	TUniquePtr<FCompletion> Completion = MakeUnique<FCompletion>();
	Completion->Generation = CandidateGeneration;
	Completion->Landblock = Landblock;
	Completion->ProviderCandidateIdentity = Candidate->ProviderCandidateIdentity;
	const TArray<FAcWaterDigest>* Requested = Candidate->TilesByLandblock.Find(Landblock);
	if (Requested)
	{
		FString PlanError;
		if (!FAcWaterTileStagePlanner::Build(
				*Candidate->Artifacts, *Requested, Completion->Plan, PlanError))
		{
			FailedLandblocks.Add(Landblock, PlanError);
			UE_LOG(LogAcWaterDomain, Warning,
				TEXT("Water staging plan rejected landblock=0x%08X candidate=%s: %s"),
				Landblock, *Candidate->ProviderCandidateIdentity, *PlanError);
			return;
		}
		const uint64 AsyncBytes = Completion->Plan.AsyncBytes;
		if (AsyncBytes > MaximumPayloadBytes ||
			ResidentBytes > MaximumPayloadBytes - AsyncBytes ||
			ReservedAsyncBytes > MaximumPayloadBytes - AsyncBytes - ResidentBytes)
		{
			BudgetDeferredLandblocks.Add(Landblock);
			return;
		}
	}
	AcWaterBuild::FTerrain Terrain;
	TArray<bool> HoverVertices;
	if (Streamer)
	{
		FAcWaterTerrainOwnershipBindingV1& Binding = Completion->OwnershipBinding;
		FString BindingError;
		const bool bPrepared = Requested
			? Streamer->PrepareWaterOwnershipBinding(
				*Candidate->Artifacts, Landblock, CandidateGeneration, Binding, BindingError)
			: Streamer->PrepareTerrainDerivedWaterBinding(
				*Candidate->Artifacts, Landblock, CandidateGeneration, Binding, BindingError);
		if (!bPrepared)
		{
			OwnershipBindingDeferredLandblocks.Add(Landblock);
			return;
		}
		Completion->bHasOwnershipBinding = true;
		Completion->bSeaMesh = FindBodyClass(*Candidate->Artifacts, Binding) == 1 || Streamer->HasSeaWater(Landblock);
		Terrain = Streamer->CaptureWaterTerrain(Landblock);
		HoverVertices = FindHoverVertices(*Streamer, Completion->Plan, *Candidate->AcwtBytes);
	}
	PendingLandblocks.Add(Landblock);
	ReservedAsyncBytes += Completion->Plan.AsyncBytes;
	TSharedRef<const FCandidate, ESPMode::ThreadSafe> CurrentCandidate = Candidate.ToSharedRef();
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State = AsyncState.ToSharedRef();
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> CurrentCancellation = Cancellation.ToSharedRef();
	WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
		[CurrentCandidate, State, CurrentCancellation, Completion = MoveTemp(Completion),
			Terrain = MoveTemp(Terrain), HoverVertices = MoveTemp(HoverVertices)]() mutable
	{
		Completion->bCancelled = CurrentCancellation->Load();
		if (!Completion->bCancelled && !Completion->Plan.Tiles.IsEmpty())
		{
			CopyWaterPayload(*CurrentCandidate->AcwtBytes, *CurrentCancellation, *Completion);
		}
		if (!Completion->bCancelled && Completion->Error.IsEmpty() && Completion->bHasOwnershipBinding)
		{
			BuildWaterBlock(*CurrentCandidate->Artifacts, Terrain, HoverVertices, *Completion);
		}
		Completion->bCancelled |= CurrentCancellation->Load();
		FScopeLock Lock(&State->Mutex);
		State->Completed.Enqueue(MoveTemp(Completion));
	}));
}

void UAcWaterDomain::DrainCompletions()
{
	if (!AsyncState)
	{
		return;
	}
	double InstallStart = 0.0;
	while (InstallStart == 0.0 || FPlatformTime::Seconds() - InstallStart < MaximumInstallSecondsPerPump)
	{
		TUniquePtr<FCompletion> Completion;
		{
			FScopeLock Lock(&AsyncState->Mutex);
			if (!AsyncState->Completed.Dequeue(Completion))
			{
				break;
			}
		}
		if (!Completion)
		{
			continue;
		}
		const bool bCurrentCandidate = Candidate && Completion->Generation != 0 &&
			Completion->Generation == CandidateGeneration &&
			Completion->ProviderCandidateIdentity == Candidate->ProviderCandidateIdentity;
		const bool bAccept = WouldAcceptCompletion(
			Completion->Generation, Completion->ProviderCandidateIdentity,
			Completion->Landblock) && !Completion->bCancelled;
		ReservedAsyncBytes = ReservedAsyncBytes >= Completion->Plan.AsyncBytes
			? ReservedAsyncBytes - Completion->Plan.AsyncBytes
			: 0;
		if (bCurrentCandidate)
		{
			PendingLandblocks.Remove(Completion->Landblock);
		}
		if (!bAccept)
		{
			++StaleCompletionCount;
			continue;
		}
		if (Completion->bHasOwnershipBinding &&
			(!Streamer || !Candidate || !Streamer->IsWaterOwnershipBindingCurrent(
				Completion->OwnershipBinding, *Candidate->Artifacts, CandidateGeneration)))
		{
			++StaleOwnershipBindingCount;
			continue;
		}
		if (!Completion->Error.IsEmpty())
		{
			FailedLandblocks.Add(Completion->Landblock, Completion->Error);
			continue;
		}
		const uint64 PayloadBytes = static_cast<uint64>(Completion->PayloadBytes.Num());
		if (PayloadBytes > MaximumPayloadBytes ||
			ResidentBytes > MaximumPayloadBytes - PayloadBytes)
		{
			BudgetDeferredLandblocks.Add(Completion->Landblock);
			continue;
		}
		if (Completion->bHasOwnershipBinding)
		{
			if (InstallStart == 0.0)
			{
				InstallStart = FPlatformTime::Seconds();
			}
			FString ResourceError;
			if (!Completion->bHasPlanes || !Streamer || !Candidate || !Streamer->InstallWaterOwnershipPlanes(
					Completion->OwnershipBinding, Completion->Planes, *Candidate->Artifacts,
					CandidateGeneration, ResourceError))
			{
				OwnershipBindingDeferredLandblocks.Add(Completion->Landblock);
				continue;
			}
		}
		TSharedRef<FStagedLandblock> Staged = MakeShared<FStagedLandblock>();
		Staged->Plan = MoveTemp(Completion->Plan);
		Staged->OwnershipBinding = MoveTemp(Completion->OwnershipBinding);
		Staged->bHasOwnershipBinding = Completion->bHasOwnershipBinding;
		Staged->bTerrainDerived = Staged->OwnershipBinding.bTerrainDerived;
		Staged->bSeaMesh = Completion->bSeaMesh;
		Staged->PayloadBytes = MoveTemp(Completion->PayloadBytes);
		Staged->Generation = Completion->Generation;
		Staged->ProviderCandidateIdentity = Completion->ProviderCandidateIdentity;
		if (Staged->bHasOwnershipBinding && Streamer && RuntimeWorld)
		{
			FString SurfaceError = Completion->SurfaceError;
			if (!SurfaceError.IsEmpty() ||
				!PrepareDedicatedSurface(*Staged, MoveTemp(Completion->Surface), SurfaceError))
			{
				if (!Streamer->ReleaseWaterOwnershipResources(Staged->OwnershipBinding))
				{
					// Retain the exact binding and its budget accounting so a later
					// stream/lifecycle edge can retry the failed non-visible release.
					ResidentBytes += PayloadBytes;
					StagedLandblocks.Add(Completion->Landblock, Staged);
				}
				FailedLandblocks.Add(Completion->Landblock, SurfaceError);
				UE_LOG(LogAcWaterDomain, Warning,
					TEXT("Dedicated water staging failed landblock=0x%08X: %s"),
					Completion->Landblock, *SurfaceError);
				continue;
			}
		}
		ResidentBytes += PayloadBytes;
		StagedLandblocks.Add(Completion->Landblock, Staged);
	}
}

bool UAcWaterDomain::WouldAcceptCompletion(
	uint64 Generation, const FString& CandidateIdentity, uint32 Landblock) const
{
	return Candidate && Generation != 0 && Generation == CandidateGeneration &&
		CandidateIdentity == Candidate->ProviderCandidateIdentity &&
		ResidentLandblocks.Contains(Landblock) && PendingLandblocks.Contains(Landblock);
}

void UAcWaterDomain::PruneWorkerTasks()
{
	WorkerTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
}

bool UAcWaterDomain::BeginNewStagingGeneration(bool bWorldGone)
{
	if (Cancellation)
	{
		Cancellation->Store(true);
	}
	Cancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	++CandidateGeneration;
	if (CandidateGeneration == 0)
	{
		CandidateGeneration = 1;
	}
	PendingLandblocks.Reset();
	BudgetDeferredLandblocks.Reset();
	OwnershipBindingDeferredLandblocks.Reset();
	ResidentLandblocks.Reset();
	FailedLandblocks.Reset();
	// Candidate replacement / bridge loss / Classic clear: drop the interaction field's stamps
	// (epoch advance) so no ring/wake survives into a different candidate or a lost world.
	InteractionField.Reset();
	return ClearStagedLandblocks(bWorldGone);
}

bool UAcWaterDomain::PrepareDedicatedSurface(
	FStagedLandblock& Staged, AcWaterBuild::FSurface&& Surface, FString& OutError)
{
	OutError.Reset();
	UWorld* World = RuntimeWorld;
	if (!World || !Candidate || !Streamer || !Staged.bHasOwnershipBinding ||
		Staged.Generation != CandidateGeneration)
	{
		OutError = TEXT("dedicated water surface requires current world, candidate, and ownership binding");
		return false;
	}
	UTexture2D* CoverageValidity = nullptr;
	UTexture2D* RouteBoundary = nullptr;
	UTexture2D* ShoreDistance = nullptr;
	if (!Streamer->GetWaterOwnershipTextures(
			Staged.OwnershipBinding, CoverageValidity, RouteBoundary, ShoreDistance))
	{
		OutError = TEXT("dedicated water surface lost its exact ownership textures");
		return false;
	}
	UMaterialInterface* SurfaceMaterial = LoadObject<UMaterialInterface>(
		nullptr, *Candidate->RouteMaterialPath);
	if (!SurfaceMaterial)
	{
		OutError = FString::Printf(TEXT("dedicated water material is unavailable: %s"),
			*Candidate->RouteMaterialPath);
		return false;
	}
	// ADR 0031 section 5: the dedicated route uses ONE material instance carrying both the
	// visible surface and the WaterSurfaceResponseV1 inputs. The neutral/base binding writes
	// response inputs into this single surface MID, so the response-capability material must
	// resolve to the same object; a mismatch or missing material fails closed to Classic.
	UMaterialInterface* SurfaceResponseMaterial = LoadObject<UMaterialInterface>(
		nullptr, *Candidate->SurfaceResponseMaterialPath);
	if (!SurfaceResponseMaterial || SurfaceResponseMaterial != SurfaceMaterial)
	{
		OutError = FString::Printf(
			TEXT("dedicated water requires one material for both surface and response contracts: %s / %s"),
			*Candidate->RouteMaterialPath, *Candidate->SurfaceResponseMaterialPath);
		return false;
	}
	const FAcWaterTerrainOwnershipBindingV1& Binding = Staged.OwnershipBinding;
	const float Width = static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm);
	const float Height = static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm);
	if (Width <= 0.0f || Height <= 0.0f)
	{
		OutError = TEXT("dedicated water surface has an empty ownership transform");
		return false;
	}
	// Body-class wave recipe (static per body) and per-body phase seed (ADR 0031 section 6).
	const AcWaterDomainInternal::FAcWaterWaveRecipeV1 BodyWaveRecipe = AcWaterDomainInternal::SelectWaterWaveRecipe(
		FindBodyClass(*Candidate->Artifacts, Binding));
	const AcWaterDomainInternal::FAcWaterWaveRecipeV1 SeaWaveRecipe = AcWaterDomainInternal::SelectWaterWaveRecipe(
		AcWaterDomainInternal::TerrainDerivedSeaBodyClass);
	const bool bSeaMesh = Staged.bSeaMesh;
	const FVector ActorLocation = AcUtil::AcWorldToUe(FVector(
		static_cast<double>(Binding.MinimumXcm) / 100.0,
		static_cast<double>(Binding.MinimumYcm) / 100.0, 0.0), World);
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(
		AActor::StaticClass(), FTransform(FQuat::Identity, ActorLocation), Params);
	if (!Actor)
	{
		OutError = TEXT("dedicated water actor allocation failed");
		return false;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Root->SetMobility(EComponentMobility::Static);
	Actor->SetActorLocationAndRotation(ActorLocation, FQuat::Identity);
	Root->RegisterComponent();
	Actor->SetActorHiddenInGame(true);
	Actor->SetActorEnableCollision(false);

	// One MID per component, configured identically for an ACWT tile and a terrain-derived sheet.
	// The sea in a river's block wears the sea's recipe and phase, so it runs on into the next block (#8572).
	auto ConfigureSurfaceMid = [&](UMaterialInstanceDynamic* Mid, bool bRuntimeSea)
	{
		const AcWaterDomainInternal::FAcWaterWaveRecipeV1& WaveRecipe = bRuntimeSea ? SeaWaveRecipe : BodyWaveRecipe;
		const float BodyPhaseSeed = AcWaterDomainInternal::ComputeBodyPhaseSeed(
			bRuntimeSea ? UAcWorldStreamer::TerrainDerivedWaterBodyId() : Binding.BodyId);
		Mid->SetTextureParameterValue(TEXT("WaterCoverageValidity"), CoverageValidity);
		Mid->SetTextureParameterValue(TEXT("WaterRouteBoundary"), RouteBoundary);
		// ADR 0031 P4B shore texture (R = ACWM shore distance; G = the issue #1119 runtime
		// land-proximity plane; B = the issue #1164 per-type wave/foam weight) + the per-class
		// foam STRENGTH (issue #1119: was a 0/1 gate for the shoreline-supporting classes; now
		// the recipe's 0..1 strength, Ocean full, Lake a hint, Wetland none).
		Mid->SetTextureParameterValue(TEXT("WaterShoreDistance"), ShoreDistance);
		Streamer->BindSeaExposure(*Mid);
		Mid->SetScalarParameterValue(TEXT("WaterFoamClassGate"), WaveRecipe.FoamStrength01);
		// Issue #1102: the ownership textures carry a neighbour gutter; the mapping must be the
		// exact one the terrain cut uses (AcWaterTerrainGrid::ComputeWaterOwnershipUv).
		FLinearColor OwnershipScale;
		FLinearColor OwnershipOffset;
		AcWaterTerrainGrid::ComputeWaterOwnershipUv(Binding, OwnershipScale, OwnershipOffset);
		Mid->SetVectorParameterValue(TEXT("WaterOwnershipScale"), OwnershipScale);
		Mid->SetVectorParameterValue(TEXT("WaterOwnershipOffset"), OwnershipOffset);
		Mid->SetScalarParameterValue(TEXT("WaterDedicatedOwner"), 1.0f);
		Mid->SetScalarParameterValue(TEXT("WaterWakeOwner"), static_cast<float>(Binding.WakeOwner));
		// Issue #1118: the wave-trough floor's interior scan is only meaningful on the shipped
		// grid/gutter; the material default is 0 (floor everywhere), so enable it explicitly.
		Mid->SetScalarParameterValue(TEXT("WaterTroughScanValid"),
			AcWaterTerrainGrid::IsWaterTroughScanCompatible(Binding.GridSide) ? 1.0f : 0.0f);
		// Issue #1164: read the per-texel type weight (shore texture B). ACWM texels carry 255, so
		// an offline body is unchanged; only a terrain-derived texel scales its waves and foam.
		Mid->SetScalarParameterValue(TEXT("WaterTypeWeightEnabled"), 1.0f);
		Mid->SetScalarParameterValue(TEXT("WaterEffectiveRendition"),
			static_cast<float>(Candidate->EffectiveRendition));
		Mid->SetScalarParameterValue(TEXT("WaterQuality"),
			static_cast<float>(WaterQuality));
		// ADR 0031 P3A static wave recipe (same for every tile of this body).
		for (int32 BandIndex = 0; BandIndex < AcWaterDomainInternal::MaxWaterWaveBandsV1; ++BandIndex)
		{
			const AcWaterDomainInternal::FAcWaterWaveBandV1& Band = WaveRecipe.Bands[BandIndex];
			Mid->SetVectorParameterValue(
				*FString::Printf(TEXT("WaterWaveBand%d"), BandIndex),
				FLinearColor(Band.AmplitudeCm, Band.WavelengthCm, Band.DirectionRad, 0.0f));
		}
		// Long swell is independent of the coastal breaker.
		const AcWaterDomainInternal::FAcWaterWaveBandV1& Swell = WaveRecipe.Swell;
		Mid->SetVectorParameterValue(TEXT("WaterWaveSwell"),
			FLinearColor(Swell.AmplitudeCm, Swell.WavelengthCm, Swell.DirectionRad, 0.0f));
		Mid->SetScalarParameterValue(TEXT("WaterWaveCrestTroughCm"), WaveRecipe.CrestTroughCm);
		Mid->SetScalarParameterValue(TEXT("WaterWavePhaseVelocity"), WaveRecipe.PhaseVelocity);
		Mid->SetScalarParameterValue(TEXT("WaterWaveNormalStrength"), WaveRecipe.NormalStrength);
		Mid->SetScalarParameterValue(
			TEXT("WaterWaveShoreFade01"), WaveRecipe.ShoreFade01);
		Mid->SetScalarParameterValue(TEXT("WaterBodyPhaseSeed"), BodyPhaseSeed);
		Mid->SetScalarParameterValue(TEXT("WaterMeshSubdiv"),
			bSeaMesh ? AcSeaSurfaceMesh::SwellSubdivisions : 1);
		// #8155: Winter's shelter at the body's landblock: a sheltered pond grows no shore ice and keeps its duckweed.
		Mid->SetScalarParameterValue(TEXT("WaterWinterShelter"), Streamer->SampleWinterShelter(
			(((Binding.BoundLandblock >> 8) & 0xff) + 0.5) * AcUtil::AcLandblockMeters,
			((Binding.BoundLandblock & 0xff) + 0.5) * AcUtil::AcLandblockMeters));
	};
	UMaterialInterface* FarSurfaceMaterial = bSeaMesh
		? LoadObject<UMaterialInterface>(nullptr, AcWaterDomainInternal::FarSeaSurfaceMaterialPath) : nullptr;
	Staged.bUsingFarSeaLod = false;
	Staged.NearComponents.Reset();
	Staged.FarComponents.Reset();
	int32 ComponentCount = 0;
	for (AcWaterBuild::FMesh& Built : Surface.Meshes)
	{
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(SurfaceMaterial, Actor);
		UMaterialInstanceDynamic* FarMid = FarSurfaceMaterial
			? UMaterialInstanceDynamic::Create(FarSurfaceMaterial, Actor) : nullptr;
		if (!Mid || (FarSurfaceMaterial && !FarMid))
		{
			OutError = TEXT("dedicated water material instance allocation failed");
			Actor->Destroy();
			return false;
		}
		ConfigureSurfaceMid(Mid, Built.bRuntimeSea);
		UAcUploadedMeshComponent& Mesh = AcWaterDomainInternal::AddWaterMesh(*Actor, *Root, *Mid, MoveTemp(Built.PackedNear));
		++ComponentCount;
		if (bSeaMesh)
		{
			Mesh.SetBoundsScale(1.08f);
			AcSeaSurfaceMesh::AddSpray(Mesh, *Mid, MoveTemp(Built.PackedSpray));
		}
		if (FarMid)
		{
			ConfigureSurfaceMid(FarMid, Built.bRuntimeSea);
			Staged.NearComponents.Add(&Mesh);
			Staged.FarComponents.Add(
				&AcWaterDomainInternal::AddWaterMesh(*Actor, *Root, *FarMid, MoveTemp(Built.PackedFar)));
			++ComponentCount;
		}
	}
	Staged.SurfaceActor = Actor;
	Staged.ComponentCount = ComponentCount;
	// Fresh components carry fresh MIDs: forget the previous actor's applied binding so the
	// binding pass gathers and writes the new ones instead of reusing stale-but-live pointers.
	// The surface revision moves too, so the binding pass's stationary fast path (which no
	// longer re-validates every region's MIDs per frame) takes the full pass.
	Staged.AppliedBinding = FAcWaterAppliedSurfaceBinding();
	++StagedSurfaceRevision;
	Staged.RegionBaseZcm = Surface.BaseZcm;
	Staged.RegionBaseZMinCm = Surface.BaseZMinCm;
	Staged.RegionBaseZMaxCm = Surface.BaseZMaxCm;
	if (bSeaMesh && !Staged.FarComponents.IsEmpty())
	{
		FVector AbsoluteCameraCm = FVector::ZeroVector;
		bool bInitialFar = false;
		if (TryGetAbsoluteCameraCm(AbsoluteCameraCm))
		{
			const AcWaterDomainInternal::FAcFarSeaDistanceRangeCm Range =
				AcWaterDomainInternal::ComputeFarSeaDistanceRangeCm(
					WaterQuality, AcWaterDomainInternal::GetFarSeaDistanceOverrideM());
			const float DistCm = AcWaterDomainInternal::HorizontalDistanceToRegionBoundsCm(
				AbsoluteCameraCm, Staged.OwnershipBinding);
			bInitialFar = DistCm >= Range.EnterFarCm;
		}
		Staged.bUsingFarSeaLod = bInitialFar;
		AcWaterDomainInternal::ApplySeaLodVisibility(Staged.NearComponents, Staged.FarComponents, bInitialFar);
	}
	return true;
}

bool UAcWaterDomain::CommitDedicatedSurface(FStagedLandblock& Staged, FString& OutError)
{
	OutError.Reset();
	AActor* SurfaceActor = Staged.SurfaceActor.Get();
	if (!SurfaceActor || !Candidate || !Streamer || !SurfaceResponse ||
		Staged.Generation != CandidateGeneration ||
		Staged.ProviderCandidateIdentity != Candidate->ProviderCandidateIdentity)
	{
		OutError = TEXT("dedicated water commit rejected stale or incomplete surface state");
		return false;
	}
	// Everything that can fail happens BEFORE the visible owner cut (CommitWaterOwnershipBinding),
	// so no failure path can leave terrain Dedicated without a live response handle.
	// (0) Preflight: a live surface handle for this region means a rejected duplicate would
	// otherwise force us to roll the rain route back to Classic under another owner. Fail closed
	// before touching the route. (One region per landblock + unregister-on-release make this
	// unreachable in the normal flow; the guard keeps the fail-closed invariant explicit.)
	if (SurfaceResponse->HasWaterSurfaceRegistration(
			Staged.OwnershipBinding.AcwmArtifactIdentity, Staged.OwnershipBinding.RegionId))
	{
		OutError = TEXT("dedicated water region already has a live surface-response handle");
		return false;
	}
	// (1) Transfer the shared rain-route cursor to DedicatedWater. Issue #1164: a terrain-derived
	// region has no configured Classic route (no ACWM region ever held one), so it registers a
	// fresh DedicatedWater cursor under the live ACWM identity instead; its rollback is a plain
	// unregister.
	FWaterRainRouteHandleV1 DedicatedRoute;
	if (Staged.bTerrainDerived)
	{
		if (!SurfaceResponse->RegisterTerrainDerivedWaterRainRoute(
				Staged.OwnershipBinding.AcwmArtifactIdentity,
				Staged.OwnershipBinding.RegionId, DedicatedRoute))
		{
			OutError = TEXT("terrain-derived water rain-route registration failed");
			return false;
		}
	}
	else if (!SurfaceResponse->TransferConfiguredWaterRainRoute(
			Staged.OwnershipBinding.RegionId,
			EAcWaterRainRouteV1::DedicatedWater, DedicatedRoute))
	{
		OutError = TEXT("dedicated water rain-route transfer failed");
		return false;
	}
	auto RestoreRainRouteToClassic = [&]()
	{
		if (Staged.bTerrainDerived)
		{
			SurfaceResponse->UnregisterWaterRainRoute(DedicatedRoute);
			return;
		}
		FWaterRainRouteHandleV1 ClassicRoute;
		if (!SurfaceResponse->RestoreConfiguredWaterRainRouteToClassic(
				Staged.OwnershipBinding.RegionId, ClassicRoute) &&
			!SurfaceResponse->EmergencySetConfiguredWaterRainRouteOwner(
				Staged.OwnershipBinding.RegionId,
				EAcWaterRainRouteV1::TerrainClassic, ClassicRoute))
		{
			OutError += TEXT("; rain-route rollback also failed and remains retained for retry");
		}
	};
	// (2) Compose the typed surface-response handle over the transferred cursor.
	const FAcEnvironmentPresentationState& Environment =
		SurfaceResponse->GetEnvironmentPresentationState();
	FWaterSurfaceRegistrationDescV1 Desc;
	Desc.AcwmArtifactIdentity = Staged.OwnershipBinding.AcwmArtifactIdentity;
	Desc.OwnershipRegionId = Staged.OwnershipBinding.RegionId;
	Desc.OwnerEpoch = Staged.OwnershipBinding.OwnerEpoch;
	Desc.StreamGeneration = Staged.OwnershipBinding.StreamGeneration;
	Desc.PresentationGeneration = static_cast<uint64>(Environment.PresentationGeneration);
	Desc.EnvironmentStateGeneration = Environment.EnvironmentStateGeneration;
	Desc.ProviderCandidateId = Candidate->ProviderCandidateIdentity;
	Desc.PackId = Candidate->PackId;
	Desc.RainRouteCursor = DedicatedRoute;
	Desc.bResponseMaterialValid = true; // PrepareDedicatedSurface validated the single MID
	FWaterSurfaceResponseHandleV1 SurfaceHandle;
	if (!SurfaceResponse->RegisterWaterSurfaceV1(Desc, SurfaceHandle))
	{
		OutError = TEXT("dedicated water surface-response registration failed");
		RestoreRainRouteToClassic();
		return false;
	}
	// (3) The visible owner cut. On failure, unwind the handle and rain route; retain Classic.
	if (!Streamer->CommitWaterOwnershipBinding(
			Staged.OwnershipBinding, *Candidate->Artifacts,
			CandidateGeneration, OutError))
	{
		SurfaceResponse->UnregisterWaterSurfaceV1(SurfaceHandle);
		RestoreRainRouteToClassic();
		return false;
	}
	// No renderer runs between these two game-thread writes: terrain relinquishes the
	// exact ACWM fraction first, then its already-built matching surface becomes visible.
	SurfaceActor->SetActorHiddenInGame(false);
	Staged.RainRouteHandle = DedicatedRoute;
	Staged.SurfaceResponseHandle = SurfaceHandle;
	Staged.bDedicatedCommitted = true;
	++StagedSurfaceRevision;
	// ADR 0031 P4A: a freshly, validly committed current-identity surface is the sole enabler of
	// the underwater pass over this region (F7/F9 recovery signal).
	Staged.bUnderwaterEligible = true;
	// Commit diagnostic (the #1009 invisible-water regression was silent end to end): reproduce
	// the shader's ownership-UV math on the CPU for the region center and log it with the mask
	// samples. The M_AcWaterSurface opacity mask is coverage.R * validity.G * owner sampled at
	// UV = clamp((WorldPosition.xy + MPC_AcWorld.WorldOriginCm.xy) * Scale + Offset); a center
	// UV far from (0.5, 0.5) means the absolute-XY reconstruction is broken and the surface
	// dither-discards everywhere.
	{
		const FAcWaterTerrainOwnershipBindingV1& B = Staged.OwnershipBinding;
		const double Width = static_cast<double>(B.MaximumXcm - B.MinimumXcm);
		const double Height = static_cast<double>(B.MaximumYcm - B.MinimumYcm);
		FLinearColor MpcOrigin(0.0f, 0.0f, 0.0f, 0.0f);
		bool bMpcRead = false;
		const UAcAssetLibrary* Assets = Subsystem
			? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
		UWorld* World = RuntimeWorld;
		if (World && Assets && Assets->WorldOriginMPC)
		{
			if (UMaterialParameterCollectionInstance* Inst =
				World->GetParameterCollectionInstance(Assets->WorldOriginMPC))
			{
				bMpcRead = Inst->GetVectorParameterValue(TEXT("WorldOriginCm"), MpcOrigin);
			}
		}
		const FVector ActorLoc = SurfaceActor->GetActorLocation();
		const FIntVector WorldOrigin = World ? World->OriginLocation : FIntVector::ZeroValue;
		// Shader-frame absolute center: actor location is origin-relative; local x spans
		// [0, Width], local y spans [0, -Height].
		const double CenterAbsX = ActorLoc.X + Width * 0.5 + MpcOrigin.R;
		const double CenterAbsY = ActorLoc.Y - Height * 0.5 + MpcOrigin.G;
		const double Uvx = Width > 0.0
			? CenterAbsX / Width - static_cast<double>(B.MinimumXcm) / Width : -1.0;
		const double Uvy = Height > 0.0
			? -CenterAbsY / Height - static_cast<double>(B.MinimumYcm) / Height : -1.0;
		const int32 Side = static_cast<int32>(B.GridSide);
		const int32 CenterIndex = Side > 0 ? (Side / 2) * Side + Side / 2 : 0;
		const uint8 CenterCoverage = B.Coverage.IsValidIndex(CenterIndex)
			? B.Coverage[CenterIndex] : 0;
		const uint8 CenterValidity = B.Validity.IsValidIndex(CenterIndex)
			? B.Validity[CenterIndex] : 0;
		const uint8 CenterShore = B.ShoreBand.IsValidIndex(CenterIndex)
			? B.ShoreBand[CenterIndex] : 0;
		// Shore-band statistics over the water fraction only (texels with coverage and
		// validity): the M_AcWaterSurface shore foam is saturate(1 - shore/0.6), so a plane
		// stuck near 0 over open water means foam covers (and whitens) the whole surface.
		uint8 WaterShoreMin = 255;
		uint8 WaterShoreMax = 0;
		int64 WaterShoreSum = 0;
		int32 WaterTexelCount = 0;
		for (int32 Index = 0; Index < B.ShoreBand.Num() &&
			Index < B.Coverage.Num() && Index < B.Validity.Num(); ++Index)
		{
			if (B.Coverage[Index] == 0 || B.Validity[Index] == 0)
			{
				continue;
			}
			const uint8 Shore = B.ShoreBand[Index];
			WaterShoreMin = FMath::Min(WaterShoreMin, Shore);
			WaterShoreMax = FMath::Max(WaterShoreMax, Shore);
			WaterShoreSum += Shore;
			++WaterTexelCount;
		}
		const int32 WaterShoreAvg = WaterTexelCount > 0
			? static_cast<int32>(WaterShoreSum / WaterTexelCount) : -1;
		UE_LOG(LogAcWaterDomain, Verbose,
			TEXT("water commit diag landblock=0x%08X region min=(%d,%d)cm max=(%d,%d)cm ")
			TEXT("actor=(%.0f,%.0f,%.0f) world_origin=(%d,%d,%d) mpc=(%.0f,%.0f,%.0f read=%d) ")
			TEXT("shader_center_uv=(%.4f,%.4f) cpu_center_coverage=%u cpu_center_validity=%u ")
			TEXT("cpu_center_shore=%u water_shore(min=%u max=%u avg=%d texels=%d)"),
			B.BoundLandblock, B.MinimumXcm, B.MinimumYcm, B.MaximumXcm, B.MaximumYcm,
			ActorLoc.X, ActorLoc.Y, ActorLoc.Z,
			WorldOrigin.X, WorldOrigin.Y, WorldOrigin.Z,
			MpcOrigin.R, MpcOrigin.G, MpcOrigin.B, bMpcRead ? 1 : 0,
			Uvx, Uvy, CenterCoverage, CenterValidity,
			CenterShore, WaterShoreMin, WaterShoreMax, WaterShoreAvg, WaterTexelCount);
	}
	return true;
}

bool UAcWaterDomain::ReleaseStagedLandblock(FStagedLandblock& Staged, bool bWorldGone)
{
	// ADR 0031 P4A: invalidate underwater eligibility at the HEAD, before the fallible release. A
	// release that then fails leaves bDedicatedCommitted stale-true but the region ineligible, so
	// the underwater verdict cannot re-enable it (F9). Only force the GLOBAL optical pass off when
	// THIS region owns the active submerged camera (f3) -- evicting an unrelated off-camera region
	// must not interrupt the pass over another still-valid region.
	if (Staged.bUnderwaterEligible)
	{
		Staged.bUnderwaterEligible = false;
		if (Staged.OwnershipBinding.RegionId == ActiveUnderwaterRegionId &&
			(bUnderwaterSubmerged || UnderwaterBlendWeight > 0.0f))
		{
			ForceUnderwaterOff();
		}
	}
	const bool bWasDedicated = Staged.bDedicatedCommitted;
	bool bTerrainRestored = true;
	// Issue #1164: a terrain-derived region has no configured Classic route. Its DedicatedWater
	// cursor stays ACTIVE through the fallible restores below (a retained surface keeps a live
	// route) and is unregistered only once destruction is certain -- including WorldGone.
	if (!bWorldGone && bWasDedicated && Staged.bHasOwnershipBinding && !Staged.bTerrainDerived)
	{
		if (!SurfaceResponse)
		{
			UE_LOG(LogAcWaterDomain, Error,
				TEXT("Water inverse handoff retained dedicated surface without rain-route owner landblock=0x%08X"),
				Staged.OwnershipBinding.BoundLandblock);
			return false;
		}
		FWaterRainRouteHandleV1 ClassicRoute;
		if (!SurfaceResponse->RestoreConfiguredWaterRainRouteToClassic(
				Staged.OwnershipBinding.RegionId, ClassicRoute))
		{
			UE_LOG(LogAcWaterDomain, Error,
				TEXT("Water inverse handoff retained dedicated surface after rain-route restore failure landblock=0x%08X"),
				Staged.OwnershipBinding.BoundLandblock);
			return false;
		}
	}
	if (!bWorldGone && Staged.bHasOwnershipBinding && Streamer)
	{
		FString RestoreError;
		if (Staged.bDedicatedCommitted &&
			!Streamer->RestoreWaterOwnershipBinding(Staged.OwnershipBinding, RestoreError))
		{
			// A derived region's cursor was never moved, so there is nothing to roll back there.
			if (!Staged.bTerrainDerived && SurfaceResponse)
			{
				FWaterRainRouteHandleV1 DedicatedRoute;
				bool bRouteRetained = SurfaceResponse->TransferConfiguredWaterRainRoute(
						Staged.OwnershipBinding.RegionId,
						EAcWaterRainRouteV1::DedicatedWater, DedicatedRoute);
				if (!bRouteRetained)
				{
					bRouteRetained = SurfaceResponse->EmergencySetConfiguredWaterRainRouteOwner(
						Staged.OwnershipBinding.RegionId,
						EAcWaterRainRouteV1::DedicatedWater, DedicatedRoute);
				}
				if (!bRouteRetained)
				{
					UE_LOG(LogAcWaterDomain, Error,
						TEXT("Water inverse retained dedicated visual state but could not restore its rain-route owner landblock=0x%08X"),
						Staged.OwnershipBinding.BoundLandblock);
				}
			}
			UE_LOG(LogAcWaterDomain, Error,
				TEXT("Water inverse handoff retained dedicated surface landblock=0x%08X: %s"),
				Staged.OwnershipBinding.BoundLandblock, *RestoreError);
			return false;
		}
		bTerrainRestored = Streamer->ReleaseWaterOwnershipResources(
			Staged.OwnershipBinding);
		if (!bTerrainRestored)
		{
			UE_LOG(LogAcWaterDomain, Error,
				TEXT("Water inverse handoff retained dedicated surface landblock=0x%08X"),
				Staged.OwnershipBinding.BoundLandblock);
			return false;
		}
	}
	// Destruction is now certain (all recoverable restores above succeeded, or bWorldGone).
	// Unregister the surface-response handle before destroying its MID. In a RETAINED failure
	// above we returned false without reaching here, so the still-visible MID keeps its handle.
	if (SurfaceResponse && Staged.bTerrainDerived && Staged.RainRouteHandle.IsValid())
	{
		// Issue #1164: release the derived DedicatedWater cursor (idempotent; a stale handle is
		// ignored) so the same synthetic region can register again after a WorldGone teardown.
		SurfaceResponse->UnregisterWaterRainRoute(Staged.RainRouteHandle);
	}
	if (SurfaceResponse && Staged.SurfaceResponseHandle.IsValid())
	{
		SurfaceResponse->UnregisterWaterSurfaceV1(Staged.SurfaceResponseHandle);
		Staged.SurfaceResponseHandle = {};
	}
	Staged.RainRouteHandle = {};
	if (AActor* Actor = Staged.SurfaceActor.Get())
	{
		if (!AcWorldTeardown::IsWorldTearingDown(Actor->GetWorld()))
		{
			Actor->SetActorHiddenInGame(true);
			Actor->Destroy();
		}
	}
	Staged.SurfaceActor.Reset();
	Staged.NearComponents.Reset();
	Staged.FarComponents.Reset();
	Staged.bSeaMesh = false;
	Staged.bUsingFarSeaLod = false;
	Staged.ComponentCount = 0;
	Staged.AppliedBinding = FAcWaterAppliedSurfaceBinding();
	Staged.bDedicatedCommitted = false;
	++StagedSurfaceRevision;
	return bTerrainRestored;
}

bool UAcWaterDomain::CanReleaseStagedLandblocks()
{
	check(IsInGameThread());
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		if (!Pair.Value.IsValid() || !Pair.Value->bHasOwnershipBinding)
		{
			continue;
		}
		if (!Streamer || !Streamer->CanRestoreWaterOwnershipBinding(
				Pair.Value->OwnershipBinding))
		{
			return false;
		}
		if (Pair.Value->bDedicatedCommitted &&
			(!SurfaceResponse ||
			 !SurfaceResponse->CanRestoreConfiguredWaterRainRouteToClassic(
				 Pair.Value->OwnershipBinding.RegionId)))
		{
			return false;
		}
	}
	return true;
}

bool UAcWaterDomain::ClearStagedLandblocks(bool bWorldGone)
{
	TArray<uint32> Released;
	for (const TPair<uint32, TSharedPtr<FStagedLandblock>>& Pair : StagedLandblocks)
	{
		if (!Pair.Value.IsValid() || ReleaseStagedLandblock(*Pair.Value, bWorldGone))
		{
			if (Pair.Value.IsValid())
			{
				const uint64 Bytes = static_cast<uint64>(Pair.Value->PayloadBytes.Num());
				ResidentBytes = Bytes <= ResidentBytes ? ResidentBytes - Bytes : 0;
			}
			Released.Add(Pair.Key);
		}
	}
	for (uint32 Landblock : Released)
	{
		StagedLandblocks.Remove(Landblock);
		++StagedSurfaceRevision;
	}
	return StagedLandblocks.IsEmpty();
}

void UAcWaterDomain::CancelAndWait()
{
	if (Cancellation)
	{
		Cancellation->Store(true);
	}
	for (TFuture<void>& Task : WorkerTasks)
	{
		Task.Wait();
	}
	WorkerTasks.Reset();
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		TUniquePtr<FCompletion> Discarded;
		while (AsyncState->Completed.Dequeue(Discarded)) {}
	}
}
