#include "AcCore/AcClientRuleProfile.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPlayerDescription.h"

#include <algorithm>
#include <cmath>
#include <vector>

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

	struct FDatSetupMarker
	{
		uint32_t SetupId = 0;
		uint32_t FirstPart = 0;
	};

	// Landscape scenery Dark Destiny added: a fir, a flowering shrub and a wetland model. Retail's Setups end at
	// 0x02001C56. A Setup and the part it draws agree by chance on no other server, so one match is enough, and a
	// release that reworks the others still matches.
	static constexpr FDatSetupMarker DarkDestinySetups[] = {
		{0x020022D3u, 0x01005CECu},
		{0x02002240u, 0x01005AE3u},
		{0x02003065u, 0x010081AFu},
	};

	bool IsDarkDestinyPortalDat(const std::filesystem::path& PortalDatPath, bool bWithOverlay)
	{
		static constexpr size_t MaximumSetupBytes = 64 * 1024;
		std::vector<uint8_t> Record;
		for (const FDatSetupMarker& Marker : DarkDestinySetups)
		{
			const EDatOverlayRecord Patched = bWithOverlay
				? ReadDatOverlayRecord(EDatOverlayFile::Portal, Marker.SetupId, Record, MaximumSetupBytes)
				: EDatOverlayRecord::Absent;
			if (Patched != EDatOverlayRecord::Available && (Patched != EDatOverlayRecord::Absent ||
				!FDatContainer::ReadInstalledRecord(PortalDatPath, Marker.SetupId, Record, MaximumSetupBytes)))
			{
				continue;
			}
			FByteReader Reader(Record.data(), Record.size());
			uint32_t Id = 0;
			uint32_t Flags = 0;
			uint32_t PartCount = 0;
			uint32_t FirstPart = 0;
			if (Reader.ReadU32(Id) && Reader.ReadU32(Flags) && Reader.ReadU32(PartCount) && PartCount != 0 &&
				Reader.ReadU32(FirstPart) && FirstPart == Marker.FirstPart)
			{
				return true;
			}
		}
		return false;
	}

	const FClientRuleProfile& FindClientRuleProfile(std::string_view Host, uint16_t Port, bool bDarkDestinyDats)
	{
		// A Dark Destiny server boots a client that does not send its logon version, so its DATs decide (#7832).
		if (bDarkDestinyDats)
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

	FCharacterCreationRules FClientRuleProfile::GetCreationRules(bool bHasExpansion) const
	{
		FCharacterCreationRules Rules;
		Rules.bAllowHeritageFourAndSanamar = bHasExpansion && !bOriginalHeritagesOnly;
		if (bOriginalHeritagesOnly)
		{
			Rules.LastHeritage = 3;
		}
		return Rules;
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
