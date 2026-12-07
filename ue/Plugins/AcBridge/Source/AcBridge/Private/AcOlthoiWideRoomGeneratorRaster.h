#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"

/**
 * The 8-bit ("L") Pillow 12.3 image operations olthoi_gallery_floors.bank runs on its root mask,
 * reproduced bit for bit: ImageDraw.polygon(fill=), ImageFilter.MaxFilter and
 * ImageFilter.GaussianBlur, and getpixel. Pixel (X, Y) is column X of row Y, as in Pillow.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** Image.new("L", (Width, Height)): row-major 8-bit pixels, zero filled. */
	struct FRasterMask
	{
		int32 Width = 0;
		int32 Height = 0;
		TArray<uint8> Pixels;

		/** getpixel((X, Y)): negative indices count from the far edge; false outside the image. */
		bool TryGet(int32 X, int32 Y, uint8& OutValue) const;
	};

	FRasterMask MakeRasterMask(int32 Width, int32 Height);
	/**
	 * ImageDraw.Draw(Mask).polygon(Points, fill=Ink): the float coordinates are truncated toward
	 * zero (C int casts, so they must lie within int range), then scanline filled.
	 */
	void FillPolygon(FRasterMask& Mask, TConstArrayView<FVector2D> Points, uint8 Ink);
	/** Mask.filter(ImageFilter.MaxFilter(Size)): an odd Size, the edges replicated. */
	FRasterMask MaxFilter(const FRasterMask& Mask, int32 Size);
	/** Mask.filter(ImageFilter.GaussianBlur(Radius)): three extended box blur passes per axis. */
	FRasterMask GaussianBlur(const FRasterMask& Mask, float Radius);
}
