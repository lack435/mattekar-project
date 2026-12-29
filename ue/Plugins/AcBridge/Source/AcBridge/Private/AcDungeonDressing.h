#pragma once

#include "AcDrudgeHall.h"
#include "AcDungeonRecipe.h"
#include "AcSanctuaryDungeon.h"
#include "AcMossDungeon.h"
#include "AcHoltburgDetailMesh.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/IntVector.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcDungeonDressing.generated.h"

struct FStreamableHandle;
class UAcWorldStreamer;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UAcDungeonGenerationService;
class FAcDungeonBlockSource;
struct FAcEnvCell;
struct FAcEnvCellRegion;
struct FProcMeshSection;

/**
 * Dungeon dressing (#3398): the run-time generated families (ADR 0055; docs/dungeon-generation.md), which
 * generate a destination's dressing during portal space (Prefetch) while the reveal waits for it
 * (IsLandblockReady), and the dungeon kits (arches, wall finishes, regions, Drudge, moss, sanctuary...).
 *
 * Owned by UAcWorldStreamer, which dresses each built cell through DressCell.
 */
UCLASS()
class UAcDungeonDressing final : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UAcWorldStreamer& InStreamer);
	static bool RoomUsesGreyMasonry(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);

	/** A cell a dungeon kit dresses (the chamber set and the recipes' kit art then need loading). */
	bool IsDressed(const FAcEnvCell& Cell) const;
	/** The recipes' kit art (wall finishes, ceiling pieces) has loaded, or failed to. */
	bool AreRecipeKitsLoaded() const;
	bool EnsurePassageFit(const FAcEnvCell& Cell, uint32 FullCellId, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	/** Whether a run-time generated family claimed the cell. */
	bool HasGeneratedFit(uint32 FullCellId) const;
	/** The cell's block is still generating a family's dressing: build the cell native and dress it later. */
	bool IsAwaitingGeneratedFit(uint32 FullCellId);
	/** Flat native rugs/inlays need the same lift as decorations on fitted kit floors. */
	bool HasStyledFloor(const FAcEnvCell& Cell) const;
	/** Game thread: dress a built cell's shell (Slots: its material slot -> surface index). */
	void DressCell(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId, const TMap<FName, int32>& Slots,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);

	/**
	 * Game thread, each streamer tick after cells retire: the generated families re-host what rode a retired cell.
	 * About once a second they also release the blocks no cell has used for a while (ReleaseUnused, #8590): a block
	 * is in use while any of its cells is wanted (DesiredEnvCells, this tick's), building or built. The Drudge hall,
	 * moss and sanctuary meshes no shell has worn for a long while go the same way (ReleaseUnworn, #9608).
	 */
	void Maintain(const TSet<uint32>& DesiredEnvCells);

	/** Game thread, each streamer tick: the generated families put up what their workers finished (FinishBuilt). */
	void FinishBuilt(const FVector& PlayerLocation, bool bCovered);

	/** Game thread: read the landblock on a worker for the families that will ask for it (FAcDungeonBlockSource::Prepare). */
	void PrepareBlock(uint32 LandblockWord);
	/** The landblock left the streaming window: drop its prepared read. */
	void ForgetPreparedBlock(uint32 LandblockWord);
	/** The export is loaded again, maybe another content slot's: drop everything read or built from its rooms. */
	void ForgetRooms();
	/** Game thread, idempotent: start generating the landblock's dressing. */
	void Prefetch(uint32 LandblockWord);

	/** No generation for the landblock is still running within its hold budget (true when it has none). */
	bool IsLandblockReady(uint32 LandblockWord);
#if WITH_EDITOR
	/**
	 * ac.DungeonCoverage: whether the landblock's dressing is final. Every generated family's block is built with no
	 * cell still deferred (IsLandblockReady's hold budget does not apply), and no per-shell worker mesh (Drudge hall,
	 * sanctuary, moss) is still building.
	 */
	bool IsLandblockSettled(uint32 LandblockWord) const;
#endif

	/** Drop the cache and pending work (streamer teardown). */
	void Reset();
	/** Status-only hibernation (#8437): drop the generated blocks, the families' inputs, cached meshes,
	 *  materials and streamable handles. The editor delegates stay. Nothing is dressed again until Wake. */
	void Hibernate();
	/** The world comes back after Hibernate: reload what the families and the kits read. Call it before a cell
	 *  or the portal hold asks: a family without its inputs answers that it has nothing to dress (#10224). */
	void Wake();

	/**
	 * Authoring preview (#4449 phase 4): regenerate the generated family logged as Name ("all": every one) from
	 * its inputs as they are now, and rebuild the streamed cells so they are dressed afresh. False when no
	 * family has that name. In the editor a recipe edit does this on its own (OnRecipeEdited).
	 */
	bool ReloadGenerated(const FString& Name);

	/** Every saved UAcDungeonRecipe under /Game/Mattekar/Rendition/WorldArt/Dungeons/, in path order (the claim order). */
	static TArray<FSoftObjectPath> FindRecipes();
	/** The recipes' light rules, in recipe order (the prefab light service places them). A recipe reload replaces them. */
	TArray<TSharedPtr<const AcDungeonLightRules::FRuleSet>> GetLightRules() const;

private:
	friend class FAcDungeonArchTest;
	friend class FAcDungeonRegionTest;
	friend class FAcSanctuaryDungeonTest;
	friend class FAcMossDungeonTest;
	friend class FAcDrudgeHallTest;
	friend class FAcDungeonTestLandblock;
	friend class FAcSlotSwitchDungeonTest;
	void DressDrudgeHall(UStaticMeshComponent& Shell, const FAcEnvCell& Cell);
	void AttachDrudgeHall(UStaticMeshComponent& Shell, UStaticMesh& Mesh);
	void FinishDrudgeHall(const FIntVector4& Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds);
	void DressMoss(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	void AttachMoss(UStaticMeshComponent& Shell, const TArray<TPair<int32, int32>>& Slots, UStaticMesh& Mesh,
		const TArray<FTransform>& Ferns);
	void FinishMoss(uint64 Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds);
	/** The recipe whose WallSurfaces hold Surface, or null. */
	const FAcDungeonRecipeKit* FindWallKit(uint32 Surface) const;
	/** The recipe whose ceiling (a full-square Kind 2 region) or floor (Kind 1) surface the region is drawn with, or null. */
	const FAcDungeonRecipeKit* FindRegionKit(const FAcEnvCell& Cell, const FAcEnvCellRegion& Region) const;
	/** Re-read the recipes' kit data and request their art. */
	void LoadRecipeKits();
	/** Maintain's release pass, at most once a second. */
	void ReleaseUnused(const TSet<uint32>& DesiredEnvCells);
	/** Shell now wears one of the per-shape meshes below; null as the mesh is made. */
	void NoteWorn(UStaticMesh& Mesh, UStaticMeshComponent* Shell);
	/** Drop every per-shape mesh, built or on its way. */
	void ForgetShapeMeshes();
	/** Drop the per-shape meshes no shell has worn for UnwornMeshSeconds; how many went. */
	int32 ReleaseUnworn(double Now);
	/** A recipe's ceiling pieces on each complete ceiling region drawn with its CeilingSurfaces. */
	void DressCeilings(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots);
	/** Every generated family has started or finished the landblock, so none will ask for its rooms again. */
	bool HaveFamiliesStarted(uint32 LandblockWord) const;
	void DressSanctuary(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots);
	void AttachSanctuary(UStaticMeshComponent& Shell, const TArray<int32>& Slots, UStaticMesh& Mesh);
	void FinishSanctuary(uint64 Key, AcHoltburgDetailMesh::FRenderData RenderData, double Seconds);

	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;
	/**
	 * The run-time generated families (ADR 0055; docs/dungeon-generation.md), one service each. Their order
	 * is the claim order: the first family whose fit binds a cell dresses it.
	 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcDungeonGenerationService>> GeneratedFamilies;
	/** The landblocks those families ask about, let go in Maintain. */
	TSharedPtr<FAcDungeonBlockSource> FamilyBlocks;
#if WITH_EDITOR
	/** A saved or unsaved edit to a recipe asset: reload its family on the next Maintain (one rebuild per tick). */
	void OnRecipeEdited(UObject* Object, struct FPropertyChangedEvent& Event);
	FDelegateHandle RecipeEditHandle;
	TSet<FString> EditedRecipes;
#endif

	/** Each passage only streams the field selected by its connected run. */
	TMap<FString, TSharedPtr<FStreamableHandle>> PassageFits;
	/** The saved recipes (FindRecipes), and what the kits read from each, in the same order. */
	TArray<FSoftObjectPath> RecipePaths;
	TArray<FAcDungeonRecipeKit> RecipeKits;
	TSharedPtr<FStreamableHandle> RecipeKitLoad;
	/** When ReleaseUnused next looks at the generated blocks. */
	double NextReleaseCheck = 0.0;
	uint32 RegionGeneration = 0;
	/** Who wears each mesh of SanctuaryMeshes, MossMeshes and DrudgeHallMeshes, and when one last did. */
	struct FWornMesh
	{
		TArray<TWeakObjectPtr<UStaticMeshComponent>> Shells;
		double LastWornSeconds = 0.0;
	};
	TMap<TObjectKey<UStaticMesh>, FWornMesh> WornMeshes;
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UStaticMesh>> SanctuaryMeshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> SanctuaryMaterials;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SanctuaryHidden = nullptr;
	struct FSanctuaryWaiting
	{
		TWeakObjectPtr<UStaticMeshComponent> Shell;
		TArray<int32> Slots;
	};
	TMap<uint64, TArray<FSanctuaryWaiting>> PendingSanctuary;
	TSharedPtr<const AcSanctuaryDungeon::FModuleLods, ESPMode::ThreadSafe> SanctuaryModules;
	bool bSanctuaryRead = false;
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UStaticMesh>> MossMeshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> MossMaterials;
	/** The biome fern clump the moss floors place (AcMossDungeon::FernPlacements). */
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> MossFern = nullptr;
	struct FMossWaiting
	{
		TWeakObjectPtr<UStaticMeshComponent> Shell;
		TArray<TPair<int32, int32>> Slots;
		TArray<FTransform> Ferns;
	};
	TMap<uint64, TArray<FMossWaiting>> PendingMoss;
	TSharedPtr<const AcMossDungeon::FModuleLods, ESPMode::ThreadSafe> MossModules;
	bool bMossRead = false;
	/** Keyed by (shape, styled slots, upper slots), each mask's bits held as int32. */
	UPROPERTY(Transient)
	/** By shape, styled slots, upper slots and, where a floor is styled, how the cell stands (AcDrudgeHall::FloorPlacement). */
	TMap<FIntVector4, TObjectPtr<UStaticMesh>> DrudgeHallMeshes;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> DrudgeHallDonor = nullptr;
	TMap<FIntVector4, TArray<TWeakObjectPtr<UStaticMeshComponent>>> PendingDrudgeHall;
	TSharedPtr<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> DrudgeHallLods;
	/** The floor panel; without it the halls' floors stay native and their walls are still dressed. */
	TSharedPtr<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> DrudgeHallFloorLods;
	TSharedPtr<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> DrudgeHallCeilingLods;
	TSharedPtr<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe> DrudgeHallDoorwayLods;
	bool bDrudgeHallRead = false;
};
