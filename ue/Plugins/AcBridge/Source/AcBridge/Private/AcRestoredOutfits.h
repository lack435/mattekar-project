#pragma once

#include "AcItemRecolor.h"
#include "AcItemReplacement.h"
#include "AcRestoredCharacterParts.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcWornGarments.h"
#include "Tasks/Task.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "AcRestoredOutfits.generated.h"

class FAcRuntimeContentArchive;
class FAcCharacterTextureRemaps;
namespace AcCore { struct FTextureMapChange; }
class UAcRuntimeContentCacheDomain;
class UAcWornGarments;
class USkeletalMesh;

/** A remastered worn piece or garment in an outfit (ADR 0056) and what its live palette recolour needs: the material
 *  slots it draws with, and the part whose palette shift recolours it. A piece recolours as an item does, with its
 *  GfxObj standing for the item's Setup; a garment through Regions, its texels' palette indices on the retail GfxObjs
 *  of the parts it covers. */
struct FAcRestoredWornRecolor
{
	FString Directory;
	int32 Part = INDEX_NONE;
	int32 FirstSlot = 0;
	int32 SlotCount = 0;
	/** A piece's GfxObj, and the first of its finest LOD's slots among AcItemReplacement's materials; 0 for a garment. */
	uint32 GfxObj = 0;
	int32 LodFirstSlot = 0;
	/** A garment's palette regions (AcItemRecolor); null for a piece and for a tinted garment. */
	TSharedPtr<const AcItemRecolor::FRegions> Regions;
	/** A garment whose payload carries palette.json: its region tints follow the covered retail surfaces' live colours
	 *  in each region's palette ranges, as a creature's variant tint does (TintSurfaces); null otherwise. */
	TSharedPtr<const FAcCreaturePilotPalette> Tint;
	TArray<FAcWornTintSurface> TintSurfaces;
	/** A garment's authored material (rooted by UAcWornGarments). */
	UMaterialInterface* Material = nullptr;
};

/** A presented Restored outfit's composition inputs: one material slot per (source mesh, slot)
 *  the outfit draws with, in the mesh's material order, so texture overrides and palette shifts
 *  apply exactly as on the Classic rig's slots. */

struct FAcRestoredOutfitCompose
{
	TArray<FAcRuntimeSkeletalMaterialSlot> Slots;
	TArray<FAcRuntimePaletteIndexMap> IndexMaps;
	TMap<int32, TArray<int32>> PartToSlots;
	TArray<FAcRestoredWornRecolor> WornRecolors;
	/** The parts remastered garments and pieces replace (a bit per part), and the first of their material slots: they
	 *  take every slot from there on, INDEX_NONE when the outfit has none (ADR 0056). */
	uint64 WornParts = 0;
	int32 FirstWornSlot = INDEX_NONE;
	/** Whether every part the object's swaps change is one a garment or piece replaces: a remastered creature draws
	 *  over this outfit only then (ADR 0056 section 4). */
	bool bEverySwapWorn = true;
};

/** F1 flips ac.RestoredCharacters (Classic/Restored A/B while characters animate) unless the
 *  player bound F1; development builds only. Called once per character-presentation tick. */
void AcPollRestoredCharactersHotkey(class UWorld* World);

enum class EAcRestoredOutfitResult : uint8
{
	Built,
	/** An input is not ready yet (a piece still rounding, a follower mesh not resident, or this
	 *  frame's build allowance spent); present Classic and ask again later. */
	Pending,
	/** This outfit cannot be Restored (no joint table, or the mesh build failed); present Classic. */
	Unavailable,
};

/**
 * Restored Characters outfits (issue #2722): a human's parts -- whatever the client resolved each
 * part to -- drawn as one skinned mesh of Restored pieces on the Classic rig's own skeleton.
 * Joint tables come from the Local runtime-restored-parts.accontent. Each part's piece is its
 * Classic mesh from the bound-mesh corpus, rounded on a worker the first time any character wears
 * it (AcRestoredPartRounding), so every GfxObj -- NPC bodies chosen by server-side appearance data
 * included -- is covered at no install cost. A GfxObj with no geometry leaves its part empty; one
 * too dense to round within budget is its Classic mesh.
 * Materials are the Classic ones (the rig's slots for unswapped parts, the follower mesh's for
 * swapped parts).
 * Outfits are cached by (Setup, Classic rig mesh, per-part GfxObj).
 */
UCLASS(Transient)
class UAcRestoredOutfits final : public UObject
{
	GENERATED_BODY()

public:
	/** Whether the parts archive carries this Setup's joint table. */
	bool CoversSetup(uint32 SetupId);
	/** This Setup's joint table (each part's parent part), or null when the archive has none. */
	const FAcRestoredPartJoints* FindJoints(uint32 SetupId);

	/** The outfit mesh for PartGfx (one GfxObj per rig part, 0 = no geometry), built on demand. With
	 *  bWornGarments (Characters Remastered), registered worn garments (ADR 0056) take the parts they replace, and a
	 *  registered piece takes a swapped part for the texture set the object's overrides (Retarget, old -> new) make;
	 *  a null Retarget (the overrides are not known yet) chooses no piece. */
	EAcRestoredOutfitResult FindOrBuild(uint32 SetupId, const FAcRuntimeSkeletalCompose& Compose,
		USkeletalMesh& RigidMesh, TConstArrayView<uint32> PartGfx, UAcRuntimeContentCacheDomain& Content,
		USkeletalMesh*& OutMesh, bool bWornGarments = false, const TMap<uint32, uint32>* Retarget = nullptr,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {});

