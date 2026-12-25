// Static-placement snow history and the P2C static spatial-registration reconciliation against
// the shared environment spatial service. UAcSurfaceResponseDomain is declared once in the
// public header and implemented across several translation units. Pure code motion split out
// of AcSurfaceResponseSnow.cpp -- behavior is unchanged.

#include "AcSurfaceResponseDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcSeasonDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include "AcSurfaceResponseInternal.h"

namespace
{
	constexpr int32 MaxStaticRecords = static_cast<int32>(UAcSurfaceResponseDomain::MaxStaticSpatialPlacements);
	// P6C reference profiling showed 256 material-history updates every frame consumed 0.45 ms
	// in a populated town. A 64-record slice keeps the history bounded and convergent while
	// leaving the surface domain below its 0.25 ms game-thread budget.
	constexpr int32 MaxStaticUpdatesPerTick = 64;

	const FName LegacyStaticSnowOwner(TEXT("LegacyStaticSnow"));

	uint64 StaticSpatialAdmissionOrder(uint64 Key)
	{
		// SplitMix64 finalizer: deterministic dispersion prevents a placement-cap prefix from
		// becoming a fixed low-landblock (north/west) seam.
		Key ^= Key >> 30;
		Key *= 0xbf58476d1ce4e5b9ull;
		Key ^= Key >> 27;
		Key *= 0x94d049bb133111ebull;
		return Key ^ (Key >> 31);
	}
}

void UAcSurfaceResponseDomain::UpdateStaticSnowHistory()
{
	if (!Streamer || !Assets) { return; }
	RefreshStaticSnowBindings();
	MaintainStaticSnowHistory();
	if (BoundStaticSnowPlacements.IsEmpty()) { return; }

	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcSurface_UpdateStaticHistory);
	const int32 UpdateCount = FMath::Min(MaxStaticUpdatesPerTick,
		BoundStaticSnowPlacements.Num());
	const float WinterWeight = Season ? Season->GetWinterWeight() : 0.0f;
	for (int32 Offset = 0; Offset < UpdateCount; ++Offset)
	{
		const int32 Index = (StaticUpdateCursor + Offset) % BoundStaticSnowPlacements.Num();
		const FAcStaticSnowPlacementSample& Placement = BoundStaticSnowPlacements[Index];
		// A placement with no roof slab still rests under the season's cover between snowfalls.
		const float RestingFloor = WinterWeight * Placement.WinterRestingFloor;
		FAcStaticSnowHistory* Record = StaticSnowHistory.Find(Placement.Key);
		if (!IsStaticSpatialPlacementAdmitted(Placement))
		{
			// Left out by the placement budget: follow the live SnowCover rather than wear the last
			// history it was given for good (#9184). While registrations are still arriving it only
			// waits its turn and keeps what it shows. One resting under the season's cover is given the live
			// cover as a value, since the live mode has no floor.
			const bool bRests = RestingFloor > 0.0f;
			if (!bStaticSpatialReconcilePending && Streamer->SetStaticSurfaceSnowHistory(
				Placement.LandblockWord, Placement.PlacementId,
				bRests ? AcSurfaceMath::StaticSnowHistory(SnowCoverDepth, RestingFloor) : 0.0f, bRests ? 2 : 1) && Record)
			{
				Record->Published = -1.0f;
			}
			continue;
		}
		if (!Record)
		{
			while (StaticSnowHistory.Num() >= MaxStaticRecords &&
				StaticInactiveHead < StaticInactiveQueue.Num())
			{
				const uint64 Candidate = StaticInactiveQueue[StaticInactiveHead++];
				const FAcStaticSnowHistory* Existing = StaticSnowHistory.Find(Candidate);
				if (Existing && !Existing->bBound) { StaticSnowHistory.Remove(Candidate); }
			}
			if (StaticSnowHistory.Num() >= MaxStaticRecords) { continue; }
			FAcStaticSnowHistory NewRecord;
			NewRecord.DepthM = SampleDrawnTerrainSnowDepth(
				Placement.LandblockWord, Placement.AcLocalOrigin);
			if (Placement.ShoreSite)
			{
				NewRecord.DepthM = FMath::Max(NewRecord.DepthM, SampleDrawnTerrainSnowDepth(
					Placement.ShoreSite->LandblockWord, Placement.ShoreSite->AcLocalOrigin));
			}
			NewRecord.DepthM *= Placement.OrientationRetention * Placement.ResponseRetention;
			NewRecord.TotalIntegral = TerrainSnowTotalIntegral;
			NewRecord.FallIntegral = TerrainSnowFallIntegral;
			NewRecord.DryIntegral = TerrainSnowDryIntegral;
			NewRecord.LastSeenIntegral = TerrainSnowTotalIntegral;
			NewRecord.bBound = true;
			Record = &StaticSnowHistory.Add(Placement.Key, NewRecord);
		}

		const float SettlementGate = ResolveStaticSnowGate(Placement);
		Record->DepthM = AcSurfaceMath::AdvanceSnowDepthIntegrals(Record->DepthM, SettlementGate,
			TerrainSnowTotalIntegral - Record->TotalIntegral,
			TerrainSnowFallIntegral - Record->FallIntegral,
			TerrainSnowDryIntegral - Record->DryIntegral);
		Record->TotalIntegral = TerrainSnowTotalIntegral;
		Record->FallIntegral = TerrainSnowFallIntegral;
		Record->DryIntegral = TerrainSnowDryIntegral;
		Record->LastSeenIntegral = TerrainSnowTotalIntegral;
		Record->bBound = true;
		const float Normalized = AcSurfaceMath::StaticSnowHistory(Record->DepthM, RestingFloor);
		if (!FMath::IsNearlyEqual(Record->Published, Normalized, 1.0f / 255.0f) &&
			Streamer->SetStaticSurfaceSnowHistory(Placement.LandblockWord,
				Placement.PlacementId, Normalized, 2))
		{
			Record->Published = Normalized;
		}
	}
	StaticUpdateCursor = (StaticUpdateCursor + UpdateCount) % BoundStaticSnowPlacements.Num();
}

