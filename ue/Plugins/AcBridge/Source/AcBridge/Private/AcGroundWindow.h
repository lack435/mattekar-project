#pragma once

#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Util/AcFrameMath.h"

/**
 * The streamed ground window (#4714): terrain, buildings (scene), scenery and surface interiors stream in the
 * (2 * Radius + 1)^2 landblocks around the player's. The radius is the Landscape quality tier's
 * (ac.TerrainRadius in DefaultScalability.ini [LandscapeQuality@N]), read live: a smaller window retires the
 * blocks it leaves under the ordinary retirement budget, a larger one streams the new ring in under the travel
 * budget.
 *
 * Past the window the far terrain (#4719, UAcFarTerrainDomain) draws coarse ground out to the far radius
 * (ac.FarTerrainRadius, also per Landscape tier). The visible ground ends at the larger of the two; the horizon
 * ring stands just past it and the weather fog's cutoff past the ring, so both follow it. The cutoff keeps the
 * sky and the moons out of the fog; the clouds stay out through r.VolumetricCloud.HeightFog 0 (an engine fork
 * switch, DefaultEngine.ini), so the cutoff no longer has to stop short of the cloud base.
 */
namespace AcGroundWindow
{
	/** Portal release waits on scenery out to 3 blocks (AcWorldStreamer), so the window never goes under it. */
	constexpr int32 MinRadius = 3;
	/** The largest window: what each extra ring of streamed buildings and scenery costs bounds it. */
	constexpr int32 MaxRadius = 8;
	/** High's window, and the one before #4714. */
	constexpr int32 DefaultRadius = 7;
	/** Most landblocks a window holds: bounds per-block resources sized by the window. */
	constexpr int32 MaxLandblocks = (2 * MaxRadius + 1) * (2 * MaxRadius + 1);
	/** The far terrain's largest reach in landblocks (~9.6 km ahead); 0 (or one inside the window) draws none. */
	constexpr int32 MaxFarRadius = 48;

	/** ac.TerrainRadius, clamped to [MinRadius, MaxRadius]. */
	int32 GetRadius();
	/** ac.FarTerrainRadius, clamped to [0, MaxFarRadius]; 0 when ac.FarTerrain is off. */
	int32 GetFarRadius();
	/** How far ground reaches in landblocks: the larger of the window and the far terrain. */
	int32 GetVisibleRadius();

	/** The farthest ground from the view within Radius: its corner, seen from the far corner of the player's block. */
	constexpr double FarthestGroundCm(int32 Radius)
	{
		return UE_DOUBLE_SQRT_2 * (Radius + 1) * AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	}
	/**
	 * The horizon ring's distance past the farthest ground: what it was before the radius became a setting (the
	 * ring at 2350 m around the High window), so a camera boom of that much never puts ground outside the ring.
	 */
	constexpr double HorizonRingMarginCm = 235000.0 - FarthestGroundCm(DefaultRadius);
	/** The ring around ground that reaches VisibleRadius landblocks (GetVisibleRadius). */
	constexpr double HorizonRingRadiusCm(int32 VisibleRadius)
	{
		return FarthestGroundCm(VisibleRadius) + HorizonRingMarginCm;
	}
	/** How far below eye level the horizon ring reaches. */
	constexpr double HorizonRingDepthCm = 80000.0;
	/**
	 * The weather fog's cutoff for ground that reaches VisibleRadius landblocks: past the whole horizon ring (its
	 * lower rim included), so fog reaches all of it, and never nearer than 2.5 km.
	 */
	float SkyFogCutoffCm(int32 VisibleRadius);
}
