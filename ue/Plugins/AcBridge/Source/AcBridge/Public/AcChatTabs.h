#pragma once

#include "AcChatLinks.h"
#include "AcLayoutProfileStore.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Box2D.h"
#include "Templates/Function.h"

struct FAcUiChatMessage;
struct FAcUiCombatHit;
struct FAcUiSystemMessage;
struct FDateTime;
struct FRandomStream;

/**
 * ADR 0046 P3: the kinds of line Chat shows. Each has a filter key a chat tab selects it by
 * (docs/ui/layout-profile-format.md "Chat tabs"): the keys are a persisted contract, only ever
 * added, never renamed or reused.
 */
enum class EAcChatKind : uint8
{
	/** chat.speech: local speech (a chat event without AC_UI_CHAT_DIRECT). */
	Speech,
	/** chat.tell: a tell to the character (AC_UI_CHAT_DIRECT), the character's sent tell (4), an admin tell (0x1F). */
	Tell,
	/** chat.system: a line the game itself showed, other than magic's. */
	System,
	/**
	 * chat.magic: the game's magic lines (retail's chat type 7) not parsed as a combat record. In the combat
	 * group since #2656 (the default Combat tab shows them); its key keeps the chat. prefix it was given.
	 */
	Magic,
	/** combat.outgoing: the character's attacks. */
	CombatOutgoing,
	/** combat.incoming: attacks on the character. */
	CombatIncoming,
	/** chat.emote: emotes (retail's chat type 0x0C, as a line or a speech record). */
	Emote,
	/**
	 * chat.spellcasting.others: another caster's spell words and casting lines (0x11; #2676). The legacy key
	 * chat.spellcasting selects this kind and SpellcastingMine together.
	 */
	SpellcastingOthers,
	/** chat.fellowship: the fellowship channel (0x13). */
	Fellowship,
	/** chat.allegiance: the allegiance channel (0x12) and the allegiance room (0x21). */
	Allegiance,
	/** chat.general: the General room (0x1B). */
	General,
	/** chat.trade: the Trade room (0x1C). */
	Trade,
	/** chat.lfg: the LFG room (0x1D). */
	Lfg,
	/** chat.roleplay: the Roleplay room (0x1E). */
	Roleplay,
	/** chat.society: the society rooms (0x20). */
	Society,
	/** chat.channel: the other channels and their echoes (8-0x0B, the abuse channel 0x0E). */
	Channel,
	/** chat.appraisal: appraisal lines (0x10). */
	Appraisal,
	/** chat.help: command errors and help (0x0F), "Commands and help". */
	Help,
	/**
	 * screen: a line retail shows centre-screen (AC_UI_SYSTEM_TEXT_SCREEN, whatever its type) and
	 * Mattekar's own centre-screen lines, "Center-screen messages" (review C9-2). In no group: no tab
	 * shows it unless its filters name it.
	 */
	Screen,
	/**
	 * combat.spells: the character's casts on a target or itself, "You cast <spell> on <target>" and
	 * "... on yourself" (#2410, review 25), magic lines (type 7) that leave chat.magic for the combat group.
	 */
	CombatSpells,
	/** chat.spellcasting.mine: the character's own spell words (0x11 whose speaker is the player; #2676). */
	SpellcastingMine,
	/**
	 * plugin.floating1-4: a Decal plugin's line for retail's floating chat window 1-4 (Decal targets 2-5; a VTank
	 * category that Virindi Chat System routes there). Retail shows it only in that window, never in the main chat,
	 * so these are in no group: no tab shows them unless its filters name them. Player chat a plugin moves to a
	 * floating window (a tell) also keeps the server's own line, so it still shows in its own kind.
	 */
	PluginFloating1,
	PluginFloating2,
	PluginFloating3,
	PluginFloating4,
};

/**
 * #2676: who the player is, for a line's speaker: the player's object id and character name, each empty
 * (0) while unknown.
 */
struct FAcChatSelf
{
	uint32 Iid = 0;
	FString Name;

	/**
	 * The speaker is the player: by object id when both ids are known, else by name ignoring case when both
	 * names are; false when neither can be compared.
	 */
	bool IsSpeaker(int64 SpeakerIid, const FString& SpeakerName) const;
};

/** A chat window's role: the Chat window (the strip of attached tabs and the entry) or one tab's own window. */
enum class EAcChatWindowRole : uint8
{
	Primary,
	Detached,
};

/** One kind as the filter menu and Chat Settings list it: the kind, its filter check box's name, its label. */
struct FAcChatKindRow
{
	EAcChatKind Kind = EAcChatKind::Speech;
	const TCHAR* FilterName = TEXT("");
	FText Label;
};

