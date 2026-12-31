#include "AcChatTabs.h"

#include "AcNativeUiEvent.h"
#include "AcUiModel.h"
#include "Algo/Reverse.h"
#include "Math/RandomStream.h"
#include "Misc/DateTime.h"
#include "ac_bridge_protocol.h" // AC_UI_COMBAT_CONDITION_* (v110)

// ADR 0046 P3 / docs/ui/layout-profile-format.md "Chat tabs": the filter keys are persisted in the
// layout profile. Keys are only ever added, never renamed or reused; a type the bridge newly
// publishes as a system line lands in chat.system unless the same build gives it a new key or an
// existing key it belongs to. A type already under chat.system stays there, except a line retail shows
// centre-screen, which is `screen` whatever its type (review C9-2), and periodic damage whose type no rule
// claims and whose wording names its direction, which is combat (a modified server's damage-over-time line).

static constexpr EAcChatKind GAcChatKinds[] = {EAcChatKind::Speech, EAcChatKind::Tell, EAcChatKind::System,
	EAcChatKind::Magic, EAcChatKind::CombatOutgoing, EAcChatKind::CombatIncoming, EAcChatKind::Emote,
	EAcChatKind::SpellcastingOthers, EAcChatKind::Fellowship, EAcChatKind::Allegiance, EAcChatKind::General,
	EAcChatKind::Trade, EAcChatKind::Lfg, EAcChatKind::Roleplay, EAcChatKind::Society, EAcChatKind::Channel,
	EAcChatKind::Appraisal, EAcChatKind::Help, EAcChatKind::Screen, EAcChatKind::CombatSpells,
	EAcChatKind::SpellcastingMine, EAcChatKind::PluginFloating1, EAcChatKind::PluginFloating2,
	EAcChatKind::PluginFloating3, EAcChatKind::PluginFloating4};
static_assert(UE_ARRAY_COUNT(GAcChatKinds) == AcChatTabs::KindCount, "every kind is listed once");

/** Retail's chat types (ACE ChatMessageType numbering; re/offsets/chat.md has the live table). */
namespace AcChatType
{
	static constexpr int32 Speech = 0x02;
	static constexpr int32 Tell = 0x03;
	static constexpr int32 OutgoingTell = 0x04;
	static constexpr int32 Combat = 0x06;
	static constexpr int32 Channel = 0x08;
	static constexpr int32 ChannelSend = 0x09;
	static constexpr int32 Social = 0x0A;
	static constexpr int32 SocialSend = 0x0B;
	static constexpr int32 Emote = 0x0C;
	static constexpr int32 Abuse = 0x0E;
	static constexpr int32 Help = 0x0F;
	static constexpr int32 Appraisal = 0x10;
	static constexpr int32 Spellcasting = 0x11;
	static constexpr int32 Allegiance = 0x12;
	static constexpr int32 Fellowship = 0x13;
	static constexpr int32 CombatEnemy = 0x15;
	static constexpr int32 CombatSelf = 0x16;
	static constexpr int32 General = 0x1B;
	static constexpr int32 Trade = 0x1C;
	static constexpr int32 Lfg = 0x1D;
	static constexpr int32 Roleplay = 0x1E;
	static constexpr int32 AdminTell = 0x1F;
	static constexpr int32 Society = 0x20;
	static constexpr int32 AllegianceRoom = 0x21;
}

