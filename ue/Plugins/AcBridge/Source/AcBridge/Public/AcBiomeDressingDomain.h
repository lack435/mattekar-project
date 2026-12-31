#pragma once

#include "AcBiomeDressingArtifact.h"
#include "AcBiomeCompactCoverageArtifact.h"
#include "AcBiomeFamilyDressingArtifact.h"
#include "AcBiomeGroundFields.h"
#include "AcBiomeMesoCullPlanner.h"
#include "AcBiomeSurfaceResponse.h"
#include "AcCharacterSceneClearing.h"
#include "AcDomain.h"
#include "AcEnvironmentSpatialService.h"
#include "AcPresentationFrame.h"
#include "AcWorldStreamerTypes.h"
#include "MattekarPlayerSettings.h"
#include "Containers/Set.h"
#include "Containers/Queue.h"
#include "Async/Future.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Templates/PimplPtr.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectPtr.h"
#include "Util/AcPresentationAssetLoad.h"

#include "AcBiomeDressingDomain.generated.h"

class AActor;
class UAcAssetLibrary;
class UAcWorldStreamer;
class FAcTownWearArtifact;
class FAcBiomeRenditionParticipant;
class FAcBiomeRuntimeMeshPins;
class FAcTerrainGroundCoverage;
class UAcRuntimeContentCacheDomain;
struct FStreamableManager;
class IMattekarRenditionParticipant;
class UAcBiomeProfileAsset;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UMattekarRenditionSubsystem;
class UAcEnvironmentInteractionDomain;
class UAcSurfaceResponseDomain;
class UStaticMesh;
class UAcBiomeMotionResolver;
class UAcBiomeResponsePresentationResolver;
class UAcBiomeMesoResolver;

/** One already-resolved species payload supplied by the rendition/provider owner. */
USTRUCT()
struct FAcBiomeSpeciesBinding
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FString SpeciesKey;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> Mesh = nullptr;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> AlternateMeshes;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material = nullptr;

	UPROPERTY(Transient)
	FString MeshCandidateIdentity;

	UPROPERTY(Transient)
	FString MaterialCandidateIdentity;

	UPROPERTY(Transient)
	FString LodPolicy;

	UPROPERTY(Transient)
	bool bCastShadow = false;

	/** Explicitly absent from this provider's composition; never a missing-mesh fallback. */
	UPROPERTY(Transient)
	bool bOmitted = false;
};

/**
 * ADR 0030 added-dressing owner. It consumes a validated immutable ACBX/ACBD pair plus
 * resolved species assets, stages hidden HISM components over bounded ticks, and reveals
 * only a complete landblock. P3 also owns the added-HISM response handles and bounded
 * deformation field while consuming immutable ADR 0029 weather/contact publications.
 *
 * Registered after SurfaceResponse and before Audio. Until ADR 0028 installs a prepared
 * candidate the domain is a bounded no-op. Its one loose runtime dependency, ACBO v1,
 * is resolved through the ADR 0028 bootstrap's exact artifact table.
 */
