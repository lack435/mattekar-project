#pragma once

#include "AcItemReplacement.h"
#include "Math/Color.h"

class UMaterialInstanceDynamic;
class UTexture2D;

/**
 * The loot recolour of a Remastered item, worn piece or garment as the PBR masters draw it on the GPU (#4408):
 * Shaders/Private/AcItemRecolor.ush over the payload's baked, mipped maps, so no per-palette texture is built.
 * This builds the shader's inputs (each palette-independent one once per payload, Setup and texture overrides; the
 * palette's own a few entries long) and mirrors its maths on the CPU, which the tests and ShiftHue / TintPixels use.
 */
namespace AcItemRecolor
{
	/** Material parameters of the recolour (build_creature_pilot_material.py, recolour()). */
	extern const FName RegionsParameter;
	extern const FName PaletteParameter;
	extern const FName IndexScaleParameter;
	extern const FName PaletteOnParameter;
	extern const FName HueParameter;
	extern const FName HueTableParameter;
	extern const FName HueOnParameter;
	extern const FName SwapParameter;
	extern const FName SwapOnParameter;

	/** A colour's chromaticity (channels summing to 1), steadied near black, where it tends to neutral. */
	FVector3f Chroma(const FLinearColor& Color);

	/** The chromaticity gap that counts as one step of hue (Chroma units). */
	inline constexpr float ChromaSigma = 0.08f;

	/**
	 * A region map with its smoothing folded in: per texel, up to two entries of a local palette (the distinct Classic
	 * palette indices the map shows) and the first's weight. Classic palette textures dither between neighbouring
	 * indices, so the per-index tint is smoothed over each texel's paletted neighbours, weighted by how alike the
	 * authored colour is there, so a tint stays inside its own material and does not bleed across a UV island border.
	 * The smoothing is linear in the per-index tints, so it is computed once, without a palette, as weights; a texel
	 * keeps its two heaviest entries (only a junction of three regions loses anything).
	 */
	struct FRegionTexel
	{
		/** 1 + the first local entry; 0 where nothing recolours. */
		uint16 First = 0;
		/** 1 + the second local entry; 0 for none. */
		uint16 Second = 0;
		/** The first entry's weight, in 255ths. */
		uint8 Weight = 255;
	};

	struct FRegions
	{
		int32 Size = 0;
		/** The Classic palette index of each local entry. */
		TArray<uint16> PaletteIndices;
		/** Per texel, Size x Size, row 0 at UV v = 0. */
		TArray<FRegionTexel> Texels;
		uint32 BasePaletteId = 0;

		bool IsValid() const { return Size > 0 && Texels.Num() == Size * Size; }
	};

	/** Build Map's FRegions; Guide is the authored colour the map was matched against (sRGB, Width x Height, any size:
	 *  each region texel averages the pixels it covers). False when the map is empty or the inputs do not match. */
	bool BuildRegions(const AcItemReplacement::FRegionMap& Map, TConstArrayView<FColor> Guide, int32 Width, int32 Height,
		FRegions& OutRegions);

	/** Per local entry of Regions, what the live palette does to its default colour (the shader's RecolorPalette):
	 *  RGB = scale x (live hue x hue weight + grey x the share of the authored hue's saturation dropped), A = scale x
	 *  the share of the authored hue kept. An entry past either palette keeps the authored colour. */
	TArray<FLinearColor> BuildPaletteTransforms(const FRegions& Regions, TConstArrayView<uint32> LiveColors,
		TConstArrayView<uint32> DefaultColors);

	/** The recoloured colour of Authored (linear) at region texel Texel: AcItemRecolorPalette on the CPU. */
	FLinearColor ApplyPalette(const FLinearColor& Authored, const FRegions& Regions, int32 Texel,
		TConstArrayView<FLinearColor> Transforms);

	/** Shift Color's hue by Tint (AcItemRecolorHue on the CPU, over sRGB values): a pixel of the base's hue turns to
	 *  the variant's at its own saturation and value; one further from that hue, or nearer grey, changes less. */
	void ShiftHue(FColor& Color, const AcItemReplacement::FSurfaceTint& Tint);

	/** The shader's inputs as transient textures: RecolorRegions (and the RecolorIndexScale it needs), RecolorPalette,
	 *  RecolorHue (per pixel 1 + its entry of Table, 0 for none) with RecolorHueTable, and RecolorSwap (per pixel the
	 *  UV of the pixel Source names it draws, BuildSurfaceSwap's). Null when the inputs are empty or do not match. */
	UTexture2D* CreateRegionsTexture(const FRegions& Regions, float& OutIndexScale);
	UTexture2D* CreatePaletteTexture(TConstArrayView<FLinearColor> Transforms);
	UTexture2D* CreateHueTexture(TConstArrayView<uint8> Entries, int32 Width, int32 Height);
	UTexture2D* CreateHueTableTexture(TConstArrayView<AcItemReplacement::FSurfaceTint> Table);
	UTexture2D* CreateSwapTexture(TConstArrayView<int32> Source, int32 Width, int32 Height);

	/** Whether Material's master draws the recolour (has its parameters): a master saved before #4408 does not. */
	bool DrawsRecolor(const UMaterialInterface& Material);

	/** Set the recolour's layers on Material; a null texture leaves its layer off. */
	void SetPalette(UMaterialInstanceDynamic& Material, UTexture2D* Regions, float IndexScale, UTexture2D* Palette);
	void SetHue(UMaterialInstanceDynamic& Material, UTexture2D* Hue, UTexture2D* Table);
	void SetSwap(UMaterialInstanceDynamic& Material, UTexture2D* Swap);
}
