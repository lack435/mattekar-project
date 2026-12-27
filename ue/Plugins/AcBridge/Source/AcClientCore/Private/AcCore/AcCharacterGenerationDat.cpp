// Engine-free. Implements the portal records in re/wire/character-creation.md.
#include "AcCore/AcCharacterGenerationDat.h"

#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"
#include "AcObjDescReader.h"
#include "AcPackedText.h"

#include <algorithm>
#include <utility>

namespace AcCore
{
	static bool ReadCreationArchiveText(FDatReader& Reader, std::string& OutText)
	{
		const size_t Length = Reader.Count(Reader.PackedCount(), 1);
		const uint8_t* Bytes = nullptr;
		if (!Reader.GetByteReader().ReadBytes(Length, Bytes) || !Reader.IsValid())
		{
			return false;
		}
		OutText.assign(reinterpret_cast<const char*>(Bytes), Length);
		return true;
	}

	template<typename ItemType, typename ReadItemType>
	static bool ReadCreationList(FDatReader& Reader, size_t MinimumSize,
		std::vector<ItemType>& OutItems, ReadItemType ReadItem)
	{
		const size_t Count = Reader.Count(Reader.PackedCount(), MinimumSize);
		OutItems.reserve(Count);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadItem(Reader, OutItems.emplace_back()))
			{
				return false;
			}
		}
		return Reader.IsValid();
	}

	template<typename ItemType, typename ReadItemType>
	static bool ReadCreationArchiveHash(FDatReader& Reader, size_t MinimumSize,
		std::map<uint32_t, ItemType>& OutItems, ReadItemType ReadItem)
	{
		constexpr uint8_t BucketPrimeCount = 23;
		if (Reader.U8() >= BucketPrimeCount)
		{
			return false;
		}
		const size_t Count = Reader.Count(Reader.PackedCount(), MinimumSize);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t Key = Reader.U32();
			const auto [Item, bInserted] = OutItems.try_emplace(Key);
			if (!bInserted || !ReadItem(Reader, Item->second))
			{
				return false;
			}
		}
		return Reader.IsValid();
	}

	static bool ReadCreationWords(FDatReader& Reader, std::vector<uint32_t>& OutWords)
	{
		return ReadCreationList(Reader, 4, OutWords, [](FDatReader& Input, uint32_t& OutWord)
		{
			OutWord = Input.U32();
			return Input.IsValid();
		});
	}

	static bool ReadCreationAreaIndices(FDatReader& Reader, std::vector<int32_t>& OutIndices)
	{
		return ReadCreationList(Reader, 4, OutIndices, [](FDatReader& Input, int32_t& OutIndex)
		{
			OutIndex = Input.I32();
			return Input.IsValid();
		});
	}

	static bool ReadCreationStartingArea(FDatReader& Reader, FCreationStartingArea& OutArea)
	{
		return ReadCreationArchiveText(Reader, OutArea.Name) &&
			ReadCreationList(Reader, 32, OutArea.Locations, [](FDatReader& Input, FCreationPosition& OutPosition)
			{
				OutPosition.CellId = Input.U32();
				OutPosition.Frame = Input.Frame();
				return Input.IsValid();
			});
	}

	static bool ReadCreationTemplate(FDatReader& Reader, FCreationTemplate& OutTemplate)
	{
		if (!ReadCreationArchiveText(Reader, OutTemplate.Name))
		{
			return false;
		}
		OutTemplate.IconId = Reader.U32();
		OutTemplate.Title = Reader.U32();
		for (int32_t& Attribute : OutTemplate.Attributes)
		{
			Attribute = Reader.I32();
		}
		return ReadCreationWords(Reader, OutTemplate.TrainedSkills) &&
			ReadCreationWords(Reader, OutTemplate.SpecializedSkills);
	}

	static bool ReadCreationAppearance(FDatReader& Reader, FObjDesc& OutAppearance)
	{
		Reader.Align();
		return ReadObjDesc(Reader.GetByteReader(), OutAppearance);
	}

	static bool ReadCreationHair(FDatReader& Reader, FCreationHairStyle& OutHair)
	{
		OutHair.IconId = Reader.U32();
		OutHair.bIsBald = Reader.U8() != 0;
		OutHair.AlternateSetupId = Reader.U32();
		return ReadCreationAppearance(Reader, OutHair.Appearance);
	}

	static bool ReadCreationEye(FDatReader& Reader, FCreationEyeStrip& OutEye)
	{
		OutEye.IconId = Reader.U32();
		OutEye.BaldIconId = Reader.U32();
		return ReadCreationAppearance(Reader, OutEye.Appearance) && ReadCreationAppearance(Reader, OutEye.BaldAppearance);
	}

	static bool ReadCreationFace(FDatReader& Reader, FCreationFaceStrip& OutFace)
	{
		OutFace.IconId = Reader.U32();
		return ReadCreationAppearance(Reader, OutFace.Appearance);
	}

	static bool ReadCreationStyle(FDatReader& Reader, FCreationClothingStyle& OutStyle)
	{
		if (!ReadCreationArchiveText(Reader, OutStyle.Name))
		{
			return false;
		}
		OutStyle.ClothingTableId = Reader.U32();
		OutStyle.StartingItemId = Reader.U32();
		return Reader.IsValid();
	}

	static bool ReadCreationGender(FDatReader& Reader, FCreationGender& OutGender)
	{
		if (!ReadCreationArchiveText(Reader, OutGender.Name))
		{
			return false;
		}
		OutGender.Scale = Reader.U32();
		OutGender.SetupId = Reader.U32();
		OutGender.SoundTableId = Reader.U32();
		OutGender.IconId = Reader.U32();
		OutGender.BasePaletteId = Reader.U32();
		OutGender.SkinPaletteSetId = Reader.U32();
		OutGender.PhysicsTableId = Reader.U32();
		OutGender.MotionTableId = Reader.U32();
		OutGender.CombatTableId = Reader.U32();
		return ReadCreationAppearance(Reader, OutGender.BaseAppearance) &&
			ReadCreationWords(Reader, OutGender.HairPaletteSetIds) &&
			ReadCreationList(Reader, 13, OutGender.HairStyles, ReadCreationHair) &&
			ReadCreationWords(Reader, OutGender.EyePaletteIds) &&
			ReadCreationList(Reader, 16, OutGender.Eyes, ReadCreationEye) &&
			ReadCreationList(Reader, 8, OutGender.Noses, ReadCreationFace) &&
			ReadCreationList(Reader, 8, OutGender.Mouths, ReadCreationFace) &&
			ReadCreationList(Reader, 9, OutGender.Headgear, ReadCreationStyle) &&
			ReadCreationList(Reader, 9, OutGender.Shirts, ReadCreationStyle) &&
			ReadCreationList(Reader, 9, OutGender.Trousers, ReadCreationStyle) &&
			ReadCreationList(Reader, 9, OutGender.Footwear, ReadCreationStyle) &&
			ReadCreationWords(Reader, OutGender.ClothingColors);
	}

	static bool ReadCreationHeritageSkill(FDatReader& Reader, FCreationHeritageSkill& OutSkill)
	{
		OutSkill.SkillId = Reader.U32();
		OutSkill.Costs.Trained = Reader.I32();
		OutSkill.Costs.Specialized = Reader.I32();
		return Reader.IsValid();
	}

	static bool ReadCreationHeritage(FDatReader& Reader, FCreationHeritage& OutHeritage)
	{
		if (!ReadCreationArchiveText(Reader, OutHeritage.Name))
		{
			return false;
		}
		OutHeritage.IconId = Reader.U32();
		OutHeritage.SetupId = Reader.U32();
		OutHeritage.EnvironmentSetupId = Reader.U32();
		OutHeritage.AttributeCredits = Reader.U32();
		OutHeritage.SkillCredits = Reader.U32();
		return ReadCreationAreaIndices(Reader, OutHeritage.PrimaryStartingAreas) &&
			ReadCreationAreaIndices(Reader, OutHeritage.SecondaryStartingAreas) &&
			ReadCreationList(Reader, 12, OutHeritage.Skills, ReadCreationHeritageSkill) &&
			ReadCreationList(Reader, 35, OutHeritage.Templates, ReadCreationTemplate) &&
			ReadCreationArchiveHash(Reader, 48, OutHeritage.Genders, ReadCreationGender);
	}

	bool DecodeCharacterGenerationDat(const uint8_t* Bytes, size_t Size, FCharacterGenerationDat& OutRecord)
	{
		FCharacterGenerationDat Decoded{};
		FDatReader Reader(Bytes, Size);
		if (Reader.U32() != CharacterGenerationDatId || Reader.U32() != CharacterGenerationDatId ||
			!ReadCreationList(Reader, 2, Decoded.StartingAreas, ReadCreationStartingArea) ||
			!ReadCreationArchiveHash(Reader, 24, Decoded.Heritages, ReadCreationHeritage) || !Reader.IsComplete())
		{
			OutRecord = {};
			return false;
		}
		OutRecord = std::move(Decoded);
		return true;
	}

	bool DecodeCreationSkillTableDat(const uint8_t* Bytes, size_t Size,
		std::map<uint32_t, FCreationSkillDefinition>& OutSkills)
	{
		OutSkills.clear();
		FDatReader Reader(Bytes, Size);
		if (Reader.U32() != CharacterSkillTableDatId)
		{
			return false;
		}
		const size_t Count = Reader.Count(Reader.U32() & 0xFFFFu, 80);
		std::map<uint32_t, FCreationSkillDefinition> Skills;
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const auto [Skill, bInserted] = Skills.try_emplace(Reader.U32());
			FCreationSkillDefinition& Definition = Skill->second;
			if (!bInserted || !ReadPackedText(Reader.GetByteReader(), Definition.Description) ||
				!ReadPackedText(Reader.GetByteReader(), Definition.Name))
			{
				return false;
			}
			Definition.IconId = Reader.U32();
			Definition.Costs.Trained = Reader.I32();
			Definition.Costs.Specialized = Reader.I32();
			Definition.Category = Reader.U32();
			Definition.CreationUse = Reader.U32();
			Definition.MinimumLevel = Reader.U32();
			Definition.Formula.Constant = Reader.U32();
			Definition.Formula.FirstFactor = Reader.U32();
			Definition.Formula.SecondFactor = Reader.U32();
			Definition.Formula.Divisor = Reader.U32();
			Definition.Formula.FirstAttribute = Reader.U32();
			Definition.Formula.SecondAttribute = Reader.U32();
			Reader.Skip(3 * sizeof(double)); // Scaling.
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutSkills = std::move(Skills);
		return true;
	}

	bool DecodeCreationClothingTableDat(const uint8_t* Bytes, size_t Size, uint32_t TableId,
		std::vector<uint32_t>& OutPaletteTemplates)
	{
		OutPaletteTemplates.clear();
		FDatReader Reader(Bytes, Size);
		if (Reader.U32() != TableId)
		{
			return false;
		}
		const size_t SetupCount = Reader.Count(Reader.U32() & 0xFFFFu, 8);
		for (size_t Setup = 0; Setup < SetupCount; ++Setup)
		{
			Reader.U32();
			const size_t PartCount = Reader.Count(12);
			for (size_t Part = 0; Part < PartCount; ++Part)
			{
				Reader.Skip(8);
				Reader.Skip(Reader.Count(8) * 8);
			}
		}
		const size_t PaletteCount = Reader.Count(Reader.U32() & 0xFFFFu, 12);
		std::vector<uint32_t> Palettes;
		Palettes.reserve(PaletteCount);
		for (size_t Palette = 0; Palette < PaletteCount; ++Palette)
		{
			Palettes.push_back(Reader.U32());
			Reader.U32(); // Icon.
			const size_t SubpaletteCount = Reader.Count(8);
			for (size_t Subpalette = 0; Subpalette < SubpaletteCount; ++Subpalette)
			{
				Reader.Skip(Reader.Count(8) * 8);
				Reader.U32(); // Palette-set ID.
			}
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutPaletteTemplates = std::move(Palettes);
		return true;
	}

	// Retail loads a clothing table only when its style is worn, and shows a style without one uncoloured:
	// one bad table must not close the creator.
	static void LoadCreationClothing(const FDatContainer& Portal, const FCreationGender& Gender,
		std::map<uint32_t, std::vector<uint32_t>>& OutPalettes)
	{
		std::vector<uint8_t> Bytes;
		for (const auto* Styles : {&Gender.Headgear, &Gender.Shirts, &Gender.Trousers, &Gender.Footwear})
		{
			for (const FCreationClothingStyle& Style : *Styles)
			{
				std::vector<uint32_t> Palettes;
				if (OutPalettes.find(Style.ClothingTableId) == OutPalettes.end() &&
					Portal.ReadBytes(Style.ClothingTableId, Bytes) &&
					DecodeCreationClothingTableDat(Bytes.data(), Bytes.size(), Style.ClothingTableId, Palettes))
				{
					OutPalettes.emplace(Style.ClothingTableId, std::move(Palettes));
				}
			}
		}
	}

	bool LacksOriginalWeaponSkills(const FDatContainer& Portal)
	{
		constexpr uint32_t SwordSkill = 11;
		std::vector<uint8_t> Bytes;
		std::map<uint32_t, FCreationSkillDefinition> Skills;
		return Portal.ReadBytes(CharacterSkillTableDatId, Bytes) &&
			DecodeCreationSkillTableDat(Bytes.data(), Bytes.size(), Skills) && Skills.find(SwordSkill) == Skills.end();
	}

	bool LoadCharacterGenerationTables(const FDatContainer& Portal, FCharacterGenerationTables& OutTables)
	{
		OutTables = {};
		FCharacterGenerationTables Tables{};
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(CharacterGenerationDatId, Bytes) ||
			!DecodeCharacterGenerationDat(Bytes.data(), Bytes.size(), Tables.CharacterGeneration) ||
			!Portal.ReadBytes(CharacterSkillTableDatId, Bytes) ||
			!DecodeCreationSkillTableDat(Bytes.data(), Bytes.size(), Tables.Skills))
		{
			return false;
		}
		for (const auto& [HeritageId, Heritage] : Tables.CharacterGeneration.Heritages)
		{
			for (const auto& [GenderId, Gender] : Heritage.Genders)
			{
				LoadCreationClothing(Portal, Gender, Tables.ClothingPaletteTemplates);
			}
		}
		OutTables = std::move(Tables);
		return true;
	}

	const FCreationHeritage* FCharacterGenerationTables::FindHeritage(uint32_t HeritageId) const
	{
		const auto Found = CharacterGeneration.Heritages.find(HeritageId);
		return Found == CharacterGeneration.Heritages.end() ? nullptr : &Found->second;
	}

	const FCreationGender* FCharacterGenerationTables::FindGender(uint32_t HeritageId, uint32_t GenderId) const
	{
		if (const FCreationHeritage* Heritage = FindHeritage(HeritageId))
		{
			const auto Found = Heritage->Genders.find(GenderId);
			return Found == Heritage->Genders.end() ? nullptr : &Found->second;
		}
		return nullptr;
	}

	FCreationSkillCosts FCharacterGenerationTables::GetSkillCosts(uint32_t HeritageId, uint32_t SkillId) const
	{
		if (const FCreationHeritage* Heritage = FindHeritage(HeritageId))
		{
			for (const FCreationHeritageSkill& Skill : Heritage->Skills)
			{
				if (Skill.SkillId == SkillId)
				{
					return Skill.Costs;
				}
			}
		}
		const auto Found = Skills.find(SkillId);
		return Found == Skills.end() ? FCreationSkillCosts{} : Found->second.Costs;
	}

	std::vector<uint32_t> FCharacterGenerationTables::GetClothingColors(const FCreationGender& Gender,
		const FCreationClothingStyle& Style) const
	{
		std::vector<uint32_t> Offered;
		const auto Found = ClothingPaletteTemplates.find(Style.ClothingTableId);
		if (Found != ClothingPaletteTemplates.end())
		{
			for (const uint32_t Color : Found->second)
			{
				if (std::find(Gender.ClothingColors.begin(), Gender.ClothingColors.end(), Color) != Gender.ClothingColors.end())
				{
					Offered.push_back(Color);
				}
			}
		}
		return Offered;
	}
}
