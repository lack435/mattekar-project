#include "AcCore/AcCharacterCreationAppearance.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcObjectPalette.h"
#include "AcDatReader.h"
#include "AcCreationClothing.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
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
						InOutParts.TextureChanges.push_back({static_cast<uint8_t>(Index), OldId, NewId});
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
		return Reader.IsComplete() && (!bBody || bPalette);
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
		if (!Gender || !Catalog.Load(Portal, Choice.Heritage, Choice.Gender) || !Catalog.Build(Look, Appearance, Preview) ||
			!ApplyCreationClothing(Portal, Gender->SetupId, Gender->Shirts, Choice.Shirt, Preview.Parts) ||
			!ApplyCreationClothing(Portal, Gender->SetupId, Gender->Trousers, Choice.Trousers, Preview.Parts) ||
			!ApplyCreationClothing(Portal, Gender->SetupId, Gender->Footwear, Choice.Footwear, Preview.Parts) ||
			!ApplyCreationClothing(Portal, Gender->SetupId, Gender->Headgear, Choice.Headgear, Preview.Parts))
		{
			return false;
		}
		Catalog.ComposePalette(Portal, Preview);
		OutSetupId = Appearance.SetupId;
		OutPreview = std::move(Preview);
		return true;
	}
}
