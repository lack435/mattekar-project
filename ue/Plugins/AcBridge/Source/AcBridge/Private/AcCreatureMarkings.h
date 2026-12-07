#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/Color.h"
#include "Math/Range.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

struct FAcRuntimePaletteIndexMap;

// Retail creature variants paint markings (tattoos, limb wraps, cuffs) from palette ranges their base
// body never uses, on the textures their clothing table swaps in (issue #3240). An authored replacement
// has no such paint, so the runtime projects it: each authored texel finds the point of the player's
// own Local mesh it stands for, and the live variant's palette index there says whether it is a mark
// and in what colour. As the item recolour does, nothing derived from retail pixels is persisted.

/** One triangle of a surface, positioned in the pose both surfaces share. Part is the Local part the
 *  triangle rides; Slot is the Local material slot (Local triangles only). */
struct FAcMarkingTriangle
{
	FVector3f A{FVector3f::ZeroVector};
	FVector3f B{FVector3f::ZeroVector};
	FVector3f C{FVector3f::ZeroVector};
	FVector2f UvA{FVector2f::ZeroVector};
	FVector2f UvB{FVector2f::ZeroVector};
	FVector2f UvC{FVector2f::ZeroVector};
	int32 Part = INDEX_NONE;
	int32 Slot = INDEX_NONE;
};

/** Where each authored texel lands on the Local surface: the Local slot and its UV there. Rows run
 *  top-down in V, the authored texture's own layout. */
struct FAcCreatureMarkingMap
{
	int32 Size = 0;
	/** Size * Size; INDEX_NONE where no authored surface is. */
	TArray<int16> Slots;
	TArray<FVector2f> Uvs;
	bool IsEmpty() const { return Size <= 0 || Slots.IsEmpty(); }
};

/**
 * Rasterize Authored by its UVs into Size x Size texels and project each texel onto the nearest Local
 * triangle of the part its authored triangle rides (any Local triangle when that part has none), so a
 * wrist never takes a thigh's paint. A texel projects from where it stands in the shared pose, which the
 * fit has already seated on the Local rig, so a mark keeps retail's height on the part: the band under
 * retail's eyes falls under the authored eyes. PartShifts (palette-4 mark_shift) moves where a part's
 * texels read their paint up (positive) or down (negative) by that many centimetres, for a face whose
 * features sit off retail's heights.
 * Covered texels then grow a few texels into the empty ones, so a filtered sample at a chart's edge does
 * not pull in nothing. Empty when Size is not positive or either surface is empty.
 */
FAcCreatureMarkingMap AcBuildCreatureMarkingMap(TConstArrayView<FAcMarkingTriangle> Authored,
	TConstArrayView<FAcMarkingTriangle> Local, int32 Size, const TMap<int32, float>& PartShifts = {});

/** One Local slot's live paint: its palette index map and the colours (ARGB) the live variant draws
 *  it in. A slot with no map is unpainted. */
struct FAcMarkingSlotPaint
{
	const FAcRuntimePaletteIndexMap* Map = nullptr;
	TConstArrayView<uint32> Colors;
	bool bClipmap = false;
};

/** Whether a retail palette index paints a mark: in a Marks range, and not a clip-map key (which draws
 *  transparent) on a clip-mapped slot. */
bool AcIsCreatureMarkIndex(uint16 Index, bool bClipmap, TConstArrayView<TRange<int32>> Marks);

/**
 * The markings overlay over the authored UVs: sRGB colour, and alpha the mark's coverage. Each texel
 * reads the four retail texels around its Local UV (the Local material samples V flipped); those in a
 * Marks range give the coverage and the colour, scaled by Brightness into the authored body's exposure.
 * The coverage is sharpened, so a 64-pixel retail mark keeps a clean edge at the authored resolution.
 * OutPixels is Size * Size; false when no texel is marked.
 */
bool AcComposeCreatureMarkings(const FAcCreatureMarkingMap& Map, TConstArrayView<FAcMarkingSlotPaint> Slots,
	TConstArrayView<TRange<int32>> Marks, float Brightness, TArray<FColor>& OutPixels);
