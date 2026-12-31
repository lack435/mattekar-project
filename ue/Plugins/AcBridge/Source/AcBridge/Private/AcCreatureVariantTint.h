#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/Range.h"
#include "Misc/Optional.h"

struct FAcRuntimePaletteIndexMap;

// Retail creature variants on one setup are mostly recolours: the client composes a different
// palette over the same palette-indexed textures (issue #3192), and the palette ranges each part
// of the body draws from change independently (a Dread Mattekar's horns turn red while its fur turns
// black). An authored replacement follows the variant region by region: each tint region of its
// region mask reads the live colour of the retail palette ranges that paint the same feature.

/** A body's palette-indexed texels by palette index: linear colour sum (RGB) and texel count (A). */
using FAcPaletteTexels = TMap<uint16,FLinearColor>;

/** Adds a palette-indexed surface's texels, coloured by Colors (ARGB), by palette index.
 *  Clip-map key indices (below 8) are transparent and do not count; an index past the palette
 *  draws the last colour, as the recolour texture does. */
void AcAccumulatePaletteTexels(const FAcRuntimePaletteIndexMap& Map, TConstArrayView<uint32> Colors, bool bClipmap,
	FAcPaletteTexels& InOutTexels);

/** Adds a palette-indexed surface's texel count per palette index to InOutCounts (grown to the largest index, at most
 *  the 2048-entry palette), before any palette colours it. Clip-map key indices (below 8) do not count. */
void AcCountPaletteIndices(const FAcRuntimePaletteIndexMap& Map, bool bClipmap, TArray<uint32>& InOutCounts);

/** Adds texel Counts (one per palette index) coloured by Colors (ARGB), by palette index; an index past the
 *  palette draws the last colour, as the recolour texture does. */
void AcAccumulatePaletteCounts(TConstArrayView<uint32> Counts, TConstArrayView<uint32> Colors, FAcPaletteTexels& InOutTexels);

/** Adds every entry of a palette's Colors (ARGB) once, by palette index: the colour of a part over a range no measured
 *  texel paints, as the Lugian's horned helm head, swapped in on part 14, paints its steel. */
void AcAccumulatePaletteEntries(TConstArrayView<uint32> Colors, FAcPaletteTexels& InOutTexels);

/** Texel-weighted mean colour of the indices inside Ranges (half-open [start, end)); every index when
 *  Ranges is empty. Unset when no texel falls inside. */
TOptional<FLinearColor> AcPaletteTexelsMean(const FAcPaletteTexels& Texels, TConstArrayView<TRange<int32>> Ranges);

/** The live palette the colour mean reads for each material slot, as composition draws it. A shift
 *  is a (part, palette index) pair and reaches every slot its part draws (one slot serves every part
 *  that draws its surface); shifts apply in order, so the last one to reach a slot is the one drawn.
 *  A slot no shift reaches is INDEX_NONE and is measured in its surface's default palette. */
TArray<int32> AcShiftedSlotPalettes(int32 SlotCount, const TMap<int32,TArray<int32>>& PartToSlots,
	TConstArrayView<TPair<int32,int32>> Shifts);

/**
 * A runtime rig's live paint per material slot, captured when its composition changes so later readers
 * (the colour mean, a replacement's markings) need no frame: the texture each slot draws (its override's
 * new texture, or 0 for its own) and the composed palette that colours it (an index into Palettes, or
 * INDEX_NONE for its surface's default palette). Signature identifies the paint, whatever the motion.
 */
struct FAcRuntimeSlotPalettes
{
	uint32 SetupId = 0;
	uint32 MotionKey = 0;
	TArray<uint32> OverrideTextures;
	TArray<int32> SlotPalettes;
	TArray<TArray<uint32>> Palettes;
	uint32 Signature = 0;
};

/**
 * The multiplier that brings an authored region to a live variant: the live retail colour's hue and
 * saturation, at the authored region's brightness scaled by how much brighter or darker the live
 * colour is than the reference template's (bounded). Retail palette means are dark and saturated,
 * so a plain ratio would clip; this keeps the authored texture's detail and value range.
 * With a Curve (over 0, to 1) brightness is read from each colour's strongest channel instead, and the live one's share of
 * the reference's is raised to it: dark dyes lift, bright ones hold back, and no channel clips on its own, so a strong
 * blue or purple keeps its hue. 0 is the plain rule.
 */
FLinearColor AcCreatureRegionTint(const FLinearColor& Live, const FLinearColor& Reference, const FLinearColor& Authored,
	float Curve = 0.0f);

/** One tint region of palette.json: how far the tint reaches (0..1), the reference template's live
 *  colour over Ranges, the authored region's mean colour, and the retail palette ranges it follows. */
struct FAcCreaturePilotTintRegion
{
	float Reach = 0.0f;
	FLinearColor Reference = FLinearColor::White;
	FLinearColor Authored = FLinearColor::White;
	TArray<TRange<int32>> Ranges;
	/** Optional "curve" (over 0, to 1): how strongly the live colour's brightness shows (AcCreatureRegionTint); 0 without it. */
	float Curve = 0.0f;
};

/**
 * Optional payload palette.json: one tint region per channel of the region mask (skin, cloth, metal,
 * leather). mattekar-authored-creature-palette-3 adds Marks, the retail palette ranges that paint a
 * variant's markings (tattoos, limb wraps) on its skin (issue #3240); palette-2 has none. Palette-4 adds
 * MarkShifts and palette-5 Eyes. Without the file the creature draws its authored colours.
 */
struct FAcCreaturePilotPalette
{
	static constexpr int32 RegionCount = 4;
	FAcCreaturePilotTintRegion Regions[RegionCount];
	int32 Version = 2;
	TArray<TRange<int32>> Marks;
	/** Palette-4: per Local part, a signed height (cm, at the bind pose) at which an authored texel reads its
	 *  retail mark, above it when positive and below it when negative. A face whose eyes sit lower on the head than retail's takes the band under retail's eyes under
	 *  its own with the difference here. */
	TMap<int32, float> MarkShifts;
	/** Palette-5: the tint of the eye texels, the ones the region mask paints white (every channel full), which no
	 *  region then tints. Retail gives a look's eyes their own colours (the Silver Tusker's red). */
	FAcCreaturePilotTintRegion Eyes;
};
/** The region names, in mask channel order. */
const TCHAR* AcCreaturePilotTintRegionName(int32 Region);
bool AcReadCreaturePilotPalette(const FString& Json, FAcCreaturePilotPalette& OutPalette, FString& OutError);
FString AcWriteCreaturePilotPalette(const FAcCreaturePilotPalette& Palette);
/** An absent file is valid and leaves OutPalette unset; a malformed one is an error. */
bool AcLoadCreaturePilotPalette(const FString& Directory, TOptional<FAcCreaturePilotPalette>& OutPalette, FString& OutError);
/** The material's eye tint: the live eye colour's multiplier as far as the eyes' reach, white without a live colour.
 *  Alpha 1 keeps every region's tint off the eyes; 0, for a palette without eyes, leaves white mask texels to the regions. */
FLinearColor AcCreatureEyeTint(const FAcCreaturePilotPalette& Palette, const TOptional<FLinearColor>& Live);
