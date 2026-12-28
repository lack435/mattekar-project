#pragma once

#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	struct FCharacterGenerationTables;

	inline constexpr uint32_t CharacterCreateMessageType = 0xF656;
	inline constexpr size_t MaximumCharacterNameBytes = 32;
	inline constexpr int32_t MinimumCreationAttribute = 10;

	// Strength, endurance, coordination, quickness, focus, self.
	using FCreationAttributes = std::array<int32_t, 6>;

	enum class ECreationSkill : uint32_t
	{
		Undefined = 0,
		Untrained = 1,
		Trained = 2,
		Specialized = 3
	};

	struct FCreationClothing
	{
		int32_t Style = -1;
		uint32_t PaletteTemplateId = 0;
		double Shade = 0;
	};

	struct FCharacterCreation
	{
		uint32_t Heritage = 0;
		uint32_t Gender = 0;
		int32_t Eyes = 0;
		int32_t Nose = 0;
		int32_t Mouth = 0;
		int32_t HairColor = 0;
		int32_t EyeColor = 0;
		int32_t HairStyle = 0;
		FCreationClothing Headgear{};
		FCreationClothing Shirt{};
		FCreationClothing Trousers{};
		FCreationClothing Footwear{};
		double SkinShade = 0;
		double HairShade = 0;
		int32_t Template = -1;
		FCreationAttributes Attributes{};
		int32_t Slot = -1;
		uint32_t ClassId = 0;
		std::vector<ECreationSkill> Skills;
		std::string Name;
		uint32_t StartingArea = 0;
		bool bIsAdmin = false;
		bool bIsEnvoy = false;
	};

	struct FCharacterCreationRules
	{
		bool bAllowHeritageFourAndSanamar = false;
		std::vector<uint32_t> AdminClassIds;
		/** The last heritage the server creates, whatever else the DAT lists. */
		uint32_t LastHeritage = (std::numeric_limits<uint32_t>::max)();
		/** The heritages the server's own DATs show no button for (ReadWithheldHeritages). */
		std::set<uint32_t> WithheldHeritages;

		bool IsHeritageOffered(uint32_t Heritage) const
		{
			return Heritage != 0 && Heritage <= LastHeritage && (Heritage != 4 || bAllowHeritageFourAndSanamar) &&
				WithheldHeritages.count(Heritage) == 0;
		}
	};

	enum class ECharacterCreationError
	{
		None,
		Heritage,
		Gender,
		Appearance,
		Clothing,
		Shade,
		AttributeRange,
		AttributeBudget,
		SkillClasses,
		SkillBudget,
		Name,
		Template,
		StartingArea,
		AdminClass
	};

	// Empty for input longer than retail's limit or containing an embedded NUL.
	AC_CORE_API std::string FormatCharacterCreationName(std::string_view Name);
	AC_CORE_API int64_t GetRemainingCreationAttributeCredits(uint32_t Budget, const FCreationAttributes& Attributes);
	AC_CORE_API uint32_t GetSpentCreationSkillCredits(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice);

	// Reset the skill vector for the chosen heritage and apply a selected profession.
	// Custom (-1) initializes all six attributes evenly, up to 50 each within the budget.
	// Failure leaves the choice unchanged.
	AC_CORE_API bool ApplyCharacterCreationTemplate(const FCharacterGenerationTables& Tables, FCharacterCreation& Choice);
	// Every skill at the heritage's base level (free skills trained or specialized, the rest untrained), as a
	// template starts from; attributes are untouched.
	AC_CORE_API void ResetCharacterCreationSkills(const FCharacterGenerationTables& Tables, FCharacterCreation& Choice);
	AC_CORE_API bool TrySetCharacterCreationSkill(const FCharacterGenerationTables& Tables, uint32_t SkillId,
		ECreationSkill Level, FCharacterCreation& Choice);

	// Classify the finished build without changing its attributes or skills.
	// Use the returned index in CharacterCreate when building from a custom choice.
	AC_CORE_API int32_t FitCharacterCreationTemplate(const FCharacterGenerationTables& Tables, const FCharacterCreation& Choice);

	AC_CORE_API ECharacterCreationError ValidateCharacterCreation(const FCharacterGenerationTables& Tables,
		const FCharacterCreation& Choice, const FCharacterCreationRules& Rules = {});

	// Pack an already validated choice. An unrepresentable length returns an empty message.
	AC_CORE_API std::vector<uint8_t> EncodeCharacterCreate(std::string_view Account, const FCharacterCreation& Choice);
}
