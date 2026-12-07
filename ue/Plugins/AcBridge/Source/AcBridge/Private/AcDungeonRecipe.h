#pragma once

#include "Engine/DataAsset.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Math/Box2D.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPtr.h"
#include "AcDungeonLightRules.h"
#include "AcDungeonSweepBuilder.h"
#include "AcDungeonRecipe.generated.h"

class UMaterialInterface;
class UStaticMesh;
struct FProcMeshSection;

/**
 * A recipe's inputs as the generator's workers read them: plain, immutable data copied from the
 * asset and its loaded art on the game thread, so no worker touches a UObject.
 */
struct FAcDungeonRecipeInputs
{
	TSet<uint32> WallSurfaces;
	/** The edge sweep's course strips, and one material per strip section index (package paths). */
	TArray<AcDungeonSweep::FStrip> Strips;
	TArray<FString> StripMaterials;
	TSet<uint32> FloorSurfaces;
	/** The region fill's donor: its levels (each with one section per material), materials and swap distances. */
	TArray<TArray<FProcMeshSection>> FloorLevels;
	TArray<FString> FloorMaterials;
	TArray<double> FloorSwaps;
	/** The donor repeats at its own plan extent (UE local cm, from its first level), its surface at height 0. */
	FVector2D FloorTileMin{ForceInit};
	FVector2D FloorTileSize{ForceInit};
	/** One level section's triangles bucketed by plan position, so a clip reads only those under its piece. */
	struct FTriangleIndex
	{
		FVector2D Origin{ForceInit};
		int32 Columns = 0;
		int32 Rows = 0;
		TArray<TArray<int32>> Buckets;
		/** The triangles whose plan bounds may overlap Box (UE local cm), each once. */
		void Query(const FBox2D& Box, TArray<int32>& OutTriangles) const;
	};
	/** Per level, per section. */
	TArray<TArray<FTriangleIndex>> FloorIndex;
	FString FloorBacking;
	TArray<FName> SkipShellTags;
};

/**
 * What the dungeon kits (UAcDungeonDressing) read from a recipe, as plain data: the finish its walls take and
 * the saved ceiling pieces a full-square ceiling takes. Package object paths; the dressing loads them.
 */
struct FAcDungeonRecipeKit
{
	FString Name;
	TSet<uint32> WallSurfaces;
	FSoftObjectPath WallFinish;
	TSet<uint32> FloorSurfaces;
	TSet<uint32> CeilingSurfaces;
	TArray<FSoftObjectPath> CeilingPieces;
	/** The height (UE cm) the ceiling pieces' underside is modelled at; a region drops them to its own. */
	double CeilingPieceHeight = 600.0;
	/** The set's light rules (the prefab light service reads them); null when it has none or they do not parse. */
	TSharedPtr<const AcDungeonLightRules::FRuleSet> Lighting;

	/** Every asset the kits need from this recipe, for one async request. */
	TArray<FSoftObjectPath> Paths() const;
};

/**
 * A dungeon finish family as data (ADR 0055, #4449 phase 3): which actual cell surfaces it dresses and
 * the art its operators lay there. The edge sweep lays course strips along the bases of walls in
 * WallSurfaces; the region fill clips the floor donor to floors in FloorSurfaces, its native floor
 * hidden under FloorBacking. One generic family (FAcDungeonRecipeFamily) runs any recipe; there is no
 * fitter per family. The dungeon kits read the rest (Kit): the finish the wall surfaces take, and the saved
 * pieces a complete ceiling on CeilingSurfaces takes. Every recipe under /Game/Mattekar/Rendition/WorldArt/
 * Dungeons/ is found at startup (UAcDungeonDressing::Initialize); ue/Tools/dungeon_recipes.py writes them.
 */
UCLASS()
class UAcDungeonRecipe final : public UDataAsset
{
	GENERATED_BODY()

public:
	/** The recipe and every asset its operators need, for one async request. */
	TArray<FSoftObjectPath> ArtPaths() const;
	/** Game thread, once the art has loaded: the workers' copy. Null, with OutError, when any art is unusable. */
	TSharedPtr<const FAcDungeonRecipeInputs, ESPMode::ThreadSafe> Snapshot(FString& OutError) const;
	/** What the dungeon kits read (no art loaded). */
	FAcDungeonRecipeKit Kit() const;

private:
	/** Actual cell surface ids (the cell's Surfaces, not slot order) whose wall bases take the strips. */
	UPROPERTY(EditAnywhere)
	TArray<int64> WallSurfaces;
	/** The course strips, laid in a seeded mix; each needs CPU access and the same material slots. */
	UPROPERTY(EditAnywhere)
	TArray<TSoftObjectPtr<UStaticMesh>> Strips;
	/** Actual cell surface ids whose level floors take the floor donor. */
	UPROPERTY(EditAnywhere)
	TArray<int64> FloorSurfaces;
	/** The tiling floor donor, clipped to each floor region at every level; it needs CPU access. */
	UPROPERTY(EditAnywhere)
	TSoftObjectPtr<UStaticMesh> Floor;
	/**
	 * The donor level the clipped floor starts from. A clipped floor is a unique mesh per placement (the donor
	 * itself is shared by every room that places it whole), so a dense donor costs memory per dungeon.
	 */
	UPROPERTY(EditAnywhere)
	int32 FloorFirstLevel = 0;
	/** The finish a dressed floor's native slot takes under the donor. */
	UPROPERTY(EditAnywhere)
	TSoftObjectPtr<UMaterialInterface> FloorBacking;
	/** A cell whose shell carries one of these tags already has an owner for this work (a fitted room). */
	UPROPERTY(EditAnywhere)
	TArray<FName> SkipShellTags;
	/** The finish every dressed cell's WallSurfaces slots take (behind the courses); none keeps the native one. */
	UPROPERTY(EditAnywhere)
	TSoftObjectPtr<UMaterialInterface> WallFinish;
	/** Actual cell surface ids whose complete full-square level ceiling takes CeilingPieces. */
	UPROPERTY(EditAnywhere)
	TArray<int64> CeilingSurfaces;
	/** Saved pieces modelled over the 10 m tile in the cell frame, their underside at CeilingPieceHeight. */
	UPROPERTY(EditAnywhere)
	TArray<TSoftObjectPtr<UStaticMesh>> CeilingPieces;
	/** UE cm: where the pieces' underside is modelled; each ceiling drops them to its own height. */
	UPROPERTY(EditAnywhere)
	float CeilingPieceHeight = 600.0f;
	/**
	 * The set's light rules, as mattekar.dungeon-light-rules.v1 JSON (AcDungeonLightRules::Parse,
	 * docs/dungeon-lighting-rules.md); empty lights nothing. A recipe may carry only this.
	 */
	UPROPERTY(EditAnywhere, meta = (MultiLine = true))
	FString Lighting;
};
