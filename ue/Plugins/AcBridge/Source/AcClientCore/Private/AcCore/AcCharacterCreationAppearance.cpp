#include "AcCore/AcCharacterCreationAppearance.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcObjectPalette.h"
#include "AcDatReader.h"
#include "AcCreationClothing.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
	// The body a setup without its own clothing wears, or 0.
	static uint32_t FindClothingFallbackSetup(uint32_t SetupId)
	{
		switch (SetupId)
		{
		case 0x02001A0F: case 0x02001A9C: case 0x02001A9E: case 0x02001A9D: case 0x02001A96: return 0x02001A0E;
		case 0x02001A0D: case 0x02001AA0: case 0x02001A9F: case 0x02001AA1: case 0x02001AA2: return 0x02001A0C;
		case 0x02001972: case 0x02001A5F: case 0x02001A6F: return 0x0200196F;
		case 0x02001A5E: case 0x02001A6E: return 0x02001970;
		case 0x02001971: case 0x02001A5D: case 0x02001A70: return 0x0200196E;
		case 0x02001A5C: case 0x02001A71: return 0x0200196D;
		case 0x02001AA3: return 0x02000001;
		case 0x02001AA4: return 0x0200004E;
		default: return 0;
		}
	}

	static bool HasClothingBody(const std::vector<uint8_t>& Bytes, uint32_t SetupId)
	{
		FDatReader Reader(Bytes.data(), Bytes.size());
		Reader.U32();
		const size_t Bodies = Reader.Count(Reader.U32() & 0xFFFFu, 8);
		for (size_t Body = 0; Body < Bodies; ++Body)
		{
			if (Reader.U32() == SetupId)
			{
				return true;
			}
			const size_t Parts = Reader.Count(12);
			for (size_t Part = 0; Part < Parts; ++Part)
			{
				Reader.Skip(8);
				Reader.Skip(Reader.Count(8) * 8);
			}
		}
		return false;
	}

	bool ApplyCreationClothing(const FDatContainer& Portal, uint32_t SetupId,
		const std::vector<FCreationClothingStyle>& Styles, const FCreationClothing& Clothing, FObjDesc& InOutParts)
	{
		if (Clothing.Style == -1)
		{
			return true;
		}
		if (Clothing.Style < 0 || static_cast<size_t>(Clothing.Style) >= Styles.size() ||
			!std::isfinite(Clothing.Shade) || Clothing.Shade < 0 || Clothing.Shade > 1)
		{
			return false;
		}
		const uint32_t TableId = Styles[Clothing.Style].ClothingTableId;
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(TableId, Bytes))
		{
			return false;
		}
		FDatReader Reader(Bytes.data(), Bytes.size());
		if (Reader.U32() != TableId)
		{
			return false;
		}
		const uint32_t Fallback = FindClothingFallbackSetup(SetupId);
		if (Fallback && !HasClothingBody(Bytes, SetupId))
		{
			SetupId = Fallback;
		}
		bool bBody = false;
		const size_t Bodies = Reader.Count(Reader.U32() & 0xFFFFu, 8);
		for (size_t Body = 0; Body < Bodies; ++Body)
		{
			const bool bSelected = Reader.U32() == SetupId;
			bBody |= bSelected;
			const size_t Parts = Reader.Count(12);
			for (size_t Part = 0; Part < Parts; ++Part)
			{
				const uint32_t Index = Reader.U32();
				const uint32_t Model = Reader.U32();
				if (bSelected && Index <= 255)
				{
					const auto Existing = std::find_if(InOutParts.AnimationPartChanges.begin(), InOutParts.AnimationPartChanges.end(),
						[Index](const FAnimationPartChange& Value) { return Value.PartIndex == Index; });
					if (Existing == InOutParts.AnimationPartChanges.end())
					{
						InOutParts.AnimationPartChanges.push_back({static_cast<uint8_t>(Index), Model});
					}
					else
					{
						Existing->PartId = Model;
					}
				}
				const size_t Textures = Reader.Count(8);
				for (size_t Texture = 0; Texture < Textures; ++Texture)
				{
					const uint32_t OldId = Reader.U32();
					const uint32_t NewId = Reader.U32();
					if (bSelected && Index <= 255)
					{
						// The garment put on last is the one seen, as retail's (ObjDesc_RemoveDuplicateTextureMapChange): boots
						// over trousers change the same texture of the same shin.
						std::vector<FTextureMapChange>& Changes = InOutParts.TextureChanges;
						Changes.erase(std::remove_if(Changes.begin(), Changes.end(), [&](const FTextureMapChange& Earlier)
						{
							return Earlier.PartIndex == Index && Earlier.OldTextureId == OldId;
						}), Changes.end());
						Changes.push_back({static_cast<uint8_t>(Index), OldId, NewId});
					}
				}
			}
		}
		bool bPalette = false;
		const size_t Templates = Reader.Count(Reader.U32() & 0xFFFFu, 12);
		for (size_t Template = 0; Template < Templates; ++Template)
		{
			// Retail returns success without applying a palette when this setup has no clothing body.
			const bool bSelected = Reader.U32() == Clothing.PaletteTemplateId && bBody;
			bPalette |= bSelected;
			Reader.U32(); // Icon.
			const size_t Subpalettes = Reader.Count(8);
			for (size_t Subpalette = 0; Subpalette < Subpalettes; ++Subpalette)
			{
				std::vector<std::pair<uint16_t, uint16_t>> Ranges;
				const size_t Count = Reader.Count(8);
				for (size_t Range = 0; Range < Count; ++Range)
				{
					const uint32_t Offset = Reader.U32();
					const uint32_t Length = Reader.U32();
					if (Offset > 2048 || Length > 2048 - Offset)
					{
						return false;
					}
					Ranges.emplace_back(static_cast<uint16_t>(Offset), static_cast<uint16_t>(Length));
				}
				const uint32_t SetId = Reader.U32();
				if (bSelected)
				{
					std::vector<uint32_t> Palettes;
					if (!ReadDatPaletteWords(Portal, SetId, Palettes) || Palettes.empty())
					{
						return false;
					}
					const uint32_t Palette = Palettes[static_cast<size_t>((Palettes.size() - 0.000001) * Clothing.Shade)];
					for (const auto& [Offset, Length] : Ranges)
					{
						InOutParts.Subpalettes.push_back({Palette, Offset, Length});
					}
				}
			}
		}
		// Template 0 is a style without colours: its parts apply and nothing is recoloured.
		return Reader.IsComplete() && (!bBody || bPalette || !Clothing.PaletteTemplateId);
	}

	bool BuildCharacterCreationPreview(const FDatContainer& Portal, const FCharacterGenerationTables& Tables,
		const FCharacterCreation& Choice, uint32_t& OutSetupId, FBarberPreview& OutPreview)
	{
		OutSetupId = 0;
		OutPreview = {};
		const FCreationGender* Gender = Tables.FindGender(Choice.Heritage, Choice.Gender);
		FBarberCatalog Catalog;
		FBarberAppearance Appearance;
		FBarberPreview Preview;
		FBarberLook Look;
		Look.HairStyle = static_cast<uint32_t>(Choice.HairStyle);
		Look.Eyes = static_cast<uint32_t>(Choice.Eyes);
		Look.Nose = static_cast<uint32_t>(Choice.Nose);
		Look.Mouth = static_cast<uint32_t>(Choice.Mouth);
		Look.HairColor = static_cast<uint32_t>(Choice.HairColor);
		Look.EyeColor = static_cast<uint32_t>(Choice.EyeColor);
		Look.SkinShade = Choice.SkinShade;
		Look.HairShade = Choice.HairShade;
		if (!Gender || !Catalog.Load(Portal, Choice.Heritage, Choice.Gender) || !Catalog.Build(Look, Appearance, Preview))
		{
			return false;
		}
		// Retail's view ignores a garment that does not apply and still shows the character (gmCG3DView_Update).
		// Its order too: a later garment covers an earlier one, so the shirt hangs over the trousers (#10030).
		ApplyCreationClothing(Portal, Appearance.SetupId, Gender->Headgear, Choice.Headgear, Preview.Parts);
		ApplyCreationClothing(Portal, Appearance.SetupId, Gender->Trousers, Choice.Trousers, Preview.Parts);
		ApplyCreationClothing(Portal, Appearance.SetupId, Gender->Shirts, Choice.Shirt, Preview.Parts);
		ApplyCreationClothing(Portal, Appearance.SetupId, Gender->Footwear, Choice.Footwear, Preview.Parts);
		Catalog.ComposePalette(Portal, Preview);
		OutSetupId = Appearance.SetupId;
		OutPreview = std::move(Preview);
		return true;
	}
}
