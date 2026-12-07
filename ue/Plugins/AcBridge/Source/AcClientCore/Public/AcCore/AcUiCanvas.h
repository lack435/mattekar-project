#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcUiArt.h"
#include <cstddef>
#include <cstdint>
#include <vector>

// A software UI compositor with retail's pixel rules (re/wire/ui-art.md): the client draws its
// windows into an A8R8G8B8 surface on the CPU, so matching it means matching that arithmetic.
namespace AcCore
{
	// An A8R8G8B8 canvas, one word per pixel, rows top to bottom.
	struct FUiCanvas
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint32_t> Pixels;
	};

	// A half-open rectangle in canvas pixels.
	struct FUiRect
	{
		int32_t Left = 0;
		int32_t Top = 0;
		int32_t Right = 0;
		int32_t Bottom = 0;
	};

	enum class EUiBlitMode : uint8_t
	{
		// Copies the source pixel, alpha included.
		Normal,
		// Blends colour by source alpha and keeps the destination alpha.
		BlendColor,
		// Blends colour and alpha (source over destination).
		BlendAll,
	};

	// The blit mode of an image media entry's draw mode.
	AC_CORE_API EUiBlitMode GetUiImageBlitMode(uint32_t DrawMode);

	// A region's opacity (0 to 1) as the byte the blit kernels scale source alpha by.
	AC_CORE_API uint8_t GetUiAlphaModifier(float Opacity);

	// One pixel of retail's software blit. An alpha modifier of zero leaves the destination.
	AC_CORE_API uint32_t BlendUiPixel(EUiBlitMode Mode, uint32_t Source, uint32_t Destination,
		uint8_t AlphaModifier);

	// Draws an image across a region the way a UI element draws its media: unscaled, tiled from
	// the region's origin shifted by the tiling offset, limited to the clip and the canvas.
	AC_CORE_API void DrawUiImage(FUiCanvas& Canvas, const FUiRect& Region, const FUiRect& Clip,
		const FUiSurface& Image, int32_t TilingOffsetX, int32_t TilingOffsetY, EUiBlitMode Mode,
		uint8_t AlphaModifier);

	// The 32 x 32 image retail substitutes for an image id it cannot load.
	AC_CORE_API FUiSurface MakeUiPlaceholderImage();

	// Glyph draw flags, as the client's text code passes them.
	enum EUiGlyphFlags : uint32_t
	{
		UiGlyphMonospace = 0x1,
		UiGlyphFromBaseline = 0x2,
		UiGlyphUseBearings = 0x1000,
		UiGlyphSkipForeground = 0x2000,
		UiGlyphDrawBackground = 0x4000,
		UiGlyphTintAtlas = 0x8000,
	};

	struct FUiFontAtlases
	{
		const FUiSurface* Foreground = nullptr;
		const FUiSurface* Background = nullptr;
	};

	// Draws one glyph at (X, Y) and returns the pen advance; a code point with no glyph and no
	// '?' fallback draws nothing and advances zero. Colours are A8R8G8B8. As in retail, Window
	// is first clamped to the canvas and (X, Y) is relative to the clamped window, so a window
	// that starts off the canvas moves its text rather than cropping it.
	AC_CORE_API uint32_t DrawUiGlyph(FUiCanvas& Canvas, const FUiRect& Window, int32_t X, int32_t Y,
		const FUiFont& Font, const FUiFontAtlases& Atlases, uint32_t CodePoint, uint32_t Color,
		uint32_t Flags, uint32_t BackgroundColor);

	// Draws one line of text as a text element does, the outline pass first when bOutline is
	// set, and returns the line's advance. Optional foreground colors have one entry per code unit.
	AC_CORE_API uint32_t DrawUiTextLine(FUiCanvas& Canvas, const FUiRect& Window, int32_t X,
		int32_t Y, const FUiFont& Font, const FUiFontAtlases& Atlases, const uint16_t* CodeUnits,
		size_t Count, uint32_t TextColor, uint32_t OutlineColor, bool bOutline,
		const uint32_t* ForegroundColors = nullptr);
}