static bool AcChatIsKnownKey(const FString& Key)
{
	if (Key.Equals(AcChatTabs::ChatGroupKey, ESearchCase::IgnoreCase) ||
		Key.Equals(AcChatTabs::CombatGroupKey, ESearchCase::IgnoreCase) ||
		Key.Equals(AcChatTabs::LegacySpellcastingKey, ESearchCase::IgnoreCase))
	{
		return true;
	}
	for (const EAcChatKind Kind : GAcChatKinds)
	{
		if (Key.Equals(AcChatTabs::KeyFor(Kind), ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

TConstArrayView<EAcChatKind> AcChatTabs::AllKinds()
{
	return GAcChatKinds;
}

bool FAcChatSelf::IsSpeaker(int64 SpeakerIid, const FString& SpeakerName) const
{
	if (Iid != 0u && SpeakerIid > 0)
	{
		return SpeakerIid == static_cast<int64>(Iid);
	}
	return !Name.IsEmpty() && !SpeakerName.IsEmpty() && SpeakerName.Equals(Name, ESearchCase::IgnoreCase);
}

/** #2676: spell words are the player's own when the player is their speaker. */
static EAcChatKind AcChatSpellWordsKind(const FAcChatSelf& Self, int64 SpeakerIid, const FString& SpeakerName)
{
	return Self.IsSpeaker(SpeakerIid, SpeakerName) ? EAcChatKind::SpellcastingMine : EAcChatKind::SpellcastingOthers;
}

EAcChatKind AcChatTabs::KindFor(const FAcUiChatMessage& Message, const FAcChatSelf& Self)
{
	if (Message.bDirect)
	{
		return EAcChatKind::Tell;
	}
	// A speech record can carry another type: ACE sends spell words and some emotes as speech.
	switch (Message.ChatType)
	{
	case AcChatType::Emote: return EAcChatKind::Emote;
	case AcChatType::Spellcasting: return AcChatSpellWordsKind(Self, Message.SenderIid, Message.SenderName);
	default: return EAcChatKind::Speech;
	}
}

/**
 * #2410: the character's own cast on a target or itself, as the server words it on a magic line
 * (ACE WorldObject_Magic: "You cast {spell} on {target}" / "... on yourself", chat type 7). The rest of
 * type 7 (heals, expiries, mana warnings, portal links, resists) stays chat.magic, which is in the combat
 * group too since #2656, so the default Combat tab shows every magic line but a portal refusal (#3943).
 */
static bool AcChatIsOwnCastOnTarget(const FString& Text)
{
	return Text.StartsWith(TEXT("You cast "), ESearchCase::CaseSensitive) &&
		Text.Contains(TEXT(" on "), ESearchCase::CaseSensitive);
}

/**
 * #3943: a refused use of a portal, as retail's client words the server's WeenieError (ACE Portal,
 * HousePortal and QuestManager refusals; the client prints them as chat type 7). They are not magic
 * results but why a use did nothing, so they are chat.system and show in the default Main tab. The
 * two recent-activity refusals are a portal's (and a recall's, or an attack's) too. A portal's own
 * magic (linking with it, recalling or summoning) is a spell's outcome and stays chat.magic.
 */
static bool AcChatIsPortalRefusal(const FString& Text)
{
	static const TCHAR* const Refusals[] = {
		TEXT("You have been teleported too recently!"),
		TEXT("You have been involved in a player killer battle too recently to do that!"),
		TEXT("You are not powerful enough to interact with that portal!"),
		TEXT("You are too powerful to interact with that portal!"),
		TEXT("Players may not interact with that portal."),
		TEXT("Player killers may not interact with that portal!"),
		TEXT("Lite Player Killers may not interact with that portal!"),
		TEXT("Non-player killers may not interact with that portal!"),
		TEXT("Only Olthoi may pass through this portal!"),
		TEXT("Olthoi may not pass through this portal!"),
		TEXT("You may not pass through this portal while Vitae weakens you!"),
		TEXT("This character must be two weeks old or have been created on an account at least two weeks old to use this portal!"),
		TEXT("You must purchase Asheron's Call -- Throne of Destiny to use this portal."),
		TEXT("You must purchase Asheron's Call: Dark Majesty to interact with that portal."),
		TEXT("You must be an Advocate to interact with that portal."),
		TEXT("You must complete a quest to interact with that portal."),
		// ACE's own magic line beside QuestSolvedTooLongAgo (0x0446), which the client words with no text.
		TEXT("You completed the quest this portal requires too long ago!"),
		TEXT("You must be a guest in this house to interact with that portal."),
		// GDLE sends its portals' refusals as text of its own, as magic lines too.
		TEXT("You are not powerful enough to use this portal yet."),
		TEXT("You are too powerful to use this portal."),
		TEXT("You try to enter the portal but there is no effect."),
		TEXT("This portal has no destination set.")};
	for (const TCHAR* const Refusal : Refusals)
	{
		if (Text.Equals(Refusal, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

/**
 * Periodic damage a server words as prose but sends with a non-combat type. Stock ACE sends its damage-
 * over-time lines as combat types (0x06 "You receive N points of periodic damage.", 0x16 "You bleed X for
 * N points of periodic health damage!"), but modified public servers send their own wording as a system
 * line ("Your dirty fighting inflicts N points of periodic damage."), which then landed in the Chat tab.
 * Only "periodic ... damage" counts: "periodic healing" is not damage, and ACE's Aetheria "periodic harm"
 * can arrive as type 0 with its heal colour (a harm tick sent as combat already goes to Combat by type).
 */
static bool AcChatIsPeriodicDamage(const FString& Text)
{
	return Text.Contains(TEXT(" points of periodic "), ESearchCase::CaseSensitive) &&
		Text.Contains(TEXT("damage"), ESearchCase::CaseSensitive);
}

/**
 * What a line no type rule claimed is: periodic damage in a wording whose direction is known is combat
 * ("You receive ..." on you, "Your dirty fighting inflicts ..." yours); anything else, including periodic
 * damage worded another way ("Your opponent inflicts ..."), stays chat.system rather than guess a direction.
 * Add a server's wording here as it is reported.
 */
static EAcChatKind AcChatUntypedLineKind(const FString& Text)
{
	if (!AcChatIsPeriodicDamage(Text))
	{
		return EAcChatKind::System;
	}
	if (Text.StartsWith(TEXT("You receive "), ESearchCase::CaseSensitive))
	{
		return EAcChatKind::CombatIncoming;
	}
	if (Text.StartsWith(TEXT("Your dirty fighting inflicts "), ESearchCase::CaseSensitive))
	{
		return EAcChatKind::CombatOutgoing;
	}
	return EAcChatKind::System;
}

static EAcChatKind AcChatMagicLineKind(const FString& Text)
{
	if (AcChatIsPortalRefusal(Text))
	{
		return EAcChatKind::System;
	}
	return AcChatIsOwnCastOnTarget(Text) ? EAcChatKind::CombatSpells : EAcChatKind::Magic;
}

EAcChatKind AcChatTabs::KindFor(const FAcUiSystemMessage& Message, const FAcChatSelf& Self)
{
	// A line retail shows centre-screen is screen whatever its type (review C9-2): retail's chat does
	// not repeat its spew box, so no default tab shows it.
	if (Message.bScreen)
	{
		return EAcChatKind::Screen;
	}
	// A Decal plugin's line (VTank's "[VTank] ..." in color 6 or 7, a /vt reply) passes its color as a retail
	// chat type, for color only: a broadcast (target 0, which retail's windows take by their text filters) or a
	// line for the main window (target 1) reads in chat, not in the tab its color's type would pick (combat for 6,
	// magic for 7). A line for one of retail's floating chat windows (Decal targets 2-5: VTank's /vt log lines, a
	// category Virindi Chat System routes there) shows only in that window on retail, so it is that window's kind,
	// which no default tab shows. Player chat a plugin moves there still arrives as the server's own line too: the
	// Decal host reports it uneaten (ChatHooks.h), so a tell is never lost to a floating window.
	if (Message.bDecalPlugin)
	{
		switch (Message.DecalChatTarget)
		{
		case 2u: return EAcChatKind::PluginFloating1;
		case 3u: return EAcChatKind::PluginFloating2;
		case 4u: return EAcChatKind::PluginFloating3;
		case 5u: return EAcChatKind::PluginFloating4;
		default: return EAcChatKind::System;
		}
	}
	// The types published as system lines before v108 (0, 5, 0x0D, 0x14, 0x17-0x1A) stay chat.system,
	// as does any type this build does not know, unless the line is periodic damage in a wording that
	// names its direction (combat; AcChatUntypedLineKind).
	switch (Message.ChatType)
	{
	case ChatTypeMagic: return AcChatMagicLineKind(Message.Text);
	// #4694: retail's garble of an Olthoi's speech or tell (or a human's, to an Olthoi listener) arrives as the
	// line retail printed, in the speech call's own type, so it reads in the tab the words would have.
	case AcChatType::Speech: return EAcChatKind::Speech;
	case AcChatType::Tell:
	case AcChatType::OutgoingTell:
	case AcChatType::AdminTell: return EAcChatKind::Tell;
	case AcChatType::Channel:
	case AcChatType::ChannelSend:
	case AcChatType::Social:
	case AcChatType::SocialSend:
	case AcChatType::Abuse: return EAcChatKind::Channel;
	case AcChatType::Emote: return EAcChatKind::Emote;
	case AcChatType::Help: return EAcChatKind::Help;
	case AcChatType::Appraisal: return EAcChatKind::Appraisal;
	// Spell words arrive as speech records (re/offsets/chat.md); a line of them names its speaker only when
	// the bridge found one, else it is another caster's.
	case AcChatType::Spellcasting:
		return Message.SpeakerLength > 0 ? AcChatSpellWordsKind(Self, Message.SpeakerIid, Message.SpeakerName)
			: EAcChatKind::SpellcastingOthers;
	case AcChatType::Allegiance:
	case AcChatType::AllegianceRoom: return EAcChatKind::Allegiance;
	case AcChatType::Fellowship: return EAcChatKind::Fellowship;
	case AcChatType::General: return EAcChatKind::General;
	case AcChatType::Trade: return EAcChatKind::Trade;
	case AcChatType::Lfg: return EAcChatKind::Lfg;
	case AcChatType::Roleplay: return EAcChatKind::Roleplay;
	case AcChatType::Society: return EAcChatKind::Society;
	// v109: combat lines no structured combat record carries (periodic, fall and bleed damage, ...).
	// Retail's own direction: 0x16 is yours, 0x15 and the general 0x06 are on you.
	case AcChatType::CombatSelf: return EAcChatKind::CombatOutgoing;
	case AcChatType::CombatEnemy:
	case AcChatType::Combat: return EAcChatKind::CombatIncoming;
	default: return AcChatUntypedLineKind(Message.Text);
	}
}

EAcChatKind AcChatTabs::KindFor(const FAcUiCombatHit& Hit)
{
	// A prose record (bText) follows its own direction flag like a structured one.
	return Hit.bOutgoing ? EAcChatKind::CombatOutgoing : EAcChatKind::CombatIncoming;
}

const TCHAR* AcChatTabs::KeyFor(EAcChatKind Kind)
{
	switch (Kind)
	{
	case EAcChatKind::Speech: return TEXT("chat.speech");
	case EAcChatKind::Tell: return TEXT("chat.tell");
	case EAcChatKind::System: return TEXT("chat.system");
	case EAcChatKind::Magic: return TEXT("chat.magic");
	case EAcChatKind::CombatOutgoing: return TEXT("combat.outgoing");
	case EAcChatKind::CombatIncoming: return TEXT("combat.incoming");
	case EAcChatKind::Emote: return TEXT("chat.emote");
	case EAcChatKind::SpellcastingOthers: return TEXT("chat.spellcasting.others");
	case EAcChatKind::SpellcastingMine: return TEXT("chat.spellcasting.mine");
	case EAcChatKind::Fellowship: return TEXT("chat.fellowship");
	case EAcChatKind::Allegiance: return TEXT("chat.allegiance");
	case EAcChatKind::General: return TEXT("chat.general");
	case EAcChatKind::Trade: return TEXT("chat.trade");
	case EAcChatKind::Lfg: return TEXT("chat.lfg");
	case EAcChatKind::Roleplay: return TEXT("chat.roleplay");
	case EAcChatKind::Society: return TEXT("chat.society");
	case EAcChatKind::Channel: return TEXT("chat.channel");
	case EAcChatKind::Appraisal: return TEXT("chat.appraisal");
	case EAcChatKind::Help: return TEXT("chat.help");
	case EAcChatKind::Screen: return TEXT("screen");
	case EAcChatKind::CombatSpells: return TEXT("combat.spells");
	case EAcChatKind::PluginFloating1: return TEXT("plugin.floating1");
	case EAcChatKind::PluginFloating2: return TEXT("plugin.floating2");
	case EAcChatKind::PluginFloating3: return TEXT("plugin.floating3");
	case EAcChatKind::PluginFloating4: return TEXT("plugin.floating4");
	}
	return TEXT("");
}

const TCHAR* AcChatTabs::GroupFor(EAcChatKind Kind)
{
	switch (Kind)
	{
	// #2656 (review 31): the game's magic lines ("You cast Heal Self and restore ...", resists, expiries)
	// are the combat group's, so `combat` selects them and `chat` does not; their key stays chat.magic.
	case EAcChatKind::Magic:
	case EAcChatKind::CombatOutgoing:
	case EAcChatKind::CombatIncoming:
	case EAcChatKind::CombatSpells: return CombatGroupKey;
	case EAcChatKind::Screen:
	case EAcChatKind::PluginFloating1:
	case EAcChatKind::PluginFloating2:
	case EAcChatKind::PluginFloating3:
	case EAcChatKind::PluginFloating4: return TEXT("");
	default: return ChatGroupKey;
	}
}

bool AcChatTabs::Selects(TConstArrayView<FString> Filters, EAcChatKind Kind)
{
	const TCHAR* Key = KeyFor(Kind);
	const TCHAR* Group = GroupFor(Kind);
	for (const FString& Filter : Filters)
	{
		if (Filter.Equals(Key, ESearchCase::IgnoreCase) || (Group[0] != 0 && Filter.Equals(Group, ESearchCase::IgnoreCase)))
		{
			return true;
		}
		// #2676: a tab saved before spell words split still shows them all.
		if ((Kind == EAcChatKind::SpellcastingMine || Kind == EAcChatKind::SpellcastingOthers) &&
			Filter.Equals(LegacySpellcastingKey, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

bool AcChatTabs::SelectsAnyChat(TConstArrayView<FString> Filters)
{
	for (const EAcChatKind Kind : GAcChatKinds)
	{
		if (FCString::Strcmp(GroupFor(Kind), ChatGroupKey) == 0 && Selects(Filters, Kind))
		{
			return true;
		}
	}
	return false;
}

TArray<FString> AcChatTabs::ToggleKind(TConstArrayView<FString> Filters, EAcChatKind Kind, bool bOn)
{
	if (Selects(Filters, Kind) == bOn)
	{
		return TArray<FString>(Filters);
	}
	bool bKindOn[KindCount] = {};
	for (int32 Index = 0; Index < KindCount; ++Index)
	{
		bKindOn[Index] = GAcChatKinds[Index] == Kind ? bOn : Selects(Filters, GAcChatKinds[Index]);
	}
	TArray<FString> Result;
	for (const TCHAR* Group : {ChatGroupKey, CombatGroupKey})
	{
		bool bAllOn = true;
		for (int32 Index = 0; Index < KindCount; ++Index)
		{
			bAllOn &= FCString::Strcmp(GroupFor(GAcChatKinds[Index]), Group) != 0 || bKindOn[Index];
		}
		if (bAllOn)
		{
			Result.Add(Group);
			continue;
		}
		for (int32 Index = 0; Index < KindCount; ++Index)
		{
			if (bKindOn[Index] && FCString::Strcmp(GroupFor(GAcChatKinds[Index]), Group) == 0)
			{
				Result.Add(KeyFor(GAcChatKinds[Index]));
			}
		}
	}
	// A kind in no group (screen) is its own key while on.
	for (int32 Index = 0; Index < KindCount; ++Index)
	{
		if (bKindOn[Index] && GroupFor(GAcChatKinds[Index])[0] == 0)
		{
			Result.Add(KeyFor(GAcChatKinds[Index]));
		}
	}
	// Keys this build does not know stay, once each, after the known ones.
	for (const FString& Filter : Filters)
	{
		if (!AcChatIsKnownKey(Filter) && !Result.ContainsByPredicate([&Filter](const FString& Kept)
			{
				return Kept.Equals(Filter, ESearchCase::IgnoreCase);
			}))
		{
			Result.Add(Filter);
		}
	}
	return Result;
}

#define LOCTEXT_NAMESPACE "MattekarChat"

TArray<TArray<FAcChatKindSection>> AcChatTabs::KindColumns()
{
	TArray<FAcChatKindSection> Left;
	Left.Add({TEXT("ChatFilterHeadingChat"), LOCTEXT("FilterGroupChat", "Chat"), {
		{EAcChatKind::Speech, TEXT("ChatFilterSpeech"), LOCTEXT("FilterSpeech", "Speech")},
		{EAcChatKind::Tell, TEXT("ChatFilterTells"), LOCTEXT("FilterTells", "Tells")},
		{EAcChatKind::Emote, TEXT("ChatFilterEmotes"), LOCTEXT("FilterEmotes", "Emotes")},
		{EAcChatKind::SpellcastingMine, TEXT("ChatFilterYourSpellWords"), LOCTEXT("FilterYourSpellWords", "Your Spell Words")},
		{EAcChatKind::SpellcastingOthers, TEXT("ChatFilterOthersSpellWords"),
			LOCTEXT("FilterOthersSpellWords", "Others' Spell Words")},
	}});
	Left.Add({TEXT("ChatFilterHeadingGame"), LOCTEXT("FilterGroupGame", "Game"), {
		{EAcChatKind::System, TEXT("ChatFilterSystem"), LOCTEXT("FilterSystem", "System Messages")},
		{EAcChatKind::Appraisal, TEXT("ChatFilterAppraisal"), LOCTEXT("FilterAppraisal", "Appraisal")},
		{EAcChatKind::Help, TEXT("ChatFilterHelp"), LOCTEXT("FilterHelp", "Commands and Help")},
		{EAcChatKind::Screen, TEXT("ChatFilterScreen"), LOCTEXT("FilterScreen", "Center-Screen Messages")},
	}});
	// What Decal plugins (or Virindi Chat System) send to retail's floating chat windows.
	Left.Add({TEXT("ChatFilterHeadingPlugins"), LOCTEXT("FilterGroupPlugins", "Plugin Windows"), {
		{EAcChatKind::PluginFloating1, TEXT("ChatFilterPluginFloating1"), LOCTEXT("FilterPluginFloating1", "Floating Chat 1")},
		{EAcChatKind::PluginFloating2, TEXT("ChatFilterPluginFloating2"), LOCTEXT("FilterPluginFloating2", "Floating Chat 2")},
		{EAcChatKind::PluginFloating3, TEXT("ChatFilterPluginFloating3"), LOCTEXT("FilterPluginFloating3", "Floating Chat 3")},
		{EAcChatKind::PluginFloating4, TEXT("ChatFilterPluginFloating4"), LOCTEXT("FilterPluginFloating4", "Floating Chat 4")},
	}, /*bHasColors*/ false});
	TArray<FAcChatKindSection> Right;
	Right.Add({TEXT("ChatFilterHeadingChannels"), LOCTEXT("FilterGroupChannels", "Channels"), {
		{EAcChatKind::Fellowship, TEXT("ChatFilterFellowship"), LOCTEXT("FilterFellowship", "Fellowship")},
		{EAcChatKind::Allegiance, TEXT("ChatFilterAllegiance"), LOCTEXT("FilterAllegiance", "Allegiance")},
		{EAcChatKind::General, TEXT("ChatFilterGeneral"), LOCTEXT("FilterGeneral", "General")},
		{EAcChatKind::Trade, TEXT("ChatFilterTrade"), LOCTEXT("FilterTrade", "Trade")},
		{EAcChatKind::Lfg, TEXT("ChatFilterLfg"), LOCTEXT("FilterLfg", "LFG")},
		{EAcChatKind::Roleplay, TEXT("ChatFilterRoleplay"), LOCTEXT("FilterRoleplay", "Roleplay")},
		{EAcChatKind::Society, TEXT("ChatFilterSociety"), LOCTEXT("FilterSociety", "Society")},
		{EAcChatKind::Channel, TEXT("ChatFilterChannels"), LOCTEXT("FilterChannels", "Other Channels")},
	}});
	Right.Add({TEXT("ChatFilterHeadingCombat"), LOCTEXT("FilterGroupCombat", "Combat"), {
		{EAcChatKind::CombatOutgoing, TEXT("ChatFilterYourAttacks"), LOCTEXT("FilterYourAttacks", "Your Attacks")},
		{EAcChatKind::CombatIncoming, TEXT("ChatFilterAttacksOnYou"), LOCTEXT("FilterAttacksOnYou", "Attacks on You")},
		{EAcChatKind::CombatSpells, TEXT("ChatFilterYourSpells"), LOCTEXT("FilterYourSpells", "Your Spells")},
		{EAcChatKind::Magic, TEXT("ChatFilterMagic"), LOCTEXT("FilterMagic", "Magic")},
	}});
	return {MoveTemp(Left), MoveTemp(Right)};
}

FText AcChatTabs::LabelFor(EAcChatKind Kind)
{
	for (const TArray<FAcChatKindSection>& Column : KindColumns())
	{
		for (const FAcChatKindSection& Section : Column)
		{
			for (const FAcChatKindRow& Row : Section.Rows)
			{
				if (Row.Kind == Kind)
				{
					return Row.Label;
				}
			}
		}
	}
	return FText::FromString(KeyFor(Kind));
}

#undef LOCTEXT_NAMESPACE

TArray<FAcLayoutChatTab> AcChatTabs::Defaults()
{
	TArray<FAcLayoutChatTab> Tabs;
	FAcLayoutChatTab& Main = Tabs.AddDefaulted_GetRef();
	Main.Id = MainTabId;
	Main.Name = TEXT("Chat");
	Main.Filters = {ChatGroupKey};
	FAcLayoutChatTab& Combat = Tabs.AddDefaulted_GetRef();
	Combat.Id = CombatTabId;
	Combat.Name = TEXT("Combat");
	Combat.Filters = {CombatGroupKey};
	return Tabs;
}

bool AcChatTabs::CountsUnread(const FAcLayoutChatTab& Tab)
{
	if (Tab.CountUnread.IsSet())
	{
		return Tab.CountUnread.GetValue();
	}
	return !Tab.Id.Equals(CombatTabId, ESearchCase::IgnoreCase);
}

int32 AcChatTabs::FindFreeWindowNumber(TConstArrayView<FAcLayoutChatTab> Tabs)
{
	for (int32 Number = 1; Number <= AcLayoutProfileFormat::MaxFloatingChatWindows; ++Number)
	{
		if (!Tabs.ContainsByPredicate([Number](const FAcLayoutChatTab& Tab) { return Tab.FloatingWindow == Number; }))
		{
			return Number;
		}
	}
	return 0;
}

FVector2D AcChatTabs::FindWindowPlace(const FBox2D& Screen, const FBox2D& From, double Gap, TConstArrayView<FBox2D> Taken)
{
	const FVector2D Size = From.GetSize();
	const FVector2D Step = Size + FVector2D(Gap, Gap);
	const auto IsFree = [&Screen, &Size, &Taken](const FVector2D& At)
	{
		const FBox2D Place(At, At + Size);
		return Place.Min.X >= Screen.Min.X && Place.Min.Y >= Screen.Min.Y && Place.Max.X <= Screen.Max.X &&
			Place.Max.Y <= Screen.Max.Y && !Taken.ContainsByPredicate([&Place](const FBox2D& Other)
			{
				// Edges that touch are clear of each other.
				return Place.Min.X < Other.Max.X && Other.Min.X < Place.Max.X && Place.Min.Y < Other.Max.Y &&
					Other.Min.Y < Place.Max.Y;
			});
	};
	const int32 Above = FMath::FloorToInt32((From.Min.Y - Screen.Min.Y) / Step.Y);
	const int32 Below = FMath::FloorToInt32((Screen.Max.Y - From.Min.Y) / Step.Y);
	const int32 Across = FMath::CeilToInt32((Screen.Max.X - Screen.Min.X) / Step.X);
	for (int32 Row = 1; Row <= Above + Below + 1; ++Row)
	{
		const double Y = From.Min.Y + Step.Y * (Row <= Above ? -Row : Row - Above - 1);
		for (int32 Column = 0; Column <= Across; ++Column)
		{
			for (const int32 Side : {1, -1})
			{
				const FVector2D At(From.Min.X + Step.X * Column * Side, Y);
				if (IsFree(At))
				{
					return At;
				}
			}
		}
	}
	// The nearest place there is lines up with From, or lies against an edge of the screen or of a window, each way.
	TArray<double> Lefts = {From.Min.X, Screen.Min.X, Screen.Max.X - Size.X};
	TArray<double> Tops = {From.Min.Y, Screen.Min.Y, Screen.Max.Y - Size.Y};
	for (const FBox2D& Other : Taken)
	{
		Lefts.Append({Other.Max.X, Other.Min.X - Size.X});
		Tops.Append({Other.Max.Y, Other.Min.Y - Size.Y});
	}
	TOptional<FVector2D> Nearest;
	for (const double Left : Lefts)
	{
		for (const double Top : Tops)
		{
			const FVector2D At(Left, Top);
			if (IsFree(At) && (!Nearest || FVector2D::DistSquared(At, From.Min) < FVector2D::DistSquared(*Nearest, From.Min)))
			{
				Nearest = At;
			}
		}
	}
	if (Nearest)
	{
		return *Nearest;
	}
	// A screen full of chat windows: just above it, on whatever stands there, its top on the screen.
	return FVector2D(From.Min.X, FMath::Max(From.Min.Y - Step.Y, Screen.Min.Y));
}

bool AcChatTabs::NumberWindows(TArray<FAcLayoutChatTab>& Tabs, const TSet<FString>& Mains)
{
	bool bChanged = false;
	TSet<int32> Used;
	TSet<FString> Numbered;
	for (FAcLayoutChatTab& Tab : Tabs)
	{
		if (Tab.FloatingWindow == 0)
		{
			continue;
		}
		if (Tab.FloatingWindow < 0 || Tab.FloatingWindow > AcLayoutProfileFormat::MaxFloatingChatWindows ||
			Used.Contains(Tab.FloatingWindow))
		{
			Tab.FloatingWindow = 0;
			bChanged = true;
			continue;
		}
		Used.Add(Tab.FloatingWindow);
		Numbered.Add(Mains.Contains(Tab.Id) ? Tab.Id : Tab.Window);
	}
	for (FAcLayoutChatTab& Tab : Tabs)
	{
		if (!Mains.Contains(Tab.Id) || Numbered.Contains(Tab.Id))
		{
			continue;
		}
		const int32 Free = FindFreeWindowNumber(Tabs);
		if (Free == 0)
		{
			break;
		}
		Tab.FloatingWindow = Free;
		bChanged = true;
	}
	return bChanged;
}

TArray<FString> AcChatTabs::FiltersForWindow(int32 Number)
{
	TArray<FString> Filters = {ChatGroupKey};
	switch (Number)
	{
	case 1: Filters.Add(KeyFor(EAcChatKind::PluginFloating1)); break;
	case 2: Filters.Add(KeyFor(EAcChatKind::PluginFloating2)); break;
	case 3: Filters.Add(KeyFor(EAcChatKind::PluginFloating3)); break;
	case 4: Filters.Add(KeyFor(EAcChatKind::PluginFloating4)); break;
	default: break;
	}
	return Filters;
}

FString AcChatTabs::MakeTabId(FRandomStream& Random, TFunctionRef<bool(const FString&)> IsTaken)
{
	constexpr int32 MaxTries = 64;
	for (int32 Try = 0; Try < MaxTries; ++Try)
	{
		const uint32 Bits = Random.GetUnsignedInt();
		const FString Id = FString::Printf(TEXT("t%08x"), Bits);
		if (!IsTaken(Id))
		{
			return Id;
		}
	}
	return FString();
}

bool AcChatTabs::NormalizeName(const FString& Entered, FString& OutName)
{
	const FString Trimmed = Entered.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed.Len() > AcLayoutProfileFormat::MaxChatTabNameLength)
	{
		return false;
	}
	OutName = Trimmed;
	return true;
}

//~ The log

FString FAcChatLog::FormatChat(const FAcUiChatMessage& Message)
{
	const FString Speaker = Message.SenderName.IsEmpty() ? TEXT("Unknown") : Message.SenderName;
	return FString::Printf(TEXT("%s: %s"), *Speaker, *Message.Text);
}

FString FAcChatLog::FormatCombat(const FAcUiCombatHit& Hit)
{
	FAcNativeCombatFeedback Feedback;
	Feedback.Name = Hit.Name;
	Feedback.Text = Hit.Text;
	Feedback.Flags = (Hit.bOutgoing ? AC_UI_COMBAT_OUTGOING : 0u)
		| (Hit.bCritical ? AC_UI_COMBAT_CRITICAL : 0u)
		| (Hit.bEvasion ? AC_UI_COMBAT_EVASION : 0u)
		| (Hit.bText ? AC_UI_COMBAT_TEXT : 0u);
	Feedback.DamageType = static_cast<uint32>(Hit.DamageType);
	Feedback.Amount = Hit.Amount;
	Feedback.AttackConditions = static_cast<uint32>(Hit.AttackConditions);
	if (Hit.Vital != EAcUiVital::Health)
	{
		Feedback.Vital = Hit.Vital == EAcUiVital::Stamina ? AC_UI_VITAL_STAMINA : AC_UI_VITAL_MANA;
	}
	return AcFormatCombatLine(Feedback);
}

FAcChatLogLine FAcChatLogLine::WithBracketedSpeaker() const
{
	FAcChatLogLine Shown = *this;
	if (!HasSpeaker() || SpeakerStart < 0 || SpeakerStart + SpeakerLength > Line.Len())
	{
		return Shown;
	}
	const int32 SpeakerEnd = SpeakerStart + SpeakerLength;
	Shown.Line = Line.Left(SpeakerStart) + TEXT("[") + Line.Mid(SpeakerStart, SpeakerLength) + TEXT("]") +
		Line.Mid(SpeakerEnd);
	Shown.SpeakerLength = SpeakerLength + 2;
	for (FAcChatLink& Link : Shown.Links)
	{
		if (Link.Start >= SpeakerEnd)
		{
			Link.Start += 2;
		}
		else if (Link.Start >= SpeakerStart)
		{
			Link.Start += 1;
		}
	}
	return Shown;
}

FAcChatLogLine FAcChatLogLine::WithTimestamp() const
{
	FAcChatLogLine Shown = *this;
	if (ArrivalTimestamp.IsEmpty() || TimestampLength > 0)
	{
		return Shown;
	}
	const int32 Length = ArrivalTimestamp.Len();
	Shown.Line = ArrivalTimestamp + Line;
	Shown.TimestampLength = Length;
	if (Shown.HasSpeaker())
	{
		Shown.SpeakerStart += Length;
	}
	for (FAcChatLink& Link : Shown.Links)
	{
		Link.Start += Length;
	}
	return Shown;
}

/**
 * Retail's sentence for a heard line (ClientCommunicationSystem's speech and tell handlers): "You say, ..." for the
 * player's own, "<name> tells you, ..." for a tell, else "<name> says, ...", another player's name a clickable tag.
 */
static void SetRetailChatText(const FAcUiChatMessage& Message, const FAcChatSelf& Self, FAcChatLogLine& OutLine)
{
	const bool bOwn = Self.IsSpeaker(Message.SenderIid, Message.SenderName);
	const bool bPlayer = Message.SenderIid >= 0x50000001 && Message.SenderIid <= 0x6FFFFFFF;
	if (bOwn && !Message.bDirect)
	{
		OutLine.RetailText = FString::Printf(TEXT("You say, \"%s\""), *Message.Text);
		return;
	}
	OutLine.RetailText = Message.bDirect
		? FString::Printf(TEXT("%s tells you, \"%s\""), *Message.SenderName, *Message.Text)
		: FString::Printf(TEXT("%s says, \"%s\""), *Message.SenderName, *Message.Text);
	if (bPlayer && !bOwn)
	{
		OutLine.RetailNameStart = 0;
		OutLine.RetailNameLength = Message.SenderName.Len();
	}
}

bool FAcChatLog::AddChat(const FAcUiChatMessage& Message)
{
	if (Message.bDirect && Message.SenderIid != 0 && Message.SenderIid == Message.TargetIid)
	{
		Add(EAcChatKind::Tell, FString::Printf(TEXT("You think, \"%s\""), *Message.Text), Message.ChatType);
		Lines.Last().RetailText = Lines.Last().Line;
		AcChatLinks::AppendCoordinates(Lines.Last().Line, Lines.Last().Links);
		return true;
	}
	Add(AcChatTabs::KindFor(Message, Self), FormatChat(Message), Message.ChatType);
	FAcChatLogLine& Added = Lines.Last();
	SetRetailChatText(Message, Self, Added);
	// "Name: text" (FormatChat): the name is the line's first SenderName.Len() characters. A line with no
	// sender shows "Unknown", which names no one (P4-8).
	if (!Message.SenderName.IsEmpty())
	{
		Added.SpeakerStart = 0;
		Added.SpeakerLength = Message.SenderName.Len();
		Added.SpeakerIid = Message.SenderIid > 0 && Message.SenderIid <= MAX_uint32 ? static_cast<uint32>(Message.SenderIid) : 0u;
		Added.SpeakerName = Message.SenderName;
	}
	AcChatLinks::AppendCoordinates(Added.Line, Added.Links, Added.SpeakerStart, Added.SpeakerLength);
	return true;
}

/**
 * #2330: the recipient of the character's own sent tell (chat type 0x04, "You tell Ann, \"hi\""): the name
 * after "You tell " up to the first ", " (a character name holds no comma). False for any other shape, or a
 * name with space at either end. "You" is the character itself and never a name.
 */
static bool FindSentTellRecipient(const FString& Text, int32& OutStart, int32& OutLength)
{
	static const FString Prefix(TEXT("You tell "));
	if (!Text.StartsWith(Prefix, ESearchCase::CaseSensitive))
	{
		return false;
	}
	const int32 Comma = Text.Find(TEXT(", "), ESearchCase::CaseSensitive, ESearchDir::FromStart, Prefix.Len());
	if (Comma <= Prefix.Len() || FChar::IsWhitespace(Text[Prefix.Len()]) || FChar::IsWhitespace(Text[Comma - 1]))
	{
		return false;
	}
	OutStart = Prefix.Len();
	OutLength = Comma - Prefix.Len();
	return true;
}

bool FAcChatLog::AddSystem(const FAcUiSystemMessage& Message)
{
	// Every line the game shows reaches the log, in its own words; a centre-screen one as screen, which
	// no default tab shows (review C9-2), and never with a speaker. A room line keeps the speaker its
	// link named (P4-8b), when the span lies on the line; so does an emote line its actor (v124, the bridge
	// reads it from retail's emote handler). A sent tell names its recipient (#2330), with no id.
	if (Message.Text.IsEmpty())
	{
		return false;
	}
	// Retail's scroll strips line feeds at either end of a line (as AcChatRetail::AppendLine does): a notice's closing
	// line feed ends its line, and is never an empty line of its own.
	int32 First = 0;
	int32 Last = Message.Text.Len();
	while (First < Last && Message.Text[First] == TEXT('\n'))
	{
		++First;
	}
	while (Last > First && Message.Text[Last - 1] == TEXT('\n'))
	{
		--Last;
	}
	if (First > 0 || Last < Message.Text.Len())
	{
		FAcUiSystemMessage Trimmed = Message;
		Trimmed.Text = Message.Text.Mid(First, Last - First);
		Trimmed.SpeakerStart = Message.SpeakerStart - First;
		return AddSystem(Trimmed);
	}
	const EAcChatKind Kind = AcChatTabs::KindFor(Message, Self);
	if (Kind == EAcChatKind::Screen)
	{
		return AddScreen(Message.Text, Message.ChatType);
	}
	// A Decal plugin's color is a retail chat type for color only: the line reads in chat, in the colour that type's
	// kind has (VTank's 7 the magic blue, 6 the incoming-combat red).
	TOptional<EAcChatKind> ColorKind;
	if (Message.bDecalPlugin)
	{
		FAcUiSystemMessage ByType = Message;
		ByType.bDecalPlugin = false;
		ColorKind = AcChatTabs::KindFor(ByType, Self);
	}
	const bool bSpeaker = Message.SpeakerLength > 0 && Message.SpeakerStart >= 0 && !Message.SpeakerName.IsEmpty() &&
		Message.SpeakerStart + Message.SpeakerLength <= Message.Text.Len();
	// A plugin's line may carry retail's link markup (#5489): the log shows the labels and keeps the links.
	FString Shown;
	TArray<FAcChatLink> Links;
	if (!bSpeaker && Message.ChatType != AcChatType::OutgoingTell && AcChatLinks::Parse(Message.Text, Shown, Links))
	{
		Add(Kind, MoveTemp(Shown), Message.ChatType);
		FAcChatLogLine& Added = Lines.Last();
		Added.Links = MoveTemp(Links);
		AcChatLinks::AppendCoordinates(Added.Line, Added.Links);
		Added.ColorKind = ColorKind;
		return true;
	}
	Add(Kind, Message.Text, Message.ChatType);
	FAcChatLogLine& Added = Lines.Last();
	Added.ColorKind = ColorKind;
	if (bSpeaker)
	{
		Added.SpeakerStart = Message.SpeakerStart;
		Added.SpeakerLength = Message.SpeakerLength;
		Added.SpeakerIid = Message.SpeakerIid > 0 && Message.SpeakerIid <= MAX_uint32 ? static_cast<uint32>(Message.SpeakerIid) : 0u;
		Added.SpeakerName = Message.SpeakerName;
	}
	else if (Message.ChatType == AcChatType::OutgoingTell)
	{
		int32 Start = 0;
		int32 Length = 0;
		if (FindSentTellRecipient(Message.Text, Start, Length))
		{
			Added.SpeakerStart = Start;
			Added.SpeakerLength = Length;
			Added.SpeakerIid = 0u;
			Added.SpeakerName = Message.Text.Mid(Start, Length);
		}
	}
	AcChatLinks::AppendCoordinates(Added.Line, Added.Links, Added.SpeakerStart, Added.SpeakerLength);
	return true;
}

bool FAcChatLog::AddNotification(const FString& Line)
{
	return AddScreen(Line, -1);
}

bool FAcChatLog::AddScreen(const FString& Line, int32 ChatType)
{
	// The client prints some centre-screen lines several times over (a portal's "In Portal Space"):
	// a line that repeats the newest line of the log is that line again.
	if (Line.IsEmpty() || (!Lines.IsEmpty() && Lines.Last().Kind == EAcChatKind::Screen && Lines.Last().Line == Line))
	{
		return false;
	}
	Add(EAcChatKind::Screen, Line, ChatType);
	return true;
}

bool FAcChatLog::AddCombat(const FAcUiCombatHit& Hit)
{
	if (Hit.bChatHidden)
	{
		return false;
	}
	Add(AcChatTabs::KindFor(Hit), FormatCombat(Hit));
	// Retail's combat colours: the player's own attacks, and attacks on the player.
	Lines.Last().RetailTextType = Hit.bOutgoing ? 22 : 21;
	return true;
}

void FAcChatLog::Add(EAcChatKind Kind, FString Line, int32 ChatType)
{
	FAcChatLogLine& Added = Lines.AddDefaulted_GetRef();
	Added.Kind = Kind;
	Added.ChatType = ChatType;
	Added.RetailTextType = ChatType;
	Added.Line = MoveTemp(Line);
	Added.Serial = NextSerial++;
	int32& Count = KindLines[static_cast<int32>(Kind)];
	if (++Count > MaxLinesPerKind)
	{
		const int32 Oldest = Lines.IndexOfByPredicate([Kind](const FAcChatLogLine& Entry) { return Entry.Kind == Kind; });
		Lines.RemoveAt(Oldest, 1, EAllowShrinking::No);
		--Count;
	}
}

void FAcChatLog::AddLocalCommand(FString Line, const FString& TabId)
{
	Add(EAcChatKind::System, MoveTemp(Line), 0);
	Lines.Last().OnlyTab = TabId;
}

void FAcChatLog::AddModLine(FString Line, FName ColorToken, int32 RetailTextType)
{
	Add(EAcChatKind::System, MoveTemp(Line), RetailTextType);
	Lines.Last().ColorToken = ColorToken;
}

void FAcChatLog::AddTabNotice(FString Line, const FString& TabId)
{
	Add(EAcChatKind::System, MoveTemp(Line), 0);
	Lines.Last().OnlyTab = TabId;
	Lines.Last().bOnlyTabIgnoresFilters = true;
}

bool FAcChatLogLine::ShowsIn(const FString& TabId, TConstArrayView<FString> Filters) const
{
	if (OnlyTab && !OnlyTab->Equals(TabId, ESearchCase::IgnoreCase))
	{
		return false;
	}
	return (OnlyTab && bOnlyTabIgnoresFilters) || AcChatTabs::Selects(Filters, Kind);
}

FString FAcChatLog::FormatTimestamp(const FDateTime& LocalTime)
{
	return FString::Printf(TEXT("%d:%02d:%02d "), LocalTime.GetHour(), LocalTime.GetMinute(), LocalTime.GetSecond());
}

void FAcChatLog::SetNewestRetailTimestamp(const FDateTime& LocalTime)
{
	if (!Lines.IsEmpty() && Lines.Last().Kind != EAcChatKind::Screen)
	{
		Lines.Last().RetailTimestamp = FormatTimestamp(LocalTime);
	}
}

void FAcChatLog::SetNewestArrivalTimestamp(const FDateTime& LocalTime)
{
	if (!Lines.IsEmpty() && Lines.Last().Kind != EAcChatKind::Screen)
	{
		Lines.Last().ArrivalTimestamp = FormatTimestamp(LocalTime);
	}
}

void FAcChatLog::SetNewestRetailEventSequence(TOptional<uint32> Sequence, uint32 BridgeEpoch)
{
	if (!Lines.IsEmpty())
	{
		Lines.Last().RetailEventSequence = Sequence;
		Lines.Last().RetailEventBridgeEpoch = BridgeEpoch;
	}
}

void FAcChatLog::SetNewestRetailWindowRoutes(TOptional<uint8> Routes)
{
	if (!Lines.IsEmpty())
	{
		Lines.Last().RetailWindowRoutes = Routes;
	}
}

void FAcChatLog::Clear()
{
	Lines.Reset();
	for (int32& Count : KindLines)
	{
		Count = 0;
	}
}

TArray<FAcChatLogLine> FAcChatLog::SelectLines(TConstArrayView<FString> Filters, int32 MaxLines) const
{
	TArray<FAcChatLogLine> Selected;
	for (int32 Index = Lines.Num() - 1; Index >= 0 && Selected.Num() < MaxLines; --Index)
	{
		if (AcChatTabs::Selects(Filters, Lines[Index].Kind))
		{
			Selected.Add(Lines[Index]);
		}
	}
	Algo::Reverse(Selected);
	return Selected;
}

TArray<FAcChatLogLine> FAcChatLog::SelectTabLines(const FString& TabId, TConstArrayView<FString> Filters,
	int32 MaxLines) const
{
	TArray<FAcChatLogLine> Selected;
	for (int32 Index = Lines.Num() - 1; Index >= 0 && Selected.Num() < MaxLines; --Index)
	{
		if (Lines[Index].ShowsIn(TabId, Filters))
		{
			Selected.Add(Lines[Index]);
		}
	}
	Algo::Reverse(Selected);
	return Selected;
}

TArray<FString> FAcChatLog::Select(TConstArrayView<FString> Filters, int32 MaxLines) const
{
	TArray<FString> Selected;
	for (FAcChatLogLine& Line : SelectLines(Filters, MaxLines))
	{
		Selected.Add(MoveTemp(Line.Line));
	}
	return Selected;
}
