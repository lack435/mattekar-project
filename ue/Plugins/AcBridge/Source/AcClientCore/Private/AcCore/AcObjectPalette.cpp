#include "AcCore/AcObjectPalette.h"
#include "AcCore/AcByteReader.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"
#include <algorithm>

namespace AcCore
{
	bool ReadDatPaletteWords(const FDatContainer& Portal, uint32_t Id, std::vector<uint32_t>& Out)
	{
		std::vector<uint8_t> Bytes;
		if (!Id || !Portal.ReadBytes(Id, Bytes))
		{
			return false;
		}
		FByteReader Reader(Bytes.data(), Bytes.size());
		uint32_t RecordId = 0;
		uint32_t Count = 0;
		if (!Reader.ReadU32(RecordId) || RecordId != Id || !Reader.ReadU32(Count) ||
			!Count || Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			return false;
		}
		Out.resize(Count);
		for (uint32_t& Word : Out)
		{
			Reader.ReadU32(Word);
		}
		return !Reader.HasFailed();
	}

	static bool ReadRuntimePalette(const FDatContainer& Portal, uint32_t Id, std::vector<uint32_t>& Out)
	{
		if (!ReadDatPaletteWords(Portal, Id, Out))
		{
			return false;
		}
		if (Out.size() == 256)
		{
			std::vector<uint32_t> Expanded;
			Expanded.reserve(2048);
			for (uint32_t Color : Out)
			{
				Expanded.insert(Expanded.end(), 8, Color);
			}
			Out = std::move(Expanded);
		}
		return true;
	}

	std::vector<uint32_t> ComposeObjectPalette(const FDatContainer& Portal,
		uint32_t Id, const std::vector<FSubpalette>& Subpalettes)
	{
		std::vector<uint32_t> Colors;
		if (!ReadRuntimePalette(Portal, Id, Colors))
		{
			return {};
		}
		std::vector<uint32_t> Source;
		for (const FSubpalette& Shift : Subpalettes)
		{
			if (!ReadRuntimePalette(Portal, Shift.PaletteId, Source) || Shift.Offset > Colors.size() ||
				Shift.ColorCount > Colors.size() - Shift.Offset || Shift.Offset > Source.size() ||
				Shift.ColorCount > Source.size() - Shift.Offset)
			{
				return {};
			}
			std::copy_n(Source.begin() + Shift.Offset, Shift.ColorCount, Colors.begin() + Shift.Offset);
		}
		return Colors;
	}

	static uint32_t FindDatImagePalette(const FDatContainer& Portal, uint32_t ImageId)
	{
		std::vector<uint8_t> Bytes;
		if (ImageId >> 24 != 6 || !Portal.ReadBytes(ImageId, Bytes))
		{
			return 0;
		}
		FDatReader Reader(Bytes.data(), Bytes.size());
		if (Reader.U32() != ImageId)
		{
			return 0;
		}
		Reader.Skip(12); // Category, width, height.
		const uint32_t Format = Reader.U32();
		const size_t DataSize = Reader.Count(Reader.U32(), 1);
		Reader.Skip(DataSize);
		if (Format != 41 && Format != 101) // P8 and INDEX16.
		{
			return 0;
		}
		Reader.Align();
		const uint32_t Palette = Reader.U32();
		return Reader.IsValid() ? Palette : 0;
	}

	static uint32_t FindDatTexturePalette(const FDatContainer& Portal, uint32_t TextureId)
	{
		std::vector<uint8_t> Bytes;
		if (TextureId >> 24 != 5 || !Portal.ReadBytes(TextureId, Bytes))
		{
			return 0;
		}
		FDatReader Reader(Bytes.data(), Bytes.size());
		if (Reader.U32() != TextureId)
		{
			return 0;
		}
		Reader.Skip(5); // Category and texture type.
		const size_t Count = Reader.Count(Reader.U32(), 4);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t Image = Reader.U32();
			if (Reader.IsValid())
			{
				if (const uint32_t Palette = FindDatImagePalette(Portal, Image))
				{
					return Palette;
				}
			}
		}
		return 0;
	}

	uint32_t FindDatPartPalette(const FDatContainer& Portal, uint32_t GfxObjId)
	{
		std::vector<uint8_t> Bytes;
		if (GfxObjId >> 24 != 1 || !Portal.ReadBytes(GfxObjId, Bytes))
		{
			return 0;
		}
		FDatReader Reader(Bytes.data(), Bytes.size());
		if (Reader.U32() != GfxObjId)
		{
			return 0;
		}
		Reader.Skip(4); // Geometry flags.
		const size_t Count = Reader.Count(Reader.PackedCount(), 4);
		std::vector<uint32_t> Surfaces;
		Surfaces.reserve(Count);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			Surfaces.push_back(Reader.U32());
		}
		if (!Reader.IsValid())
		{
			return 0;
		}
		for (uint32_t Surface : Surfaces)
		{
			if (!Portal.ReadBytes(Surface, Bytes))
			{
				return 0;
			}
			FDatReader Material(Bytes.data(), Bytes.size());
			const uint32_t Flags = Material.U32();
			const uint32_t Texture = Material.U32(); // Color when the surface is solid.
			uint32_t Palette = (Flags & 6u) ? Material.U32() : 0;
			Material.Skip(12); // Translucency, luminosity and diffuse.
			if (!Material.IsValid())
			{
				return 0;
			}
			if (!Palette && (Flags & 6u))
			{
				Palette = FindDatTexturePalette(Portal, Texture);
			}
			if (Palette)
			{
				return Palette;
			}
		}
		return 0;
	}
}