void UAcSurfaceResponseDomain::RefreshStaticSnowBindings()
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcSurface_RefreshStaticBindings);
	TArray<FAcStaticSnowPlacementSample> Upserts;
	TArray<uint64> RemovedKeys;
	bool bFullSnapshot = false;
	if (Streamer->GetStaticSurfaceSnowPlacementChanges(
		StaticBindingsRevision, bFullSnapshot, Upserts, RemovedKeys))
	{
		auto MarkBound = [this](uint64 Key)
		{
			if (FAcStaticSnowHistory* Record = StaticSnowHistory.Find(Key))
			{
				if (!Record->bBound)
				{
					Record->TotalIntegral = TerrainSnowTotalIntegral;
					Record->FallIntegral = TerrainSnowFallIntegral;
					Record->DryIntegral = TerrainSnowDryIntegral;
				}
				Record->bBound = true;
				// A placement that streamed back in has a new binding that wears nothing yet.
				Record->Published = -1.0f;
			}
		};
		auto MarkUnbound = [this](uint64 Key)
		{
			if (FAcStaticSnowHistory* Record = StaticSnowHistory.Find(Key))
			{
				Record->TotalIntegral = TerrainSnowTotalIntegral;
				Record->FallIntegral = TerrainSnowFallIntegral;
				Record->DryIntegral = TerrainSnowDryIntegral;
				Record->bBound = false;
				Record->LastSeenIntegral = TerrainSnowTotalIntegral;
				StaticInactiveQueue.Add(Key);
			}
		};

		if (bFullSnapshot)
		{
			TSet<uint64> NewKeys;
			NewKeys.Reserve(Upserts.Num());
			for (const FAcStaticSnowPlacementSample& Placement : Upserts)
			{
				NewKeys.Add(Placement.Key);
				MarkBound(Placement.Key);
			}
			for (const uint64 Key : BoundStaticSnowKeys)
			{
				if (!NewKeys.Contains(Key)) { MarkUnbound(Key); }
			}
			BoundStaticSnowPlacements = MoveTemp(Upserts);
			BoundStaticSnowKeys = MoveTemp(NewKeys);
			BoundStaticSnowPlacementIndices.Reset();
			BoundStaticSnowPlacementIndices.Reserve(BoundStaticSnowPlacements.Num());
			for (int32 Index = 0; Index < BoundStaticSnowPlacements.Num(); ++Index)
			{
				BoundStaticSnowPlacementIndices.Add(BoundStaticSnowPlacements[Index].Key, Index);
			}
			StaticSpatialDesiredBindingsRevision = 0;
			RebuildStaticSpatialDesiredRegistrations();
		}
		else
		{
			for (const uint64 Key : RemovedKeys)
			{
				const int32* FoundIndex = BoundStaticSnowPlacementIndices.Find(Key);
				if (!FoundIndex) { continue; }
				const int32 Index = *FoundIndex;
				RemoveStaticSpatialDesiredPlacement(BoundStaticSnowPlacements[Index]);
				const int32 LastIndex = BoundStaticSnowPlacements.Num() - 1;
				if (Index != LastIndex)
				{
					BoundStaticSnowPlacements[Index] = MoveTemp(BoundStaticSnowPlacements[LastIndex]);
					BoundStaticSnowPlacementIndices.FindChecked(
						BoundStaticSnowPlacements[Index].Key) = Index;
				}
				BoundStaticSnowPlacements.Pop(EAllowShrinking::No);
				BoundStaticSnowPlacementIndices.Remove(Key);
				BoundStaticSnowKeys.Remove(Key);
				MarkUnbound(Key);
			}
			for (const FAcStaticSnowPlacementSample& Placement : Upserts)
			{
				if (const int32* FoundIndex = BoundStaticSnowPlacementIndices.Find(Placement.Key))
				{
					RemoveStaticSpatialDesiredPlacement(BoundStaticSnowPlacements[*FoundIndex]);
					BoundStaticSnowPlacements[*FoundIndex] = Placement;
				}
				else
				{
					const int32 Index = BoundStaticSnowPlacements.Add(Placement);
					BoundStaticSnowPlacementIndices.Add(Placement.Key, Index);
					BoundStaticSnowKeys.Add(Placement.Key);
				}
				AddStaticSpatialDesiredPlacement(Placement);
				MarkBound(Placement.Key);
			}
			StaticSpatialDesiredBindingsRevision = StaticBindingsRevision;
		}
		StaticSnowGateCache.Reset();
		bStaticSpatialReconcilePending = true;
		StaticUpdateCursor = BoundStaticSnowPlacements.IsEmpty()
			? 0 : StaticUpdateCursor % BoundStaticSnowPlacements.Num();
	}
	// Consume the still-open prior publication window so newly streamed legacy scenery can
	// preserve its existing same-tick history update. PublishEnvironmentState reconciles again
	// after opening the next window, replacing these handles if its generation changed.
	ReconcileStaticSpatialRegistrations();
}

