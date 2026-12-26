#pragma once

#include "CoreTypes.h"

// Rebuilds the global distance field once per arrival, and once more for a block whose field came late (#9658).
//
// Lumen composes the global field on the first frames of a new view, while the meshes around it still
// have only their coarsest distance field loaded. The engine composes it again when the finer fields
// arrive only for the two innermost clipmaps (50 m), so past that the coarse ground stayed until the
// player walked there: it stood above the real ground along every crease at the foot of a slope, shut
// out the sky light, and left a straight sunlit-yellow strip in the snow.
//
// A rebuild is one frame's compute work (1.7 ms on an RTX 4090). Walking needs none: the fields are loaded
// by the time a clipmap reaches them.
namespace AcDistanceFieldRebuild
{
	// Portal space starts to collapse: rebuild while it still covers the view, so the light does not shift in sight.
	void RequestForArrival();

	// A field near the camera attached after its block was drawn (a first visit). Requests close together share
	// one rebuild, and these rebuilds keep a minimum gap from the previous one.
	void RequestForLateField();

	// Drops whatever is pending.
	void Shutdown();

	// How many rebuilds have run since startup (the automation test's observable).
	int32 GetRebuildCount();
}
