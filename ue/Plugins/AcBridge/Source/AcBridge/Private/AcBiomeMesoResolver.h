#pragma once

#include "AcBiomeDressingDomain.h" // UAcBiomeDressingDomain::FCommittedBlock, FPendingBlock::FMesoInstance
#include "AcBiomeMesoCullPlanner.h"
#include "AcPresentationFrame.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Misc/Optional.h"
#include "UObject/Object.h"

#include "AcBiomeMesoResolver.generated.h"

// FAcBiomeDynamicBoundsArtifact, FAcCoherentPresentationFrameV1, FAcAnimatedObjectPresentationFrameV1
// and FPresentationSourceEpochV1 come in through AcBiomeDressingDomain.h (which includes the
// presentation-frame and biome-artifact headers). FPresentationSourceEpochV1 is a value member here,
// so it must stay a complete type rather than a forward declaration.

/**
 * Owned "meso" (dynamic medium-scale object) subsystem for UAcBiomeDressingDomain, extracted from
 * the domain god-class. It holds the meso cull planner, the applied-observation set, the forced-hidden
 * landblock ring, and the per-source-epoch meso world/stream generation bookkeeping. It owns no
 * committed blocks or HISM instances: the domain passes its committed-block map in on the calls that
 * touch per-block visibility/registration, exactly as UAcBiomeResponsePresentationResolver does, so
 * block residency and lifecycle stay wholly the domain's.
 *
 * It needs no collaborators, so the domain creates it as a default subobject (like ResponsePresentation)
 * and it is fully usable on a domain that never ran Initialize (the automation tests construct the
 * domain directly).
 */
UCLASS()
class UAcBiomeMesoResolver final : public UObject
{
	GENERATED_BODY()

public:
	/** Drop all per-session meso state (planner, observations, forced-hidden ring, epochs). */
	void ResetMesoState();

	/** Landblock reveal readiness, downgraded to RevealWithMesoHidden while a sync is pending or the
	 *  landblock is in a forced-hidden ring. */
	FAcBiomeMesoCullReadiness GetMesoCullReadiness(uint32 Landblock) const;

	/** On a new presentation source epoch: begin a fresh meso world, drop stale observations, and
	 *  re-register every committed block. No-op when the source epoch is unchanged. */
	void BeginWorldIfSourceChanged(
		const FPresentationSourceEpochV1& SourceEpoch,
		TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks);

	/** Per-frame meso reconciliation. Valid presentation: diff observations into the planner, tick it,
	 *  then apply visibility across the blocks. Invalid: mark sync pending and hide-reconcile only.
	 *  BudgetScale multiplies the per-tick caps while a loading hold covers the world (#4480). */
	void UpdatePresentation(
		bool bPresentationValid,
		const FAcCoherentPresentationFrameV1* Presentation,
		const FAcBiomeDynamicBoundsArtifact* DynamicBounds,
		TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks,
		double BudgetScale);

	/** Register a committed block's meso placements with the planner (assigns its stream generation and
	 *  clears its pending flag on success). Called by the domain when a block finishes staging, and
	 *  internally during a world-epoch change. */
	bool RegisterCommittedBlock(uint32 Landblock, UAcBiomeDressingDomain::FCommittedBlock& Block);

	/** Release a destroyed block's planner registration for the active meso world. */
	void StreamOutLandblock(uint32 Landblock, uint64 StreamGeneration);

	/** The active meso world epoch (part of the domain's rendition-continuity fingerprint). */
	uint64 GetActiveWorldEpoch() const { return ActiveMesoWorldEpoch; }

	/** Count of landblocks registered with the planner (harness introspection). */
	int32 GetRegisteredLandblockCount() const { return MesoCullPlanner.GetRegisteredLandblockCount(); }

private:
	/** One observed dynamic object and how it maps onto the planner (or why it forces a hide). */
	struct FObservedMesoObject
	{
		TOptional<FAcBiomeMesoObjectInput> PlannerInput;
		uint64 ObjectEpoch = 0;
		uint32 ForcedHiddenLandblock = 0;
		bool bPlayerLocal = false;
		bool bForceAllMesoHidden = false;
		bool bPlannerRejected = false;
	};

	bool BuildMesoObjectObservation(
		const FAcAnimatedObjectPresentationFrameV1& Published,
		uint32 PlayerGuid, uint32 PlayerLandblock,
		const FAcBiomeDynamicBoundsArtifact* DynamicBounds,
		FObservedMesoObject& OutObservation) const;
	void SynchronizeMesoObjects(
		const FAcCoherentPresentationFrameV1& Presentation,
		const FAcBiomeDynamicBoundsArtifact* DynamicBounds);
	void UpdateMesoVisibility(
		uint32 PlayerLandblock, TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks);
	static void SetMesoVisible(UAcBiomeDressingDomain::FCommittedBlock& Block, bool bVisible);

	FAcBiomeMesoCullPlanner MesoCullPlanner;
	/** This tick's UpdatePresentation BudgetScale, read by the per-tick caps. */
	double BudgetScale = 1.0;
	TMap<uint32, FObservedMesoObject> AppliedMesoObjects;
	TSet<uint32> ForcedMesoHiddenLandblocks;
	FPresentationSourceEpochV1 ActiveMesoSourceEpoch;
	uint64 ActiveMesoWorldEpoch = 0;
	uint64 NextMesoWorldEpoch = 1;
	uint64 NextMesoStreamGeneration = 1;
	uint32 LastMesoRegistrationAttemptLandblock = 0;
	bool bMesoObjectSyncPending = false;
};
