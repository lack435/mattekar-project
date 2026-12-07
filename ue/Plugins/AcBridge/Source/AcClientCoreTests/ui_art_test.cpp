#include "AcCore/AcUiArt.h"
#include "AcCore/AcUiCanvas.h"

#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <vector>

using AcCore::BlendUiPixel;
using AcCore::DecodeUiFont;
using AcCore::DecodeUiSurface;
using AcCore::DrawUiGlyph;
using AcCore::DrawUiImage;
using AcCore::DrawUiTextLine;
using AcCore::EUiBlitMode;
using AcCore::EUiSurfaceKind;
using AcCore::FUiCanvas;
using AcCore::FUiFont;
using AcCore::FUiFontAtlases;
using AcCore::FUiFontMetrics;
using AcCore::FUiGlyph;
using AcCore::FUiRect;
using AcCore::FUiSurface;
using AcCore::GetUiAlphaModifier;
using AcCore::GetUiImageBlitMode;
using AcCore::MakeUiPlaceholderImage;
using AcCore::UiGlyphDrawBackground;
using AcCore::UiGlyphFromBaseline;
using AcCore::UiGlyphMonospace;
using AcCore::UiGlyphUseBearings;

class FRecord final
{
public:
	void Byte(uint8_t Value) { Bytes.push_back(Value); }
	void Half(uint16_t Value)
	{
		Byte(static_cast<uint8_t>(Value));
		Byte(static_cast<uint8_t>(Value >> 8));
	}
	void Word(uint32_t Value)
	{
		Half(static_cast<uint16_t>(Value));
		Half(static_cast<uint16_t>(Value >> 16));
	}
	void Words(std::initializer_list<uint32_t> Values)
	{
		for (uint32_t Value : Values)
		{
			Word(Value);
		}
	}
	void Glyph(uint16_t CodeUnit, uint16_t X, uint16_t Y, uint8_t Width, uint8_t Height, int8_t Before,
		int8_t After, int8_t Top)
	{
		Half(CodeUnit);
		Half(X);
		Half(Y);
		Byte(Width);
		Byte(Height);
		Byte(static_cast<uint8_t>(Before));
		Byte(static_cast<uint8_t>(After));
		Byte(static_cast<uint8_t>(Top));
	}

	std::vector<uint8_t> Bytes;
};

static FRecord SurfaceRecord(uint32_t Format, uint32_t Width, uint32_t Height, std::initializer_list<uint8_t> Payload)
{
	FRecord Record;
	Record.Words({0x06001234u, 6, Width, Height, Format, static_cast<uint32_t>(Payload.size())});
	for (uint8_t Value : Payload)
	{
		Record.Byte(Value);
	}
	return Record;
}

static void DecodesSurfaceFormats()
{
	FUiSurface Surface;
	FRecord Rgb = SurfaceRecord(20, 2, 1, {0x10, 0x20, 0x30, 0x40, 0x50, 0x60});
	assert(DecodeUiSurface(Rgb.Bytes.data(), Rgb.Bytes.size(), Surface));
	assert(Surface.Id == 0x06001234u && Surface.Category == 6 && Surface.Kind == EUiSurfaceKind::Pixels);
	assert(Surface.Pixels == (std::vector<uint32_t>{0xFF302010u, 0xFF605040u}));

	FRecord Argb = SurfaceRecord(21, 1, 1, {0x01, 0x02, 0x03, 0x04});
	assert(DecodeUiSurface(Argb.Bytes.data(), Argb.Bytes.size(), Surface));
	assert(Surface.Pixels == std::vector<uint32_t>{0x04030201u});

	FRecord Alpha = SurfaceRecord(28, 3, 1, {0, 0x80, 0xFF});
	assert(DecodeUiSurface(Alpha.Bytes.data(), Alpha.Bytes.size(), Surface));
	assert(Surface.Kind == EUiSurfaceKind::Alpha && Surface.Alpha == (std::vector<uint8_t>{0, 0x80, 0xFF}));

	FRecord Jpeg = SurfaceRecord(500, 0, 0, {0xFF, 0xD8, 0xFF, 0xD9});
	assert(DecodeUiSurface(Jpeg.Bytes.data(), Jpeg.Bytes.size(), Surface));
	assert(Surface.Kind == EUiSurfaceKind::Jpeg && Surface.Jpeg.size() == 4 && !Surface.Width);

	// A payload that disagrees with the dimensions, trailing bytes, a short record and an
	// unsupported format all fail and leave the output empty.
	FRecord Short = SurfaceRecord(20, 2, 1, {1, 2, 3});
	assert(!DecodeUiSurface(Short.Bytes.data(), Short.Bytes.size(), Surface) && Surface.Pixels.empty());
	FRecord Trailing = SurfaceRecord(28, 1, 1, {7});
	Trailing.Byte(0);
	assert(!DecodeUiSurface(Trailing.Bytes.data(), Trailing.Bytes.size(), Surface));
	assert(!DecodeUiSurface(Argb.Bytes.data(), Argb.Bytes.size() - 1, Surface));
	FRecord Palette = SurfaceRecord(41, 1, 1, {0});
	assert(!DecodeUiSurface(Palette.Bytes.data(), Palette.Bytes.size(), Surface));
	// Dimensions whose byte count wraps 64 bits to the payload size must not pass.
	FRecord Huge = SurfaceRecord(21, 1u << 30, 1u << 30, {});
	assert(!DecodeUiSurface(Huge.Bytes.data(), Huge.Bytes.size(), Surface) && Surface.Pixels.empty());
}