void UAcSurfaceResponseDomain::RebuildStaticSpatialDesiredRegistrations()
{
	if (StaticSpatialDesiredBindingsRevision == StaticBindingsRevision) { return; }
	StaticSpatialDesiredRegistrations.Reset();
	StaticSpatialDesiredGroupReferences.Reset();
	for (const FAcStaticSnowPlacementSample& Placement : BoundStaticSnowPlacements)
	{
		AddStaticSpatialDesiredPlacement(Placement);
	}
	StaticSpatialDesiredBindingsRevision = StaticBindingsRevision;
}

void UAcSurfaceResponseDomain::AddStaticSpatialDesiredPlacement(
	const FAcStaticSnowPlacementSample& Placement)
{
	if (Placement.StableGroupKey == 0 || Placement.StreamGeneration == 0 ||
		Placement.GroupPlacementCount == 0)
	{
		return;
	}
	uint32& References = StaticSpatialDesiredGroupReferences.FindOrAdd(Placement.StableGroupKey);
	++References;
	FAcEnvironmentSpatialRegistrationV1& Registration =
		StaticSpatialDesiredRegistrations.FindOrAdd(Placement.StableGroupKey);
	Registration.OwnerId = LegacyStaticSnowOwner;
	Registration.StableGroupKey = Placement.StableGroupKey;
	Registration.LandblockWord = Placement.LandblockWord;
	Registration.PlacementCount = Placement.GroupPlacementCount;
	Registration.StreamGeneration = Placement.StreamGeneration;
	Registration.Kind = Placement.SpatialKind == EAcStaticSnowSpatialKindV1::HismGroup
		? EAcEnvironmentSpatialPlacementKindV1::HismGroup
		: EAcEnvironmentSpatialPlacementKindV1::StaticComponent;
	Registration.ResponseClass = EAcEnvironmentSpatialResponseClassV1::PlacementHistory;
}

