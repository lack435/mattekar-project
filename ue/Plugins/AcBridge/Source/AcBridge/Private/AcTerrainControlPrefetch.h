#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "Math/Vector.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FAcBakedTerrainReader;
struct FAcTerrainControlBuildScratch;

/** One landblock's terrain control data as SpawnTerrainGenerated uses it: plain bytes, no UObject. */
struct FAcTerrainControlPlanes
{
	/** Texels per side of IdxRgba and WtRgba; 0 when the block's control did not read. */
	int32 TextureSize = 0;
	TArray<uint8> IdxRgba;
	TArray<uint8> WtRgba;
	/** The textures carry the neighbours' gutter (false: a uniform block's 1x1 constant). */
	bool bPadded = false;
	bool bHasRoad = false;
	/** The block or its neighbours' gutter can draw the obsidian plains surface (#9352). */
	bool bShowsObsidian = false;
	/** The cells where no volcanic surface can show, one bit each (AcQuietVolcanicGround). */
	uint64 QuietCells = 0;
	/** The block's own planes in the blob's texel format, Resolution texels per side. */
	TArray<uint8> Idx;
	TArray<uint8> Wt;
	int32 Resolution = 0;
	/** The index plane with its gutter, still in the blob's format; only when asked for. */
	TArray<uint8> PaddedIdx;
};

/**
 * Prepares terrain control data on workers before the block that needs it spawns (#9385). Reading and inflating
 * nine blocks' planes and filtering them was half of a terrain spawn on the game thread, and it depends only on
 * the control blob, so nothing can make a prepared block stale. The caller asks early for the blocks the player
 * is about to bring into range; a block taken before a worker reached it is prepared by the caller's own thread.
 */
class FAcTerrainControlPrefetch final
{
public:
	explicit FAcTerrainControlPrefetch(FAcBakedTerrainReader& InReader);
	~FAcTerrainControlPrefetch();
	FAcTerrainControlPrefetch(const FAcTerrainControlPrefetch&) = delete;
	FAcTerrainControlPrefetch& operator=(const FAcTerrainControlPrefetch&) = delete;

	/**
	 * Starts preparing a block unless it already is. bHeld: the player waits in portal space for it. Background workers
	 * can stand still for seconds while pipelines compile, and the spawn then waits for them (#10122), so a block a
	 * background worker has not finished is prepared again.
	 */
	void Request(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx, bool bHeld = false);
	/** The block's planes: the prepared ones, or prepared here. Forgets the block. */
	FAcTerrainControlPlanes Take(uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx);
	bool IsRequested(uint32 LandblockWord) const { return Tasks.Contains(LandblockWord); }
	/** A requested block's planes are there to take. */
	bool IsReady(uint32 LandblockWord) const;
	/** Forgets every finished block Keep refuses; one still being prepared goes on a later call. */
	void Prune(TFunctionRef<bool(uint32 LandblockWord)> Keep);
	/** Frees what background workers finished after a hold had it prepared again. */
	void DropSuperseded();
	/** Waits for the workers and forgets everything; the reader's files may close afterwards. */
	void Reset();
	/** Releases idle worker scratch buffers after an arrival burst. */
	void TrimScratch();
	int32 Num() const { return Tasks.Num(); }
	SIZE_T GetCachedScratchBytes() const;

	/**
	 * The blocks that enter the (2 * Radius + 1)^2 window if the player crosses an edge of their block that is
	 * nearer than MarginMeters: one strip per near edge, both and the corner's when two are near. LocalMeters is the
	 * player's place in Center's block.
	 */
	static void CollectApproachingBlocks(uint32 CenterWord, const FVector& LocalMeters, double MarginMeters,
		int32 Radius, TSet<uint32>& Out);

	/** The work itself; safe on any thread while the reader's files stay open. */
	static FAcTerrainControlPlanes Build(FAcBakedTerrainReader& Reader, uint32 LandblockWord, int32 Padding, bool bKeepPaddedIdx);

private:
	static constexpr int32 MaxCachedScratches = 8;
	static constexpr SIZE_T MaxScratchBytes = 2 * 1024 * 1024;
	static FAcTerrainControlPlanes BuildWithScratch(FAcBakedTerrainReader& Reader, uint32 LandblockWord, int32 Padding,
		bool bKeepPaddedIdx, FAcTerrainControlBuildScratch& Scratch);
	TUniquePtr<FAcTerrainControlBuildScratch> AcquireScratch();
	void ReleaseScratch(TUniquePtr<FAcTerrainControlBuildScratch> Scratch);

	FAcBakedTerrainReader& Reader;
	TMap<uint32, UE::Tasks::TTask<FAcTerrainControlPlanes>> Tasks;
	/** Requested without bHeld. */
	TSet<uint32> BackgroundWords;
	/** Background tasks prepared again for a hold. They read through the reader until they end. */
	TArray<UE::Tasks::TTask<FAcTerrainControlPlanes>> Superseded;
	mutable FCriticalSection ScratchLock;
	TArray<TUniquePtr<FAcTerrainControlBuildScratch>> FreeScratches;
};
