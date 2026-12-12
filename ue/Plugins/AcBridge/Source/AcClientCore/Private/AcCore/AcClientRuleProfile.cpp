#include "AcCore/AcClientRuleProfile.h"

#include "AcCore/AcPlayerDescription.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
	static constexpr FClientRuleProfile DarkDestinyRules = []
	{
		FClientRuleProfile Rules{};
		Rules.LogonVersion = "i104";
		Rules.Vitae = {2.0, 5.0, 12500};
		Rules.CombatBand = {24, 5}; // Run and a class above Specialized.
		Rules.ShieldLevelProperty = 25; // Level
		Rules.UnknownShieldText = "Covers Front";
		Rules.ExpandedRandomHeritageCount = 3;
		Rules.RenamedStartingArea = "Sanamar";
		Rules.StartingAreaLabel = "Random";
		Rules.bLandscapeDetailFollowsBuildingDetail = true;
		return Rules;
	}();

	struct FClientRuleEndpoint
	{
		std::string_view Host;
		uint16_t Port = 0;
		const FClientRuleProfile& Rules;
	};

	static constexpr FClientRuleEndpoint ClientRuleEndpoints[] = {
		{"darkdestiny.xyz", 9000, DarkDestinyRules},
	};

	const FClientRuleProfile& FindClientRuleProfile(std::string_view Host, uint16_t Port, uint32_t PortalIteration)
	{
		// A Dark Destiny server boots a client that does not send its logon version, so its DATs decide (#7832).
		if (PortalIteration >= DarkDestinyFirstPortalIteration)
		{
			return DarkDestinyRules;
		}
		const auto LowerAscii = [](char Character)
		{
			return Character >= 'A' && Character <= 'Z' ? Character + ('a' - 'A') : Character;
		};
		for (const FClientRuleEndpoint& Endpoint : ClientRuleEndpoints)
		{
			if (Endpoint.Port == Port && std::equal(Host.begin(), Host.end(), Endpoint.Host.begin(),
				Endpoint.Host.end(), [&](char Left, char Right) { return LowerAscii(Left) == Right; }))
			{
				return Endpoint.Rules;
			}
		}
		return RetailClientRules;
	}

	uint32_t FClientVitaeCurve::GetThreshold(uint32_t Level, float Vitae) const
	{
		const double Rounded = (LevelMultiplier * std::pow(static_cast<double>(Level), LevelExponent) + 20.0) *
			std::pow(static_cast<double>(Vitae), 5.0) + 0.5;
		return Rounded > 0.0
			? static_cast<uint32_t>(std::min(Rounded, static_cast<double>(MaximumThreshold)))
			: 0;
	}

	bool FClientCombatBand::IsVisible(const FPlayerDescriptionQualities& Qualities) const
	{
		const auto Skill = Qualities.Skills.Entries.find(SkillId);
		return Skill != Qualities.Skills.Entries.end() &&
			Skill->second.AdvancementClass <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) &&
			Skill->second.AdvancementClass >= MinimumAdvancementClass;
	}
}
