#pragma once

#include "AcRuntimeStaticMesh.h"

/**
 * restored-part rounding (issue #2722), run in the game rather than at install: one GfxObj's
 * Classic part mesh PN-triangle rounded at the highest level (2..4) whose output stays within
 * TriangleBudget triangles, then welded. Only interior edges whose two triangles agree on
 * position and normal curve, within a normal gate; each bulge is capped by its edge length, and
 * every corner sinks by the area-weighted mean bulge around it so the surface keeps its volume.
 * Hard edges (armor rims, flat caps) stay sharp. Pure and thread-safe: the outfit service runs it
 * on a worker as characters come into view.
 */
namespace AcRestoredPartRounding
{
	inline constexpr int32 TriangleBudget = 1200;
	inline constexpr float GateDegrees = 110.0f;
	inline constexpr float BulgeCap = 0.2f;

	/** The PN level for a piece of SourceTriangles triangles, or 1 when it is too dense to round
	 *  within the budget (the Classic mesh is then the piece). */
	int32 LevelFor(int32 SourceTriangles);

	/** Round In into Out at Level (2..4). Sections keep their surfaces, in ascending surface order. */
	void Round(const FAcRuntimeStaticMeshData& In, int32 Level, FAcRuntimeStaticMeshData& Out);
}
