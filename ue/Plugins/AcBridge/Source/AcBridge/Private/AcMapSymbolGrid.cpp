#include "AcMapSymbolGrid.h"

#include "AcMapInteraction.h"
#include "AcMapPlaceLabels.h"
#include "Containers/Set.h"
#include "MattekarMapSubsystem.h"

/** How many cells from its own a symbol may move to find a free one. */
static constexpr int32 GSearchCells = 2;
/** The cell against the drawn symbol's square: a little under its ink, so neighbours sit snug without a gap. */
static constexpr double GCellShare = 0.85;

/** A lone personal marker: the player put it on an exact spot, which the grid never moves it from. */
static bool IsHeldMarker(const FMattekarMapPoiFeature& Feature)
{
	return Feature.Origin == EAcMapPoiOrigin::Personal && Feature.Count == 1;
}

double AcMapSymbolGrid::CellPixels(int32 TileLevel)
{
	// Sized for the largest symbol drawn at the level: a group's, from level 1 out; level 0 groups nothing (each
	// location is its own symbol there), so its cells fit a single location's.
	const bool bGroupsDrawn = TileLevel > 0;
	return AcMapInteraction::EffectivePoiPixelSize(TileLevel, bGroupsDrawn) * AcMapInteraction::PoiArtScale * GCellShare;
}

double AcMapSymbolGrid::Place(TArrayView<FMattekarMapPoiFeature> Features, double WorldPixels, double CellPixels)
{
	for (FMattekarMapPoiFeature& Feature : Features)
	{
		Feature.GridOffset = FVector2D::ZeroVector;
	}
	if (WorldPixels <= 0.0 || CellPixels <= 0.0)
	{
		return 0.0;
	}
	TArray<int32> Order;
	Order.Reserve(Features.Num());
	for (int32 Index = 0; Index < Features.Num(); ++Index)
	{
		if (Features[Index].Category != TEXT("region"))
		{
			Order.Add(Index);
		}
	}
	// The player's own markers first, each held on the spot it was placed; then the most important claim their cells;
	// a group before a lone symbol of its kind; then by id, so the same locations always lay out the same way.
	Order.Sort([&Features](int32 A, int32 B)
	{
		const FMattekarMapPoiFeature& First = Features[A];
		const FMattekarMapPoiFeature& Second = Features[B];
		if (IsHeldMarker(First) != IsHeldMarker(Second))
		{
			return IsHeldMarker(First);
		}
		const int32 FirstPriority = AcMapPlaceLabels::LabelPriority(First.Category, First.Origin);
		const int32 SecondPriority = AcMapPlaceLabels::LabelPriority(Second.Category, Second.Origin);
		if (FirstPriority != SecondPriority)
		{
			return FirstPriority < SecondPriority;
		}
		if ((First.Count > 1) != (Second.Count > 1))
		{
			return First.Count > 1;
		}
		return First.Id < Second.Id;
	});
	TSet<FIntPoint> Taken;
	Taken.Reserve(Order.Num());
	double LargestOffset = 0.0;
	for (const int32 Index : Order)
	{
		FMattekarMapPoiFeature& Feature = Features[Index];
		const FVector2D Pixel = Feature.Normalized * WorldPixels;
		const FIntPoint Home(FMath::FloorToInt(Pixel.X / CellPixels), FMath::FloorToInt(Pixel.Y / CellPixels));
		if (IsHeldMarker(Feature))
		{
			// A marker the player placed stays exactly where they put it; it keeps the others out of its cell.
			Taken.Add(Home);
			continue;
		}
		// Its own cell is the nearest whenever it is free (a neighbour's centre only ties on the cell's edge).
		const bool bHomeFree = !Taken.Contains(Home);
		bool bFound = bHomeFree;
		FIntPoint Best = Home;
		double BestDistanceSquared = TNumericLimits<double>::Max();
		for (int32 DeltaY = -GSearchCells; DeltaY <= GSearchCells && !bHomeFree; ++DeltaY)
		{
			for (int32 DeltaX = -GSearchCells; DeltaX <= GSearchCells; ++DeltaX)
			{
				const FIntPoint Cell(Home.X + DeltaX, Home.Y + DeltaY);
				if (Taken.Contains(Cell))
				{
					continue;
				}
				const FVector2D Centre((Cell.X + 0.5) * CellPixels, (Cell.Y + 0.5) * CellPixels);
				const double DistanceSquared = FVector2D::DistSquared(Centre, Pixel);
				if (DistanceSquared < BestDistanceSquared)
				{
					BestDistanceSquared = DistanceSquared;
					Best = Cell;
					bFound = true;
				}
			}
		}
		if (!bFound)
		{
			continue;
		}
		Taken.Add(Best);
		const FVector2D Centre((Best.X + 0.5) * CellPixels, (Best.Y + 0.5) * CellPixels);
		Feature.GridOffset = (Centre - Pixel) / WorldPixels;
		LargestOffset = FMath::Max(LargestOffset, Feature.GridOffset.Size());
	}
	return LargestOffset;
}

double AcMapSymbolGrid::Strength(double ContinuousZoom)
{
	// Zoom 0 is the closest level the locations are laid out for (a landblock 256 px across); the two closer zooms
	// magnify it, and there the symbols ease back onto their true places.
	constexpr double FullZoom = 0.0;
	constexpr double ExactZoom = static_cast<double>(AcMapInteraction::MinimumZoomLevel);
	return FMath::Clamp((ContinuousZoom - ExactZoom) / (FullZoom - ExactZoom), 0.0, 1.0);
}
