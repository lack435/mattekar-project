#pragma once

#include "AcItemRecolor.h"
#include "AcItemReplacement.h"
#include "AcRestoredCharacterParts.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcWornGarments.h"
#include "ReferenceSkeleton.h"
#include "Tasks/Task.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"

#include <atomic>

#include "AcRestoredOutfits.generated.h"

struct FAcGarmentHinge;
struct FAcGarmentSeams;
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
	/** Of those, the parts whole garments cover, and the first of the garments' slots (INDEX_NONE with none). */
	uint64 GarmentParts = 0;
	int32 FirstGarmentSlot = INDEX_NONE;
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
	/** An input is not ready yet (a piece still rounding or a follower mesh not resident); keep the current look and
	 *  ask again later. */
	Pending,
	/** A few frames at most: its joint table or a piece is still being read off the disk (#9434), or every input is in and
	 *  the outfit is being put together off the game thread or waits for a later frame's build allowance. Keep the current
	 *  look and ask again. */
	Building,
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
	/** Whether the last FindOrBuild still waited for a record a worker reads. */
	bool IsReadingInputs() const { return bReadingInputs; }
	/** Whether one of those records was a part's piece. */
	bool IsReadingPieces() const { return bReadingPieces; }
	/** Whether any of these parts draws a rounded piece, not a Classic mesh too dense to round. */
	bool HasRoundedPiece(TConstArrayView<uint32> PartGfx) const;
	/** Start reading what an outfit of these parts needs (0 for a part not known yet), before its rig is in (#9434). */
	void Prefetch(uint32 SetupId, TConstArrayView<uint32> PartGfx);
	/** This Setup's joint table (each part's parent part), or null when the archive has none or, with bOutPending, while a
	 *  worker reads it: ask again next frame. */
	const FAcRestoredPartJoints* FindJoints(uint32 SetupId, bool* bOutPending = nullptr);

	/** The outfit mesh for PartGfx (one GfxObj per rig part, 0 = no geometry), built on demand. With
	 *  bWornGarments (Characters Remastered), registered worn garments (ADR 0056) take the parts they replace, and a
	 *  registered piece takes a swapped part for the texture set the object's overrides (Retarget, old -> new) make;
	 *  a null Retarget (the overrides are not known yet) chooses no piece. PaletteFor gives a part's live palette, which
	 *  with the overrides says whether the wearer has a look a garment is for. bKeepGeometry keeps the vertices and
	 *  triangles of a mesh this call starts readable after they are uploaded (FAcRuntimeSkeletalMesh::Prepare). */
	EAcRestoredOutfitResult FindOrBuild(uint32 SetupId, const FAcRuntimeSkeletalCompose& Compose,
		USkeletalMesh& RigidMesh, TConstArrayView<uint32> PartGfx, UAcRuntimeContentCacheDomain& Content,
		USkeletalMesh*& OutMesh, bool bWornGarments = false, const TMap<uint32, uint32>* Retarget = nullptr,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {}, bool bKeepGeometry = true,
		TFunctionRef<TConstArrayView<uint32>(int32 Part)> PaletteFor = [](int32) { return TConstArrayView<uint32>(); });

	/** Composition inputs for a mesh this service built, or null for any other mesh. */
	const FAcRestoredOutfitCompose* FindCompose(const USkeletalMesh* Mesh) const;

	/** The per-bone boxes of a mesh this service built, or null for any other mesh. Cursor picking
	 *  tests them at the live pose: the outfit's bounds cover every pose the Classic rig was measured
	 *  in (#3499). Non-owning, current game-thread turn only. */
	const FAcRuntimeSkeletalBoundsBasis* FindBoundsBasis(const USkeletalMesh& Mesh) const;

	/** Start reading the registered worn garments' payloads off the game thread (UAcWornGarments::Prewarm). */
	void PrewarmWornGarments();

	/** Drop every cached outfit and the archive (a reconfigured corpus). */
	void Reset();
	/** How often any outfits were dropped (Reset, ReloadWorn): an outfit found before the last time must be found again. */
	static uint32 GetReloads() { return Reloads; }
	virtual void BeginDestroy() override;
	/** Read the worn catalog and its payloads again and rebuild every outfit on next use, keeping the rounded parts
	 *  (ac.WornReload); returns the payload directories the old catalog named. */
	TArray<FString> ReloadWorn();
	/** Write widths.json into the payload directory of every garment last built on SetupId: the retail part widths it
	 *  covers there, the reference other bodies widen it against (#4892; ac.WornWriteWidths). Returns the files written. */
	int32 WriteWornWidths(uint32 SetupId);

	/** The per-frame build allowance while a loading hold covers the world: one build a frame, scaled by the
	 *  Frame Rate Limit (#4480), so the tunnel keeps its frame rate (#8607). Outside a hold, the usual two. */
	void SetHoldBuildPacing(bool bInHolding, double Scale)
	{
		bHolding = bInHolding;
		BuildBudgetScale = Scale;
	}

