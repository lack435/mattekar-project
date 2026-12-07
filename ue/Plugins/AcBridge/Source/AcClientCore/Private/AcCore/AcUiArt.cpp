#include "AcCore/AcUiArt.h"

#include "AcCore/AcByteReader.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t FormatR8G8B8 = 20;
	static constexpr uint32_t FormatA8R8G8B8 = 21;
	static constexpr uint32_t FormatA8 = 28;
	static constexpr uint32_t FormatJpeg = 500;
	static constexpr size_t GlyphRecordSize = 11;
	static constexpr uint16_t FallbackCodeUnit = '?';

	static uint32_t GetBitsPerPixel(uint32_t Format)
	{
		switch (Format)
		{
		case FormatR8G8B8:
			return 24;
		case FormatA8R8G8B8:
			return 32;
		case FormatA8:
			return 8;
		default:
			return 0;
		}
	}

	bool DecodeUiSurface(const uint8_t* Bytes, size_t Size, FUiSurface& OutSurface)
	{
		OutSurface = {};
		FByteReader Reader(Bytes, Size);
		FUiSurface Surface;
		int32_t Width = 0;
		int32_t Height = 0;
		uint32_t PayloadSize = 0;
		Reader.ReadU32(Surface.Id);
		Reader.ReadU32(Surface.Category);
		Reader.ReadI32(Width);
		Reader.ReadI32(Height);
		Reader.ReadU32(Surface.Format);
		Reader.ReadU32(PayloadSize);
		const uint8_t* Payload = nullptr;
		if (!Reader.ReadBytes(PayloadSize, Payload) || Reader.GetRemaining() || Width < 0 || Height < 0)
		{
			return false;
		}
		Surface.Width = static_cast<uint32_t>(Width);
		Surface.Height = static_cast<uint32_t>(Height);
		if (Surface.Format == FormatJpeg)
		{
			// The stored dimensions are zero; the stream carries its own.
			Surface.Kind = EUiSurfaceKind::Jpeg;
			Surface.Jpeg.assign(Payload, Payload + PayloadSize);
			OutSurface = std::move(Surface);
			return true;
		}
		const uint64_t BitsPerPixel = GetBitsPerPixel(Surface.Format);
		const uint64_t PixelCount = uint64_t{Surface.Width} * Surface.Height;
		// Every format has at least one byte per pixel, so a valid count never exceeds the
		// payload, which bounds the product and the allocation by the record's own size.
		if (!BitsPerPixel || PixelCount > PayloadSize || PixelCount * BitsPerPixel / 8 != PayloadSize)
		{
			return false;
		}
		if (Surface.Format == FormatA8)
		{
			Surface.Kind = EUiSurfaceKind::Alpha;
			Surface.Alpha.assign(Payload, Payload + PayloadSize);
		}
		else
		{
			Surface.Kind = EUiSurfaceKind::Pixels;
			Surface.Pixels.resize(static_cast<size_t>(PixelCount));
			for (size_t Index = 0; Index < Surface.Pixels.size(); ++Index)
			{
				if (Surface.Format == FormatA8R8G8B8)
				{
					std::memcpy(&Surface.Pixels[Index], Payload + Index * 4, 4);
				}
				else
				{
					// Bytes are blue, green, red; the blit gives them an opaque alpha.
					const uint8_t* Pixel = Payload + Index * 3;
					Surface.Pixels[Index] = 0xFF000000u | uint32_t{Pixel[2]} << 16 |
						uint32_t{Pixel[1]} << 8 | Pixel[0];
				}
			}
		}
		OutSurface = std::move(Surface);
		return true;
	}

	bool FUiFont::Decode(const uint8_t* Bytes, size_t Size, FUiFont& OutFont)
	{
		OutFont = {};
		FByteReader Reader(Bytes, Size);
		FUiFont Font;
		uint32_t Count = 0;
		Reader.ReadU32(Font.Metrics.Id);
		Reader.ReadU32(Font.Metrics.MaxCharHeight);
		Reader.ReadU32(Font.Metrics.MaxCharWidth);
		Reader.ReadU32(Count);
		if (Reader.HasFailed() || Count > 0xFFFF || Count > Reader.GetRemaining() / GlyphRecordSize)
		{
			return false;
		}
		Font.Glyphs.resize(Count);
		for (FUiGlyph& Glyph : Font.Glyphs)
		{
			Reader.ReadU16(Glyph.CodeUnit);
			Reader.ReadU16(Glyph.AtlasX);
			Reader.ReadU16(Glyph.AtlasY);
			Reader.ReadU8(Glyph.Width);
			Reader.ReadU8(Glyph.Height);
			Reader.ReadI8(Glyph.BearingBefore);
			Reader.ReadI8(Glyph.BearingAfter);
			Reader.ReadI8(Glyph.BearingTop);
		}
		Reader.ReadU32(Font.Metrics.HorizontalBorder);
		Reader.ReadU32(Font.Metrics.VerticalBorder);
		Reader.ReadI32(Font.Metrics.BaselineOffset);
		Reader.ReadU32(Font.Metrics.ForegroundSurface);
		Reader.ReadU32(Font.Metrics.BackgroundSurface);
		if (Reader.HasFailed() || Reader.GetRemaining())
		{
			return false;
		}
		if (!Font.Glyphs.empty())
		{
			// The map spans the lowest to highest listed unit. A later duplicate wins, and a
			// unit in the span that no glyph lists keeps index zero.
			uint16_t Min = 0xFFFF;
			uint16_t Max = 0;
			for (const FUiGlyph& Glyph : Font.Glyphs)
			{
				Min = std::min(Min, Glyph.CodeUnit);
				Max = std::max(Max, Glyph.CodeUnit);
			}
			Font.MinCodeUnit = Min;
			Font.CharacterMap.assign(size_t{Max} - Min + 1, 0);
			for (size_t Index = 0; Index < Font.Glyphs.size(); ++Index)
			{
				Font.CharacterMap[Font.Glyphs[Index].CodeUnit - Min] = static_cast<uint16_t>(Index);
			}
		}
		OutFont = std::move(Font);
		return true;
	}

	bool FUiFont::ContainsCodeUnit(uint16_t CodeUnit) const
	{
		const size_t Offset = static_cast<size_t>(CodeUnit) - MinCodeUnit;
		return !Glyphs.empty() && CodeUnit >= MinCodeUnit && Offset < CharacterMap.size();
	}

	const FUiGlyph* FUiFont::FindGlyph(uint32_t CodePoint) const
	{
		if (Glyphs.empty())
		{
			return nullptr;
		}
		uint16_t CodeUnit = static_cast<uint16_t>(CodePoint);
		for (;;)
		{
			const size_t Offset = static_cast<size_t>(CodeUnit) - MinCodeUnit;
			if (CodeUnit >= MinCodeUnit && Offset < CharacterMap.size())
			{
				return &Glyphs[CharacterMap[Offset]];
			}
			if (CodeUnit == FallbackCodeUnit)
			{
				return nullptr;
			}
			CodeUnit = FallbackCodeUnit;
		}
	}
}