static FRecord FontRecord(std::initializer_list<uint16_t> CodeUnits)
{
	FRecord Record;
	Record.Words({0x40000001u, 12, 9, static_cast<uint32_t>(CodeUnits.size())});
	uint16_t X = 0;
	for (uint16_t CodeUnit : CodeUnits)
	{
		Record.Glyph(CodeUnit, X, 0, 2, 2, -1, 1, 3);
		X = static_cast<uint16_t>(X + 2);
	}
	Record.Words({1, 2, 4, 0x06000010u, 0x06000011u});
	return Record;
}

static void DecodesFontsAndLooksUpGlyphsLikeRetail()
{
	FUiFont Font;
	FRecord Record = FontRecord({'A', 'C', '?', 'C'});
	assert(DecodeUiFont(Record.Bytes.data(), Record.Bytes.size(), Font));
	const FUiFontMetrics& Metrics = Font.GetMetrics();
	assert(Metrics.Id == 0x40000001u && Metrics.MaxCharHeight == 12 && Metrics.MaxCharWidth == 9);
	assert(Metrics.HorizontalBorder == 1 && Metrics.VerticalBorder == 2 && Metrics.BaselineOffset == 4);
	assert(Metrics.ForegroundSurface == 0x06000010u && Metrics.BackgroundSurface == 0x06000011u);
	assert(Font.GetGlyphs().size() == 4 && Font.GetGlyphs()[0].BearingBefore == -1);

	const FUiGlyph* Glyphs = Font.GetGlyphs().data();
	assert(Font.FindGlyph('A') == &Glyphs[0]);
	// The later of two duplicate entries wins.
	assert(Font.FindGlyph('C') == &Glyphs[3]);
	// An unlisted unit inside the range ('?' .. 'C') selects glyph zero, not the fallback.
	assert(Font.FindGlyph('B') == &Glyphs[0]);
	// A unit outside the range falls back to '?', and only the low 16 bits count.
	assert(Font.FindGlyph('z') == &Glyphs[2]);
	assert(Font.FindGlyph(0x10041u) == &Glyphs[0]);

	FRecord NoFallback = FontRecord({'A'});
	assert(DecodeUiFont(NoFallback.Bytes.data(), NoFallback.Bytes.size(), Font));
	assert(Font.FindGlyph('A') && !Font.FindGlyph('Q'));

	assert(!DecodeUiFont(Record.Bytes.data(), Record.Bytes.size() - 1, Font) && Font.GetGlyphs().empty());
	Record.Byte(0);
	assert(!DecodeUiFont(Record.Bytes.data(), Record.Bytes.size(), Font));
}

