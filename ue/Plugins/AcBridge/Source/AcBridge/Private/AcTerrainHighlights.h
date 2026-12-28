#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"

class UAcWorldStreamer;
class UMattekarPlayerSettings;
enum class EAcTerrainHighlightColor : uint8;

/**
 * #8413: Settings > Accessibility's terrain highlights. Unclimbable slopes tint every terrain triangle too steep to
 * stand on (AcTerrainMath::AcIsUnwalkableTriangle, the retail walkable limit); impassable water tints every landblock
 * that is water at all 81 vertices, the blocks physics stops a walker at. Display only: the client stays authoritative.
 * Remastered draws them through UAcTerrainHighlightDomain, Original View in its terrain pass.
 */
namespace AcTerrainHighlights
{
	/** A highlight's tint: the colour's own red, green and blue, and Alpha at OpacityPercent of the normal opacity. */
	FColor GetTint(EAcTerrainHighlightColor Color, uint8 NormalAlpha, float OpacityPercent);
	/** The player's tints (#9967), the same in Remastered (M_TerrainHighlight) and Original View. */
	FColor GetSlopeTint(const UMattekarPlayerSettings& Settings);
	FColor GetWaterTint(const UMattekarPlayerSettings& Settings);

	/** One landblock's highlight triangles, three corners each, in the block's UE frame: (x, -y, z) cm from its origin. */
	struct FBlockTriangles
	{
		TArray<FVector3f> Slope;
		TArray<FVector3f> Water;
	};

	/**
	 * Block's highlights from the heights and types the terrain renders (UAcWorldStreamer::GetTerrainVertex), each
	 * corner raised above the ground (by its kind's lift) so the tint draws over the surface it marks. False when the
	 * block has no terrain record.
	 */
	struct FBuildOptions
	{
		bool bSlopes = false;
		bool bWater = false;
		float SlopeLiftCentimeters = 0.0f;
		float WaterLiftCentimeters = 0.0f;
	};
	bool BuildBlock(const UAcWorldStreamer& Streamer, uint32 Block, const FBuildOptions& Options, FBlockTriangles& Out);
}
