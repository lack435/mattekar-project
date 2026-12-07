#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/Map.h"

class UMaterialInstanceDynamic;

namespace AcWorldStreamerVolcanic
{
	/**
	 * Discover every volcanic ground landblock and its rebase-stable ellipse envelope from
	 * WorldTerrain: Aerlinthe's 123 island blocks keep their exact accepted envelope, and every
	 * non-Aerlinthe active volcanic cluster (Lava 25 / DryAsh 26) gets an automatically fitted
	 * bounding ellipse covering its active vertices plus a tight transition rim.
	 */
	void BuildVolcanicGroundEnvelopes(
		const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
		int32 VertexDim,
		float CellSizeM,
		TMap<uint32, FAcVolcanicGroundEnvelope>& OutEnvelopes);

	/**
	 * Apply the accepted volcanic ground-surface parameters to one terrain material instance.
	 *
	 * Both terrain spawn paths (runtime heightmesh and imported fallback mesh) must receive the
	 * SAME set: the per-landblock strength gate AND the rebase-stable eligibility ellipse. A MID that
	 * only receives the strength inherits the material defaults for the ellipse (centre 0, radii 1),
	 * so its eligibility collapses to zero and the block silently falls back to the retail texture
	 * array; that is what put 12 m retail lava tiles next to remastered crust across the caldera.
	 */
	void ApplyVolcanicGroundParameters(
		UMaterialInstanceDynamic* MID,
		const FAcVolcanicGroundEnvelope* Envelope,
		bool bRemasteredWorldArt);
}