static void BlendsLikeTheRetailKernels()
{
	assert(GetUiImageBlitMode(1) == EUiBlitMode::Normal && GetUiImageBlitMode(2) == EUiBlitMode::BlendColor);
	assert(GetUiImageBlitMode(3) == EUiBlitMode::BlendAll && GetUiImageBlitMode(0) == EUiBlitMode::Normal);
	assert(GetUiAlphaModifier(1.0f) == 255 && GetUiAlphaModifier(0.5f) == 127 && GetUiAlphaModifier(0.0f) == 0);

	// Normal copies alpha too; a zero modifier draws nothing in every mode.
	assert(BlendUiPixel(EUiBlitMode::Normal, 0x00112233u, 0xFF445566u, 1) == 0x00112233u);
	assert(BlendUiPixel(EUiBlitMode::BlendAll, 0xFF112233u, 0xFF445566u, 0) == 0xFF445566u);

	// Half-alpha red over opaque blue: weight 129 in eight-bit fixed point, alpha kept.
	assert(BlendUiPixel(EUiBlitMode::BlendColor, 0x80FF0000u, 0xFF0000FFu, 255) == 0xFF80007Fu);
	assert(BlendUiPixel(EUiBlitMode::BlendColor, 0x80FF0000u, 0x200000FFu, 255) == 0x2080007Fu);
	assert(BlendUiPixel(EUiBlitMode::BlendAll, 0x80FF0000u, 0xFF0000FFu, 255) == 0xFF80007Fu);
	// Over half-alpha blue the coverage is 193: 255 * 129 / 193 rounds to 170, alpha 192.
	assert(BlendUiPixel(EUiBlitMode::BlendAll, 0x80FF0000u, 0x800000FFu, 255) == 0xC0AA0055u);
	// A transparent destination, or an opaque source at full strength, takes the source.
	assert(BlendUiPixel(EUiBlitMode::BlendAll, 0x80FF0000u, 0x000000FFu, 255) == 0x80FF0000u);
	assert(BlendUiPixel(EUiBlitMode::BlendAll, 0xFF123456u, 0x800000FFu, 255) == 0xFF123456u);
	// A modifier below full scales source alpha first: 255 * 128 >> 8 = 127, weight 128.
	assert(BlendUiPixel(EUiBlitMode::BlendColor, 0xFFFF0000u, 0xFF000000u, 127) == 0xFF7F0000u);
	// A source alpha that the modifier scales to zero leaves the destination.
	assert(BlendUiPixel(EUiBlitMode::BlendColor, 0x01FF0000u, 0xFF000000u, 127) == 0xFF000000u);
}

static FUiCanvas MakeCanvas(uint32_t Width, uint32_t Height, uint32_t Fill)
{
	FUiCanvas Canvas;
	Canvas.Width = Width;
	Canvas.Height = Height;
	Canvas.Pixels.assign(size_t{Width} * Height, Fill);
	return Canvas;
}

static void TilesImagesFromTheRegionOrigin()
{
	FUiSurface Image;
	Image.Width = 2;
	Image.Height = 2;
	Image.Pixels = {0xFF000001u, 0xFF000002u, 0xFF000003u, 0xFF000004u};
	FUiCanvas Canvas = MakeCanvas(6, 4, 0);
	// Region (1,1)-(6,4), tiled one pixel to the right, clipped to x < 5.
	DrawUiImage(Canvas, {1, 1, 6, 4}, {0, 0, 5, 4}, Image, 1, 0, EUiBlitMode::Normal, 255);
	const std::vector<uint32_t> Expected = {
		0, 0, 0, 0, 0, 0,
		0, 0xFF000002u, 0xFF000001u, 0xFF000002u, 0xFF000001u, 0,
		0, 0xFF000004u, 0xFF000003u, 0xFF000004u, 0xFF000003u, 0,
		0, 0xFF000002u, 0xFF000001u, 0xFF000002u, 0xFF000001u, 0,
	};
	assert(Canvas.Pixels == Expected);

	// A negative offset wraps the same way, and nothing outside the canvas is touched.
	FUiCanvas Small = MakeCanvas(2, 1, 0);
	DrawUiImage(Small, {-1, 0, 4, 1}, {-5, -5, 9, 9}, Image, -1, 0, EUiBlitMode::Normal, 255);
	assert(Small.Pixels == (std::vector<uint32_t>{0xFF000001u, 0xFF000002u}));

	// A canvas whose storage disagrees with its size is left alone.
	FUiCanvas Unbacked;
	Unbacked.Width = 1;
	Unbacked.Height = 1;
	DrawUiImage(Unbacked, {0, 0, 1, 1}, {0, 0, 1, 1}, Image, 0, 0, EUiBlitMode::Normal, 255);
	assert(Unbacked.Pixels.empty());

	const FUiSurface Placeholder = MakeUiPlaceholderImage();
	assert(Placeholder.Width == 32 && Placeholder.Pixels[0] == 0xFF4C4C66u);
	assert(Placeholder.Pixels[28 * 32 + 28] == 0xFF4C4C66u && Placeholder.Pixels[28 * 32 + 29] == 0xFFFFFFFFu);
	assert(Placeholder.Pixels[29 * 32] == 0xFFFFFFFFu);
}

