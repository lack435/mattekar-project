#pragma once

#include "AcBiomeDressingDomain.h"
#include "AcBiomeRestingPress.h"
#include "AcBiomeSurfaceResponse.h"
#include "AcEnvironmentSpatialService.h"
#include "MattekarPlayerSettings.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcBiomeResponsePresentationResolver.generated.h"

class UAcAssetLibrary;
class UAcBiomeMotionResolver;
class UAcEnvironmentInteractionDomain;
class UAcObjectMirror;
class UAcSurfaceResponseDomain;
class UAcWorldStreamer;
class UWorld;

/**
 * Owned surface-response presentation path for UAcBiomeDressingDomain. It holds the ADR 0029
 * response state -- the surface-response registry, the bounded deformation field, the response
 * artifact identity, the environment contact-demand lease, and the streamed spatial registrations
 * -- and drives per-frame history/spatial reconciliation plus the biome-motion drivers derived from
 * the deformation field. It owns no committed blocks or mesh instances: the domain passes the
 * committed-block map (whose per-group response handles this resolver stamps) in on every call, so
 * block residency and lifecycle stay wholly the domain's.
 */
UCLASS()
class UAcBiomeResponsePresentationResolver final : public UObject
{
	GENERATED_BODY()

public:
	/** Captures the domain-owned collaborators this resolver delegates to. */
	void Initialize(
		UAcSurfaceResponseDomain* InSurfaceResponse,
		UAcEnvironmentInteractionDomain* InEnvironmentInteraction,
		UAcBiomeMotionResolver* InMotionResolver,
		UAcWorldStreamer* InStreamer,
		UAcAssetLibrary* InAssets,
		const UAcObjectMirror* InObjectMirror);

	/** Drops the collaborator references. The domain calls this once its own teardown has run. */
	void Shutdown();

	/** Publishes the committed artifact's response identity so registration can proceed. */
	void BeginArtifact(const FAcBiomeArtifactGenerationV2& Generation);

	/** The live response artifact identity; the domain retains and reapplies it across a bridge loss. */
	FAcBiomeArtifactGenerationV2 GetResponseArtifactGeneration() const
	{
		return ResponseArtifactGeneration;
	}

	/** Drops the response artifact identity without the full world reset (candidate cleared). */
	void ClearResponseArtifact() { ResponseArtifactGeneration = {}; }

	/** Registers a newly staged block's HISM groups with the surface-response registry. */
	bool RegisterResponseGroups(
		uint32 Landblock, const UAcBiomeDressingDomain::FPendingBlock& Pending,
		UAcBiomeDressingDomain::FCommittedBlock& Block, FString& OutError);

	/** Re-registers any response/spatial handles dropped by an environment generation change. */
	void RefreshResponseRegistrations(
		TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks);

	/** Advances bounded snow-history custom data across the resident blocks for this tick. */
	void AdvanceResponseHistory(
		TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks, float Dt);

	/** Per-frame response reconciliation: registrations, motion bindings, deformation, history. */
	void UpdateResponsePresentation(
		TMap<uint32, UAcBiomeDressingDomain::FCommittedBlock>& Blocks, UWorld* World, float Dt,
		const FAcBiomeDressingArtifact* Artifact, EAcBiomeDressingQuality Quality);

	/** Releases a destroyed block's response and spatial registrations. */
	void UnregisterResponseGroups(UAcBiomeDressingDomain::FCommittedBlock& Block);

	/**
	 * Tears down the world's response state; bResetHistory also drops the artifact identity. The
	 * certified motion set is not touched: it derives from the artifact, so the domain that owns
	 * the artifact resets or keeps it.
	 */
	void ReleaseResponsePresentation(bool bResetHistory, UWorld* World);

	const FAcBiomeSurfaceResponseStatusV1& GetSurfaceResponseStatus() const
	{
		return SurfaceResponseRegistry.GetStatus();
	}
	int32 GetDeformationStampCount() const { return DeformationField.GetStampCount(); }
	uint64 GetDeformationFieldEpoch() const { return DeformationField.GetFieldEpoch(); }
	bool IsDeformationReducedMotion() const { return DeformationField.IsReducedMotion(); }
	bool HasContactDemand() const { return ContactDemandLease.IsValid(); }
#if WITH_DEV_AUTOMATION_TESTS
	FAcBiomeSurfaceResponseRegistryV1& GetSurfaceResponseRegistryForTesting()
	{
		return SurfaceResponseRegistry;
	}
#endif

private:
	void UpdateContactDemand(bool bActive, bool bReducedMotion);
	void DrainPendingSpatialUnregisters();
	void RefreshOriginalMotionBindings(
		const FAcBiomeDressingArtifact* Artifact, EAcBiomeDressingQuality Quality);
	void ReleaseOriginalMotionBindings();
	void WriteBiomeMotionDrivers(UWorld* World);
	friend class FAcBiomeWindCellTest;
	static uint64 MakeResponseGroupKey(
		uint32 Landblock, const UAcBiomeDressingDomain::FGroupPlan& Group);

	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeMotionResolver> MotionResolver = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;

	/** Source of the resting-object footprints the ground cover bends around (#2827). */
	UPROPERTY(Transient)
	TObjectPtr<const UAcObjectMirror> ObjectMirror = nullptr;

	FAcBiomeSurfaceResponseRegistryV1 SurfaceResponseRegistry;
	FAcBiomeDeformationFieldV1 DeformationField;
	FAcBiomeRestingPressV1 RestingPress;
	/** Characters moving through the grass part it through the same press (#2833). */
	FAcBiomeCharacterPassV1 CharacterPass;
	FAcBiomeArtifactGenerationV2 ResponseArtifactGeneration;
	FEnvironmentContactDemandLeaseV1 ContactDemandLease;
	TArray<FAcEnvironmentSpatialRegistrationHandleV1> PendingSpatialUnregisters;
	uint64 LastResponseEnvironmentGeneration = 0;
	int64 LastResponsePresentationGeneration = 0;
	uint32 ResponseHistoryLandblockCursor = 0;
	uint64 NextResponseStreamGeneration = 1;
};
