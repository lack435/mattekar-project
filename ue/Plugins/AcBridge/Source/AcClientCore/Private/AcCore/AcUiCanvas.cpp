#include "AcCore/AcUiCanvas.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

// The general alpha blend is single-precision float arithmetic whose rounding the canvas must
// reproduce, so keep the compiler from contracting or reassociating it in fast-math builds.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcCore
{
	static constexpr uint32_t ColorMask = 0x00FFFFFFu;
	static constexpr uint32_t AlphaMask = 0xFF000000u;
	static constexpr uint32_t OpaqueWeight = 256;
	static constexpr uint32_t FormatA8R8G8B8 = 21;
	static constexpr uint32_t PlaceholderColor = 0xFF4C4C66u;
	static constexpr uint32_t PlaceholderEdgeColor = 0xFFFFFFFFu;
	static constexpr int32_t PlaceholderSize = 32;
	static constexpr uint32_t MaxGlyphExtent = 1u << 24;
	static constexpr int32_t PlaceholderEdgeStart = 29;
	static constexpr uint32_t OutlineFlags = UiGlyphTintAtlas | UiGlyphUseBearings;
	static constexpr uint32_t OutlineAtlasFlags = UiGlyphDrawBackground | UiGlyphSkipForeground |
		UiGlyphUseBearings;
	static constexpr uint32_t OutlinePassBackground = 0xFF000000u;

	static uint32_t GetChannel(uint32_t Pixel, unsigned Channel)
	{
		return (Pixel >> (Channel * 8)) & 0xFF;
	}

	static uint32_t ClampChannel(int32_t Value)
	{
		return static_cast<uint32_t>(std::clamp(Value, 0, 255));
	}

	// Colour channels move toward the source by Weight / 256 in fixed point; alpha is kept.
	static uint32_t BlendColorChannels(uint32_t Source, uint32_t Destination, uint32_t Weight)
	{
		uint32_t Result = Destination & AlphaMask;
		for (unsigned Channel = 0; Channel < 3; ++Channel)
		{
			const int32_t DestinationValue = static_cast<int32_t>(GetChannel(Destination, Channel));
			const int32_t SourceValue = static_cast<int32_t>(GetChannel(Source, Channel));
			const int32_t Delta = ((DestinationValue * static_cast<int32_t>(Weight)) >> 8) -
				((SourceValue * static_cast<int32_t>(Weight)) >> 8);
			Result |= ClampChannel(DestinationValue - Delta) << (Channel * 8);
		}
		return Result;
	}

	// Source over a partly transparent destination: every channel moves toward the source by
	// Weight / Coverage in single precision, rounded to nearest, and alpha becomes the coverage.
	static uint32_t BlendAllChannels(uint32_t Source, uint32_t Destination, uint32_t Weight)
	{
		const uint32_t DestinationCoverage = (Destination >> 24) + 1;
		const uint32_t Coverage = DestinationCoverage + Weight - ((DestinationCoverage * Weight) >> 8);
		const float WeightValue = static_cast<float>(Weight);
		const float CoverageValue = static_cast<float>(Coverage);
		uint32_t Result = 0;
		for (unsigned Channel = 0; Channel < 3; ++Channel)
		{
			const float DestinationValue = static_cast<float>(GetChannel(Destination, Channel));
			const float SourceValue = static_cast<float>(GetChannel(Source, Channel));
			const float Step = (DestinationValue - SourceValue) * WeightValue / CoverageValue;
			const float Value = std::nearbyint(DestinationValue - Step);
			Result |= ClampChannel(static_cast<int32_t>(Value)) << (Channel * 8);
		}
		return Result | ((Coverage - 1) & 0xFF) << 24;
	}

	EUiBlitMode GetUiImageBlitMode(uint32_t DrawMode)
	{
		switch (DrawMode)
		{
		case 2:
			return EUiBlitMode::BlendColor;
		case 3:
			return EUiBlitMode::BlendAll;
		default:
			return EUiBlitMode::Normal;
		}
	}

	uint8_t GetUiAlphaModifier(float Opacity)
	{
		const double Scaled = static_cast<double>(Opacity) * 255.0;
		if (!(Scaled > -9.2e18 && Scaled < 9.2e18))
		{
			return 0;
		}
		return static_cast<uint8_t>(static_cast<int64_t>(Scaled) & 0xFF);
	}

	uint32_t BlendUiPixel(EUiBlitMode Mode, uint32_t Source, uint32_t Destination, uint8_t AlphaModifier)
	{
		if (!AlphaModifier)
		{
			return Destination;
		}
		if (Mode == EUiBlitMode::Normal)
		{
			return Source;
		}
		const uint32_t Modifier = uint32_t{AlphaModifier} + 1;
		uint32_t Alpha = Source >> 24;
		if (Modifier != OpaqueWeight)
		{
			Alpha = (Alpha * Modifier) >> 8;
		}
		if (!Alpha)
		{
			return Destination;
		}
		const uint32_t Weight = Alpha + 1;
		if (Mode == EUiBlitMode::BlendColor)
		{
			if (Weight == OpaqueWeight)
			{
				return (Destination & AlphaMask) | (Source & ColorMask);
			}
			return BlendColorChannels(Source, Destination, Weight);
		}
		const uint32_t DestinationAlpha = Destination >> 24;
		if (Weight == OpaqueWeight || !DestinationAlpha)
		{
			return Source;
		}
		if (DestinationAlpha == 0xFF)
		{
			return BlendColorChannels(Source, Destination, Weight);
		}
		return BlendAllChannels(Source, Destination, Weight);
	}

	static int32_t Wrap(int64_t Value, int32_t Size)
	{
		const int64_t Remainder = Value % Size;
		return static_cast<int32_t>(Remainder < 0 ? Remainder + Size : Remainder);
	}

	// Whether a buffer holds exactly Width x Height elements, without the product wrapping on x86.
	static bool HasStorage(uint32_t Width, uint32_t Height, size_t Size)
	{
		return uint64_t{Width} * Height == Size;
	}

	void DrawUiImage(FUiCanvas& Canvas, const FUiRect& Region, const FUiRect& Clip,
		const FUiSurface& Image, int32_t TilingOffsetX, int32_t TilingOffsetY, EUiBlitMode Mode,
		uint8_t AlphaModifier)
	{
		if (Image.Kind != EUiSurfaceKind::Pixels || !Image.Width || !Image.Height ||
			!HasStorage(Image.Width, Image.Height, Image.Pixels.size()) ||
			!HasStorage(Canvas.Width, Canvas.Height, Canvas.Pixels.size()))
		{
			return;
		}
		const int32_t Left = std::max({Region.Left, Clip.Left, 0});
		const int32_t Top = std::max({Region.Top, Clip.Top, 0});
		const int32_t Right = std::min({Region.Right, Clip.Right, static_cast<int32_t>(Canvas.Width)});
		const int32_t Bottom = std::min({Region.Bottom, Clip.Bottom, static_cast<int32_t>(Canvas.Height)});
		const int32_t ImageWidth = static_cast<int32_t>(Image.Width);
		const int32_t ImageHeight = static_cast<int32_t>(Image.Height);
		for (int32_t Y = Top; Y < Bottom; ++Y)
		{
			const int32_t V = Wrap(int64_t{Y} - Region.Top + TilingOffsetY, ImageHeight);
			uint32_t* Row = Canvas.Pixels.data() + size_t{static_cast<uint32_t>(Y)} * Canvas.Width;
			const uint32_t* ImageRow = Image.Pixels.data() + size_t{static_cast<uint32_t>(V)} * Image.Width;
			for (int32_t X = Left; X < Right; ++X)
			{
				const int32_t U = Wrap(int64_t{X} - Region.Left + TilingOffsetX, ImageWidth);
				Row[X] = BlendUiPixel(Mode, ImageRow[U], Row[X], AlphaModifier);
			}
		}
	}

	FUiSurface MakeUiPlaceholderImage()
	{
		FUiSurface Image;
		Image.Width = PlaceholderSize;
		Image.Height = PlaceholderSize;
		Image.Format = FormatA8R8G8B8;
		Image.Pixels.assign(size_t{PlaceholderSize} * PlaceholderSize, PlaceholderColor);
		for (int32_t Y = 0; Y < PlaceholderSize; ++Y)
		{
			for (int32_t X = 0; X < PlaceholderSize; ++X)
			{
				if (X >= PlaceholderEdgeStart || Y >= PlaceholderEdgeStart)
				{
					Image.Pixels[static_cast<size_t>(Y * PlaceholderSize + X)] = PlaceholderEdgeColor;
				}
			}
		}
		return Image;
	}

	// A sub-rectangle of a surface. Retail clamps it to the surface and never lets it become
	// empty: a rectangle wholly outside keeps one pixel at the nearest edge.
	static FUiRect AttachWindow(FUiRect Rect, int32_t SurfaceWidth, int32_t SurfaceHeight)
	{
		Rect.Left = std::max(Rect.Left, 0);
		Rect.Top = std::max(Rect.Top, 0);
		Rect.Right = std::max(std::min(Rect.Right, SurfaceWidth), 1);
		Rect.Bottom = std::max(std::min(Rect.Bottom, SurfaceHeight), 1);
		if (Rect.Right <= Rect.Left)
		{
			Rect.Left = Rect.Right - 1;
		}
		if (Rect.Bottom <= Rect.Top)
		{
			Rect.Top = Rect.Bottom - 1;
		}
		return Rect;
	}

	struct FGlyphRects
	{
		FUiRect Source;
		FUiRect Destination;
	};

	// The atlas and canvas rectangles of one glyph, grown by the outline border and clipped to
	// the text window. The destination's bottom grows by the horizontal border, as in retail.
	static FGlyphRects MakeGlyphRects(const FUiGlyph& Glyph, int32_t X, int32_t Y, int32_t ClipWidth,
		int32_t ClipHeight, int32_t HorizontalBorder, int32_t VerticalBorder)
	{
		FGlyphRects Rects;
		const int32_t Width = Glyph.Width;
		const int32_t Height = Glyph.Height;
		Rects.Source = {Glyph.AtlasX - HorizontalBorder, Glyph.AtlasY - VerticalBorder,
			Glyph.AtlasX + Width + HorizontalBorder, Glyph.AtlasY + Height + VerticalBorder};
		Rects.Destination = {X - HorizontalBorder, Y - VerticalBorder, X + Width + HorizontalBorder,
			Y + Height + HorizontalBorder};
		if (Rects.Destination.Left < 0)
		{
			Rects.Source.Left -= Rects.Destination.Left;
			Rects.Destination.Left = 0;
		}
		if (Rects.Destination.Top < 0)
		{
			Rects.Source.Top -= Rects.Destination.Top;
			Rects.Destination.Top = 0;
		}
		if (Rects.Destination.Right > ClipWidth)
		{
			Rects.Source.Right += ClipWidth - Rects.Destination.Right;
			Rects.Destination.Right = ClipWidth;
		}
		if (Rects.Destination.Bottom > ClipHeight)
		{
			Rects.Source.Bottom += ClipHeight - Rects.Destination.Bottom;
			Rects.Destination.Bottom = ClipHeight;
		}
		return Rects;
	}

	// Composites an atlas rectangle onto the canvas. A tinted draw uses the atlas as coverage
	// for Color, whose alpha scales it; an untinted one blends the atlas's own pixels.
	static void DrawAtlas(FUiCanvas& Canvas, const FUiRect& Window, const FUiSurface& Atlas,
		const FGlyphRects& Rects, bool bTint, uint32_t Color)
	{
		const bool bAlphaAtlas = Atlas.Kind == EUiSurfaceKind::Alpha;
		const bool bPixelAtlas = Atlas.Kind == EUiSurfaceKind::Pixels;
		if ((!bAlphaAtlas && !bPixelAtlas) || !Atlas.Width || !Atlas.Height ||
			(bTint && bPixelAtlas && Atlas.Format != FormatA8R8G8B8))
		{
			return;
		}
		const FUiRect Source = AttachWindow(Rects.Source, static_cast<int32_t>(Atlas.Width),
			static_cast<int32_t>(Atlas.Height));
		const FUiRect Destination = AttachWindow({Rects.Destination.Left + Window.Left,
			Rects.Destination.Top + Window.Top, Rects.Destination.Right + Window.Left,
			Rects.Destination.Bottom + Window.Top}, static_cast<int32_t>(Canvas.Width),
			static_cast<int32_t>(Canvas.Height));
		const int32_t Width = std::min(Source.Right - Source.Left, Destination.Right - Destination.Left);
		const int32_t Height = std::min(Source.Bottom - Source.Top, Destination.Bottom - Destination.Top);
		const uint8_t Strength = static_cast<uint8_t>(Color >> 24);
		for (int32_t Row = 0; Row < Height; ++Row)
		{
			const size_t AtlasRow = size_t{static_cast<uint32_t>(Source.Top + Row)} * Atlas.Width;
			uint32_t* CanvasRow = Canvas.Pixels.data() +
				size_t{static_cast<uint32_t>(Destination.Top + Row)} * Canvas.Width;
			for (int32_t Column = 0; Column < Width; ++Column)
			{
				const size_t AtlasIndex = AtlasRow + static_cast<uint32_t>(Source.Left + Column);
				uint32_t& Pixel = CanvasRow[Destination.Left + Column];
				if (bTint)
				{
					const uint32_t Coverage = bAlphaAtlas ? Atlas.Alpha[AtlasIndex] : Atlas.Pixels[AtlasIndex] >> 24;
					Pixel = BlendUiPixel(EUiBlitMode::BlendAll, Coverage << 24 | (Color & ColorMask), Pixel,
						Strength);
				}
				else
				{
					Pixel = BlendUiPixel(EUiBlitMode::BlendAll, Atlas.Pixels[AtlasIndex], Pixel, 0xFF);
				}
			}
		}
	}

	static bool IsAtlasUsable(const FUiSurface* Atlas)
	{
		if (!Atlas)
		{
			return false;
		}
		return HasStorage(Atlas->Width, Atlas->Height,
			Atlas->Kind == EUiSurfaceKind::Alpha ? Atlas->Alpha.size() : Atlas->Pixels.size());
	}

	uint32_t DrawUiGlyph(FUiCanvas& Canvas, const FUiRect& Window, int32_t X, int32_t Y,
		const FUiFont& Font, const FUiFontAtlases& Atlases, uint32_t CodePoint, uint32_t Color,
		uint32_t Flags, uint32_t BackgroundColor)
	{
		const FUiGlyph* Glyph = Font.FindGlyph(CodePoint);
		if (!Glyph || !Canvas.Width || !Canvas.Height || !HasStorage(Canvas.Width, Canvas.Height, Canvas.Pixels.size()))
		{
			return 0;
		}
		const FUiFontMetrics& Metrics = Font.GetMetrics();
		uint32_t Advance = Glyph->Width;
		int64_t DestinationX = X;
		if (Flags & UiGlyphMonospace)
		{
			Advance = Metrics.MaxCharWidth + 1;
		}
		else if (Flags & UiGlyphUseBearings)
		{
			DestinationX += Glyph->BearingBefore;
			Advance = static_cast<uint32_t>(Glyph->BearingBefore + Glyph->Width + Glyph->BearingAfter);
		}
		int64_t DestinationY = int64_t{Y} + Glyph->BearingTop;
		if (Flags & UiGlyphFromBaseline)
		{
			DestinationY -= Metrics.BaselineOffset;
		}
		// Retail's 32-bit rectangle arithmetic wraps for absurd positions or borders. Nothing
		// that far out can reach a canvas, so draw nothing rather than overflow.
		if (std::llabs(DestinationX) > int64_t{MaxGlyphExtent} || std::llabs(DestinationY) > int64_t{MaxGlyphExtent})
		{
			return Advance;
		}
		const FUiRect TextWindow = AttachWindow(Window, static_cast<int32_t>(Canvas.Width),
			static_cast<int32_t>(Canvas.Height));
		const int32_t ClipWidth = TextWindow.Right - TextWindow.Left;
		const int32_t ClipHeight = TextWindow.Bottom - TextWindow.Top;
		const FGlyphRects Rects = MakeGlyphRects(*Glyph, static_cast<int32_t>(DestinationX),
			static_cast<int32_t>(DestinationY), ClipWidth, ClipHeight, 0, 0);
		if (Rects.Source.Left >= Rects.Source.Right || Rects.Source.Top >= Rects.Source.Bottom)
		{
			return Advance;
		}
		if (IsAtlasUsable(Atlases.Background) && (Flags & UiGlyphDrawBackground) &&
			Metrics.HorizontalBorder <= MaxGlyphExtent && Metrics.VerticalBorder <= MaxGlyphExtent)
		{
			const FGlyphRects BorderRects = MakeGlyphRects(*Glyph, static_cast<int32_t>(DestinationX),
				static_cast<int32_t>(DestinationY), ClipWidth,
				ClipHeight, static_cast<int32_t>(Metrics.HorizontalBorder),
				static_cast<int32_t>(Metrics.VerticalBorder));
			const bool bTint = Atlases.Background->Kind == EUiSurfaceKind::Alpha || (Flags & UiGlyphTintAtlas);
			DrawAtlas(Canvas, TextWindow, *Atlases.Background, BorderRects, bTint, BackgroundColor);
		}
		if (!(Flags & UiGlyphSkipForeground) && IsAtlasUsable(Atlases.Foreground))
		{
			const bool bTint = Atlases.Foreground->Kind == EUiSurfaceKind::Alpha || (Flags & UiGlyphTintAtlas);
			DrawAtlas(Canvas, TextWindow, *Atlases.Foreground, Rects, bTint, Color);
		}
		return Advance;
	}

	static int32_t Offset(uint32_t Coordinate, int32_t Delta)
	{
		return static_cast<int32_t>(Coordinate + static_cast<uint32_t>(Delta));
	}

	uint32_t DrawUiTextLine(FUiCanvas& Canvas, const FUiRect& Window, int32_t X, int32_t Y,
		const FUiFont& Font, const FUiFontAtlases& Atlases, const uint16_t* CodeUnits, size_t Count,
		uint32_t TextColor, uint32_t OutlineColor, bool bOutline, const uint32_t* ForegroundColors)
	{
		if (!CodeUnits)
		{
			return 0;
		}
		for (int32_t Pass = bOutline ? 0 : 1; Pass < 2; ++Pass)
		{
			// The pen wraps like retail's unsigned coordinates instead of overflowing.
			uint32_t PenX = static_cast<uint32_t>(X);
			for (size_t Index = 0; Index < Count; ++Index)
			{
				const uint16_t CodeUnit = CodeUnits[Index];
				if (CodeUnit == '\n')
				{
					continue;
				}
				uint32_t Advance = 0;
				if (Pass == 1)
				{
					const uint32_t Color = ForegroundColors ? ForegroundColors[Index] : TextColor;
					Advance = DrawUiGlyph(Canvas, Window, static_cast<int32_t>(PenX), Y, Font, Atlases, CodeUnit, Color,
						UiGlyphUseBearings, OutlineColor);
				}
				else if (Atlases.Background)
				{
					Advance = DrawUiGlyph(Canvas, Window, static_cast<int32_t>(PenX), Y, Font, Atlases, CodeUnit, TextColor,
						OutlineAtlasFlags, OutlineColor);
				}
				else
				{
					// Without an outline atlas the glyph is stamped at its eight neighbours.
					for (int32_t OffsetY = -1; OffsetY < 2; ++OffsetY)
					{
						for (int32_t OffsetX = -1; OffsetX < 2; ++OffsetX)
						{
							if (OffsetX || OffsetY)
							{
								Advance = DrawUiGlyph(Canvas, Window, Offset(PenX, OffsetX), Offset(static_cast<uint32_t>(Y), OffsetY), Font,
									Atlases, CodeUnit, OutlineColor, OutlineFlags, OutlinePassBackground);
							}
						}
					}
				}
				PenX += Advance;
			}
			if (Pass == 1)
			{
				return PenX - static_cast<uint32_t>(X);
			}
		}
		return 0;
	}
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(pop)
#endif