private:
	friend class FAcKeptOutfitTest;
	static inline uint32 Reloads = 0;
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

	/** An outfit's geometry put together from its pieces, with its garments fitted on, its joints cut and its render
	 *  buffers filled: pure mesh work, 5-15 ms for a townsman (#9372) and 30 ms or more for a robe (#9280), so it runs off
	 *  the game thread. It reads the pieces (Pieces, and AcItemReplacement's payloads) and the garments' payloads and
	 *  fits, which WornGarments owns: WaitForOutfitJobs runs before any of those are dropped. Everything else it holds
	 *  itself. */
	struct FOutfitJob
	{
		FReferenceSkeleton RigBones;
		FAcRestoredPartJoints Joints;
		TArray<FAcRestoredOutfitPiece> Pieces;
		TArray<FAcWornGarmentDraw> Garments;
		TArray<FTransform> PartBinds;
		TArray<FVector3f> PartScales;
		/** The retail mesh of each covered part; empty for the others. */
		TArray<TOptional<FAcRuntimeStaticMeshData>> RetailParts;
		FTransform RootBind = FTransform::Identity;
		int32 FirstGarmentSlot = 0;
		bool bWiden = true;
		bool bPlace = true;
		bool bKeepGeometry = true;

		/** The outfit to draw, and as many coarser levels as the garment with the most has. */
		FAcRuntimeSkeletalMeshData Mesh;
		TArray<FAcRuntimeSkeletalMeshData> Coarser;
		/** The outfit before its joints were cut, when they were: what a garment's recolour projects from. */
		FAcRuntimeSkeletalMeshData Uncut;
		TSharedPtr<const FAcGarmentSeams> Seams;
		/** The garments' hinged plates, on bones Mesh and Coarser share. */
		TArray<FAcGarmentHinge> Hinges;
		FAcRuntimeSkeletalBoundsBasis BoundsBasis;
		/** Mesh and Coarser with their render buffers filled. */
		TSharedPtr<FAcRuntimeSkeletalPrepared> Prepared;
		/** Per garment. */
		TArray<TArray<FAcWornPartWidths>> Widths;
		TArray<TArray<FAcWornPartWidening>> Widening;
		/** Why the outfit cannot be built; empty when it can. */
		FString Error;
		/** Why its joints could not be cut; it then draws whole. */
		FString SplitError;

		uint64 LastAskedFrame = 0;
		UE::Tasks::FTask Task;
	};
	/** Everything a job needs for its garments but its first garment's slot. */
	static void SetGarmentInputs(FOutfitJob& Job, TConstArrayView<FAcWornGarmentDraw> Garments,
		TConstArrayView<FTransform> RigPose, TConstArrayView<FVector3f> PartScales, TConstArrayView<uint32> PartGfx,
		const TBitArray<>& Covered);
	/** A job's steps, in order; each does nothing once Error is set. */
	static void AssemblePieces(FOutfitJob& Job);
	static void FitGarments(FOutfitJob& Job);
	static void CutJoints(FOutfitJob& Job);
	static void FillBuffers(FOutfitJob& Job);
	/** Forget the finished jobs nobody has asked for in a while. */
	void DropUnaskedJobs();
	void WaitForOutfitJobs();

	bool EnsureArchive();
	/** Record a baked garment's live palette recolour (its region map) in Out, read
	 *  from the garment's Section of the outfit before its joints were cut (MeshData); nothing when it has no palette regions. */
	void AddGarmentRecolor(const struct FAcWornGarmentDraw& Garment, const FAcRuntimeSkeletalMeshData& MeshData,
		const FAcRuntimeSkeletalMeshSection& Section, const FReferenceSkeleton& RigBones, const FAcRuntimeSkeletalCompose& Compose, TConstArrayView<uint32> PartGfx,
		const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content, int32 Slot, FAcRestoredOutfitCompose& Out);
	/** Record a garment tinted through its payload's palette.json: the covered parts' retail texels per palette index,
	 *  each surface in its current (overridden) texture; false when no covered part has a palette-indexed surface. */
	bool AddGarmentTint(const struct FAcWornGarmentDraw& Garment, FAcCreaturePilotPalette&& Palette,
		TConstArrayView<uint32> PartGfx, const FAcCharacterTextureRemaps& Remaps, UAcRuntimeContentCacheDomain& Content,
		int32 Slot, FAcRestoredOutfitCompose& Out);
	enum class EPiece : uint8
	{
		Ready,
		/** A worker is reading it off the disk. */
		Reading,
		/** It is read, and a worker rounds it. */
		Rounding,
		/** It has no geometry: the part draws nothing, as in Classic. */
		Missing,
	};
	/** Gfx's Restored piece, null unless OutState is Ready. Reads and rounds it off the game thread when first asked. */
	const FAcRuntimeStaticMeshData* FindPiece(uint32 Gfx, EPiece& OutState);
	/** Ask for every part's piece, and for the Classic mesh of each part a garment covers, so all of an outfit's reading
	 *  and rounding runs in parallel. Sets the flags for what is still in work and leaves them otherwise. */
	void RequestPieces(TConstArrayView<uint32> PartGfx, const TBitArray<>& Covered, bool& bOutReading, bool& bOutRounding);
	void PruneOutfits();

	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive;
	bool bArchiveTried = false;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> ClassicArchive;
	bool bClassicArchiveTried = false;
	struct FPieceJob
	{
		/** The rounded mesh, or the Classic one when it is too dense to round; unset when the record cannot be read. */
		TOptional<FAcRuntimeStaticMeshData> Result;
		/** Ready once a worker is done with Result. */
		std::atomic<EPiece> State = EPiece::Reading;
		/** Whether Result is rounded. */
		bool bRounded = false;
	};
	/** Shared with the worker that reads and rounds it, so thread-safe reference counting. */
	TMap<uint32, TSharedPtr<FPieceJob, ESPMode::ThreadSafe>> PendingPieces;
	/** Outfits being put together, or ready and not yet asked for again. */
	TMap<FOutfitKey, TSharedPtr<FOutfitJob, ESPMode::ThreadSafe>> OutfitJobs;
	uint64 BuildFrame = 0;
	int32 BuildsThisFrame = 0;
	double BuildBudgetScale = 1.0;
	bool bHolding = false;
	TMap<uint32, FAcRestoredPartJoints> Joints;
	TSet<uint32> MissingJoints;
	bool bReadingInputs = false;
	bool bReadingPieces = false;
	TSet<uint32> RoundedPieces;
	/** Joint tables a worker is reading; unset when the record cannot be read. */
	TMap<uint32, UE::Tasks::TTask<TOptional<FAcRestoredPartJoints>>> PendingJoints;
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
