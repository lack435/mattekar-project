#pragma once

#include "AcMapPoi.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"

/**
 * The world map's place names (ADR 0026): which locations are named at a zoom, and where each name goes so none
 * covers another or another location's symbol. Layout only: the surface measures and paints.
 */
namespace AcMapPlaceLabels
{
	/** The most zoomed-out tile level a location's name shows at; INDEX_NONE when it is never named. */
	int32 MaximumLabelLevel(const FString& Category, EAcMapPoiOrigin Origin);

	/** How much of a name shows at a continuous zoom: whole at or closer than its level, gone one step further out. */
	float LabelAlpha(int32 MaximumLevel, double ContinuousZoom);

	/** Which names win a crowded spot: towns first, then outposts, portals, landmarks, markers, dungeons and the rest. */
	int32 LabelPriority(const FString& Category, EAcMapPoiOrigin Origin);

	struct FCandidate
	{
		/** The caller's own index for the location. */
		int32 Index = INDEX_NONE;
		/** The symbol's centre and half its size (surface units). */
		FVector2D Anchor = FVector2D::ZeroVector;
		double IconHalf = 0.0;
		FVector2D TextSize = FVector2D::ZeroVector;
		int32 Priority = 0;
		/** Hovered, focused or pinned: named first, wherever it is. */
		bool bEmphasized = false;
	};

	/** Something drawn that a name must not cover: a location's symbol, a region's name, the player's arrow. */
	struct FObstacle
	{
		FBox2D Box = FBox2D(ForceInit);
		/** A name ranked before this may cover it (a town's over a vendor's purse); AlwaysClear never. */
		int32 Priority = AlwaysClear;
		static constexpr int32 AlwaysClear = -1;
	};

	struct FPlacement
	{
		int32 Index = INDEX_NONE;
		/** The name's top-left corner (surface units). */
		FVector2D Position = FVector2D::ZeroVector;
	};

	/**
	 * Places each candidate's name to the right of its symbol, else to its left, in priority order (emphasized first):
	 * a name that would cover a placed name, an obstacle it does not rank before, or leave the surface, is left out.
	 */
	void Place(TConstArrayView<FCandidate> Candidates, TConstArrayView<FObstacle> Obstacles, const FVector2D& SurfaceSize,
		TArray<FPlacement>& OutPlacements);
}
