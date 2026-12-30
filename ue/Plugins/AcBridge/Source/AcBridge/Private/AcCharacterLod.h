#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "Containers/ArrayView.h"

enum class EAcCharacterDetail : uint8;
class UMaterialInterface;
class USkeletalMesh;
class USkeleton;

/** A payload's measured level-of-detail rule (lods.json, tools/creature_pilot/lods.py): the rest radius its screen
 *  sizes are measured against and, per coarser level, the smallest screen size at which that level's surface moves at
 *  most 2 px at 4K. Empty: the payload has no coarser levels. */
struct FAcCharacterLodRule
{
	double RadiusCm = 0;
	TArray<double, TInlineAllocator<4>> MinScreenSizes;
};

/** What a Character Detail tier allows (#4534): the triangles every character may draw together, how much sooner
 *  than its comfort thresholds a character steps down (as foliage.LODDistanceScale does for instanced meshes), how
 *  far its measured floors relax (their 2 px at 4K budget times this), and the bytes remastered creature payloads may
 *  hold Near together (ADR 0057 phase 3; the video memory headroom caps it further). */
struct FAcCharacterLodTier
{
	int64 TriangleBudget = 1000000;
	double DistanceScale = 1.0;
	double FloorScale = 1.0;
	int64 NearPayloadBytes = 1024ll << 20;
};

/** One remastered creature the crowd budget places (#4527). */
struct FAcCharacterLodCandidate
{
	/** UE's bounds-sphere screen size (1 fills the screen); 0 when it was not drawn recently. */
	double ScreenSize = 0;
	/** Triangles at each level of detail, finest first. */
	TArray<int32, TInlineAllocator<4>> Triangles;
	/** Per coarser level, the smallest screen size it may draw at (FAcCharacterLodRule); none: no floor. */
	TArray<double, TInlineAllocator<4>> Floors;
	/** The level it drew last, INDEX_NONE for a new one. */
	int32 Previous = INDEX_NONE;
};

/**
 * Levels of detail for remastered creatures (#4527). Their payloads are dense (about 100k triangles for an Olthoi) and
 * a room can hold dozens: every one is skinned, drawn in several passes and rebuilt for ray tracing each frame, on or
 * off screen. Each payload carries coarser levels (lod1/mesh.json onward); a creature draws the level its screen size
 * asks for, and while the creatures together would draw more than a triangle budget, the least prominent step down
 * first, so the few that fill the screen keep their detail. Ray tracing always uses a coarse level.
 */
namespace AcCharacterLod
{
	/** ac.CharacterLod.Force holds every budgeted character at one level, to judge it. */
	bool IsLevelForced();

	/** Screen sizes below which a creature drops to the next level (levels 1, 2, 3). */
	constexpr double ScreenSizes[] = {0.30, 0.12, 0.04};
	/** The level ray tracing draws at least (the shadows and bounce light of a creature do not need its detail). */
	constexpr int32 RayTracingMinLevel = 2;

	/** Build a creature's drawn mesh with its coarser levels, on Skeleton (a new one when null); each level's engine
	 *  screen size is the finer of ScreenSizes and its measured floor in Rule. */
	USkeletalMesh* BuildMesh(const FAcRuntimeSkeletalMeshData& Detail, TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser,
		const FAcCharacterLodRule& Rule, TConstArrayView<UMaterialInterface*> Materials, USkeleton* Skeleton, FString& OutError);

	/** Any thread: the levels of BuildMesh, checked and with their render buffers filled. Null with OutError when refused.
	 *  bKeepGeometry as FAcRuntimeSkeletalMesh::Prepare. */
	TSharedPtr<FAcRuntimeSkeletalPrepared> PrepareMesh(const FAcRuntimeSkeletalMeshData& Detail,
		TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser, const FAcCharacterLodRule& Rule, FString& OutError,
		bool bKeepGeometry = true);
	/** Game thread: BuildMesh's mesh from what PrepareMesh filled for the same Detail (its buffers are taken). */
	USkeletalMesh* BuildPreparedMesh(const FAcRuntimeSkeletalMeshData& Detail, FAcRuntimeSkeletalPrepared& Prepared,
		TConstArrayView<UMaterialInterface*> Materials, USkeleton* Skeleton, FString& OutError);

	/** Read lods.json for a payload with Levels coarser levels: its format, a positive radius and one positive,
	 *  non-increasing minimum screen size per level. */
	bool ReadRule(const FString& Json, int32 Levels, FAcCharacterLodRule& OutRule, FString& OutError);

	/**
	 * The level each candidate draws: by screen size against the finer of ScreenSizes and its floors (a level changes
	 * only once its size is 15% past the threshold, so one standing near it does not flicker), the coarsest when not
	 * drawn recently, then, while the total passes TriangleBudget (0: no budget), the least prominent step down first,
	 * each as far as its floors allow before the next moves. No level is ever drawn above its floor.
	 */
	TArray<int32> Choose(TConstArrayView<FAcCharacterLodCandidate> Candidates, int64 TriangleBudget);
	/** As above, under a Character Detail tier: comfort thresholds divided by its distance scale, floors times its floor
	 *  scale (a coarser tier steps down sooner and accepts a bigger move at a swap). */
	TArray<int32> Choose(TConstArrayView<FAcCharacterLodCandidate> Candidates, const FAcCharacterLodTier& Tier);

	/** The level a screen size asks for by the comfort thresholds alone (ScreenSizes), for a character the crowd budget
	 *  does not place (one whose mesh has no coarser levels). */
	int32 ComfortLevel(double ScreenSize);

	/** How many frames apart a character re-solves its pose (#4702): every frame at levels 0 and 1, every 2nd at level 2,
	 *  every 4th at level 3 or coarser or once it has not been drawn lately. Level INDEX_NONE (unplaced) is level 0. */
	int32 PoseInterval(int32 Level, bool bDrawnLately);

	/** Whether a character posed every Interval frames re-solves on Frame; spread by its object id, so a crowd does not
	 *  solve together. */
	bool IsPoseDue(uint64 Frame, uint32 ObjectId, int32 Interval);

	/** The tier a Character Detail setting gives. */
	FAcCharacterLodTier TierFor(EAcCharacterDetail Detail);

	/** The screen size below which a creature of a payload with Rule draws its coarsest level under Tier, as Choose places
	 *  it before the budget: the threshold into that level, the finer of the comfort table and its floor. A payload with
	 *  no coarser levels takes the last comfort threshold. ADR 0057 holds a payload Near above it. */
	double CoarsestScreenSize(const FAcCharacterLodRule& Rule, const FAcCharacterLodTier& Tier);
}