struct FGlyphFixture
{
	FUiFont Font;
	FUiSurface Foreground;
	FUiSurface Background;
};

// 'A' is a 2 x 2 solid glyph at atlas (1,1) with bearings (-1, +2, top 1); 'Q' is absent.
static FGlyphFixture MakeGlyphFixture(uint32_t HorizontalBorder, uint32_t VerticalBorder)
{
	FGlyphFixture Fixture;
	FRecord Record;
	Record.Words({0x40000002u, 4, 3, 2});
	Record.Glyph('A', 1, 1, 2, 2, -1, 2, 1);
	Record.Glyph('?', 0, 0, 1, 1, 0, 0, 0);
	Record.Words({HorizontalBorder, VerticalBorder, 3, 0x06000020u, 0x06000021u});
	bool bDecoded = DecodeUiFont(Record.Bytes.data(), Record.Bytes.size(), Fixture.Font);
	assert(bDecoded);
	(void)bDecoded;
	for (FUiSurface* Atlas : {&Fixture.Foreground, &Fixture.Background})
	{
		Atlas->Kind = EUiSurfaceKind::Alpha;
		Atlas->Format = 28;
		Atlas->Width = 4;
		Atlas->Height = 4;
		Atlas->Alpha.assign(16, 0);
	}
	for (int32_t Y = 1; Y < 3; ++Y)
	{
		for (int32_t X = 1; X < 3; ++X)
		{
			Fixture.Foreground.Alpha[static_cast<size_t>(Y * 4 + X)] = 0xFF;
		}
	}
	Fixture.Background.Alpha.assign(16, 0xFF);
	return Fixture;
}

static uint32_t At(const FUiCanvas& Canvas, uint32_t X, uint32_t Y)
{
	return Canvas.Pixels[size_t{Y} * Canvas.Width + X];
}

static size_t CountColor(const FUiCanvas& Canvas, uint32_t Color)
{
	size_t Count = 0;
	for (uint32_t Pixel : Canvas.Pixels)
	{
		Count += Pixel == Color;
	}
	return Count;
}

static void DrawsGlyphsWithRetailMetrics()
{
	const FGlyphFixture Fixture = MakeGlyphFixture(0, 0);
	const FUiFontAtlases Atlases{&Fixture.Foreground, nullptr};
	const uint32_t White = 0xFFFFFFFFu;

	// Plain advance is the glyph width; bearings shift the pen and widen the advance.
	FUiCanvas Canvas = MakeCanvas(8, 8, 0xFF000000u);
	assert(DrawUiGlyph(Canvas, {0, 0, 8, 8}, 2, 2, Fixture.Font, Atlases, 'A', White, 0, 0) == 2);
	assert(At(Canvas, 2, 3) == White && At(Canvas, 3, 4) == White && At(Canvas, 2, 2) == 0xFF000000u);
	assert(CountColor(Canvas, White) == 4);

	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	assert(DrawUiGlyph(Canvas, {1, 1, 8, 8}, 2, 2, Fixture.Font, Atlases, 'A', White, UiGlyphUseBearings, 0) == 3);
	assert(At(Canvas, 2, 4) == White && At(Canvas, 3, 5) == White && CountColor(Canvas, White) == 4);

	// Monospace advances by the widest glyph plus one; the baseline flag lifts by its offset.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	assert(DrawUiGlyph(Canvas, {0, 0, 8, 8}, 0, 4, Fixture.Font, Atlases, 'A', White,
		UiGlyphMonospace | UiGlyphFromBaseline, 0) == 4);
	assert(At(Canvas, 0, 2) == White && At(Canvas, 1, 3) == White && CountColor(Canvas, White) == 4);

	// Colour alpha scales coverage: half strength over opaque black.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	DrawUiGlyph(Canvas, {0, 0, 8, 8}, 0, 0, Fixture.Font, Atlases, 'A', 0x80FFFFFFu, 0, 0);
	assert(At(Canvas, 0, 1) == 0xFF808080u);

	// A missing glyph draws '?'; with no '?' a glyph draws nothing and advances zero.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	assert(DrawUiGlyph(Canvas, {0, 0, 8, 8}, 0, 0, Fixture.Font, Atlases, 'Q', White, 0, 0) == 1);

	// The text window clips the glyph, and the clipped part does not shift the rest.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	DrawUiGlyph(Canvas, {0, 0, 3, 8}, 2, 0, Fixture.Font, Atlases, 'A', White, 0, 0);
	assert(At(Canvas, 2, 1) == White && At(Canvas, 3, 1) == 0xFF000000u && CountColor(Canvas, White) == 2);

	// A window that starts off the canvas is clamped first and positions are relative to the
	// clamped window, so the glyph moves with it rather than being cropped.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	DrawUiGlyph(Canvas, {-2, 0, 8, 8}, 0, 0, Fixture.Font, Atlases, 'A', White, 0, 0);
	assert(At(Canvas, 0, 1) == White && At(Canvas, 1, 2) == White && CountColor(Canvas, White) == 4);

	// Absurd positions and borders draw nothing instead of overflowing.
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	assert(DrawUiGlyph(Canvas, {0, 0, 8, 8}, 0x7FFFFFF0, 0x7FFFFFF0, Fixture.Font, Atlases, 'A', White,
		UiGlyphUseBearings, 0) == 3);
	assert(CountColor(Canvas, White) == 0);
	const FGlyphFixture Wide = MakeGlyphFixture(0x7FFFFFFFu, 0x7FFFFFFFu);
	Canvas = MakeCanvas(8, 8, 0xFF000000u);
	DrawUiGlyph(Canvas, {0, 0, 8, 8}, 2, 2, Wide.Font, {&Wide.Foreground, &Wide.Background}, 'A', White,
		UiGlyphDrawBackground, White);
	assert(CountColor(Canvas, White) == 4);
}

