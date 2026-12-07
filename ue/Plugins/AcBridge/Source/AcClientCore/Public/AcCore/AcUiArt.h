#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <vector>

// Retail UI art from the player's portal DAT: RenderSurface image records and bitmap fonts
// (re/wire/ui-art.md). Nothing here is shipped; every byte comes from the installed DATs.
namespace AcCore
{
	enum class EUiSurfaceKind : uint8_t
	{
		// Pixels holds one A8R8G8B8 word per pixel, rows top to bottom.
		Pixels,
		// Alpha holds one coverage byte per pixel (font atlases).
		Alpha,
		// Jpeg holds a complete JFIF stream; the record carries no dimensions.
		Jpeg,
	};

	struct FUiSurface
	{
		uint32_t Id = 0;
		uint32_t Category = 0;
		uint32_t Width = 0;
		uint32_t Height = 0;
		uint32_t Format = 0;
		EUiSurfaceKind Kind = EUiSurfaceKind::Pixels;
		std::vector<uint32_t> Pixels;
		std::vector<uint8_t> Alpha;
		std::vector<uint8_t> Jpeg;
	};

	// Decodes the RenderSurface formats the UI and its fonts use: R8G8B8 (expanded with opaque
	// alpha), A8R8G8B8, A8 and raw JPEG. Other formats, a short payload or trailing bytes fail.
	AC_CORE_API bool DecodeUiSurface(const uint8_t* Bytes, size_t Size, FUiSurface& OutSurface);

	struct FUiGlyph
	{
		uint16_t CodeUnit = 0;
		uint16_t AtlasX = 0;
		uint16_t AtlasY = 0;
		uint8_t Width = 0;
		uint8_t Height = 0;
		int8_t BearingBefore = 0;
		int8_t BearingAfter = 0;
		int8_t BearingTop = 0;
	};

	struct FUiFontMetrics
	{
		uint32_t Id = 0;
		uint32_t MaxCharHeight = 0;
		uint32_t MaxCharWidth = 0;
		// Outline padding around each glyph in the background atlas.
		uint32_t HorizontalBorder = 0;
		uint32_t VerticalBorder = 0;
		int32_t BaselineOffset = 0;
		// RenderSurface ids of the glyph and outline atlases; zero when absent.
		uint32_t ForegroundSurface = 0;
		uint32_t BackgroundSurface = 0;
	};

	class FUiFont final
	{
	public:
		// Retail's lookup: a code unit inside the font's range resolves through the character
		// map, where an unlisted unit selects the first glyph; one outside it falls back to '?'.
		AC_CORE_API const FUiGlyph* FindGlyph(uint32_t CodePoint) const;
		// Whether the font covers a code unit, without the '?' fallback: inside the range an
		// unlisted unit counts, as it does for retail's per-glyph font choice.
		AC_CORE_API bool ContainsCodeUnit(uint16_t CodeUnit) const;
		const FUiFontMetrics& GetMetrics() const { return Metrics; }
		const std::vector<FUiGlyph>& GetGlyphs() const { return Glyphs; }
		// Reads a Font record; a malformed one fails and leaves OutFont empty.
		AC_CORE_API static bool Decode(const uint8_t* Bytes, size_t Size, FUiFont& OutFont);

	private:

		FUiFontMetrics Metrics;
		std::vector<FUiGlyph> Glyphs;
		std::vector<uint16_t> CharacterMap;
		uint16_t MinCodeUnit = 0;
	};

	inline bool DecodeUiFont(const uint8_t* Bytes, size_t Size, FUiFont& OutFont)
	{
		return FUiFont::Decode(Bytes, Size, OutFont);
	}
}
