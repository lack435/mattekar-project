#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstdint>
#include <vector>

namespace AcCore
{
	class FDatContainer;
	struct FSubpalette;

	// Palette records and palette-set records are both counted arrays of words.
	bool ReadDatPaletteWords(const FDatContainer& Portal, uint32_t Id, std::vector<uint32_t>& Out);
	AC_CORE_API std::vector<uint32_t> ComposeObjectPalette(const FDatContainer& Portal,
		uint32_t Id, const std::vector<FSubpalette>& Subpalettes);
	// As ComposeObjectPalette, but for a player's Olthoi: the darkest entries of most of its colours are a neutral gray in
	// retail's data (#10177), which our light shows; here they take the colour's own hue, no brighter than they are.
	AC_CORE_API std::vector<uint32_t> ComposeShownPalette(const FDatContainer& Portal,
		uint32_t Id, const std::vector<FSubpalette>& Subpalettes);
	// First original surface palette of an applied GfxObj, or zero when absent/unreadable.
	AC_CORE_API uint32_t FindDatPartPalette(const FDatContainer& Portal, uint32_t GfxObjId);
	// Original 0x05 SurfaceTexture IDs of an applied GfxObj's surfaces (one entry per textured surface).
	// False when the GfxObj or any of its surfaces could not be read from Portal.
	AC_CORE_API bool FindDatPartTextures(const FDatContainer& Portal, uint32_t GfxObjId, std::vector<uint32_t>& OutTextures);
}