static void DrawsOutlinesLikeTheTextElement()
{
	const uint32_t Black = 0xFF000000u;
	const uint32_t Red = 0xFFFF0000u;
	const uint32_t Blue = 0xFF0000FFu;

	// Without an outline atlas the glyph is stamped at its eight neighbours, then filled.
	FGlyphFixture Fixture = MakeGlyphFixture(0, 0);
	FUiCanvas Canvas = MakeCanvas(8, 8, Black);
	const uint16_t Text[] = {'A', '\n'};
	assert(DrawUiTextLine(Canvas, {0, 0, 8, 8}, 2, 2, Fixture.Font, {&Fixture.Foreground, nullptr}, Text, 2,
		Red, Blue, true) == 3);
	// Fill: bearings put the 2 x 2 glyph at (1,3)-(2,4); the outline rings it.
	assert(At(Canvas, 1, 3) == Red && At(Canvas, 2, 4) == Red);
	assert(At(Canvas, 0, 2) == Blue && At(Canvas, 3, 5) == Blue && At(Canvas, 0, 5) == Blue);
	assert(CountColor(Canvas, Red) == 4 && CountColor(Canvas, Blue) == 12);

	// With an outline atlas its border rectangle is drawn instead. The destination's bottom
	// grows by the horizontal border, not the vertical one, so a 0 x 1 border loses its
	// bottom row: the outline shows above the glyph only.
	Fixture = MakeGlyphFixture(0, 1);
	Canvas = MakeCanvas(8, 8, Black);
	assert(DrawUiTextLine(Canvas, {0, 0, 8, 8}, 2, 2, Fixture.Font, {&Fixture.Foreground, &Fixture.Background},
		Text, 1, Red, Blue, true) == 3);
	assert(At(Canvas, 1, 2) == Blue && At(Canvas, 2, 2) == Blue && At(Canvas, 1, 3) == Red);
	assert(At(Canvas, 1, 5) == Black && At(Canvas, 0, 3) == Black);
	assert(CountColor(Canvas, Red) == 4 && CountColor(Canvas, Blue) == 2);

	// Without bOutline only the fill pass runs.
	Canvas = MakeCanvas(8, 8, Black);
	DrawUiTextLine(Canvas, {0, 0, 8, 8}, 2, 2, Fixture.Font, {&Fixture.Foreground, &Fixture.Background}, Text, 1,
		Red, Blue, false);
	assert(CountColor(Canvas, Blue) == 0 && CountColor(Canvas, Red) == 4);
}

int main()
{
	DecodesSurfaceFormats();
	DecodesFontsAndLooksUpGlyphsLikeRetail();
	BlendsLikeTheRetailKernels();
	TilesImagesFromTheRegionOrigin();
	DrawsGlyphsWithRetailMetrics();
	DrawsOutlinesLikeTheTextElement();
	return 0;
}