UCLASS()
class ACBRIDGE_API UAcBiomeDressingDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcBiomeDressingDomain();
	~UAcBiomeDressingDomain() override;

	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }
	void OnWorldPresentationHibernated() override;
	/** Cancels pending async asset handles and block plans before PIE FlushAsyncLoading (#7359). */
	void CancelPendingLoadsForTeardown();
	/** Destroys any committed blocks outside the current wanted set that were held behind portal cover (#9947). */
	void FlushDepartedBlocks();

	/** Game-thread legacy/provider commit seam. Standalone ACBD objects cannot bypass paired validation. */
	bool CommitPreparedArtifact(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, FString& OutError);
	bool CommitPreparedArtifact(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, FString& OutError);
	bool CommitPreparedArtifact(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, const FString& InProviderCandidateIdentity, FString& OutError);
	bool CommitPreparedArtifact(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
		const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& InCompactCoverage,
		const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& InFamilyDressing,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, const FString& InProviderCandidateIdentity, FString& OutError);
	/**
	 * ADR 0049: the ground-cover fields the planner samples (null: every channel neutral).
	 * Resident blocks re-stream so they pick up the new fields.
	 */
	void SetGroundFields(TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> InGroundFields);
	/**
	 * ADR 0049 authoring loop (`ac.biome.ReloadGroundFields`): reopen the world tiers this
	 * provider committed from their shipped directories (a region re-bake rewrites chunks in
	 * place), take the given fields, and re-stream every resident block.
	 */
	void ReloadGroundCoverForAuthoring(TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> InGroundFields);
	/** Fallible provider validation performed during Prepare; Commit only publishes this state. */
	bool ValidatePreparedArtifact(
		const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& InArtifacts,
		const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, FString& OutError) const;

	/** Every block wanted near the player, or near a place of a character scene, shows its ground cover. */
	bool IsSettled() const;

	int32 GetCommittedLandblockCount() const;
	int32 GetCommittedComponentCount() const { return CommittedComponentCount; }
	int32 GetCommittedInstanceCount() const { return CommittedInstanceCount; }
	const FAcBiomeSurfaceResponseStatusV1& GetSurfaceResponseStatus() const;
	FAcEnvironmentSpatialServiceStatusV1 GetEnvironmentSpatialServiceStatus() const;
	int32 GetDeformationStampCount() const;
	uint64 GetDeformationFieldEpoch() const;
	bool IsDeformationReducedMotion() const;
	bool HasContactDemand() const;
	uint64 GetArtifactGeneration() const { return ArtifactGeneration; }
	const FString& GetProviderCandidateIdentity() const { return ProviderCandidateIdentity; }
	uint64 GetCatalogEpoch() const { return CatalogEpoch; }
	void SetBiomeDressingQuality(EAcBiomeDressingQuality InQuality);
	EAcBiomeDressingQuality GetBiomeDressingQuality() const { return BiomeDressingQuality; }
	/** Bounded participant continuity fingerprint for the current artifact/field/HISM cut. */
	bool CaptureRenditionContinuity(TArray<uint8>& OutBytes) const;
	static FString MakeDynamicBoundSemanticKey(uint32 ModelId);
	FAcBiomeMesoCullReadiness GetMesoCullReadiness(uint32 Landblock) const;
	/**
	 * TeleportGate may reveal when the ground cover around Landblock (its block and the eight around
	 * it) is built and shown, or has nothing to show there, and its Meso is current or already
	 * fail-hidden. A world set's tiers still loading count as not built.
	 */
	bool IsLandblockRevealSafe(uint32 Landblock) const;
	/** Rebase resident committed and staging HISM wrappers to the streamer's current shader tier. */
	void RefreshSurfaceShaderMaterials(UAcWorldStreamer& InStreamer);

