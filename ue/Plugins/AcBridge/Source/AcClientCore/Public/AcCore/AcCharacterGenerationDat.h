#pragma once

#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcPhysicsDat.h"

#include <cstddef>
#include <map>

namespace AcCore
{
	class FDatContainer;

	inline constexpr uint32_t CharacterGenerationDatId = 0x0E000002;
	inline constexpr uint32_t CharacterSkillTableDatId = 0x0E000004;

	struct FCreationPosition
	{
		uint32_t CellId = 0;
		FDatFrame Frame{};
	};

	struct FCreationStartingArea
	{
		std::string Name;
		std::vector<FCreationPosition> Locations;
	};

	struct FCreationSkillCosts
	{
		int32_t Trained = -1;
		int32_t Specialized = -1;
	};

	struct FCreationHeritageSkill
	{
		uint32_t SkillId = 0;
		FCreationSkillCosts Costs{};
	};

	struct FCreationSkillDefinition
	{
		std::string Description;
		std::string Name;
		uint32_t IconId = 0;
		FCreationSkillCosts Costs{};
		uint32_t Category = 0;
		uint32_t CreationUse = 0;
		uint32_t MinimumLevel = 0;
		FQualityFormula Formula{};
	};

	struct FCreationTemplate
	{
		std::string Name;
		uint32_t IconId = 0;
		uint32_t Title = 0;
		FCreationAttributes Attributes{};
		std::vector<uint32_t> TrainedSkills;
		std::vector<uint32_t> SpecializedSkills;
	};

	struct FCreationHairStyle
	{
		uint32_t IconId = 0;
		bool bIsBald = false;
		uint32_t AlternateSetupId = 0;
		FObjDesc Appearance{};
	};

	struct FCreationEyeStrip
	{
		uint32_t IconId = 0;
		uint32_t BaldIconId = 0;
		FObjDesc Appearance{};
		FObjDesc BaldAppearance{};
	};

	struct FCreationFaceStrip
	{
		uint32_t IconId = 0;
		FObjDesc Appearance{};
	};

	struct FCreationClothingStyle
	{
		std::string Name;
		uint32_t ClothingTableId = 0;
		uint32_t StartingItemId = 0;
	};

	struct FCreationGender
	{
		std::string Name;
		uint32_t Scale = 0;
		uint32_t SetupId = 0;
		uint32_t SoundTableId = 0;
		uint32_t IconId = 0;
		uint32_t BasePaletteId = 0;
		uint32_t SkinPaletteSetId = 0;
		uint32_t PhysicsTableId = 0;
		uint32_t MotionTableId = 0;
		uint32_t CombatTableId = 0;
		FObjDesc BaseAppearance{};
		std::vector<uint32_t> HairPaletteSetIds;
		std::vector<FCreationHairStyle> HairStyles;
		std::vector<uint32_t> EyePaletteIds;
		std::vector<FCreationEyeStrip> Eyes;
		std::vector<FCreationFaceStrip> Noses;
		std::vector<FCreationFaceStrip> Mouths;
		std::vector<FCreationClothingStyle> Headgear;
		std::vector<FCreationClothingStyle> Shirts;
		std::vector<FCreationClothingStyle> Trousers;
		std::vector<FCreationClothingStyle> Footwear;
		std::vector<uint32_t> ClothingColors;
	};

	struct FCreationHeritage
	{
		std::string Name;
		uint32_t IconId = 0;
		uint32_t SetupId = 0;
		uint32_t EnvironmentSetupId = 0;
		uint32_t AttributeCredits = 0;
		uint32_t SkillCredits = 0;
		std::vector<int32_t> PrimaryStartingAreas;
		std::vector<int32_t> SecondaryStartingAreas;
		std::vector<FCreationHeritageSkill> Skills;
		std::vector<FCreationTemplate> Templates;
		std::map<uint32_t, FCreationGender> Genders;
	};

	struct FCharacterGenerationDat
	{
		std::vector<FCreationStartingArea> StartingAreas;
		std::map<uint32_t, FCreationHeritage> Heritages;
	};

	struct FCharacterGenerationTables
	{
		FCharacterGenerationDat CharacterGeneration{};
		std::map<uint32_t, FCreationSkillDefinition> Skills;
		// A clothing table the DAT lacks or that does not decode has no entry: its styles offer no colour.
		std::map<uint32_t, std::vector<uint32_t>> ClothingPaletteTemplates;

		AC_CORE_API const FCreationHeritage* FindHeritage(uint32_t HeritageId) const;
		AC_CORE_API const FCreationGender* FindGender(uint32_t HeritageId, uint32_t GenderId) const;
		AC_CORE_API FCreationSkillCosts GetSkillCosts(uint32_t HeritageId, uint32_t SkillId) const;
		// The palette templates a style can wear that the gender offers, in the style's own order (the swatches' order).
		AC_CORE_API std::vector<uint32_t> GetClothingColors(const FCreationGender& Gender, const FCreationClothingStyle& Style) const;
	};

	// Decode complete records. Any failure clears the output.
	AC_CORE_API bool DecodeCharacterGenerationDat(const uint8_t* Bytes, size_t Size, FCharacterGenerationDat& OutRecord);
	AC_CORE_API bool DecodeCreationSkillTableDat(const uint8_t* Bytes, size_t Size,
		std::map<uint32_t, FCreationSkillDefinition>& OutSkills);
	bool DecodeCreationClothingTableDat(const uint8_t* Bytes, size_t Size, uint32_t TableId,
		std::vector<uint32_t>& OutPaletteTemplates);
	/**
	 * Whether a portal DAT's skill table is a later one than a classic GDL server's: it has no Sword (11), which the
	 * 2013 weapon skills replaced. False too when the table cannot be read, which says nothing.
	 */
	AC_CORE_API bool LacksOriginalWeaponSkills(const FDatContainer& Portal);
	AC_CORE_API bool LoadCharacterGenerationTables(const FDatContainer& Portal, FCharacterGenerationTables& OutTables);
}
