#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string_view>

namespace AcCore
{
	struct FCharacterCreationRules;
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

	/** What a server may not have at all. The client then offers no control, window or command for it. */
	enum class EServerFeature : uint32_t
	{
		None = 0,
		Trade = 1u << 0,
		Friends = 1u << 1,
		Squelch = 1u << 2,
		Titles = 1u << 3,
		Afk = 1u << 4,
		/** The legacy channels: joining, leaving, listing and talking on them. Not the chat rooms. */
		Channels = 1u << 5,
		CorpsePermits = 1u << 6,
		/** Officers, name, lock, bans, chat gags, booting by name and setting the message of the day. */
		AllegianceManagement = 1u << 7,
		BookWriting = 1u << 8,
		Chess = 1u << 9,
		/** PK Lite and the arenas. */
		PlayerKillerArenas = 1u << 10,
		HouseBooting = 1u << 11,
		HouseListings = 1u << 12,
		/** Asking for a character's age and birth. */
		CharacterTimes = 1u << 13,
		Contracts = 1u << 14,
		VoidMagic = 1u << 15,
		LevelEightSpells = 1u << 16,
		/** The skills that replaced the old weapon skills (Heavy Weapons), and those added with them (Dirty Fighting). */
		LaterSkills = 1u << 17,
		/** Augmentations, luminance, weapon and summoning masteries, and enlightenment. */
		LaterAdvancement = 1u << 18,
		/** Cloaks and trinkets. */
		LaterEquipment = 1u << 19,
		/** The societies with their chat, and the Olthoi chat. */
		SocietyChat = 1u << 20,
		/** Telling a player when their allegiance logs in or out. */
		AllegianceLogins = 1u << 21,
		VolatileRares = 1u << 22,
		All = (1u << 23) - 1,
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
		/** The server creates only the first three heritages, whatever expansion flag it sends. */
		bool bOriginalHeritagesOnly = false;
		/** A deleted character is gone at once: the server keeps none greyed on the list to restore. */
		bool bDeletesCharactersAtOnce = false;
		/**
		 * Seconds between health queries for the selected target. 0 asks once: the server then sends the health again by
		 * itself while the target stays selected.
		 */
		double HealthQueryInterval = 0.0;
		/** Seconds the server gets to answer a login request before it is sent again. */
		double LogonRetryInterval = 2.0;
		/**
		 * Minimum seconds between outbound appraisal (Identify) actions. 0 sends every request at once (ACE and modern
		 * GDLE). Classic GDL (1.17) silently drops requests arriving less than 0.5 s apart, so its profile leaves margin
		 * for network jitter.
		 */
		double AppraisalInterval = 0.0;
		/**
		 * Seconds after a finished swing or shot in which the server refuses any attack request, even while it repeats
		 * the attack by itself. Such a server keeps a request it gets at any other time for its next swing. 0: the server
		 * has no such pause (ACE and GDLE).
		 */
		double AttackPause = 0.0;
		/**
		 * An attack request that arrives while the server has an attack under way ends both attacks, and the fight. A
		 * repeating server starts the next one right behind each AttackDone, so its repeat is cancelled and that cancel's
		 * own AttackDone awaited before another request goes.
		 */
		bool bRequestEndsSwing = false;
		/**
		 * The server refuses a logoff, and an item used on a target, with nothing but "You're too busy!" (0x028A) while the
		 * character does something else. No logoff or UseDone of its own follows.
		 */
		bool bRefusesWhenBusy = false;
		/** The server sends the shop's stock after a refused vendor order too: only the UseDone behind it says how it went. */
		bool bEndsOrdersWithUseDone = false;
		/** The server answers a salvage of items with its result (0x02B4). */
		bool bSendsSalvageResult = true;
		/** The server says why it does nothing with a salvage bag or another crafting item used on a target. */
		bool bExplainsCraftingRefusals = true;
		/** EServerFeature bits. */
		uint32_t MissingFeatures = 0;

		constexpr bool Supports(EServerFeature Feature) const
		{
			return (MissingFeatures & static_cast<uint32_t>(Feature)) == 0;
		}

		AC_CORE_API FCharacterCreationRules GetCreationRules(bool bHasExpansion) const;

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
	/** GDLE, which the player's saved server type names. What the DATs or the address set in Rules stays. */
	constexpr FClientRuleProfile MakeGdleRules(FClientRuleProfile Rules)
	{
		Rules.bRequestEndsSwing = true;
		return Rules;
	}
	/**
	 * Classic GDL (Classic Dereth 1.17), the February 2005 rules. No address or DAT names such a server: its answer to
	 * a status check does (IsOldGdlStatusReply), which the later GDLE never sends. What the DATs set in Rules stays.
	 */
	constexpr FClientRuleProfile MakeClassicGdlRules(FClientRuleProfile Rules)
	{
		Rules.bOriginalHeritagesOnly = true;
		Rules.bDeletesCharactersAtOnce = true;
		// It sends a target's health only as the answer to a query. Later servers refresh it about this often.
		Rules.HealthQueryInterval = 5.0;
		// It takes a repeated request for a second login of the account, and boots the first.
		Rules.LogonRetryInterval = 15.0;
		// It silently drops an Identify that arrives less than 0.5 s after the last accepted one; leave 0.1 s for jitter.
		Rules.AppraisalInterval = 0.6;
		// It refuses attacks for 1 s after each swing, so that cancelling a reload gains nothing; 0.1 s is for jitter.
		Rules.AttackPause = 1.1;
		Rules.bRequestEndsSwing = false;
		Rules.bRefusesWhenBusy = true;
		Rules.bEndsOrdersWithUseDone = true;
		// A salvage only takes the items and hands over the bags. A bag used on an item it has no recipe for ends like a
		// success, and one used in a combat stance ends with an error the client has no words for.
		Rules.bSendsSalvageResult = false;
		Rules.bExplainsCraftingRefusals = false;
		// It reads none of these features' actions, and sends nothing for them.
		Rules.MissingFeatures = static_cast<uint32_t>(EServerFeature::All);
		return Rules;
	}
	inline constexpr FClientRuleProfile ClassicGdlClientRules = MakeClassicGdlRules(RetailClientRules);
	/**
	 * Whether a portal DAT is a Dark Destiny release, told by scenery only Dark Destiny ships. The iteration says
	 * nothing: any custom server may number its DATs above retail's 2072 (#9037). With bWithOverlay the active
	 * overlay's records come first (AcDatOverlay.h).
	 */
	AC_CORE_API bool IsDarkDestinyPortalDat(const std::filesystem::path& PortalDatPath, bool bWithOverlay = false);
	/**
	 * The rules of the server the player connects to: Dark Destiny's for its public endpoint, or for any server when
	 * the player's installed portal DAT is a Dark Destiny release, so a local or mirrored Dark Destiny server reached
	 * by address gets them too.
	 */
	AC_CORE_API const FClientRuleProfile& FindClientRuleProfile(std::string_view Host, uint16_t Port,
		bool bDarkDestinyDats = false);
}