#if WITH_DEV_AUTOMATION_TESTS
	bool CommitPreparedArtifactForTesting(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> InDynamicBounds,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, FString& OutError);
	void ClearPreparedArtifactForTesting();
	void SetResidentLandblocksForTesting(const TSet<uint32>& InLandblocks);
	void SetBuildInstancesPerTickForTesting(int32 InBudget);
	void SetTeleportGateForTesting(class UAcTeleportGate* InGate) { TeleportGate = InGate; }
	bool WaitForBlockPlanForTesting() const
	{
		return PendingBlockPlan.IsValid() && PendingBlockPlan.WaitFor(FTimespan::FromSeconds(5));
	}
	void ResetPerformanceMetricsForTesting();
	float GetLastTickMillisecondsForTesting() const { return LastTickMilliseconds; }
	float GetLastCommitMillisecondsForTesting() const { return LastCommitMilliseconds; }
	void ClearResolvedCandidateForTesting() { ClearResolvedCandidate(); }
	bool HasDynamicBoundsArtifactForTesting() const { return DynamicBoundsArtifact.IsValid(); }
	void SetProviderDynamicBoundsForTesting(
		TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> InBounds)
	{
		check(!bTestArtifactInjected);
		DynamicBoundsArtifact = MoveTemp(InBounds);
	}
	AActor* GetCommittedActorForTesting(uint32 Landblock) const;
	AActor* GetPendingActorForTesting() const;
	UAcBiomeResponsePresentationResolver* GetResponsePresentationForTesting() const
	{
		return ResponsePresentation;
	}
	int32 GetRegisteredMesoLandblockCountForTesting() const;
	int32 GetCommittedMesoComponentCountForTesting() const;
	int32 GetCommittedMesoInstanceCountForTesting() const;
	int32 GetCertifiedMotionMeshCountForTesting() const;
	bool IsTestArtifactInjectedForTesting() const { return bTestArtifactInjected; }
	void SetRuntimeSetupCacheForTesting(UAcRuntimeContentCacheDomain* InCache)
	{
		RuntimeSetupCache = InCache;
	}
	bool HasRuntimeSpeciesPinsForTesting() const { return RuntimeSpeciesPins.IsValid(); }
	bool IsUsingTestResidentLandblocksForTesting() const { return bUseTestResidentLandblocks; }
	int32 GetBuildInstancesPerTickForTesting() const { return TestBuildInstancesPerTick; }
	void SetMesoProfileEnabledForTesting(bool bEnabled)
	{
		if (bMesoProfileEnabled != bEnabled)
		{
			bMesoProfileEnabled = bEnabled;
			DestroyAll();
			ResetMesoState();
			FailedBlocks.Reset();
		}
	}
	void SetRemasteredOnlyAdmittedForTesting(bool bEnabled)
	{
		if (bRemasteredOnlyAdmitted != bEnabled)
		{
			bRemasteredOnlyAdmitted = bEnabled;
			DestroyAll();
			ResetMesoState();
			FailedBlocks.Reset();
		}
	}
#endif

