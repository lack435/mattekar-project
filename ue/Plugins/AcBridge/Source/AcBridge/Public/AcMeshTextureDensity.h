#pragma once

#include "MeshUVChannelInfo.h"

struct FMeshDescription;

/**
 * Texture-streaming metadata for meshes the editor's full build never measures. The streamer asks
 * each texture for (slot UV density x component scale) texels per unit of screen size, so a slot
 * left at zero, or preset to a placeholder, streams blurred mips at every distance (#3662, #3671).
 * A cooked build cannot measure later (UStaticMesh::UpdateUVChannelData is editor-only), so a
 * runtime-built mesh carries what these return from its creation.
 */
namespace AcMeshTextureDensity
{
	/**
	 * Adds one polygon group's channel-0 measurement (every group's when PolygonGroup is INDEX_NONE)
	 * to a running weighted sum, as the full build measures a section: each triangle weighs
	 * sqrt(area) and measures sqrt(area / UV area) world centimetres per UV unit, and the outer 10%
	 * of a call's measurements are dropped. Any thread.
	 */
	ACBRIDGE_API void Accumulate(const FMeshDescription& Description, int32 PolygonGroup,
		float& InOutWeightedDensity, float& InOutWeight);

	/** A slot whose channel 0 carries the accumulated density; zero when nothing had UV area. */
	ACBRIDGE_API FMeshUVChannelInfo Measured(float WeightedDensity, float Weight);

	/** A slot whose material projects its textures instead of reading the mesh UVs: every channel
	 * takes the world centimetres one texture repeat covers, marked as an override. */
	ACBRIDGE_API FMeshUVChannelInfo Projected(float RepeatCentimeters);
}
