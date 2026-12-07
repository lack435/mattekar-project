#include "AcChatTabs.h"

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
	EAcChatKind::SpellcastingMine};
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

static FString AcChatCombatDamageName(int32 DamageType)
{
	switch (DamageType)
	{
	case 0x01: return TEXT("slashing");
	case 0x02: return TEXT("piercing");
	case 0x04: return TEXT("bludgeoning");
	case 0x08: return TEXT("cold");
	case 0x10: return TEXT("fire");
	case 0x20: return TEXT("acid");
	case 0x40: return TEXT("electric");
	case 0x80: return TEXT("health");
	case 0x100: return TEXT("stamina");
	case 0x200: return TEXT("mana");
	case 0x400: return TEXT("nether");
	default: return FString::Printf(TEXT("type 0x%X"), DamageType);
	}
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
		TEXT("You must be a guest in this house to interact with that portal.")};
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
	case EAcChatKind::Screen: return TEXT("");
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
		{EAcChatKind::SpellcastingMine, TEXT("ChatFilterYourSpellWords"), LOCTEXT("FilterYourSpellWords", "Your spell words")},
		{EAcChatKind::SpellcastingOthers, TEXT("ChatFilterOthersSpellWords"),
			LOCTEXT("FilterOthersSpellWords", "Others' spell words")},
	}});
	Left.Add({TEXT("ChatFilterHeadingGame"), LOCTEXT("FilterGroupGame", "Game"), {
		{EAcChatKind::System, TEXT("ChatFilterSystem"), LOCTEXT("FilterSystem", "System messages")},
		{EAcChatKind::Appraisal, TEXT("ChatFilterAppraisal"), LOCTEXT("FilterAppraisal", "Appraisal")},
		{EAcChatKind::Help, TEXT("ChatFilterHelp"), LOCTEXT("FilterHelp", "Commands and help")},
		{EAcChatKind::Screen, TEXT("ChatFilterScreen"), LOCTEXT("FilterScreen", "Center-screen messages")},
	}});
	TArray<FAcChatKindSection> Right;
	Right.Add({TEXT("ChatFilterHeadingChannels"), LOCTEXT("FilterGroupChannels", "Channels"), {
		{EAcChatKind::Fellowship, TEXT("ChatFilterFellowship"), LOCTEXT("FilterFellowship", "Fellowship")},
		{EAcChatKind::Allegiance, TEXT("ChatFilterAllegiance"), LOCTEXT("FilterAllegiance", "Allegiance")},
		{EAcChatKind::General, TEXT("ChatFilterGeneral"), LOCTEXT("FilterGeneral", "General")},
		{EAcChatKind::Trade, TEXT("ChatFilterTrade"), LOCTEXT("FilterTrade", "Trade")},
		{EAcChatKind::Lfg, TEXT("ChatFilterLfg"), LOCTEXT("FilterLfg", "LFG")},
		{EAcChatKind::Roleplay, TEXT("ChatFilterRoleplay"), LOCTEXT("FilterRoleplay", "Roleplay")},
		{EAcChatKind::Society, TEXT("ChatFilterSociety"), LOCTEXT("FilterSociety", "Society")},
		{EAcChatKind::Channel, TEXT("ChatFilterChannels"), LOCTEXT("FilterChannels", "Other channels")},
	}});
	Right.Add({TEXT("ChatFilterHeadingCombat"), LOCTEXT("FilterGroupCombat", "Combat"), {
		{EAcChatKind::CombatOutgoing, TEXT("ChatFilterYourAttacks"), LOCTEXT("FilterYourAttacks", "Your attacks")},
		{EAcChatKind::CombatIncoming, TEXT("ChatFilterAttacksOnYou"), LOCTEXT("FilterAttacksOnYou", "Attacks on you")},
		{EAcChatKind::CombatSpells, TEXT("ChatFilterYourSpells"), LOCTEXT("FilterYourSpells", "Your spells")},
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
	if (Hit.bText && !Hit.Text.IsEmpty())
	{
		return Hit.Text;
	}
	const FString Other = Hit.Name.IsEmpty() ? TEXT("Unknown") : Hit.Name;
	if (Hit.bEvasion)
	{
		// Retail's evasion lines (the evasion notification handlers, re/offsets/chat.md).
		return Hit.bOutgoing
			? FString::Printf(TEXT("%s evaded your attack."), *Other)
			: FString::Printf(TEXT("You evaded %s!"), *Other);
	}
	if (Hit.Vital != EAcUiVital::Health)
	{
		// v126 (#2376): a stamina or mana drain reads as retail's drain line does, less the spell's name
		// (the record does not carry it).
		const TCHAR* const VitalName = Hit.Vital == EAcUiVital::Stamina ? TEXT("stamina") : TEXT("mana");
		return Hit.bOutgoing
			? FString::Printf(TEXT("You drain %d points of %s from %s."), Hit.Amount, VitalName, *Other)
			: FString::Printf(TEXT("%s drains %d points of your %s."), *Other, Hit.Amount, VitalName);
	}
	// Retail's words ahead of the hit, in its order (the attacker and defender notification handlers,
	// re/offsets/chat.md): critical, overpower, sneak attack, recklessness ("Reckless!" on you).
	const bool bHasWeaponText = !Hit.Text.IsEmpty();
	FString Prefix;
	if (Hit.bCritical)
	{
		Prefix += bHasWeaponText && Hit.bOutgoing ? TEXT("Critical hit!  ") : TEXT("Critical hit! ");
	}
	if ((Hit.AttackConditions & AC_UI_COMBAT_CONDITION_OVERPOWER) != 0)
	{
		Prefix += TEXT("Overpower! ");
	}
	if ((Hit.AttackConditions & AC_UI_COMBAT_CONDITION_SNEAK_ATTACK) != 0)
	{
		Prefix += TEXT("Sneak Attack! ");
	}
	if ((Hit.AttackConditions & AC_UI_COMBAT_CONDITION_RECKLESSNESS) != 0)
	{
		Prefix += Hit.bOutgoing ? TEXT("Recklessness! ") : TEXT("Reckless! ");
	}
	// Retail's sentence after the hit when critical protection turned a critical hit aside.
	const TCHAR* Protection = TEXT("");
	if ((Hit.AttackConditions & AC_UI_COMBAT_CONDITION_CRITICAL_PROTECTION) != 0)
	{
		Protection = Hit.bOutgoing
			? TEXT(" Your target's Critical Protection augmentation allows them to avoid your critical hit!")
			: TEXT(" Your Critical Protection augmentation allows you to avoid a critical hit!");
	}
	if (bHasWeaponText)
	{
		return Prefix + Hit.Text + Protection;
	}
	const FString Damage = Hit.DamageType == 0
		? FString::Printf(TEXT("%d damage"), Hit.Amount)
		: FString::Printf(TEXT("%d %s damage"), Hit.Amount, *AcChatCombatDamageName(Hit.DamageType));
	return Hit.bOutgoing
		? FString::Printf(TEXT("%sYou hit %s for %s.%s"), *Prefix, *Other, *Damage, Protection)
		: FString::Printf(TEXT("%s%s hits you for %s.%s"), *Prefix, *Other, *Damage, Protection);
}

FAcChatLogLine FAcChatLogLine::WithBracketedSpeaker() const
{
	FAcChatLogLine Shown = *this;
	if (!HasSpeaker() || SpeakerStart < 0 || SpeakerStart + SpeakerLength > Line.Len())
	{
		return Shown;
	}
	Shown.Line = Line.Left(SpeakerStart) + TEXT("[") + Line.Mid(SpeakerStart, SpeakerLength) + TEXT("]") +
		Line.Mid(SpeakerStart + SpeakerLength);
	Shown.SpeakerLength = SpeakerLength + 2;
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
	Add(AcChatTabs::KindFor(Message, Self), FormatChat(Message), Message.ChatType);
	SetRetailChatText(Message, Self, Lines.Last());
	// "Name: text" (FormatChat): the name is the line's first SenderName.Len() characters. A line with no
	// sender shows "Unknown", which names no one (P4-8).
	if (!Message.SenderName.IsEmpty())
	{
		FAcChatLogLine& Added = Lines.Last();
		Added.SpeakerStart = 0;
		Added.SpeakerLength = Message.SenderName.Len();
		Added.SpeakerIid = Message.SenderIid > 0 && Message.SenderIid <= MAX_uint32 ? static_cast<uint32>(Message.SenderIid) : 0u;
		Added.SpeakerName = Message.SenderName;
	}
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
	const bool bSpeaker = Message.SpeakerLength > 0 && Message.SpeakerStart >= 0 && !Message.SpeakerName.IsEmpty() &&
		Message.SpeakerStart + Message.SpeakerLength <= Message.Text.Len();
	// A plugin's line may carry retail's link markup (#5489): the log shows the labels and keeps the links.
	FString Shown;
	TArray<FAcChatLink> Links;
	if (!bSpeaker && Message.ChatType != AcChatType::OutgoingTell && AcChatLinks::Parse(Message.Text, Shown, Links))
	{
		Add(Kind, MoveTemp(Shown), Message.ChatType);
		Lines.Last().Links = MoveTemp(Links);
		return true;
	}
	Add(Kind, Message.Text, Message.ChatType);
	if (bSpeaker)
	{
		FAcChatLogLine& Added = Lines.Last();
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
			FAcChatLogLine& Added = Lines.Last();
			Added.SpeakerStart = Start;
			Added.SpeakerLength = Length;
			Added.SpeakerIid = 0u;
			Added.SpeakerName = Message.Text.Mid(Start, Length);
		}
	}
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
	Lines.Last().LocalCommandTab = TabId;
}

void FAcChatLog::SetNewestRetailTimestamp(const FDateTime& LocalTime)
{
	if (!Lines.IsEmpty() && Lines.Last().Kind != EAcChatKind::Screen)
	{
		Lines.Last().RetailTimestamp = FString::Printf(TEXT("%d:%02d:%02d "),
			LocalTime.GetHour(), LocalTime.GetMinute(), LocalTime.GetSecond());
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

TArray<FString> FAcChatLog::Select(TConstArrayView<FString> Filters, int32 MaxLines) const
{
	TArray<FString> Selected;
	for (FAcChatLogLine& Line : SelectLines(Filters, MaxLines))
	{
		Selected.Add(MoveTemp(Line.Line));
	}
	return Selected;
}
