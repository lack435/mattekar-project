#pragma once

#include "Containers/ArrayView.h"

struct FMattekarMapPoiFeature;

/**
 * The Map's location symbols quantized onto a grid of symbol-sized cells (#4917), so a town's crowded symbols spread
 * into a tidy block instead of piling on each other, and eased back to their true places as the player zooms in.
 * The grid is laid per tile level in world pixels, so it does not shift as the view pans.
 */
namespace AcMapSymbolGrid
{
	/** The grid's cell at a tile level, in pixels: one drawn symbol, snug. */
	double CellPixels(int32 TileLevel);

	/**
	 * Sets each feature's GridOffset: the move (normalized, at full strength) to the centre of a free cell near it,
	 * the most important first (a town before its vendors), the nearest free cell within two of its own. A lone
	 * personal marker stays exactly where the player put it and keeps the others out of its cell; a feature with no free
	 * cell nearby, and a region's name, stays where it is too. Returns the largest offset.
	 */
	double Place(TArrayView<FMattekarMapPoiFeature> Features, double WorldPixels, double CellPixels);

	/** How much of a feature's GridOffset applies at a continuous zoom: all of it at zoom 0 and out, none at the closest. */
	double Strength(double ContinuousZoom);
}