private:
	friend class FAcBiomeRenditionParticipant;
	friend class UAcBiomeResponsePresentationResolver;
	friend class UAcBiomeMesoResolver;
	friend class FAcBiomeWindCellTest;
	friend class FAcSpringFlowerSitesTest;
	friend class FAcBiomeBlockPlanTest;
	friend class FAcBiomeGroundFieldsTest;
	friend class FAcBiomeCoverageVariantsTest;
	friend class FAcBiomeUnboundSpeciesDroppedTest;
	struct FGroupPlan
	{
		const FAcBiomeSpeciesBinding* Binding = nullptr;
		/** Worker plans contain only this index; Bindings are resolved on the game thread. */
		int32 BindingIndex = INDEX_NONE;
		FAcBiomeDigest ZoneId;
		EAcBiomeDressingLayer Layer = EAcBiomeDressingLayer::Micro;
		EAcBiomeResponseClass ResponseClass = EAcBiomeResponseClass::Rigid;
		/** Wind cell of a dense swaying group split for the wind budget; INDEX_NONE = whole block. */
		int32 WindCell = INDEX_NONE;
		int32 FlowerSlot = INDEX_NONE;
		/** The lawn clump mesh (AcBiomeLawnClumps) the group draws its placements with;
		 *  INDEX_NONE = the binding's mesh. */
		int32 ClumpVariant = INDEX_NONE;
		int32 ShapeIndex = 0;
		TArray<FAcBiomeDressingPlacement> Placements;
	};
	/** Issue #1604: splits dense swaying groups into wind cells within the component limit. */
	static void SplitDenseGroupsIntoWindCells(TArray<FGroupPlan>& Groups, int32 ComponentLimit);

	struct FCommittedBlock;

	struct FPendingBlock
	{
		struct FMesoInstance
		{
			TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
			int32 InstanceIndex = INDEX_NONE;
			FAcBiomeMesoPlacementInput PlannerInput;
			FTransform VisibleTransform = FTransform::Identity;
		};

		~FPendingBlock();

		uint32 Landblock = 0;
		TWeakObjectPtr<AActor> Actor;
		/** Old visible block kept intact until the replacement reveals, and restored if the swap fails (#8219). */
		TUniquePtr<FCommittedBlock> ReplacedBlock;
		TArray<FGroupPlan> Groups;
		TArray<FAcCharacterSceneClearing> Clearings;
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Components;
		TArray<FMesoInstance> MesoInstances;
		int32 GroupIndex = 0;
		int32 PlacementIndex = 0;
		int32 AddedInstances = 0;
		bool bAwaitingResponseRegistration = false;
	};

	/** No UObjects or live console variables are read by the planning worker. */
	struct FBlockPlanInput
	{
		uint32 Landblock = 0;
		uint64 Generation = 0;
		TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Artifact;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> CompactCoverage;
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> FamilyDressing;
		/** ADR 0049 ground-cover fields; null leaves every placement neutral. */
		TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> GroundFields;
		int32 TerrainSide = 0;
		TArray<uint8> FlowerTerrain;
		FLinearColor FlowerAridity = FLinearColor::Transparent;
		TArray<uint8> RegionalGrassExclusion;
		TArray<uint8> RegionalMountainGroundMask;
		/** Town wear (ACBW), Remastered only; null leaves every placement unworn. */
		TSharedPtr<const FAcTownWearArtifact> TownWear;
		struct FSpecies
		{
			FString SpeciesKey;
			FString MeshCandidateIdentity;
			FString MaterialCandidateIdentity;
			FString LodPolicy;
			bool bOmitted = false;
			/** How far the species' drawn mesh reaches from its root at scale 1, horizontally: the
			 *  widest mesh that can draw it (a short-grass stand variant, a lawn clump). The floor
			 *  cutout keeps that whole disc on ground; 0 tests the root alone. */
			float FootprintRadiusCm = 0.0f;
			int32 ShapeCount = 1;
		};
		TArray<FSpecies> SpeciesBindings;
		/** The rendered ground (terrain cut) of this block and its eight neighbours, indexed
		 *  [DX+1][DY+1]; null for an uncut block. A plant near the block edge can reach a floor in
		 *  the next block (#3111). */
		TSharedPtr<const FAcTerrainGroundCoverage> Ground[3][3];
		EAcBiomeDressingQuality Quality = EAcBiomeDressingQuality::High;
		bool bRemasteredOnlyAdmitted = false;
		bool bMesoProfileEnabled = true;
		/** Ground a character scene keeps free of plants; empty in the world. */
		TArray<FAcCharacterSceneClearing> Clearings;
	};
	struct FBlockPlanResult
	{
		uint32 Landblock = 0;
		uint64 Generation = 0;
		TArray<FAcCharacterSceneClearing> Clearings;
		TArray<FGroupPlan> Groups;
		FString Error;
		bool bSucceeded = false;
	};

	struct FCommittedBlock
	{
		struct FFlowerGroup
		{
			TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
			int32 BindingIndex = INDEX_NONE;
			int32 Slot = INDEX_NONE;
			TArray<FVector> GrassScales;
		};
		TArray<FFlowerGroup> Flowers;
		bool bFlowering = false;

		struct FResponseGroup
		{
			TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
			TArray<FAcBiomeDigest> PlacementKeys;
			FBiomeSurfaceResponseHandleV1 SurfaceHandle;
			FAcEnvironmentSpatialRegistrationHandleV1 SpatialHandle;
			uint64 StableGroupKey = 0;
			EAcBiomeResponseClass ResponseClass = EAcBiomeResponseClass::Rigid;
			FVector SampleAbsoluteCm = FVector::ZeroVector;
			int32 CustomDataApplyIndex = INDEX_NONE;
			TArray<float> PendingHistories;
			TArray<uint8> PendingHistoryModes;
			/** The histories last written to the component's instance custom data. A pending set
			 *  equal to these is not re-applied (issue #1269: a converged history re-dirtied the
			 *  HISM render state every visit). Cleared when the environment generation moves. */
			TArray<float> AppliedHistories;
			TArray<uint8> AppliedHistoryModes;
		};

		TWeakObjectPtr<AActor> Actor;
		TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> MesoComponents;
		TArray<FPendingBlock::FMesoInstance> MesoInstances;
		TArray<FResponseGroup> ResponseGroups;
		/** What it was planned with. */
		TArray<FAcCharacterSceneClearing> Clearings;
		uint64 StreamGeneration = 0;
		uint64 ResponseStreamGeneration = 0;
		uint64 AppliedCullGeneration = 0;
		uint64 PendingCullGeneration = 0;
		int32 PendingCullApplyIndex = INDEX_NONE;
		int32 ComponentCount = 0;
		int32 InstanceCount = 0;
		bool bRevealed = false;
		bool bNeedsRebuild = false;
		bool bMesoVisible = false;
		bool bMesoRegistrationPending = false;
	};

	static constexpr int32 MaximumActiveLandblocks = 256;
	bool EnsureBlockPlanReady(uint32 Landblock);
	/** A block with other clearings than its scene has now is built again, the old one shown till then. */
	void FollowClearings();
	/** The nearest wanted block to NearestTo (0: the lowest) that has cover still to be built; not the one being built. */
	TOptional<uint32> FindNextBlock(const TSet<uint32>& Resident, uint32 NearestTo) const;
	/** Whether that block was begun: its meshes are loaded and its plan is made. */
	bool StartNextBlock(const TSet<uint32>& Resident, uint32 NearestTo, UWorld& World);
	/** What a frame that long gives to the ground cover of an arrival the loading picture still hides (#10103). */
	static double GetArrivalCoverSeconds(double FrameSeconds);
	/** Has it planned, to begin as soon as the one being built is done. */
	void PlanNextBlock(const TSet<uint32>& Resident, uint32 NearestTo);
	/** Remastered compact coverage exists for the block (either world artifact). */
	bool HasCompactBlock(uint32 Landblock) const;
	/** World family dressing exists for the block (Remastered art admitted). */
	bool HasFamilyBlock(uint32 Landblock) const;
	static bool BuildBlockPlan(const FBlockPlanInput& Input, TArray<FGroupPlan>& OutGroups, FString& OutError);
	/** ADR 0049: samples the runtime ground-cover channels (scale, height, height variation, tint) of
	 *  each world-tier placement's kit -- `coverage` for compact rows, the ACBK kit otherwise. */
	static void ApplyGroundFieldShape(const FBlockPlanInput& Input,
		TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements);
	/** ADR 0049's generated wear layer: drops the ground cover town wear clears and records the
	 *  wear on what it keeps, before selection, so caps and instances count only drawn plants. */
	static void ApplyTownWear(const FBlockPlanInput& Input,
		TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements);
	/** BuildBlockPlan phases (AcBiomeDressingBlockPlan.cpp). Gather expands the sparse, compact and
	 *  family rows of the block. */
	static bool GatherBlockPlacements(const FBlockPlanInput& Input,
		TArray<FAcBiomeDressingPlacement>& OutPlacements,
		TArray<FAcBiomeDressingPlacement>& OutCompactPlacements, FString& OutError);
	/** The terrain cutout (#3082): drops the Micro rows whose footprint disc -- the species' reach at
	 *  the placement's scale and field scale -- leaves the rendered ground for a building floor. */
	static void ApplyGroundCutout(const FBlockPlanInput& Input,
		TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements);
	/** Drops hillside outcrops on regional BarrenMountains ground and adjusts grass around surviving
	 *  outcrop faces/shelves (#9829). */
	static void ApplyHillsideOutcrops(const FBlockPlanInput& Input, int32 HillsideOutcropKit,
		TArray<FAcBiomeDressingPlacement>& Placements, TArray<FAcBiomeDressingPlacement>& CompactPlacements);
	/** Classifies the rows and keeps the quality tier's share. Returns false when the quality is
	 *  Off: the plan is then valid and empty. */
	static bool SelectBlockPlacements(const FBlockPlanInput& Input,
		const TSet<FString>& OmittedSpecies, const TArray<FAcBiomeDressingPlacement>& Placements,
		TArray<FAcBiomeDressingPlacement>& CompactPlacements,
		TSet<const FAcBiomeDressingPlacement*>& OutIncluded);
	static bool GroupSparsePlacements(const FBlockPlanInput& Input,
		const TArray<FAcBiomeDressingPlacement>& Placements,
		const TSet<const FAcBiomeDressingPlacement*>& Included,
		TArray<FGroupPlan>& OutGroups, FString& OutError);
	static bool GroupCompactPlacements(const FBlockPlanInput& Input,
		TArray<FAcBiomeDressingPlacement>& CompactPlacements, TArray<FGroupPlan>& OutGroups,
		FString& OutError);
