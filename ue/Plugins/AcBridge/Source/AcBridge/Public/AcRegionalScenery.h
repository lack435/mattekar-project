#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "AcRegionalScenery.generated.h"

class UAcRegionalSceneryData;
class UAcWorldStreamer;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
struct FAcRegionalSceneryCell;
class FAcCanyonStream;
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
	TArray<uint8> CopyGrassExclusion(uint32 Landblock) const;
	bool IsPagePending(uint32 Landblock) const;
	void BindObsidianSurface(UMaterialInstanceDynamic& Material);

	// Install a transient editor study in place of the streamed region.
	UFUNCTION(BlueprintCallable, Category="Biome")
	void SetRegions(const TArray<UAcRegionalSceneryData*>& InRegions);
#if WITH_EDITOR
	UFUNCTION(BlueprintCallable, Category="Biome")
	static UMaterialInterface* DuplicateStudyMaterial(UMaterialInterface* Source);
#endif

private:
	friend class FAcCanyonStream;
	friend class FAcObsidianStream;
	TSharedPtr<FAcObsidianStream> Obsidian;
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
		int32 NextGroup = 0;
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
	void RestoreGround(uint32 Landblock, const FGroundBinding& Binding);
	UPROPERTY(Transient) TMap<uint32, TObjectPtr<UMaterialInstanceDynamic>> OriginalGround;
	FIntVector LastOrigin = FIntVector::ZeroValue;

	static int32 GroundRegionPriority(const UAcRegionalSceneryData& Region);
	void UpdateGround(UAcWorldStreamer& Streamer, const TSet<uint32>& Resident);
	void AddRegion(UAcRegionalSceneryData& Region);
	void RemoveRegion(UAcRegionalSceneryData& Region);
	bool EnsureCellActor(FCellState& Cell, UWorld& World);
	void BuildGroup(FCellState& Cell, AActor& Actor, UAcWorldStreamer& Streamer);
};