/** A heading and the kinds under it (the filter menu and Chat Settings show the same sections). */
struct FAcChatKindSection
{
	const TCHAR* HeadingName = TEXT("");
	FText Heading;
	TArray<FAcChatKindRow> Rows;
	/** Chat Settings lists the section's colours: false when its lines keep their plugin's colour (Plugin windows). */
	bool bHasColors = true;
};

/** Pure chat-tab logic: kinds, filter keys, the default tabs, tab ids and names. */
namespace AcChatTabs
{
	/**
	 * Retail's magic chat type (eTextTypeMagic, 7; ACE ChatMessageType.Magic). The bridge publishes
	 * a type-7 line only when its combat parser did not already make it a combat record
	 * (bridge/src/system_text_wire.h ShouldPublish).
	 */
	inline constexpr int32 ChatTypeMagic = 7;
	/** The default tabs' fixed ids (ADR 0046 Contracts). */
	inline constexpr const TCHAR* MainTabId = TEXT("Main");
	inline constexpr const TCHAR* CombatTabId = TEXT("Combat");
	/** The group keys: every kind of the group, including kinds a later build adds. */
	inline constexpr const TCHAR* ChatGroupKey = TEXT("chat");
	inline constexpr const TCHAR* CombatGroupKey = TEXT("combat");
	/**
	 * #2676: the key spell words had before they split into chat.spellcasting.mine and .others. Still read (it
	 * selects both kinds, so a saved tab naming it shows what it showed); never written.
	 */
	inline constexpr const TCHAR* LegacySpellcastingKey = TEXT("chat.spellcasting");
	inline constexpr int32 KindCount = 25;
	/** Every kind, in EAcChatKind order. */
	TConstArrayView<EAcChatKind> AllKinds();

	/** Spell words (0x11) are SpellcastingMine when Self is their speaker, else SpellcastingOthers. */
	EAcChatKind KindFor(const FAcUiChatMessage& Message, const FAcChatSelf& Self = FAcChatSelf());
	EAcChatKind KindFor(const FAcUiSystemMessage& Message, const FAcChatSelf& Self = FAcChatSelf());
	EAcChatKind KindFor(const FAcUiCombatHit& Hit);
	/** The kind's filter key ("chat.speech", ...). */
	const TCHAR* KeyFor(EAcChatKind Kind);
	/**
	 * The kind's group key ("chat" or "combat"), or empty for a kind in no group (screen). Not always its
	 * key's prefix: chat.magic is in the combat group (#2656).
	 */
	const TCHAR* GroupFor(EAcChatKind Kind);
	/**
	 * A tab with these filters shows the kind: its key or its group's, ignoring case (and for spell words,
	 * the legacy chat.spellcasting).
	 */
	bool Selects(TConstArrayView<FString> Filters, EAcChatKind Kind);
	/** A tab with these filters shows at least one kind of the chat group. */
	bool SelectsAnyChat(TConstArrayView<FString> Filters);
	/**
	 * Filters with Kind turned on or off. Unknown keys are kept; a group whose kinds are all on is
	 * written as its group key, and turning one of them off writes the kinds still on; a kind in no
	 * group is written as its own key while on. Filters that already select (or not) the kind come
	 * back unchanged. The legacy chat.spellcasting is written as the spell-word kinds still on.
	 */
	TArray<FString> ToggleKind(TConstArrayView<FString> Filters, EAcChatKind Kind, bool bOn);
	/** Main "Chat" ["chat"] and Combat "Combat" ["combat"]: what a `Chat` entry without tabs reads as. */
	TArray<FAcLayoutChatTab> Defaults();
	/**
	 * #2621: the tab counts unread lines (its strip shows the count and the tell mark): the player's
	 * choice (`countUnread`), else on for every tab but Combat (CombatTabId), which players rarely watch.
	 */
	bool CountsUnread(const FAcLayoutChatTab& Tab);
	/**
	 * #10035: give every window of its own a number (`floatingWindow`), for the Toggle Chat Window 1-4 keys. A tab keeps
	 * the number it has, back on the Chat window too (its key then pops it out again); a number out of range, or one an
	 * earlier tab has, goes. A window (Mains: the main tabs' ids) none of whose tabs has a number gets the lowest free
	 * one on its main tab, while there is one. True if anything changed.
	 */
	bool NumberWindows(TArray<FAcLayoutChatTab>& Tabs, const TSet<FString>& Mains);
	/** The lowest number no tab has, or 0 with none left. */
	int32 FindFreeWindowNumber(TConstArrayView<FAcLayoutChatTab> Tabs);
	/**
	 * Where a new chat window as big as From goes on Screen, clear of Taken: in the row above From, nearest first, then
	 * the rows further up, its own and below; else the nearest place left; on a full screen, just above From.
	 */
	FVector2D FindWindowPlace(const FBox2D& Screen, const FBox2D& From, double Gap, TConstArrayView<FBox2D> Taken);
	/** What a window made for the key Number shows: chat, as a new tab does, and that floating window's plugin lines. */
	TArray<FString> FiltersForWindow(int32 Number);
	/** "t" and 8 hex digits from Random that IsTaken refuses; empty if every try was taken. */
	FString MakeTabId(FRandomStream& Random, TFunctionRef<bool(const FString&)> IsTaken);
	/** A tab name as entered: trimmed; false when that is empty or over 24 characters. */
	bool NormalizeName(const FString& Entered, FString& OutName);
	/**
	 * Every kind, grouped as a player looks for it, column by column: Chat and Game on the left,
	 * Channels and Combat on the right. Each kind is in exactly one section.
	 */
	TArray<TArray<FAcChatKindSection>> KindColumns();
	/** The kind's label as KindColumns lists it ("Tells", "Your attacks"). */
	FText LabelFor(EAcChatKind Kind);
}

