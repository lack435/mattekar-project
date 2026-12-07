#pragma once

#include "CoreTypes.h"

// Re-adds every primitive to its scene when dynamic shadows come back on, so things that were
// already in the world cast shadows again.
//
// The engine builds a primitive's cached shadow-depth draw commands when the primitive is added to
// the scene, and skips them while r.ShadowQuality is 0 (FShadowDepthPassMeshProcessor::
// TryAddMeshBatch). Nothing rebuilds them when the quality is raised again, so a world entered at
// Low shadows kept every character, creature and prop shadowless after the player chose High,
// while anything spawned afterwards cast normally. This watches r.ShadowQuality (whichever path
// sets it: the settings menu, the editor's Scalability menu, the console) and, when it goes from
// off to on, recreates every component's render state once on the next tick (the engine's own
// remedy for cached-state cvars, as Lumen and distance fields do). The change costs one hitch; a
// change between two shadowed tiers costs nothing.
namespace AcShadowCasterRefresh
{
	void Startup();
	void Shutdown();

	// How many refreshes have run since startup (the automation test's observable).
	int32 GetRefreshCount();
}