#if WITH_DEV_AUTOMATION_TESTS
	static void ResetUnresolvedSpeciesWarningsForTesting();
#endif
	static void SortGroupPlans(const FBlockPlanInput& Input, TArray<FGroupPlan>& OutGroups);
	static void SplitFlowerSlots(const FBlockPlanInput& Input, TArray<FGroupPlan>& Groups, int32 Limit);
	void UpdateFlowers(uint32 Landblock, FCommittedBlock& Block);
	bool StartBlock(uint32 Landblock, UWorld& World);
	void AdvancePendingBlock();
	/** Thin wrapper over MesoResolver->ResetMesoState(); kept so the inline test helpers and the
	 *  Deinitialize/OnBridgeLost/candidate-clear paths call one domain-side name. */
	void ResetMesoState();
	void RebuildCertifiedMotionMeshes();
	void DestroyBlock(uint32 Landblock, bool bDeferDestruction = false);
	void RetireReplacedBlock(uint32 Landblock, FCommittedBlock& Replaced, bool bDeferDestruction);
	void RestoreReplacedBlock(uint32 Landblock, TUniquePtr<FCommittedBlock>& Replaced);
	void RetireBlockActor(AActor& Actor);
	void DrainRetiredBlocks(bool bUnbounded);
	void MarkResidentBlocksForRebuild();
	void DestroyAll();
	/** Short-grass materials and their authored BiomeColorTint. Upright blades take the low moon
	 *  face-on with no self-shadow, so they read day-bright at night; ac.NightGrassBrightness
	 *  scales the tint by the night blend (AcBiomeDressingDomain.cpp). */
	TMap<TWeakObjectPtr<class UMaterialInstanceDynamic>, FLinearColor> NightGrassMaterials;
	float AppliedNightGrassFactor = 1.0f;
	void RegisterNightGrassMaterial(class UMaterialInstanceDynamic& Material);
	void UpdateNightGrass();
	/** Re-fade resident blocks when ac.biome.SmallCoverDistanceScale moves (live A/B). */
	void ApplySmallCoverDistanceScaleIfChanged();
	float AppliedSmallCoverDistanceScale = -1.0f;
	void CollectResidentLandblocks(TSet<uint32>& OutLandblocks) const;
	/** The ground of a landblock its plants keep free: a character scene's, and newer objects standing over its edge. */
	TArray<FAcCharacterSceneClearing> FindClearings(uint32 Landblock) const;
	/** Drop landblocks whose land the installed world set was not baked from (AcWorldSet::CoversLandblock). */
	void RemoveUncoveredLandblocks(TSet<uint32>& Landblocks) const;
	/** Drop resident landblocks outside the biome streaming radius around the player's block, or a character scene's places
	 *  (the caldera keeps at least a five-block radius under Remastered). AcBiomeDressingResidency.cpp. */
	void FilterResidentLandblocksToBiomeRadius(
		TSet<uint32>& Resident, uint32 PlayerLandblock, int32 Radius) const;
	void LoadDynamicBoundsArtifact();
	void RegisterRenditionParticipant();
	void UnregisterRenditionParticipant();
	void ClearResolvedCandidate();
	bool CommitPreparedArtifactWithBounds(
		TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
		const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
		const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& InCompactCoverage,
		const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& InFamilyDressing,
		const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
		uint64 InGeneration, bool bReplaceDynamicBounds,
		const FString& InProviderCandidateIdentity, FString& OutError);
