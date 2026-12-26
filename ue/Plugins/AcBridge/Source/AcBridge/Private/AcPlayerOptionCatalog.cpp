#include "AcPlayerOptionCatalog.h"

#include "AcCore/AcPlayerStateActions.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace AcPlayerOptionCatalog
{
	const TArray<FAcPlayerOptionDefinition>& Entries()
	{
		static const TArray<FAcPlayerOptionDefinition> Catalog = {
			{TEXT("gameplay.accept_allegiance_requests"),
				AC_PLAYER_OPTION_IGNORE_ALLEGIANCE_REQUESTS,
				NSLOCTEXT("MattekarSettings", "AcceptAllegiance", "Accept Allegiance Requests"),
				NSLOCTEXT("MattekarSettings", "AcceptAllegianceDescription", "Allows other players to send allegiance requests to this character."),
				true, EAcPlayerOptionSection::Social,
				NSLOCTEXT("MattekarSettings", "AcceptAllegianceRequestsSearchWords", "swear vassal patron monarch")},
			{TEXT("gameplay.accept_fellowship_requests"),
				AC_PLAYER_OPTION_IGNORE_FELLOWSHIP_REQUESTS,
				NSLOCTEXT("MattekarSettings", "AcceptFellowship", "Accept Fellowship Requests"),
				NSLOCTEXT("MattekarSettings", "AcceptFellowshipDescription", "Allows other players to send fellowship requests to this character."),
				true, EAcPlayerOptionSection::Fellowship,
				NSLOCTEXT("MattekarSettings", "AcceptFellowshipRequestsSearchWords", "fellow party group invite")},
			{TEXT("gameplay.accept_trade_requests"),
				AC_PLAYER_OPTION_IGNORE_TRADE_REQUESTS,
				NSLOCTEXT("MattekarSettings", "AcceptTrade", "Accept Trade Requests"),
				NSLOCTEXT("MattekarSettings", "AcceptTradeDescription", "Allows other players to open secure trade with this character."),
				true, EAcPlayerOptionSection::Social,
				NSLOCTEXT("MattekarSettings", "AcceptTradeRequestsSearchWords", "secure trade")},
			{TEXT("gameplay.fellowship_share_xp"),
				AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP,
				NSLOCTEXT("MattekarSettings", "FellowshipShareXp", "Share Fellowship Experience and Luminance"),
				NSLOCTEXT("MattekarSettings", "FellowshipShareXpDescription", "Seeds experience and luminance sharing when this character creates a fellowship."),
				false, EAcPlayerOptionSection::Fellowship,
				NSLOCTEXT("MattekarSettings", "FellowshipShareXpSearchWords", "fellow party group xp")},
			{TEXT("gameplay.fellowship_share_loot"),
				AC_PLAYER_OPTION_FELLOWSHIP_SHARE_LOOT,
				NSLOCTEXT("MattekarSettings", "FellowshipShareLoot", "Share Fellowship Loot"),
				NSLOCTEXT("MattekarSettings", "FellowshipShareLootDescription", "Seeds loot sharing when this character creates a fellowship."),
				false, EAcPlayerOptionSection::Fellowship,
				NSLOCTEXT("MattekarSettings", "FellowshipShareLootSearchWords", "fellow party group")},
			{TEXT("gameplay.auto_accept_fellowship_requests"),
				AC_PLAYER_OPTION_FELLOWSHIP_AUTO_ACCEPT_REQUESTS,
				NSLOCTEXT("MattekarSettings", "AutoAcceptFellowship", "Automatically Accept Fellowship Requests"),
				NSLOCTEXT("MattekarSettings", "AutoAcceptFellowshipDescription", "Automatically joins incoming fellowship requests; this is distinct from allowing requests."),
				false, EAcPlayerOptionSection::Fellowship,
				NSLOCTEXT("MattekarSettings", "AutoAcceptFellowshipRequestsSearchWords", "fellow party group invite")},
			{TEXT("gameplay.coordinates_on_radar"),
				AC_PLAYER_OPTION_COORDINATES_ON_RADAR,
				NSLOCTEXT("MattekarSettings", "ShowCoordinates", "Show Coordinates on Radar"),
				NSLOCTEXT("MattekarSettings", "ShowCoordinatesDescription", "Shows the character's client-authored coordinates on the Mattekar radar."),
				false, EAcPlayerOptionSection::RadarAndTargeting,
				NSLOCTEXT("MattekarSettings", "CoordinatesOnRadarSearchWords", "coords location minimap compass")},
			// #2398: retail's option 14, under its retail name. The selection markers read it each frame.
			{TEXT("gameplay.vivid_targeting_indicator"),
				AC_PLAYER_OPTION_VIVID_TARGETING_INDICATOR,
				NSLOCTEXT("MattekarSettings", "VividTargetingIndicator", "Vivid Targeting Indicator"),
				NSLOCTEXT("MattekarSettings", "VividTargetingIndicatorDescription", "Marks your selected target with bright corner markers, and with an arrow at the screen's edge while it is off-screen."),
				false, EAcPlayerOptionSection::RadarAndTargeting,
				NSLOCTEXT("MattekarSettings", "VividTargetingIndicatorSearchWords", "selection marker arrow")},
			{TEXT("gameplay.use_craft_success_dialog"),
				AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG,
				NSLOCTEXT("MattekarSettings", "UseCraftSuccessDialog", "Show Crafting Chance Confirmation"),
				NSLOCTEXT("MattekarSettings", "UseCraftSuccessDialogDescription", "Asks the server for its authoritative chance confirmation before applicable crafting actions."),
				false, EAcPlayerOptionSection::Crafting,
				NSLOCTEXT("MattekarSettings", "UseCraftSuccessDialogSearchWords", "tinker tinkering percent")},
			{TEXT("gameplay.salvage_multiple"),
				AC_PLAYER_OPTION_SALVAGE_MULTIPLE,
				NSLOCTEXT("MattekarSettings", "SalvageMultiple", "Salvage Multiple Materials at Once"),
				NSLOCTEXT("MattekarSettings", "SalvageMultipleDescription", "Allows one salvage batch to include more than one client-approved material group."),
				false, EAcPlayerOptionSection::Crafting,
				NSLOCTEXT("MattekarSettings", "SalvageMultipleSearchWords", "ust tinkering")},
			{TEXT("gameplay.appear_offline"),
				AC_PLAYER_OPTION_APPEAR_OFFLINE,
				NSLOCTEXT("MattekarSettings", "AppearOffline", "Appear Offline"),
				NSLOCTEXT("MattekarSettings", "AppearOfflineDescription", "Advertises this character as offline to players who have added them as a friend."),
				false, EAcPlayerOptionSection::Social,
				NSLOCTEXT("MattekarSettings", "AppearOfflineSearchWords", "invisible hide status friends")},
			{DisplayChatTimestamps,
				AC_PLAYER_OPTION_DISPLAY_TIMESTAMPS,
				NSLOCTEXT("MattekarSettings", "DisplayChatTimestamps", "Display Timestamps"),
				NSLOCTEXT("MattekarSettings", "DisplayChatTimestampsDescription", "Shows the local time on new lines in Original View chat. In the Remastered chat, right-click a tab and choose Show timestamps."),
				false, EAcPlayerOptionSection::Chat,
				NSLOCTEXT("MattekarSettings", "DisplayChatTimestampsSearchWords", "time clock")},
			{TEXT("gameplay.run_as_default_movement"), AcCore::RunAsDefaultMovementOptionId,
				NSLOCTEXT("MattekarSettings", "RunAsDefaultMovement", "Run as Default Movement"),
				NSLOCTEXT("MattekarSettings", "RunAsDefaultMovementDescription", "Run by default. Hold the gait modifier to walk."),
				false, EAcPlayerOptionSection::Movement,
				NSLOCTEXT("MattekarSettings", "RunAsDefaultMovementSearchWords", "walk speed always run")},
			{TEXT("gameplay.auto_repeat_attack"), AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK,
				{}, {}, false, EAcPlayerOptionSection::CombatPanel},
			{TEXT("gameplay.keep_target_in_view"), AC_PLAYER_OPTION_KEEP_TARGET_IN_VIEW,
				{}, {}, false, EAcPlayerOptionSection::CombatPanel},
			{TEXT("gameplay.auto_target"), AC_PLAYER_OPTION_AUTO_TARGET,
				{}, {}, false, EAcPlayerOptionSection::CombatPanel},
			{TEXT("gameplay.side_by_side_vitals"), SideBySideVitalsOptionId,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_world_tooltips"), DisplayWorldTooltipsOptionId,
				NSLOCTEXT("MattekarSettings", "DisplayWorldTooltips", "Display 3D Tooltips"),
				NSLOCTEXT("MattekarSettings", "DisplayWorldTooltipsDescription", "Shows a tooltip when the pointer rests on an object in the world."),
				false, EAcPlayerOptionSection::RadarAndTargeting,
				NSLOCTEXT("MattekarSettings", "DisplayWorldTooltipsSearchWords", "hover mouseover names")},
			{TEXT("gameplay.display_spell_durations"), DisplaySpellDurationsOptionId,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.disable_most_weather_effects"), AC_PLAYER_OPTION_DISABLE_MOST_WEATHER_EFFECTS,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.disable_distance_fog"), DisableDistanceFogOptionId,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			// The rest of the Original View Character page's check boxes, by retail's PlayerOption index
			// (re/wire/ui-options-character.md). The native session stores and sends each under its own rules.
			{TEXT("gameplay.persistent_at_day"), 5u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			// #9757: retail's "Let Other Players Give You Items". The server refuses the gift while it is off.
			{TEXT("gameplay.allow_give"), 6u,
				NSLOCTEXT("MattekarSettings", "AllowGive", "Let Other Players Give You Items"),
				NSLOCTEXT("MattekarSettings", "AllowGiveDescription", "Off, an item another player hands you is refused, and they are told you are not accepting gifts."),
				false, EAcPlayerOptionSection::Social,
				NSLOCTEXT("MattekarSettings", "AllowGiveSearchWords", "gift gifts receive accept hand")},
			{TEXT("gameplay.use_deception"), 9u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.stay_in_chat_mode"), 11u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.advanced_combat_ui"), 12u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.accept_loot_permits"), 16u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.disable_house_restriction_effects"), 22u,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.drag_item_on_player_opens_secure_trade"), 23u,
				NSLOCTEXT("MattekarSettings", "DragItemOnPlayerOpensTrade", "Drag Item on Player Opens Secure Trade"),
				NSLOCTEXT("MattekarSettings", "DragItemOnPlayerOpensTradeDescription", "Dropping an item on another player offers it in a secure trade. Off, the item is given at once."),
				false, EAcPlayerOptionSection::Social,
				NSLOCTEXT("MattekarSettings", "DragItemOnPlayerOpensTradeSearchWords", "give drop")},
			{TEXT("gameplay.use_charge_attack"), 25u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_allegiance_chat"), 27u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_date_of_birth"), 28u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_age"), 29u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_chess_rank"), 30u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_fishing_skill"), 31u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_number_deaths"), 32u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_general_chat"), 35u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_trade_chat"), 36u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_lfg_chat"), 37u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_roleplay_chat"), 38u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.display_number_character_titles"), 40u,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.main_pack_preferred"), 41u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.lead_missile_targets"), 42u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.use_fast_missiles"), 43u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.filter_language"), 44u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.confirm_volatile_rare_use"), 45u,
				{}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			{TEXT("gameplay.hear_society_chat"), 46u, {}, {}, false, EAcPlayerOptionSection::OriginalViewCharacter},
			// #7156: retail's "Show your helm or head gear" and "Show your cloak". Both go to the server at once, which
			// sends the character's new appearance to everyone around.
			{TEXT("gameplay.show_helm"), 47u,
				NSLOCTEXT("MattekarSettings", "ShowHelm", "Show Helm"),
				NSLOCTEXT("MattekarSettings", "ShowHelmDescription", "Shows the helm or head gear this character wears, to you and to other players."),
				false, EAcPlayerOptionSection::Appearance,
				NSLOCTEXT("MattekarSettings", "ShowHelmSearchWords", "helmet hat head hide")},
			{TEXT("gameplay.show_cloak"), 50u,
				NSLOCTEXT("MattekarSettings", "ShowCloak", "Show Cloak"),
				NSLOCTEXT("MattekarSettings", "ShowCloakDescription", "Shows the cloak this character wears, to you and to other players."),
				false, EAcPlayerOptionSection::Appearance,
				NSLOCTEXT("MattekarSettings", "ShowCloakSearchWords", "cape hide")},
			// #9637: retail's "Show Allegiance Logons". The server sends the logins and logouts only while it is on.
			{TEXT("gameplay.display_allegiance_logon_notifications"), 24u,
				NSLOCTEXT("MattekarSettings", "DisplayAllegianceLogons", "Show Allegiance Logons"),
				NSLOCTEXT("MattekarSettings", "DisplayAllegianceLogonsDescription", "Shows a line in chat when your monarch, your patron or one of your vassals logs in or out."),
				false, EAcPlayerOptionSection::Chat,
				NSLOCTEXT("MattekarSettings", "DisplayAllegianceLogonsSearchWords", "vassal patron monarch login logout online offline")},
			// #9637: retail's "Listen to PK death messages". The native session drops the server's lines while it is off.
			{TEXT("gameplay.hear_pk_death_messages"), 52u,
				NSLOCTEXT("MattekarSettings", "HearPkDeathMessages", "Listen to PK Death Messages"),
				NSLOCTEXT("MattekarSettings", "HearPkDeathMessagesDescription", "Shows a line in chat when one player kills another, wherever it happens."),
				false, EAcPlayerOptionSection::Chat,
				NSLOCTEXT("MattekarSettings", "HearPkDeathMessagesSearchWords", "player killer kill announcement pvp")},
		};
		return Catalog;
	}

	FText SectionTitle(EAcPlayerOptionSection Section)
	{
		switch (Section)
		{
		case EAcPlayerOptionSection::Fellowship:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionFellowship", "Fellowship");
		case EAcPlayerOptionSection::RadarAndTargeting:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionRadarAndTargeting", "Radar and Targeting");
		case EAcPlayerOptionSection::Crafting:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionCrafting", "Crafting");
		case EAcPlayerOptionSection::Chat:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionChat", "Chat");
		case EAcPlayerOptionSection::Movement:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionMovement", "Movement");
		case EAcPlayerOptionSection::Appearance:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionAppearance", "Appearance");
		case EAcPlayerOptionSection::CombatPanel:
		case EAcPlayerOptionSection::OriginalViewCharacter:
			return FText::GetEmpty();
		case EAcPlayerOptionSection::Social:
		default:
			return NSLOCTEXT("MattekarSettings", "GameplaySectionSocial", "Social");
		}
	}

	const FAcPlayerOptionDefinition* Find(FName Id)
	{
		return Entries().FindByPredicate(
			[Id](const FAcPlayerOptionDefinition& Entry)
			{
				return Entry.Id == Id;
			});
	}

	const FAcPlayerOptionDefinition* FindNative(uint32 NativeOptionId)
	{
		return Entries().FindByPredicate(
			[NativeOptionId](const FAcPlayerOptionDefinition& Entry)
			{
				return Entry.NativeOptionId == NativeOptionId;
			});
	}

	bool ToPlayerValue(
		const FAcPlayerOptionDefinition& Definition, bool bNativeValue)
	{
		return Definition.bInvertNativeValue ? !bNativeValue : bNativeValue;
	}

	bool ToNativeValue(
		const FAcPlayerOptionDefinition& Definition, bool bPlayerValue)
	{
		return Definition.bInvertNativeValue ? !bPlayerValue : bPlayerValue;
	}
}