/**
 * One line of the chat log: its kind, retail's chat type where it had one, its text as shown, and its
 * speaker's name where the line shows one (ADR 0046 P4-8: a click on it starts a tell or selects them).
 */
struct FAcChatLogLine
{
	EAcChatKind Kind = EAcChatKind::Speech;
	/** The kind whose colour the line takes when it is not Kind's (a Decal plugin's line: its color's type). */
	TOptional<EAcChatKind> ColorKind;
	/** Explicit theme colour token overriding Kind/ColorKind (mod local lines: color.info/positive/warning/negative). */
	TOptional<FName> ColorToken;
	/** Retail's chat type of the line (a chat or system line), or -1 (a combat record, a Mattekar line). */
	int32 ChatType = -1;
	FString Line;
	/** The speaker's name in Line: its first character and length; a length of 0 is no actionable name. */
	int32 SpeakerStart = 0;
	int32 SpeakerLength = 0;
	/** The speaker's object id, or 0 when the line did not say (Select is then off). */
	uint32 SpeakerIid = 0;
	/** The name a tell goes to (as the line shows it). */
	FString SpeakerName;
	/** The line's place in its log's arrival order (unique per log, never reused): a selection keeps to its line. */
	uint64 Serial = 0;
	/**
	 * The one Remastered tab that shows the line (a local command's error, a Find Target alert), or only retail windows
	 * when the value is empty; unset, every tab its filters select.
	 */
	TOptional<FString> OnlyTab;
	/** #8790: OnlyTab shows the line whatever its filters say (find_target.md: "whatever that window's filters say"). */
	bool bOnlyTabIgnoresFilters = false;
	/**
	 * The line as retail's chat window prints it (re/wire/ui-chat.md), when that differs from Line: the client's
	 * own sentence for speech and tells. Empty for a line retail prints as it is (system and combat lines).
	 */
	FString RetailText;
	/** A local-time prefix recorded when the character's timestamp option was enabled at arrival. */
	FString RetailTimestamp;
	/**
	 * #7805: the local-time prefix of the line's arrival ("5:06:07 ", retail's form), for a Remastered tab that
	 * shows timestamps; empty for a centre-screen line, which no view stamps.
	 */
	FString ArrivalTimestamp;
	/** As a view shows it: the leading characters of Line that are its timestamp (WithTimestamp), else 0. */
	int32 TimestampLength = 0;
	/** The clickable name in the retail line (its first character and length; 0 length: none). */
	int32 RetailNameStart = 0;
	int32 RetailNameLength = 0;
	/** Retail's text type for the line's colour, or -1 for a line retail's chat does not print (Mattekar's own). */
	int32 RetailTextType = -1;
	TOptional<uint32> RetailEventSequence;
	uint32 RetailEventBridgeEpoch = 0;
	/** Which of Main and the four floating windows accepted the line at arrival, when known. */
	TOptional<uint8> RetailWindowRoutes;
	/** The links in Line (#5489), a plugin's <Tell:IIDString> markup shown as its label; only on a line with no speaker. */
	TArray<FAcChatLink> Links;

