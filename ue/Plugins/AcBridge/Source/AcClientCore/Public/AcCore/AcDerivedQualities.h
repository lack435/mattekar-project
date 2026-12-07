#pragma once

#include "AcCore/AcEnchantmentRegistry.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace AcCore
{
	class FDatContainer;

	struct FQualityFormula
	{
		uint32_t Constant = 0;
		uint32_t FirstFactor = 0;
		uint32_t SecondFactor = 0;
		uint32_t Divisor = 0;
		uint32_t FirstAttribute = 0;
		uint32_t SecondAttribute = 0;
	};

	struct FSkillFormula
	{
		uint32_t MinimumClass = 0;
		FQualityFormula Formula;
		std::string Name;
		int32_t TrainingCreditCost = -1;
	};

	struct FQualityTables
	{
		std::array<FQualityFormula, 3> VitalFormulas{};
		std::map<uint32_t, FSkillFormula> Skills;
		std::vector<uint32_t> AttributeExperience;
		std::vector<uint32_t> VitalExperience;
		std::vector<uint32_t> TrainedExperience;
		std::vector<uint32_t> SpecializedExperience;
		std::vector<uint64_t> CharacterLevelExperience;
	};

	// Load the formula and experience records from the installed portal DAT.
	AC_CORE_API bool LoadQualityTables(const FDatContainer& PortalDat, FQualityTables& OutTables);

	struct FBurden
	{
		int32_t Weight = 0;
		int32_t Capacity = 0;
		float Load = 0.0f;
		float MovementMultiplier = 1.0f;
		bool bCanJump = true;
	};

	// A query view over the caller-owned decoded qualities, registry, and DAT tables.
	class FDerivedQualities final
	{
	public:
		AC_CORE_API FDerivedQualities(const FPlayerDescriptionQualities& Qualities, const FEnchantmentRegistry& Registry,
			const FQualityTables& Tables);

		AC_CORE_API std::optional<uint32_t> GetAttribute(uint32_t Id, bool bRaw = false) const;
		// IDs 1/3/5 are maximum health/stamina/mana. IDs 2/4/6 are current.
		AC_CORE_API std::optional<uint32_t> GetVital(uint32_t Id, bool bRaw = false) const;
		AC_CORE_API std::optional<uint32_t> GetSkill(uint32_t Id, bool bRaw = false) const;
		// CACQualities::InqSkillLevel: the skill's trained start and the ranks bought, without the attribute part or any
		// bonus (a spell's range reads it). Zero for a skill the character has no record of.
		AC_CORE_API uint32_t GetSkillLevel(uint32_t Id) const;
		AC_CORE_API FBurden GetBurden() const;

	private:
		std::optional<uint32_t> Calculate(const FQualityFormula& Formula, bool bRaw) const;
		int32_t GetInteger(uint32_t Key) const;
		uint32_t GetPositiveInteger(uint32_t Key) const;

		const FPlayerDescriptionQualities& Qualities;
		const FEnchantmentRegistry& Registry;
		const FQualityTables& Tables;
	};
}
