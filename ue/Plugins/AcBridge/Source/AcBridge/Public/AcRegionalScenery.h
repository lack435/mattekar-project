#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "PipelineStateCache.h"
#include "PSOPrecache.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/SoftObjectPath.h"
#include "AcRegionalScenery.generated.h"

class UAcRegionalSceneryData;
class UAcWorldStreamer;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
struct FAcPlacedContentCount;
struct FAcRegionalSceneryCell;
class FAcCanyonStream;
class FAcDryGround;
class FAcGroundCards;
class FAcTundraStream;
class FAcObsidianStream;
class FAcWetlandStream;
class FAcDesertCoastStream;
class FAcBarrenMountainStream;
class UTexture2D;

/** Region batches share the biome domain's residency and the normal GPU-scene foliage path. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcRegionalScenerySubsystem final : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;
	void Update(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident, uint32 PlayerWord, int32 Radius);
	void RefreshSurfaceShaderMaterials(UAcWorldStreamer& Streamer) const;
	void ClearVisible();
	/** Adds the scenery groups of the cells Landblock leads to OutCount (#9563). */
	void CountPlaced(uint32 Landblock, FAcPlacedContentCount& OutCount) const;
	TArray<uint8> CopyGrassExclusion(uint32 Landblock) const;
	TArray<uint8> CopyMountainGroundMask(uint32 Landblock) const;
	bool IsPagePending(uint32 Landblock) const;
	bool IsGroundBindingPending(uint32 Landblock) const;
	bool DeferTerrainVisibilityIfPending(uint32 Landblock, AActor& TerrainActor);
	bool DeferOuterTerrainVisibilityIfPending(uint32 Landblock, AActor& TerrainActor, uint32 PlayerLandblock);
	bool IsTerrainVisibilityDeferred(uint32 Landblock) const { return DeferredTerrainVisibility.Contains(Landblock); }
	uint64 GetGroundVisibilityRevision() const { return GroundVisibilityRevision; }
	/** The region's material Landblock's ground is drawn with in place of Native, before its page is in; empty where Native stays. */
	FSoftObjectPath FindGround(uint32 Landblock, const FSoftObjectPath& Native) const;
	/** Compiles the pipelines a ground of Material draws with, as Surface is drawn, in the background; returns what still
	 *  compiles. Without a Surface: as the streamer sets up a landblock's (UAcWorldStreamer::SpawnTerrainGenerated). The first request also asks for the shaders the material is missing. Without bLumenCards it leaves out
	 *  the pipeline of its Lumen cards, the other of the two slow ones. */
	static FGraphEventArray RequestGroundPipelines(UMaterialInterface& Material, const UStaticMeshComponent* Surface,
		EPSOPrecachePriority Priority, bool bLumenCards);
	/** Whether Material's shaders are compiled, as a packaged game's always are. Before, its pipelines can't be. */
	static bool HasGroundShaders(const UMaterialInterface& Material);
	/** Which landblocks' ground is part of Lumen's bounced light. */
	FAcGroundCards& GetGroundCards();
	/** Which landblocks draw their ground without its water code. */
	FAcDryGround& GetDryGround();
	void BindObsidianSurface(UMaterialInstanceDynamic& Material);
	/** How many of the first view's early requests (RequestFirstViewPipelines) still load or compile. */
	uint32 CountFirstViewPipelines();
	/** How many of the pipelines still compile that canyon cliffs in range wait for before they are attached. */
	uint32 CountReliefPipelines();
	/** Compiles the pipelines canyon cliffs draw with, in the background, long before a canyon is near. Asks once. */
	void RequestReliefPipelines();

	// Install a transient editor study in place of the streamed region.
	UFUNCTION(BlueprintCallable, Category="Biome")
	void SetRegions(const TArray<UAcRegionalSceneryData*>& InRegions);
#if WITH_EDITOR
	UFUNCTION(BlueprintCallable, Category="Biome")
	static UMaterialInterface* DuplicateStudyMaterial(UMaterialInterface* Source);
#endif