void UAcSurfaceResponseDomain::RemoveStaticSpatialDesiredPlacement(
	const FAcStaticSnowPlacementSample& Placement)
{
	uint32* References = StaticSpatialDesiredGroupReferences.Find(Placement.StableGroupKey);
	if (!References) { return; }
	if (*References > 1)
	{
		--*References;
		return;
	}
	StaticSpatialDesiredGroupReferences.Remove(Placement.StableGroupKey);
	StaticSpatialDesiredRegistrations.Remove(Placement.StableGroupKey);
}

void UAcSurfaceResponseDomain::ReconcileStaticSpatialRegistrations()
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcSurface_ReconcileStaticBindings);
	const FAcEnvironmentSpatialServiceStatusV1& Status =
		EnvironmentSpatialService.GetStatus();
	if (StaticSpatialServiceGeneration != Status.ServiceGeneration)
	{
		StaticSpatialRegistrationHandles.Reset();
		ActiveStaticSpatialGroupKeys.Reset();
		StaticSpatialServiceGeneration = Status.ServiceGeneration;
		bStaticSpatialReconcilePending = true;
	}
	RebuildStaticSpatialDesiredRegistrations();
	if (!Status.bAvailable) { return; }
	if (!bStaticSpatialReconcilePending &&
		StaticSpatialReconciledBindingsRevision == StaticBindingsRevision)
	{
		return;
	}
	bool bRetryNeeded = false;
	auto RecordRejection = [&](const FAcEnvironmentSpatialServiceStatusV1& Before,
		uint64 GroupKey) -> bool
	{
		const FAcEnvironmentSpatialServiceStatusV1& After =
			EnvironmentSpatialService.GetStatus();
		const bool bMutationBudget = After.MutationBudgetRejectCount >
			Before.MutationBudgetRejectCount;
		bRetryNeeded |= bMutationBudget;
		++StaticSpatialRejectionCount;
		if ((StaticSpatialRejectionCount & (StaticSpatialRejectionCount - 1)) == 0)
		{
			const TCHAR* Reason = bMutationBudget ? TEXT("mutation-budget")
				: (After.RegistrationCapRejectCount > Before.RegistrationCapRejectCount
					? TEXT("placement-cap")
					: (After.IdentityConflictRejectCount > Before.IdentityConflictRejectCount
						? TEXT("identity-conflict") : TEXT("invalid-or-stale")));
			UE_LOG(LogAcWeather, Warning,
				TEXT("AC surface spatial registration rejected (%s): group=0x%016llX "
					"registered=%u placements=%u rejection=%llu"),
				Reason, GroupKey, After.RegisteredGroupCount,
				After.RegisteredPlacementCount, StaticSpatialRejectionCount);
		}
		return bMutationBudget;
	};

	TArray<uint64> ExistingKeys;
	StaticSpatialRegistrationHandles.GetKeys(ExistingKeys);
	ExistingKeys.Sort();
	for (const uint64 GroupKey : ExistingKeys)
	{
		if (StaticSpatialDesiredRegistrations.Contains(GroupKey)) { continue; }
		if (EnvironmentSpatialService.GetStatus().MutationsThisFrame >=
			FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame)
		{
			bRetryNeeded = true;
			break;
		}
		const FAcEnvironmentSpatialRegistrationHandleV1 Handle =
			StaticSpatialRegistrationHandles.FindRef(GroupKey);
		const FAcEnvironmentSpatialServiceStatusV1 Before = Status;
		if (EnvironmentSpatialService.Unregister(Handle))
		{
			StaticSpatialRegistrationHandles.Remove(GroupKey);
		}
		else
		{
			const bool bRetryThisHandle = RecordRejection(Before, GroupKey);
			// A non-budget rejection means the service no longer recognizes this exact serial:
			// its record is gone or a newer registration superseded it. Retrying this stale
			// handle cannot release the current record and would strand the pending loop.
			if (!bRetryThisHandle) { StaticSpatialRegistrationHandles.Remove(GroupKey); }
		}
	}

	ActiveStaticSpatialGroupKeys.Reset();
	TArray<uint64> DesiredKeys;
	StaticSpatialDesiredRegistrations.GetKeys(DesiredKeys);
	DesiredKeys.Sort([](uint64 Left, uint64 Right)
	{
		const uint64 LeftOrder = StaticSpatialAdmissionOrder(Left);
		const uint64 RightOrder = StaticSpatialAdmissionOrder(Right);
		return LeftOrder == RightOrder ? Left < Right : LeftOrder < RightOrder;
	});
	uint64 ReconcileCapOmissionCount = 0;
	uint64 ReconcileCapOmittedPlacementCount = 0;
	uint32 SelectedStaticPlacementCount = 0;
	for (const uint64 GroupKey : DesiredKeys)
	{
		FAcEnvironmentSpatialRegistrationV1 Registration =
			StaticSpatialDesiredRegistrations.FindChecked(GroupKey);
		Registration.PresentationGeneration = Status.PresentationGeneration;
		Registration.EnvironmentStateGeneration = Status.EnvironmentStateGeneration;
		// Preserve the P2C exact static-placement budget while the shared service reserves a
		// second bounded half for remastered populations owned by later domains. Selection
		// remains the same stable hashed prefix used before the shared cap was enlarged.
		if (SelectedStaticPlacementCount > MaxStaticSpatialPlacements ||
			Registration.PlacementCount >
				MaxStaticSpatialPlacements - SelectedStaticPlacementCount)
		{
			++ReconcileCapOmissionCount;
			ReconcileCapOmittedPlacementCount += Registration.PlacementCount;
			continue;
		}
		SelectedStaticPlacementCount += Registration.PlacementCount;
		const FAcEnvironmentSpatialRegistrationHandleV1* Existing =
			StaticSpatialRegistrationHandles.Find(GroupKey);
		if (Existing && Existing->StreamGeneration == Registration.StreamGeneration)
		{
			ActiveStaticSpatialGroupKeys.Add(GroupKey);
			continue;
		}
		// The bounded shared-service cap is an intentional admission bound, not a failed
		// registration. DesiredKeys has a stable order, so omit new groups that do not fit
		// instead of submitting them only to generate thousands of expected cap rejections.
		// Let replacements reach Register: it accounts for the old group's placement charge
		// before deciding whether the newer stream generation fits.
		if (Existing == nullptr &&
			!EnvironmentSpatialService.WouldAdmitNewGroup(Registration.PlacementCount))
		{
			++ReconcileCapOmissionCount;
			ReconcileCapOmittedPlacementCount += Registration.PlacementCount;
			continue;
		}
		// Reconciliation is intentionally incremental. Once another registration or removal
		// consumes the frame's last mutation, keep scanning existing matches so their history
		// remains active, but defer every remaining mutation instead of submitting a burst of
		// requests that the service must reject one by one.
		if (EnvironmentSpatialService.GetStatus().MutationsThisFrame >=
			FAcEnvironmentSpatialServiceV1::MaxMutationsPerFrame)
		{
			bRetryNeeded = true;
			continue;
		}
		FAcEnvironmentSpatialRegistrationHandleV1 Handle;
		const FAcEnvironmentSpatialServiceStatusV1 Before = Status;
		if (EnvironmentSpatialService.Register(Registration, Handle))
		{
			StaticSpatialRegistrationHandles.Add(GroupKey, Handle);
			ActiveStaticSpatialGroupKeys.Add(GroupKey);
		}
		else
		{
			RecordRejection(Before, GroupKey);
		}
	}
	// A budget-limited pass is only an intermediate view: stale registrations may still own
	// placement capacity and later desired groups have not had their turn yet. Publish cap
	// diagnostics only from the converged pass so retries do not multiply the same omissions.
	if (ReconcileCapOmissionCount != 0 && !bRetryNeeded)
	{
		StaticSpatialCapOmissionCount += ReconcileCapOmissionCount;
		StaticSpatialCapOmittedPlacementCount += ReconcileCapOmittedPlacementCount;
		const uint32 LogBucket = FMath::FloorLog2_64(StaticSpatialCapOmissionCount) + 1u;
		if (LogBucket > StaticSpatialCapOmissionLogBucket)
		{
			StaticSpatialCapOmissionLogBucket = LogBucket;
			// Real omitted content when the placement budget is full. Already power-of-2
			// bucketed on the omission count, so it stays at Display (default-visible)
			// without flooding -- capacity exhaustion should not be silent.
			UE_LOG(LogAcWeather, Display,
				TEXT("AC surface spatial admission capped: omitted_groups=%llu "
					"omitted_placements=%llu registered=%u placements=%u "
					"total_omitted_groups=%llu total_omitted_placements=%llu"),
				ReconcileCapOmissionCount, ReconcileCapOmittedPlacementCount,
				Status.RegisteredGroupCount, Status.RegisteredPlacementCount,
				StaticSpatialCapOmissionCount, StaticSpatialCapOmittedPlacementCount);
		}
	}
	StaticSpatialReconciledBindingsRevision = StaticBindingsRevision;
	bStaticSpatialReconcilePending = bRetryNeeded;
}