	/** Composition inputs for a mesh this service built, or null for any other mesh. */
	const FAcRestoredOutfitCompose* FindCompose(const USkeletalMesh* Mesh) const;

	/** The per-bone boxes of a mesh this service built, or null for any other mesh. Cursor picking
	 *  tests them at the live pose: the outfit's bounds cover every pose the Classic rig was measured
	 *  in (#3499). Non-owning, current game-thread turn only. */
	const FAcRuntimeSkeletalBoundsBasis* FindBoundsBasis(const USkeletalMesh& Mesh) const;

	/** Drop every cached outfit and the archive (a reconfigured corpus). */
	void Reset();
	/** Read the worn catalog and its payloads again and rebuild every outfit on next use, keeping the rounded parts
	 *  (ac.WornReload); returns the payload directories the old catalog named. */
	TArray<FString> ReloadWorn();
	/** Write widths.json into the payload directory of every garment last built on SetupId: the retail part widths it
	 *  covers there, the reference other bodies widen it against (#4892; ac.WornWriteWidths). Returns the files written. */
	int32 WriteWornWidths(uint32 SetupId);

	/** Scales the per-frame build allowance while a loading hold covers the world (#4480); 1 otherwise. */
	void SetBuildBudgetScale(double Scale) { BuildBudgetScale = Scale; }

private:
	struct FOutfitKey
	{
		uint32 SetupId = 0;
		FObjectKey RigidMesh;
		TArray<uint32> PartGfx;
		/** The worn garments drawn (a hash of their directories); 0 when none. */
		uint32 Worn = 0;

		bool operator==(const FOutfitKey& Other) const
		{
			return SetupId == Other.SetupId && RigidMesh == Other.RigidMesh && PartGfx == Other.PartGfx && Worn == Other.Worn;
		}
		friend uint32 GetTypeHash(const FOutfitKey& Key)
		{
			uint32 Hash = HashCombine(HashCombine(GetTypeHash(Key.SetupId), GetTypeHash(Key.RigidMesh)), Key.Worn);
			for (const uint32 Gfx : Key.PartGfx)
			{
				Hash = HashCombine(Hash, GetTypeHash(Gfx));
			}
			return Hash;
		}
	};

	bool EnsureArchive();
	/** Record a baked garment's live palette recolour (its region map) in Out; nothing when it has no palette regions. */
	void AddGarmentRecolor(const struct FAcWornGarmentDraw& Garment, const FAcRuntimeSkeletalMeshData& MeshData,
		const FReferenceSkeleton& RigBones, const FAcRuntimeSkeletalCompose& Compose, TConstArrayView<uint32> PartGfx,
		const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content, int32 Slot, FAcRestoredOutfitCompose& Out);
	/** Record a garment tinted through its payload's palette.json: the covered parts' retail texels per palette index,
	 *  each surface in its current (overridden) texture; false when no covered part has a palette-indexed surface. */
	bool AddGarmentTint(const struct FAcWornGarmentDraw& Garment, FAcCreaturePilotPalette&& Palette,
		TConstArrayView<uint32> PartGfx, const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content,
		int32 Slot, FAcRestoredOutfitCompose& Out);
	/** Gfx's Restored piece; null with bOutPending while it rounds, or null when it has no geometry. */
	const FAcRuntimeStaticMeshData* FindPiece(uint32 Gfx, bool& bOutPending);
	void PruneOutfits();

	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	bool bArchiveTried = false;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> ClassicArchive;
	bool bClassicArchiveTried = false;
	struct FPieceJob
	{
		FAcRuntimeStaticMeshData Source;
		FAcRuntimeStaticMeshData Result;
		UE::Tasks::FTask Task;
	};
	/** Shared with the worker that rounds it, so thread-safe reference counting. */
	TMap<uint32, TSharedPtr<FPieceJob, ESPMode::ThreadSafe>> PendingPieces;
	uint64 BuildFrame = 0;
	int32 BuildsThisFrame = 0;
	double BuildBudgetScale = 1.0;
	TMap<uint32, FAcRestoredPartJoints> Joints;
	TSet<uint32> MissingJoints;
	/** Boxed: an outfit holds piece pointers across later inserts. */
	TMap<uint32, TUniquePtr<FAcRuntimeStaticMeshData>> Pieces;
	TSet<uint32> MissingPieces;
	TSet<FOutfitKey> FailedOutfits;
	TMap<FOutfitKey, TWeakObjectPtr<USkeletalMesh>> OutfitsByKey;
	TMap<FObjectKey, FAcRestoredOutfitCompose> ComposeByMesh;
	TMap<FObjectKey, FAcRuntimeSkeletalBoundsBasis> BoundsBasisByMesh;
	/** The retail part widths each garment (payload directory) last covered on each Setup (#4892). */
	TMap<TPair<FString, uint32>, TArray<FAcWornPartWidths>> MeasuredWidths;

	/** Remastered worn garments (ADR 0056), created on first Remastered use. */
	UPROPERTY(Transient)
	TObjectPtr<UAcWornGarments> WornGarments = nullptr;

	/** Roots the built outfit meshes; pruned when their rig goes away or the cache grows. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<USkeletalMesh>> OutfitMeshes;

	/** The flat per-part materials and their textures of the ac.WornDebugParts outfit being built (development builds),
	 *  held from their creation until its mesh holds them. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> DebugPartObjects;
};
