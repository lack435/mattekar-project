#pragma once

#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"

/**
 * The terrain distance-field and card builds that have not started (#9500). The shared representation
 * pool runs its tasks in the order they were added, so a terrain task carries no block: when it
 * starts, it takes the block nearest the player from here. The streamer drops a block that unloaded
 * before its build started.
 */
class FAcTerrainMeshRepQueue final
{
public:
	/** A block spawned again replaces its waiting build. */
	void Add(uint32 LandblockWord, TUniqueFunction<void()>&& Build);

	/** Game thread: the block the player stands in, and which waiting blocks are still loaded. */
	void Update(uint32 PlayerLandblock, TFunctionRef<bool(uint32 LandblockWord)> IsLoaded);

	/** Runs the nearest waiting build, on the calling thread. False when none waits. */
	bool RunNearest();

private:
	struct FEntry
	{
		uint32 LandblockWord = 0;
		TUniqueFunction<void()> Build;
	};

	FCriticalSection Mutex;
	/** In the order they were added, which breaks a tie in distance. */
	TArray<FEntry> Waiting;
	uint32 Center = 0;
	bool bHasCenter = false;
};