bool UAcSurfaceResponseDomain::IsStaticSpatialPlacementAdmitted(
	const FAcStaticSnowPlacementSample& Placement) const
{
	return ActiveStaticSpatialGroupKeys.Contains(Placement.StableGroupKey);
}

float UAcSurfaceResponseDomain::ResolveStaticSnowGate(
	const FAcStaticSnowPlacementSample& Placement)
{
	float Gate = SampleHistorySnowGate(
		Placement.LandblockWord, Placement.AcLocalOrigin);
	if (Placement.ShoreSite)
	{
		// Water takes no snow, but a deck above it does (#9285).
		Gate = FMath::Max(Gate, SampleHistorySnowGate(
			Placement.ShoreSite->LandblockWord, Placement.ShoreSite->AcLocalOrigin));
	}
	return AcSurfaceMath::Clamp01(Gate * Placement.OrientationRetention *
		Placement.ResponseRetention);
}

void UAcSurfaceResponseDomain::MaintainStaticSnowHistory()
{
	int32 Checked = 0;
	while (StaticInactiveHead < StaticInactiveQueue.Num() &&
		Checked++ < AcSurfaceResponsePrivate::MaxHistoryExpirationsPerTick)
	{
		const uint64 Key = StaticInactiveQueue[StaticInactiveHead];
		const FAcStaticSnowHistory* Record = StaticSnowHistory.Find(Key);
		if (!Record || Record->bBound)
		{
			++StaticInactiveHead;
			continue;
		}
		if (TerrainSnowTotalIntegral - Record->LastSeenIntegral <
			AcSurfaceResponsePrivate::InactiveHistoryHorizonSeconds)
		{
			break;
		}
		StaticSnowHistory.Remove(Key);
		++StaticInactiveHead;
	}
	if (StaticInactiveHead > 1024 && StaticInactiveHead * 2 > StaticInactiveQueue.Num())
	{
		StaticInactiveQueue.RemoveAt(0, StaticInactiveHead, EAllowShrinking::No);
		StaticInactiveHead = 0;
	}
}

void UAcSurfaceResponseDomain::RebaseStaticSnowHistoryIntegrals()
{
	for (TPair<uint64, FAcStaticSnowHistory>& Pair : StaticSnowHistory)
	{
		Pair.Value.TotalIntegral = TerrainSnowTotalIntegral;
		Pair.Value.FallIntegral = TerrainSnowFallIntegral;
		Pair.Value.DryIntegral = TerrainSnowDryIntegral;
	}
}