private:
	friend struct FAcFirstViewLoadsTestAccess;
	friend class FAcCanyonStream;
	friend class FAcObsidianStream;
	TSharedPtr<FAcObsidianStream> Obsidian;
	TSharedPtr<class FAcQuietGroundLoads> QuietGround;
	TSharedPtr<FAcGroundCards> GroundCards;
	TSharedPtr<FAcDryGround> DryGround;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> ObsidianSurface = nullptr;
	friend class FAcTundraStream;
	friend class FAcWetlandStream;
	friend class FAcDesertCoastStream;
	friend class FAcBarrenMountainStream;
	TSharedPtr<FAcBarrenMountainStream> BarrenMountains;
	TSharedPtr<FAcDesertCoastStream> DesertCoast;
	TSharedPtr<FAcWetlandStream> Wetland;
	TSharedPtr<FAcTundraStream> Tundra;
	TSharedPtr<FAcCanyonStream> Canyon;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRegionalSceneryData>> Regions;
	TMap<uint32, UAcRegionalSceneryData*> RegionByWord;
	TMap<uint32, UAcRegionalSceneryData*> MountainByWord;
	struct FCellState
	{
		const FAcRegionalSceneryCell* Source = nullptr;
		UAcRegionalSceneryData* Region = nullptr;
		TWeakObjectPtr<AActor> Actor;
		bool bReliefAttached = false;
		int32 NextGroup = 0;
		/** The built groups that stand nowhere: a building floor covers every instance. */
		TArray<int32> CoveredGroups;
		/** In range at the last update. */
		bool bWanted = false;
	};
	TArray<FCellState> Cells;
	struct FGroundBinding
	{
		TWeakObjectPtr<UAcRegionalSceneryData> Region;
		TWeakObjectPtr<UAcRegionalSceneryData> SecondaryRegion;
		TWeakObjectPtr<UStaticMeshComponent> Component;
		TWeakObjectPtr<UMaterialInstanceDynamic> Applied;
		bool bSetRigidShadows = false;
	};
	TMap<uint32, FGroundBinding> Ground;
	struct FDeferredTerrainVisibility
	{
		TWeakObjectPtr<UStaticMeshComponent> Component;
		double DeferredAtSeconds = 0.0;
	};
	TMap<uint32, FDeferredTerrainVisibility> DeferredTerrainVisibility;
	uint64 GroundVisibilityRevision = 0;
	bool IsAnyGroundStreamPending(uint32 Landblock) const;
	void FlushDeferredTerrainVisibility(const UAcWorldStreamer& Streamer, const TSet<uint32>& Resident,
		uint32 PlayerWord, int32 RevealBelowDistance);
	void RevealAllDeferredTerrain();
	void RestoreGround(uint32 Landblock, const FGroundBinding& Binding);
	UPROPERTY(Transient) TMap<uint32, TObjectPtr<UMaterialInstanceDynamic>> OriginalGround;
	FIntVector LastOrigin = FIntVector::ZeroValue;

	static int32 GroundRegionPriority(const UAcRegionalSceneryData& Region);
	void UpdateGround(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident);
	/** Compile the slowest pipelines of the first view in the background, before login. Water, far terrain and horizon are
	 *  procedural meshes, which never ask for their own: with a cold driver cache the frame that first drew each waited 1-2 s (#9467). */
	void RequestFirstViewPipelines();
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> EarlySurfaces;
	FGraphEventArray FirstViewPipelines;
	/** What FirstViewPipelines were asked for with. */
	TArray<TPair<TWeakObjectPtr<UMaterialInterface>, FPSOPrecacheParams>> FirstViewMaterials;
	/** Whether Region's canyon relief can be drawn at once. A procedural mesh does not ask for its own pipelines either:
	 *  the frame that first drew the cliffs by the Mana Siphon waited 1.7 s (#9989). Asks for them until it can. */
	bool IsReliefReady(const UAcRegionalSceneryData& Region);
	FGraphEventArray ReliefPipelines;
	bool bReliefAsked = false;
	uint32 FirstViewLoads = 0;
#if WITH_EDITOR
	/** Compile the ground pipelines of every region in the background, so they are usually ready before the player arrives. */
	void RequestGroundEarly(const UAcWorldStreamer& Streamer, const TSet<uint32>& Resident);
#endif
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> EarlyGround;
	FString EarlyGroundTier;
#endif
	void AddRegion(UAcRegionalSceneryData& Region);
	void RemoveRegion(UAcRegionalSceneryData& Region);
	bool EnsureCellActor(FCellState& Cell, UWorld& World);
	void BuildGroup(FCellState& Cell, AActor& Actor, UAcWorldStreamer& Streamer);
};