#if WITH_DEV_AUTOMATION_TESTS
	void ResetTestArtifactOwnership(bool bRestorePreTestDynamicBounds);
#endif

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<class UAcWorldStreamer> Streamer = nullptr;
	/** Read for the loading hold's budget scale (#4480). It ticks later: last frame's hold. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;
	/** This tick's AcHoldPacing scale (1 outside a hold), applied to the per-tick build caps. */
	double HoldBudgetScale = 1.0;
	/** Owns WPO on ground cover (issue #1604); cached at Initialize. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcVegetationWindDomain> VegetationWind = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<class UAcSeasonDomain> Season = nullptr;

	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UStaticMesh>> FlowerMeshes;

	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse = nullptr;

	/** The setup-mesh runtime cache (the Local bound-mesh corpus) the Restored species come
	 *  from (issue #1682). */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeSetupCache = nullptr;

	/** Pins on the committed Restored species meshes in RuntimeSetupCache; dropping them
	 *  releases the pins. Null for any other committed candidate. */
	TSharedPtr<const FAcBiomeRuntimeMeshPins> RuntimeSpeciesPins;

	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeProfileAsset> ProfileAsset = nullptr;

	UPROPERTY(Transient)
	TArray<FAcBiomeSpeciesBinding> SpeciesBindings;

	TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Artifact;
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> PreparedArtifacts;
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> DynamicBoundsArtifact;
	TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> CompactCoverageArtifact;
	TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> FamilyDressingArtifact;
	TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> GroundFields;
	FString WorldTierRoot;
	/** WorldTierRoot's tiers are loading on a worker; until they land its blocks cannot build. */
	bool bWorldTiersLoading = false;
	void RefreshWorldSetTiers();
	/** The blocks this domain wants dressed: last tick's resident set inside the biome radius. */
	TSet<uint32> WantedLandblocks;
	/** The regional scenery was put off to a later frame (FAcAheadAllowance). */
	bool bRegionalWaits = false;
	/** Landblock's ground cover is shown, failed, capped out, or has nothing to build. */
	bool IsBlockDressingSettled(uint32 Landblock) const;
	TSharedPtr<IMattekarRenditionParticipant> RenditionParticipant;
	TPimplPtr<FStreamableManager> StreamableManager; // pimpl: the header only forward-declares it
	FAcPresentationAssetLoad TownGroundLoad;
	FAcPresentationAssetLoad LawnClumpLoad;
	bool EnsureDecorationReady(uint32 Landblock);
	friend class FAcBiomeDecorationAssetsTest;
	TMap<uint32, FCommittedBlock> CommittedActors;
	TQueue<TWeakObjectPtr<AActor>> RetiredBlockActors;
	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeMotionResolver> MotionResolver = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeResponsePresentationResolver> ResponsePresentation = nullptr;
	/** Owned "meso" dynamic-object subsystem: the cull planner, applied observations, forced-hidden
	 *  ring, and meso world/stream bookkeeping. Created as a default subobject (needs no collaborators)
	 *  so it exists on Initialize-less test domains, matching ResponsePresentation. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBiomeMesoResolver> MesoResolver = nullptr;
	TUniquePtr<FPendingBlock> PendingBlock;
	TFuture<FBlockPlanResult> PendingBlockPlan;
	TOptional<FBlockPlanResult> ReadyBlockPlan;
	uint64 BlockPlanGeneration = 1;
	// The meso cull planner, applied observations, forced-hidden ring, active source/world epochs,
	// stream-generation counter, last-registration cursor, and the sync-pending flag all moved to
	// UAcBiomeMesoResolver.
	uint64 ArtifactGeneration = 0;
	uint64 CatalogEpoch = 0;
	FString ProviderCandidateIdentity;
	int32 CommittedComponentCount = 0;
	int32 CommittedInstanceCount = 0;
	TMap<uint32, FString> FailedBlocks;
	EAcBiomeDressingQuality BiomeDressingQuality = EAcBiomeDressingQuality::High;
	bool bMesoProfileEnabled = true;
	bool bRemasteredOnlyAdmitted = false;

#if WITH_DEV_AUTOMATION_TESTS
	TSet<uint32> TestResidentLandblocks;
	bool bUseTestResidentLandblocks = false;
	int32 TestBuildInstancesPerTick = 0;
	bool bTestArtifactInjected = false;
	float LastTickMilliseconds = 0.0f;
	float LastCommitMilliseconds = 0.0f;
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>
		PreTestDynamicBoundsArtifact;
#endif
};
