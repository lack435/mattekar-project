#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Math/Color.h"

struct FImage;

/**
 * Contact sheets for review captures (the item studio's motions, ac_weapon_fx_shot): equal square BGRA8 frames tiled
 * left to right then down, with a one-pixel seam, each numbered in its top left corner with a tiny bitmap font.
 */
namespace AcContactSheet
{
	/** Set one pixel of a BGRA8 image; outside the image does nothing. */
	void Plot(FImage& Image, int32 X, int32 Y, const FColor& Color);

	/** Draw Number with a 3x5 digit font, each font pixel Scale pixels wide, its top left at (Left, Top). */
	void DrawNumber(FImage& Image, int32 Left, int32 Top, int32 Number, int32 Scale, const FColor& Color);

	/**
	 * Tile Frames (equal square BGRA8 images) Columns to a row into OutImage, numbering each from 1 in its top left
	 * corner: across the whole sheet, or within each row when bNumberEachRow (a row per variant of the same burst).
	 */
	void Tile(const TArray<FImage>& Frames, int32 Columns, bool bNumberEachRow, FImage& OutImage);
}
