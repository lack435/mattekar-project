#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <limits>
#include <string_view>

namespace AcCore
{
	struct FPlayerDescriptionQualities;

	inline constexpr std::string_view RetailLogonVersion = "1802";

	struct FClientVitaeCurve
	{
		double LevelExponent = 2.5;
		double LevelMultiplier = 2.5;
		uint32_t MaximumThreshold = std::numeric_limits<uint32_t>::max();

		AC_CORE_API uint32_t GetThreshold(uint32_t Level, float Vitae) const;
	};

	struct FClientCombatBand
	{
		uint32_t SkillId = 50; // Recklessness
		uint32_t MinimumAdvancementClass = 2; // Trained

		AC_CORE_API bool IsVisible(const FPlayerDescriptionQualities& Qualities) const;
	};

	// Client-side rules only. The server still accepts or rejects game actions.
	struct FClientRuleProfile
	{
		std::string_view LogonVersion = RetailLogonVersion;
		FClientVitaeCurve Vitae;
		FClientCombatBand CombatBand;
		uint32_t ShieldLevelProperty = 28; // ArmorLevel
		std::string_view UnknownShieldText;
		int32_t ExpandedRandomHeritageCount = 4;
		std::string_view RenamedStartingArea;
		std::string_view StartingAreaLabel;
		bool bLandscapeDetailFollowsBuildingDetail = false;

		int32_t GetRandomHeritageCount(bool bHasExpansion) const
		{
			return bHasExpansion ? ExpandedRandomHeritageCount : 3;
		}

		std::string_view GetStartingAreaLabel(std::string_view Name) const
		{
			return Name == RenamedStartingArea && !StartingAreaLabel.empty() ? StartingAreaLabel : Name;
		}
	};

	inline constexpr FClientRuleProfile RetailClientRules{};
	/** Dark Destiny numbers its DAT releases from this portal iteration (DD 1.3 is 10086); retail ended at 2072. */
	inline constexpr uint32_t DarkDestinyFirstPortalIteration = 10000;
	/**
	 * The rules of the server the player connects to: Dark Destiny's for its public endpoint, or for any server when
	 * the player's portal DAT is a Dark Destiny release (PortalIteration, the installed portal DAT's iteration, 0 when
	 * unknown), so a local or mirrored Dark Destiny server reached by address gets them too.
	 */
	AC_CORE_API const FClientRuleProfile& FindClientRuleProfile(std::string_view Host, uint16_t Port,
		uint32_t PortalIteration = 0);
}
