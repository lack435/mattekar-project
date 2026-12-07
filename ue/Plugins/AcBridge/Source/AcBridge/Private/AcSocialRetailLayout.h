#pragma once

#include "HAL/Platform.h"

namespace AcSocialRetail
{
	inline constexpr uint32 Layout = 0x21000031u;
	inline constexpr uint32 Root = 0x1000028Bu;
	inline constexpr uint32 Close = 0x10000290u;
	inline constexpr uint32 OpenTab = 0x0Cu;
	inline constexpr uint32 ClosedTab = 0x0Bu;
	inline constexpr uint32 PlayerOptionStrings = 0x10000003u;

	struct FTab
	{
		uint32 Button;
		uint32 Page;
	};

	inline constexpr FTab Tabs[] = {
		{0x1000028Cu, 0x10000291u},
		{0x1000028Eu, 0x10000292u},
		{0x10000512u, 0x10000513u},
		{0x1000053Bu, 0x1000054Au},
	};

	namespace Allegiance
	{
		inline constexpr uint32 Layout = 0x2100002Fu;
		inline constexpr uint32 Name = 0x10000251u;
		inline constexpr uint32 Followers = 0x10000252u;
		inline constexpr uint32 Rank = 0x10000253u;
		inline constexpr uint32 MonarchGroup = 0x10000255u;
		inline constexpr uint32 MonarchLabel = 0x10000256u;
		inline constexpr uint32 MonarchName = 0x10000257u;
		inline constexpr uint32 MonarchFollowers = 0x10000258u;
		inline constexpr uint32 PatronGroup = 0x1000025Au;
		inline constexpr uint32 PatronName = 0x1000025Cu;
		inline constexpr uint32 VassalList = 0x10000260u;
		inline constexpr uint32 Ignore = 0x10000262u;
		inline constexpr uint32 Swear = 0x10000263u;
		inline constexpr uint32 Break = 0x10000264u;
		inline constexpr uint32 Kick = 0x10000265u;
		inline constexpr uint32 VassalRow = 0x10000266u;
		inline constexpr uint32 VassalName = 0x10000268u;
		inline constexpr uint32 VassalExperience = 0x10000269u;
		inline constexpr uint32 VassalOffline = 0x100004AAu;
		inline constexpr uint32 ExperienceLabel = 0x10000491u;
		inline constexpr uint32 Experience = 0x10000492u;
	}

	namespace Fellowship
	{
		inline constexpr uint32 Layout = 0x21000030u;
		inline constexpr uint32 Creation = 0x1000026Bu;
		inline constexpr uint32 Introduction = 0x1000026Cu;
		inline constexpr uint32 IntroductionText = 0x049A77A3u;
		inline constexpr uint32 NameInput = 0x1000026Fu;
		inline constexpr uint32 Ignore = 0x10000270u;
		inline constexpr uint32 AutoAccept = 0x10000271u;
		inline constexpr uint32 ShareExperience = 0x10000272u;
		inline constexpr uint32 ShareLoot = 0x10000273u;
		inline constexpr uint32 Create = 0x10000274u;
		inline constexpr uint32 Roster = 0x10000275u;
		inline constexpr uint32 Name = 0x10000276u;
		inline constexpr uint32 List = 0x10000279u;
		inline constexpr uint32 Leader = 0x1000027Bu;
		inline constexpr uint32 Quit = 0x1000027Cu;
		inline constexpr uint32 Openness = 0x1000027Du;
		inline constexpr uint32 Recruit = 0x1000027Eu;
		inline constexpr uint32 Dismiss = 0x1000027Fu;
		inline constexpr uint32 Disband = 0x10000280u;
		inline constexpr uint32 Row = 0x10000281u;
		inline constexpr uint32 MemberName = 0x10000283u;
		inline constexpr uint32 MemberLevelShare = 0x10000284u;
		inline constexpr uint32 Health = 0x10000285u;
		inline constexpr uint32 HealthLabel = 0x10000286u;
		inline constexpr uint32 Stamina = 0x10000287u;
		inline constexpr uint32 StaminaLabel = 0x10000288u;
		inline constexpr uint32 Mana = 0x10000289u;
		inline constexpr uint32 ManaLabel = 0x1000028Au;
	}

	namespace Friends
	{
		inline constexpr uint32 Layout = 0x2100005Du;
		inline constexpr uint32 Add = 0x10000514u;
		inline constexpr uint32 Remove = 0x10000515u;
		inline constexpr uint32 Tell = 0x10000516u;
		inline constexpr uint32 List = 0x10000517u;
		inline constexpr uint32 Row = 0x10000519u;
		inline constexpr uint32 MemberName = 0x1000051Au;
		inline constexpr uint32 NameInput = 0x1000051Bu;
		inline constexpr uint32 MemberStatus = 0x1000051Fu;
		inline constexpr uint32 AppearOffline = 0x1000052Cu;
	}

	namespace Squelch
	{
		inline constexpr uint32 Layout = 0x21000060u;
		inline constexpr uint32 List = 0x1000053Eu;
		inline constexpr uint32 NameInput = 0x10000540u;
		inline constexpr uint32 Row = 0x10000541u;
		inline constexpr uint32 Name = 0x10000542u;
		inline constexpr uint32 Status = 0x1000054Du;
		inline constexpr uint32 Remove = 0x10000547u;
		inline constexpr uint32 SquelchCharacter = 0x1000054Bu;
		inline constexpr uint32 SquelchAccount = 0x1000054Cu;
		inline constexpr uint32 IsCharacter = 0x10000056u;
		inline constexpr uint32 IsAccount = 0x10000057u;
	}

	struct FOption
	{
		uint32 Button;
		const TCHAR* Key;
		const char* Label;
		bool bInverted = false;
	};

	inline constexpr FOption Options[] = {
		{Allegiance::Ignore, TEXT("gameplay.accept_allegiance_requests"), "ID_PlayerOption_IgnoreAllegianceRequests", true},
		{Fellowship::Ignore, TEXT("gameplay.accept_fellowship_requests"), "ID_PlayerOption_IgnoreFellowshipRequests", true},
		{Fellowship::AutoAccept, TEXT("gameplay.auto_accept_fellowship_requests"), "ID_PlayerOption_FellowshipAutoAcceptRequests"},
		{Fellowship::ShareExperience, TEXT("gameplay.fellowship_share_xp"), "ID_PlayerOption_FellowshipShareXP"},
		{Fellowship::ShareLoot, TEXT("gameplay.fellowship_share_loot"), "ID_PlayerOption_FellowshipShareLoot"},
		{Friends::AppearOffline, TEXT("gameplay.appear_offline"), nullptr},
	};
}
