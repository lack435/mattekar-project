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

#include "AcWaterDomainInternal.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY(LogAcWaterDomain);

namespace
{
	constexpr int32 MaximumConcurrentWaterStages = 4;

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

	uint32 ReadWaterU32(const uint8* Bytes)
	{
		uint32 Value = 0;
		FMemory::Memcpy(&Value, Bytes, sizeof(Value));
		return Value;
	}

	int32 ReadWaterI32(const uint8* Bytes)
	{
		int32 Value = 0;
		FMemory::Memcpy(&Value, Bytes, sizeof(Value));
		return Value;
	}

	int16 ReadWaterI16(const uint8* Bytes)
	{
		int16 Value = 0;
		FMemory::Memcpy(&Value, Bytes, sizeof(Value));
		return Value;
	}

	FVector DecodeWaterNormal(int16 OctX, int16 OctY)
	{
		const float X = static_cast<float>(OctX) / 32767.0f;
		const float Y = static_cast<float>(OctY) / 32767.0f;
		FVector Normal(X, -Y, 1.0f - FMath::Abs(X) - FMath::Abs(Y));
		if (Normal.Z < 0.0f)
		{
			const float OldX = Normal.X;
			Normal.X = (1.0f - FMath::Abs(Normal.Y)) * FMath::Sign(OldX);
			Normal.Y = (1.0f - FMath::Abs(OldX)) * FMath::Sign(Normal.Y);
		}
		return Normal.GetSafeNormal(SMALL_NUMBER, FVector::UpVector);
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

void UAcWaterDomain::PumpStaging(const TSet<uint32>& InResidentLandblocks)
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
	OrderedResident.Sort();
	for (uint32 Landblock : OrderedResident)
	{
		if (WorkerTasks.Num() >= MaximumConcurrentWaterStages)
		{
			break;
		}
		if (StagedLandblocks.Contains(Landblock) || PendingLandblocks.Contains(Landblock) ||
			BudgetDeferredLandblocks.Contains(Landblock) || FailedLandblocks.Contains(Landblock) ||
			OwnershipBindingDeferredLandblocks.Contains(Landblock) ||
			!Candidate->TilesByLandblock.Contains(Landblock))
		{
			continue;
		}
		bDidWork = true;
		DispatchLandblock(Landblock);
	}
	// Issue #1164: terrain-derived water regions -- resident landblocks the candidate has no
	// ACWM region for, whose terrain record carries water (the open sea, standing fresh water).
	// Same visible transaction as an ACWT region; the producer is the terrain record, staged
	// synchronously (nothing to read asynchronously), a bounded few per pump.
	if (!Streamer || !RuntimeWorld)
	{
		return;
	}
	int32 DerivedStages = 0;
	for (uint32 Landblock : OrderedResident)
	{
		if (DerivedStages >= AcWaterDomainInternal::MaximumTerrainDerivedStagesPerPump)
		{
			break;
		}
		if (StagedLandblocks.Contains(Landblock) || PendingLandblocks.Contains(Landblock) ||
			FailedLandblocks.Contains(Landblock) ||
			OwnershipBindingDeferredLandblocks.Contains(Landblock) ||
			Candidate->TilesByLandblock.Contains(Landblock) ||
			!Streamer->HasTerrainDerivedWater(Landblock))
		{
			continue;
		}
		// Every ATTEMPT counts against the pump budget, not just a success: a failing block still
		// paid for its planes/sheet, and a failure storm must not sweep every resident landblock
		// through one pump.
		++DerivedStages;
		bDidWork = true;
		FString StageError;
		StageTerrainDerivedLandblock(Landblock, StageError);
	}
}

bool UAcWaterDomain::StageTerrainDerivedLandblock(uint32 Landblock, FString& OutError)
{
	check(Candidate && Streamer && RuntimeWorld);
	OutError.Reset();
	FAcWaterTerrainOwnershipBindingV1 Binding;
	if (!Streamer->PrepareTerrainDerivedWaterBinding(
			*Candidate->Artifacts, Landblock, CandidateGeneration, Binding, OutError))
	{
		// Not realized yet (retry next pump) or genuinely not a derived region; the latter is
		// filtered by HasTerrainDerivedWater/TilesByLandblock before we get here.
		OwnershipBindingDeferredLandblocks.Add(Landblock);
		return false;
	}
	if (!Streamer->StageWaterOwnershipResources(
			Binding, *Candidate->Artifacts, CandidateGeneration, OutError))
	{
		OwnershipBindingDeferredLandblocks.Add(Landblock);
		return false;
	}
	TSharedRef<FStagedLandblock> Staged = MakeShared<FStagedLandblock>();
	Staged->OwnershipBinding = MoveTemp(Binding);
	Staged->bHasOwnershipBinding = true;
	Staged->bTerrainDerived = true;
	Staged->Generation = CandidateGeneration;
	Staged->ProviderCandidateIdentity = Candidate->ProviderCandidateIdentity;
	if (!PrepareDedicatedSurface(*Staged, OutError))
	{
		if (!Streamer->ReleaseWaterOwnershipResources(Staged->OwnershipBinding))
		{
			StagedLandblocks.Add(Landblock, Staged); // retain for a later release retry
		}
		FailedLandblocks.Add(Landblock, OutError);
		UE_LOG(LogAcWaterDomain, Warning,
			TEXT("Terrain-derived water staging failed landblock=0x%08X: %s"), Landblock, *OutError);
		return false;
	}
	StagedLandblocks.Add(Landblock, Staged);
	return true;
}

void UAcWaterDomain::DispatchLandblock(uint32 Landblock)
{
	check(Candidate && Cancellation && AsyncState);
	const TArray<FAcWaterDigest>* Requested = Candidate->TilesByLandblock.Find(Landblock);
	if (!Requested || Requested->IsEmpty())
	{
		return;
	}
	FAcWaterTileStagePlan StagePlan;
	FString PlanError;
	if (!FAcWaterTileStagePlanner::Build(
			*Candidate->Artifacts, *Requested, StagePlan, PlanError))
	{
		FailedLandblocks.Add(Landblock, PlanError);
		UE_LOG(LogAcWaterDomain, Warning,
			TEXT("Water staging plan rejected landblock=0x%08X candidate=%s: %s"),
			Landblock, *Candidate->ProviderCandidateIdentity, *PlanError);
		return;
	}
	if (StagePlan.AsyncBytes > MaximumPayloadBytes ||
		ResidentBytes > MaximumPayloadBytes - StagePlan.AsyncBytes ||
		ReservedAsyncBytes > MaximumPayloadBytes - StagePlan.AsyncBytes - ResidentBytes)
	{
		BudgetDeferredLandblocks.Add(Landblock);
		return;
	}
	FAcWaterTerrainOwnershipBindingV1 OwnershipBinding;
	bool bHasOwnershipBinding = false;
	if (Streamer)
	{
		FString BindingError;
		if (!Streamer->PrepareWaterOwnershipBinding(
				*Candidate->Artifacts, Landblock, CandidateGeneration,
				OwnershipBinding, BindingError))
		{
			OwnershipBindingDeferredLandblocks.Add(Landblock);
			return;
		}
		bHasOwnershipBinding = true;
	}
	PendingLandblocks.Add(Landblock);
	ReservedAsyncBytes += StagePlan.AsyncBytes;
	TSharedRef<const FCandidate, ESPMode::ThreadSafe> CurrentCandidate = Candidate.ToSharedRef();
	TSharedRef<FAsyncState, ESPMode::ThreadSafe> State = AsyncState.ToSharedRef();
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> CurrentCancellation = Cancellation.ToSharedRef();
	const uint64 Generation = CandidateGeneration;
	WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
		[CurrentCandidate, State, CurrentCancellation, Generation, Landblock,
			StagePlan = MoveTemp(StagePlan), OwnershipBinding = MoveTemp(OwnershipBinding),
			bHasOwnershipBinding]() mutable
	{
		TUniquePtr<FCompletion> Completion = MakeUnique<FCompletion>();
		Completion->Generation = Generation;
		Completion->Landblock = Landblock;
		Completion->ProviderCandidateIdentity = CurrentCandidate->ProviderCandidateIdentity;
		Completion->bCancelled = CurrentCancellation->Load();
		Completion->Plan = MoveTemp(StagePlan);
		Completion->OwnershipBinding = MoveTemp(OwnershipBinding);
		Completion->bHasOwnershipBinding = bHasOwnershipBinding;
		if (!Completion->bCancelled)
		{
			const TConstArrayView<uint8> Source(*CurrentCandidate->AcwtBytes);
			Completion->PayloadBytes.Reserve(static_cast<int32>(Completion->Plan.AsyncBytes));
			for (const FAcWaterTilePayload& Tile : Completion->Plan.Tiles)
			{
				if (CurrentCancellation->Load())
				{
					Completion->bCancelled = true;
					Completion->PayloadBytes.Reset();
					break;
				}
				if (!CopyWaterSpan(Source, Tile.VertexOffset, Tile.VertexBytes,
						Completion->PayloadBytes, Completion->Error) ||
					!CopyWaterSpan(Source, Tile.TriangleOffset, Tile.TriangleBytes,
						Completion->PayloadBytes, Completion->Error) ||
					!CopyWaterSpan(Source, Tile.SeamOffset, Tile.SeamBytes,
						Completion->PayloadBytes, Completion->Error) ||
					!CopyWaterSpan(Source, Tile.FlowOffset, Tile.FlowBytes,
						Completion->PayloadBytes, Completion->Error))
				{
					Completion->PayloadBytes.Reset();
					break;
				}
			}
			if (Completion->Error.IsEmpty() &&
				static_cast<uint64>(Completion->PayloadBytes.Num()) != Completion->Plan.AsyncBytes)
			{
				Completion->Error = TEXT("staged water payload byte count does not match its plan");
				Completion->PayloadBytes.Reset();
			}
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
	for (;;)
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
			FString ResourceError;
			if (!Streamer || !Candidate || !Streamer->StageWaterOwnershipResources(
					Completion->OwnershipBinding, *Candidate->Artifacts,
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
		Staged->PayloadBytes = MoveTemp(Completion->PayloadBytes);
		Staged->Generation = Completion->Generation;
		Staged->ProviderCandidateIdentity = Completion->ProviderCandidateIdentity;
		if (Staged->bHasOwnershipBinding && Streamer && RuntimeWorld)
		{
			FString SurfaceError;
			if (!PrepareDedicatedSurface(*Staged, SurfaceError))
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

// Filters one ACWT tile's triangles through the cascade-bridge and hover guards, emitting the
// kept triangles tile-local and marking the vertices they reference. Returns false (with
// OutError) when a triangle escapes the validated tile span.
static bool FilterAcWaterDedicatedTileTriangles(
	const FAcWaterTilePayload& Tile, const uint8* TriangleRows, const TArray<FVector>& Positions,
	const TArray<bool>& HoverVertices, TArray<int32>& OutTriangles, TArray<bool>& OutKeptVertices,
	int32& OutDroppedSteepTriangles, FString& OutError)
{
	for (uint32 TriangleIndex = 0; TriangleIndex < Tile.TriangleCount; ++TriangleIndex)
	{
		const uint8* Row = TriangleRows + static_cast<uint64>(TriangleIndex) * 16ull;
		const uint32 A = ReadWaterU32(Row);
		const uint32 B = ReadWaterU32(Row + 4);
		const uint32 C = ReadWaterU32(Row + 8);
		if (A < Tile.FirstVertex || B < Tile.FirstVertex || C < Tile.FirstVertex ||
			A >= Tile.FirstVertex + Tile.VertexCount ||
			B >= Tile.FirstVertex + Tile.VertexCount ||
			C >= Tile.FirstVertex + Tile.VertexCount)
		{
			OutError = TEXT("dedicated water triangle escaped its validated tile span");
			return false;
		}
		// ACWT cascade-bridge guard (ADR 0041 s5, user-flagged at the 0x1CBB/0x1DBA canyon):
		// the offline mesher triangulates a body across elevation discontinuities, emitting
		// near-vertical 'water wall' triangles between an upstream section and the valley
		// below (worst observed: 38 m of rise in one 24 m triangle). The ACWM mask agrees
		// with retail that the bank between them is NOT water (coverage 0), so dropping the
		// bridge leaves exactly retail's read -- grass bank, flat water below -- with no
		// hole (terrain only relinquishes texels the mask claims). Real bodies are flat per
		// section (waves displace centimeters), so a generous per-triangle rise threshold
		// only ever removes bridges. Proper fix is offline in the reconstruction; this
		// guard keeps the corpus presentable until that lands.
		const float TriangleZSpanCm =
			FMath::Max3(Positions[static_cast<int32>(A - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(B - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(C - Tile.FirstVertex)].Z) -
			FMath::Min3(Positions[static_cast<int32>(A - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(B - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(C - Tile.FirstVertex)].Z);
		// Hover guard: any vertex more than 4 m above the authored heightfield marks the
		// triangle a reconstruction artifact (see the vertex loop). The z-span guard stays
		// as the terrain-record-unavailable fallback for the cascade walls themselves.
		const bool bHoverTriangle =
			HoverVertices[static_cast<int32>(A - Tile.FirstVertex)] ||
			HoverVertices[static_cast<int32>(B - Tile.FirstVertex)] ||
			HoverVertices[static_cast<int32>(C - Tile.FirstVertex)];
		if (bHoverTriangle || TriangleZSpanCm > 300.0f)
		{
			++OutDroppedSteepTriangles;
			continue;
		}
		// Emit A,B,C UNswapped: with the y-negation above this lands the FRONT face pointing
		// up. The old A,C,B swap left the visible top surface a backface (proven live: the
		// material flipped single-sided culled the whole surface from above), which broke
		// Lumen reflections -- Lumen biases its ray origins along the geometric facing, so
		// every reflection ray started below the plane and self-occluded into the sky
		// fallback (the ADR 0041 s5 milky-water finding). SSR was blind to it (reflect() is
		// sign-invariant); the material stays two-sided for the underwater view.
		OutTriangles.Add(static_cast<int32>(A - Tile.FirstVertex));
		OutTriangles.Add(static_cast<int32>(B - Tile.FirstVertex));
		OutTriangles.Add(static_cast<int32>(C - Tile.FirstVertex));
		OutKeptVertices[static_cast<int32>(A - Tile.FirstVertex)] = true;
		OutKeptVertices[static_cast<int32>(B - Tile.FirstVertex)] = true;
		OutKeptVertices[static_cast<int32>(C - Tile.FirstVertex)] = true;
	}
	return true;
}

bool UAcWaterDomain::PrepareDedicatedSurface(FStagedLandblock& Staged, FString& OutError)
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
	TConstArrayView<uint8> SurfProximity;
	if (!Streamer->GetWaterOwnershipTextures(
			Staged.OwnershipBinding, CoverageValidity, RouteBoundary, ShoreDistance, SurfProximity))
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
	// Issue #1164: a terrain-derived region has no ACWB body; it takes the runtime sea class.
	const FAcWaterOwnershipRegionV1* Region = Staged.bTerrainDerived ? nullptr :
		Candidate->Artifacts->GetIndexAndTiles().FindOwnershipRegion(Binding.RegionId);
	const uint8 BodyClass = Staged.bTerrainDerived
		? AcWaterDomainInternal::TerrainDerivedSeaBodyClass
		: (Region ? Region->BodyClass : uint8{255});
	const AcWaterDomainInternal::FAcWaterWaveRecipeV1 WaveRecipe = AcWaterDomainInternal::SelectWaterWaveRecipe(BodyClass);
	const float BodyPhaseSeed = AcWaterDomainInternal::ComputeBodyPhaseSeed(Binding.BodyId);
	const bool bSeaMesh = BodyClass == 1 || Streamer->HasSeaWater(Binding.BoundLandblock);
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
	auto ConfigureSurfaceMid = [&](UMaterialInstanceDynamic* Mid)
	{
		Mid->SetTextureParameterValue(TEXT("WaterCoverageValidity"), CoverageValidity);
		Mid->SetTextureParameterValue(TEXT("WaterRouteBoundary"), RouteBoundary);
		// ADR 0031 P4B shore texture (R = ACWM shore distance; G = the issue #1119 runtime
		// land-proximity plane; B = the issue #1164 per-type wave/foam weight) + the per-class
		// foam STRENGTH (issue #1119: was a 0/1 gate for the shoreline-supporting classes; now
		// the recipe's 0..1 strength, Ocean full, Lake a hint, Wetland none).
		Mid->SetTextureParameterValue(TEXT("WaterShoreDistance"), ShoreDistance);
		Mid->SetScalarParameterValue(TEXT("WaterFoamClassGate"), WaveRecipe.FoamStrength01);
		// Issue #1102: the ownership textures carry a neighbour gutter; the mapping must be the
		// exact one the terrain cut uses (UAcWorldStreamer::ComputeWaterOwnershipUv).
		FLinearColor OwnershipScale;
		FLinearColor OwnershipOffset;
		UAcWorldStreamer::ComputeWaterOwnershipUv(Binding, OwnershipScale, OwnershipOffset);
		Mid->SetVectorParameterValue(TEXT("WaterOwnershipScale"), OwnershipScale);
		Mid->SetVectorParameterValue(TEXT("WaterOwnershipOffset"), OwnershipOffset);
		Mid->SetScalarParameterValue(TEXT("WaterDedicatedOwner"), 1.0f);
		// Issue #1118: the wave-trough floor's interior scan is only meaningful on the shipped
		// grid/gutter; the material default is 0 (floor everywhere), so enable it explicitly.
		Mid->SetScalarParameterValue(TEXT("WaterTroughScanValid"),
			UAcWorldStreamer::IsWaterTroughScanCompatible(Binding.GridSide) ? 1.0f : 0.0f);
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
		Mid->SetScalarParameterValue(TEXT("WaterMeshSubdiv"), bSeaMesh ? AcSeaSurfaceMesh::SwellSubdivisions : 1);
	};
	if (Staged.bTerrainDerived)
	{
		return PrepareTerrainDerivedDedicatedSurface(
			Staged, *Actor, *Root, *SurfaceMaterial, Width, Height,
			bSeaMesh, SurfProximity, ConfigureSurfaceMid, OutError);
	}
	return PrepareTiledDedicatedSurface(
		Staged, *Actor, *Root, *SurfaceMaterial, Width, Height,
		bSeaMesh, SurfProximity, ConfigureSurfaceMid, OutError);
}

bool UAcWaterDomain::PrepareTerrainDerivedDedicatedSurface(
	FStagedLandblock& Staged, AActor& Actor, USceneComponent& Root,
	UMaterialInterface& SurfaceMaterial, float Width, float Height,
	bool bSeaMesh, TConstArrayView<uint8> SurfProximity,
	TFunctionRef<void(UMaterialInstanceDynamic*)> ConfigureSurfaceMid, FString& OutError)
{
	const FAcWaterTerrainOwnershipBindingV1& Binding = Staged.OwnershipBinding;
	int32 ComponentCount = 0;
	double BaseZSumCm = 0.0;
	int64 BaseZCount = 0;
	int32 BaseZMinCm = MAX_int32;
	int32 BaseZMaxCm = MIN_int32;
	// Issue #1164: the flat terrain-derived sheet. Positions arrive in absolute AC cm and
	// map into the actor frame exactly as an ACWT tile does (x - MinX, -(y - MinY), z).
	TArray<FVector> SheetAcCm;
	TArray<int32> Triangles;
	if (!Streamer->BuildTerrainDerivedWaterSheet(Binding.BoundLandblock, SheetAcCm, Triangles))
	{
		OutError = TEXT("terrain-derived water sheet has no renderable geometry");
		Actor.Destroy();
		return false;
	}
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	Positions.Reserve(SheetAcCm.Num());
	Normals.Reserve(SheetAcCm.Num());
	UVs.Reserve(SheetAcCm.Num());
	for (const FVector& P : SheetAcCm)
	{
		Positions.Add(FVector(
			P.X - static_cast<double>(Binding.MinimumXcm),
			-(P.Y - static_cast<double>(Binding.MinimumYcm)), P.Z));
		Normals.Add(FVector::UpVector);
		UVs.Add(FVector2D(
			(P.X - static_cast<double>(Binding.MinimumXcm)) / Width,
			(P.Y - static_cast<double>(Binding.MinimumYcm)) / Height));
		const int32 Zcm = FMath::RoundToInt(static_cast<float>(P.Z));
		BaseZSumCm += static_cast<double>(Zcm);
		++BaseZCount;
		BaseZMinCm = FMath::Min(BaseZMinCm, Zcm);
		BaseZMaxCm = FMath::Max(BaseZMaxCm, Zcm);
	}
	if (bSeaMesh)
	{
		AcSeaSurfaceMesh::Subdivide(Positions, Normals, UVs, Triangles, SurfProximity);
	}
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(&Actor);
	Mesh->SetupAttachment(&Root);
	Mesh->SetMobility(EComponentMobility::Static);
	Mesh->RegisterComponent();
	const TArray<FLinearColor> Colors;
	const TArray<FProcMeshTangent> Tangents;
	Mesh->CreateMeshSection_LinearColor(
		0, Positions, Triangles, Normals, UVs, Colors, Tangents, false, false);
	if (bSeaMesh)
	{
		Mesh->SetBoundsScale(1.08f);
	}
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetGenerateOverlapEvents(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetCastShadow(false);
	Mesh->bAffectDistanceFieldLighting = false;
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(&SurfaceMaterial, &Actor);
	if (!Mid)
	{
		OutError = TEXT("terrain-derived water material instance allocation failed");
		Actor.Destroy();
		return false;
	}
	ConfigureSurfaceMid(Mid);
	Mesh->SetMaterial(0, Mid);
	if (bSeaMesh)
	{
		AcSeaSurfaceMesh::AddSpray(*Mesh, *Mid, SurfProximity);
	}
	ComponentCount = 1;
	Staged.SurfaceActor = &Actor;
	Staged.ComponentCount = ComponentCount;
	// Fresh components carry fresh MIDs: forget the previous actor's applied binding so the
	// binding pass gathers and writes the new ones instead of reusing stale-but-live pointers.
	// The surface revision moves too, so the binding pass's stationary fast path (which no
	// longer re-validates every region's MIDs per frame) takes the full pass.
	Staged.AppliedBinding = FAcWaterAppliedSurfaceBinding();
	++StagedSurfaceRevision;
	Staged.RegionBaseZcm = static_cast<float>(BaseZSumCm / static_cast<double>(BaseZCount));
	Staged.RegionBaseZMinCm = static_cast<float>(BaseZMinCm);
	Staged.RegionBaseZMaxCm = static_cast<float>(BaseZMaxCm);
	UE_LOG(LogAcWaterDomain, Verbose,
		TEXT("terrain-derived water landblock=0x%08X vertices=%d triangles=%d base_z=[%d..%d]cm"),
		Binding.BoundLandblock, Positions.Num(), Triangles.Num() / 3, BaseZMinCm, BaseZMaxCm);
	return true;
}

bool UAcWaterDomain::PrepareTiledDedicatedSurface(
	FStagedLandblock& Staged, AActor& Actor, USceneComponent& Root,
	UMaterialInterface& SurfaceMaterial, float Width, float Height,
	bool bSeaMesh, TConstArrayView<uint8> SurfProximity,
	TFunctionRef<void(UMaterialInstanceDynamic*)> ConfigureSurfaceMid, FString& OutError)
{
	const FAcWaterTerrainOwnershipBindingV1& Binding = Staged.OwnershipBinding;
	int64 Cursor = 0;
	int32 ComponentCount = 0;
	double BaseZSumCm = 0.0;
	int64 BaseZCount = 0;
	int32 BaseZMinCm = MAX_int32;
	int32 BaseZMaxCm = MIN_int32;
	for (const FAcWaterTilePayload& Tile : Staged.Plan.Tiles)
	{
		const uint64 TileBytes = Tile.TotalBytes();
		if (Tile.VertexBytes != static_cast<uint64>(Tile.VertexCount) * 32ull ||
			Tile.TriangleBytes != static_cast<uint64>(Tile.TriangleCount) * 16ull ||
			Cursor < 0 || static_cast<uint64>(Cursor) > static_cast<uint64>(Staged.PayloadBytes.Num()) ||
			TileBytes > static_cast<uint64>(Staged.PayloadBytes.Num()) - static_cast<uint64>(Cursor))
		{
			OutError = TEXT("dedicated water staged tile layout is inconsistent");
			Actor.Destroy();
			return false;
		}
		const uint8* VertexRows = Staged.PayloadBytes.GetData() + Cursor;
		const uint8* TriangleRows = VertexRows + Tile.VertexBytes;
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		TArray<bool> HoverVertices;
		TArray<int32> VertexBaseZcm;
		Positions.Reserve(static_cast<int32>(Tile.VertexCount));
		Normals.Reserve(static_cast<int32>(Tile.VertexCount));
		UVs.Reserve(static_cast<int32>(Tile.VertexCount));
		HoverVertices.Reserve(static_cast<int32>(Tile.VertexCount));
		VertexBaseZcm.Reserve(static_cast<int32>(Tile.VertexCount));
		DecodeDedicatedTileVertices(Tile, VertexRows, Binding, Width, Height,
			Positions, Normals, UVs, HoverVertices, VertexBaseZcm);
		TArray<int32> Triangles;
		Triangles.Reserve(static_cast<int32>(Tile.TriangleCount) * 3);
		// The RegionBaseZ stats gate underwater admission (spread <= 2 m) and the wake/rain
		// surface bands (mean +- 4 m), so they must describe the geometry that actually
		// RENDERS: a vertex referenced only by dropped cascade-bridge/hover triangles (worst
		// observed 38 m up a canyon wall) would otherwise inflate the spread and silently
		// disqualify a body whose rendered surface is now flat.
		TArray<bool> KeptVertices;
		KeptVertices.SetNumZeroed(static_cast<int32>(Tile.VertexCount));
		int32 DroppedSteepTriangles = 0;
		if (!FilterAcWaterDedicatedTileTriangles(Tile, TriangleRows, Positions, HoverVertices,
				Triangles, KeptVertices, DroppedSteepTriangles, OutError))
		{
			Actor.Destroy();
			return false;
		}
		for (int32 VertexIndex = 0; VertexIndex < KeptVertices.Num(); ++VertexIndex)
		{
			if (!KeptVertices[VertexIndex])
			{
				continue;
			}
			const int32 BaseZcm = VertexBaseZcm[VertexIndex];
			BaseZSumCm += static_cast<double>(BaseZcm);
			++BaseZCount;
			BaseZMinCm = FMath::Min(BaseZMinCm, BaseZcm);
			BaseZMaxCm = FMath::Max(BaseZMaxCm, BaseZcm);
		}
		if (DroppedSteepTriangles > 0)
		{
			UE_LOG(LogAcWaterDomain, Log,
				TEXT("dedicated water landblock=0x%08X dropped %d cascade-bridge/hover ")
				TEXT("triangle(s) (z-span > 3 m or vertex > 4 m above terrain; offline ")
				TEXT("mesher item)"),
				Binding.BoundLandblock, DroppedSteepTriangles);
		}
		if (Positions.IsEmpty() || (Triangles.IsEmpty() && DroppedSteepTriangles == 0))
		{
			OutError = TEXT("dedicated water tile contains no renderable geometry");
			Actor.Destroy();
			return false;
		}
		if (Triangles.IsEmpty())
		{
			// Every triangle in this tile was a cascade bridge; the mask claims no flat water
			// here, so there is nothing to present. Skip the component, keep the commit.
			Cursor += static_cast<int64>(TileBytes);
			continue;
		}
		if (bSeaMesh)
		{
			AcSeaSurfaceMesh::Subdivide(Positions, Normals, UVs, Triangles, SurfProximity);
		}
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(&Actor);
		Mesh->SetupAttachment(&Root);
		Mesh->SetMobility(EComponentMobility::Static);
		Mesh->RegisterComponent();
		const TArray<FLinearColor> Colors;
		const TArray<FProcMeshTangent> Tangents;
		Mesh->CreateMeshSection_LinearColor(
			0, Positions, Triangles, Normals, UVs, Colors, Tangents,
			false, false);
		if (bSeaMesh)
		{
			Mesh->SetBoundsScale(1.08f);
		}
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		Mesh->bAffectDistanceFieldLighting = false;
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(&SurfaceMaterial, &Actor);
		if (!Mid)
		{
			OutError = TEXT("dedicated water material instance allocation failed");
			Actor.Destroy();
			return false;
		}
		ConfigureSurfaceMid(Mid);
		Mesh->SetMaterial(0, Mid);
		if (bSeaMesh)
		{
			AcSeaSurfaceMesh::AddSpray(*Mesh, *Mid, SurfProximity);
		}
		++ComponentCount;
		Cursor += static_cast<int64>(TileBytes);
	}
	if (Cursor != Staged.PayloadBytes.Num())
	{
		OutError = TEXT("dedicated water payload has trailing bytes after tile decode");
		Actor.Destroy();
		return false;
	}
	Staged.SurfaceActor = &Actor;
	Staged.ComponentCount = ComponentCount;
	// Fresh components carry fresh MIDs (see the terrain-derived branch above).
	Staged.AppliedBinding = FAcWaterAppliedSurfaceBinding();
	++StagedSurfaceRevision;
	Staged.RegionBaseZcm = BaseZCount > 0
		? static_cast<float>(BaseZSumCm / static_cast<double>(BaseZCount)) : 0.0f;
	Staged.RegionBaseZMinCm = BaseZCount > 0 ? static_cast<float>(BaseZMinCm) : 0.0f;
	Staged.RegionBaseZMaxCm = BaseZCount > 0 ? static_cast<float>(BaseZMaxCm) : 0.0f;
	return true;
}

void UAcWaterDomain::DecodeDedicatedTileVertices(
	const FAcWaterTilePayload& Tile, const uint8* VertexRows,
	const FAcWaterTerrainOwnershipBindingV1& Binding, float Width, float Height,
	TArray<FVector>& OutPositions, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUVs,
	TArray<bool>& OutHoverVertices, TArray<int32>& OutVertexBaseZcm) const
{
	for (uint32 VertexIndex = 0; VertexIndex < Tile.VertexCount; ++VertexIndex)
	{
		const uint8* Row = VertexRows + static_cast<uint64>(VertexIndex) * 32ull;
		const int32 Xcm = ReadWaterI32(Row + 8);
		const int32 Ycm = ReadWaterI32(Row + 12);
		const int32 BaseZcm = ReadWaterI32(Row + 20);
		OutVertexBaseZcm.Add(BaseZcm);
		OutPositions.Add(FVector(
			static_cast<float>(Xcm - Binding.MinimumXcm),
			-static_cast<float>(Ycm - Binding.MinimumYcm),
			static_cast<float>(BaseZcm)));
		OutNormals.Add(DecodeWaterNormal(ReadWaterI16(Row + 24), ReadWaterI16(Row + 26)));
		OutUVs.Add(FVector2D(
			static_cast<float>(Xcm - Binding.MinimumXcm) / Width,
			static_cast<float>(Ycm - Binding.MinimumYcm) / Height));
		// Hover guard input (ADR 0041 s5): AC water rests ON the terrain -- classic water
		// IS terrain lying at the water plane, and real depressions run at most ~2 m deep,
		// so a water vertex more than 4 m ABOVE the authored heightfield can only be a
		// reconstruction artifact (an upstream tile meshed out over a bank, whose underside
		// then juts from the hillside as black sawtooth ledges). Fail-open when the terrain
		// record is unavailable.
		float TerrainHeightCm = 0.0f;
		OutHoverVertices.Add(
			Streamer &&
			Streamer->GetTerrainHeightAtAcCm(
				static_cast<double>(Xcm), static_cast<double>(Ycm), TerrainHeightCm) &&
			static_cast<float>(BaseZcm) > TerrainHeightCm + 400.0f);
	}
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