	bool HasSpeaker() const { return SpeakerLength > 0; }
	/** The tab TabId, whose filters are Filters, shows the line. */
	bool ShowsIn(const FString& TabId, TConstArrayView<FString> Filters) const;
	/**
	 * The line as the native log shows it (#2319): an actionable speaker's name in square brackets
	 * ("[Ann]: Well met."), its span covering the brackets so the whole bracketed name is the click and
	 * hover target. SpeakerName stays bare (a tell or Select never carries a bracket); a line with no
	 * speaker is returned as it is.
	 */
	FAcChatLogLine WithBracketedSpeaker() const;
	/**
	 * #7805: the line with its ArrivalTimestamp before it (TimestampLength its length), the speaker and links moved
	 * along with the text; a line with no timestamp is returned as it is.
	 */
	FAcChatLogLine WithTimestamp() const;
};

/**
 * ADR 0046 P3: every line Chat can show, in arrival order, the newest MaxLinesPerKind of each kind.
 * The chat domain owns one; each chat view shows the newest lines its filters select.
 */
class FAcChatLog
{
public:
	static constexpr int32 MaxLinesPerKind = 100;
	/** A view shows at most this many lines (retail-like scrollback; the old per-tab cap). */
	static constexpr int32 MaxViewLines = 100;

	/**
	 * Each formats its line and appends it; false (nothing added) for an empty system line, and for a
	 * centre-screen line (screen) that repeats the newest line of the log (review C9-2: one teleport's
	 * five "In Portal Space" prints are one line).
	 */
	bool AddChat(const FAcUiChatMessage& Message);
	/** #2676: the player, whose own spell words are SpellcastingMine (the chat domain follows the frame's). */
	void SetSelf(const FAcChatSelf& InSelf) { Self = InSelf; }
	const FAcChatSelf& GetSelf() const { return Self; }
	bool AddSystem(const FAcUiSystemMessage& Message);
	/** Mattekar's own centre-screen line (UAcNotificationsDomain::Post), as screen; false as AddSystem. */
	bool AddNotification(const FString& Line);
	bool AddCombat(const FAcUiCombatHit& Hit);
	void Add(EAcChatKind Kind, FString Line, int32 ChatType = -1);
	void AddLocalCommand(FString Line, const FString& TabId);
	/** #10581: a mod-attributed local line, plain display text (no speaker, no links) with its semantic tone colour. */
	void AddModLine(FString Line, FName ColorToken, int32 RetailTextType);
	/** #8790: a local line (chat.system) only TabId's tab shows, whatever its filters say. */
	void AddTabNotice(FString Line, const FString& TabId);
	/** Stamp the line just added. Retail excludes centre-screen text. */
	void SetNewestRetailTimestamp(const FDateTime& LocalTime);
	/** #7805: record the line just added's arrival time (ArrivalTimestamp); centre-screen text keeps none. */
	void SetNewestArrivalTimestamp(const FDateTime& LocalTime);
	/** The Serial the next line added will carry. */
	uint64 GetNextSerial() const { return NextSerial; }
	/** "5:06:07 ": retail's chat timestamp form (local hours unpadded, then minutes and seconds). */
	static FString FormatTimestamp(const FDateTime& LocalTime);
	void SetNewestRetailEventSequence(TOptional<uint32> Sequence, uint32 BridgeEpoch);
	void SetNewestRetailWindowRoutes(TOptional<uint8> Routes);
	void Clear();

	const TArray<FAcChatLogLine>& GetLines() const { return Lines; }
	/** The newest MaxLines lines Filters select, oldest first. */
	TArray<FAcChatLogLine> SelectLines(TConstArrayView<FString> Filters, int32 MaxLines = MaxViewLines) const;
	/** The newest MaxLines lines the tab TabId (with Filters) shows (FAcChatLogLine::ShowsIn), oldest first. */
	TArray<FAcChatLogLine> SelectTabLines(const FString& TabId, TConstArrayView<FString> Filters,
		int32 MaxLines = MaxViewLines) const;
	/** As SelectLines, their text alone. */
	TArray<FString> Select(TConstArrayView<FString> Filters, int32 MaxLines = MaxViewLines) const;

	/** "Name: text" (speech and tells). */
	static FString FormatChat(const FAcUiChatMessage& Message);
	/** Retail's prose when the record carries it, else the structured hit as a sentence. */
	static FString FormatCombat(const FAcUiCombatHit& Hit);

private:
	/** Append a screen line unless it repeats the newest line; false when it does or is empty. */
	bool AddScreen(const FString& Line, int32 ChatType);

	TArray<FAcChatLogLine> Lines;
	/** The next line's Serial (a Clear keeps counting, so a selection never lands on a newer line). */
	uint64 NextSerial = 1;
	FAcChatSelf Self;
	int32 KindLines[AcChatTabs::KindCount] = {};
};
