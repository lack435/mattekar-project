#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/Box2D.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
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

	/** ac.TerrainRadius, clamped to [MinRadius, MaxRadius]; the character scene's own while one is drawn. */
	int32 GetRadius();
	/** The same without a character scene: the window once the player is in the world. */
	int32 GetPlayerRadius();
	/** A place behind character select (#9476): what its camera can see of the window around it is streamed. */
	struct FScenePlace
	{
		uint32 Landblock = 0;
		/** Where the figure stands, in absolute Unreal centimetres (no world origin). */
		FVector FigureCm = FVector::ZeroVector;
		/** The Unreal yaw the camera looks along, in degrees. */
		double CameraYaw = 0.0;
		bool operator==(const FScenePlace& Other) const = default;
	};
	/** Streams Places, the one shown first, each with a window of Radius (under MinRadius), in the player's stead. */
	void SetScene(int32 Radius, TConstArrayView<FScenePlace> Places);
	/** The window is the player's again. */
	void ClearScene();
	/** A character scene is drawn. */
	bool IsScene();
	TConstArrayView<FScenePlace> GetScenePlaces();
	/** The places to dress: the scene's, else the player's one. */
	int32 CountViews();
	/** Changes with the places streamed. */
	uint32 GetSceneRevision();
	/** How many landblocks Landblock is from the player's, or from the nearest place of a scene. */
	int32 DistanceTo(uint32 Landblock, uint32 PlayerLandblock);
	/** Landblock is within Radius of the player's, or of any place of a scene. */
	bool IsNear(uint32 Landblock, uint32 PlayerLandblock, int32 Radius);
	/** Landblock's buildings and scenery are wanted: always the player's, a scene's only where its camera may see them. */
	bool WantsPlacements(uint32 Landblock);
	/** The box, in absolute Unreal centimetres, may be in a scene's view; always so without one. */
	bool MaySee(const FBox2D& AbsoluteCm);
	/** Place's camera may see ground in the landblocks (MinX, MinY) to (MaxX, MaxY). */
	bool MaySeeBlocks(const FScenePlace& Place, int32 MinX, int32 MinY, int32 MaxX, int32 MaxY);
	/** The same for the room at Local, in metres in Landblock: one out of sight shows through no window. */
	bool WantsRoom(uint32 Landblock, const FVector2D& Local);
	/** Calls Visit(landblock, its distance from its window's centre) for the window around PlayerLandblock, and for
	 *  every place of a scene (they may overlap). */
	template <typename VisitType>
	void ForEachLandblock(uint32 PlayerLandblock, VisitType&& Visit)
	{
		const int32 Radius = GetRadius();
		const auto VisitWindow = [Radius, &Visit](uint32 Center)
		{
			const int32 CenterX = (Center >> 8) & 0xFF;
			const int32 CenterY = Center & 0xFF;
			for (int32 X = FMath::Max(CenterX - Radius, 0); X <= FMath::Min(CenterX + Radius, 0xFF); ++X)
			{
				for (int32 Y = FMath::Max(CenterY - Radius, 0); Y <= FMath::Min(CenterY + Radius, 0xFF); ++Y)
				{
					Visit(static_cast<uint32>((X << 8) | Y), FMath::Max(FMath::Abs(X - CenterX), FMath::Abs(Y - CenterY)));
				}
			}
		};
		VisitWindow(PlayerLandblock);
		for (const FScenePlace& Place : GetScenePlaces())
		{
			if (Place.Landblock != PlayerLandblock)
			{
				VisitWindow(Place.Landblock);
			}
		}
	}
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
