#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FAcLocalAccountScope;
class FConfigFile;

/**
 * ADR 0046 P3: one chat tab in the `Chat` entry's `tabs` list (docs/ui/layout-profile-format.md
 * "Chat tabs"). Filters are kept exactly as read (unknown and repeated keys included).
 */
struct ACBRIDGE_API FAcLayoutChatTab
{
	FString Id;
	FString Name;
	TArray<FString> Filters;
	/**
	 * `window` (P3-27c): the id of the main tab of the window this tab is docked in, as read (the chat
	 * domain resolves a dangling one to Chat's window); empty for none, and then not written.
	 */
	FString Window;
	/**
	 * `countUnread` (#2621): the player's choice whether the tab counts unread lines, as read; unset when
	 * the file has none (AcChatTabs::CountsUnread's default then applies), and then not written.
	 */
	TOptional<bool> CountUnread;
	/**
	 * `timestamps` (#7805): the tab shows each line's local arrival time before it, as Original View's
	 * timestamp option does. Off when the file has none, and then not written.
	 */
	bool bShowTimestamps = false;
	/**
	 * `floatingWindow` (#10035): the number (1-4) of the chat window key the tab answers to (Toggle Chat Window 1-4);
	 * 0 for none, and then not written.
	 */
	int32 FloatingWindow = 0;
	/** The tab's unknown fields, in file order. Never null. */
	TSharedRef<FJsonObject> Extra = MakeShared<FJsonObject>();

	/** A deep copy (Extra is not shared with the source). */
	FAcLayoutChatTab Clone() const;
};

/**
 * #2190: one pinned effect in the `EffectPins` entry's `pins` list (docs/ui/layout-profile-format.md
 * "Effect pins"). A pin is keyed by its spell category, or by its spell when the category is 0. Name and
 * IconId are a display cache for a pin whose effect is not on the character.
 */
struct ACBRIDGE_API FAcLayoutEffectPin
{
	/** The spell category (every level of a spell line shares it); 0 when the pin is by spell. */
	int64 Category = 0;
	/** The spell pinned (1-65535): the last one seen in the category. */
	int64 SpellId = 0;
	/** The cached display name, 0-64 characters. */
	FString Name;
	/** The cached icon id; 0 for none. */
	int64 IconId = 0;
	/** The pin's unknown fields, in file order. Never null. */
	TSharedRef<FJsonObject> Extra = MakeShared<FJsonObject>();

	/** A deep copy (Extra is not shared with the source). */
	FAcLayoutEffectPin Clone() const;
	/** Two pins with one key are the same pin: the category when it is nonzero, else the spell. */
	bool HasSameKey(const FAcLayoutEffectPin& Other) const;
};

/**
 * #2590: one retail spell tab in the `ActionBar` entry's `spellTabs` list (docs/ui/layout-profile-format.md
 * "Spell bar mode and tabs"). The list's order is the strip order; Window and Cells are optional.
 */
struct ACBRIDGE_API FAcLayoutSpellTab
{
	/** The retail favorites tab, 1-8. */
	int32 Tab = 0;
	/** `window`: the main tab (1-8) of the split window this tab is docked in; 0 for none, and then not written. */
	int32 Window = 0;
	/** `cells`: the tab's slots in fill order, a spell id or 0 for a gap. Absent (false): no gaps saved. */
	bool bHasCells = false;
	TArray<int32> Cells;
	/** The tab's unknown fields, in file order. Never null. */
	TSharedRef<FJsonObject> Extra = MakeShared<FJsonObject>();

	/** A deep copy (Extra is not shared with the source). */
	FAcLayoutSpellTab Clone() const;
};

/** #2590: the spell bar's mode, per character (the `ActionBar` entry's `spellBarMode`). */
enum class EAcSpellBarMode : uint8
{
	/** One spell bar showing retail's open tab (the default). */
	Single,
	/** Spell tabs may be dragged into windows of their own (the split windows land in a later slice). */
	Split,
};

/** #9857: the Spellbook's target filter, per character (the `Magic` entry's `spellFilters.target`). */
enum class EAcSpellTargetFilter : uint8
{
	/** Every learned spell passes (the default; absent from the file). */
	All = 0,
	/** Beneficial spells cast on yourself (self buffs, heals, fellowship buffs, and helpful armor/weapon buffs). */
	Self = 1,
	/** Beneficial spells cast on another creature or player (including helpful armor/weapon buffs). */
	Other = 2,
	/** Everything else: war, void, debuffs, harmful item spells, lock spells, portals, and recalls. */
	CombatAndUtility = 3,
};

/**
 * ADR 0046 section 5: one panel's placement in a layout profile. The known fields are typed;
 * any field this build does not know is kept in Extra and written back unchanged.
 */
struct ACBRIDGE_API FAcLayoutEntry
{
	/** The frame's centre as a fraction of the viewport, each axis in [0, 1]. */
	bool bHasAnchor = false;
	FVector2D Anchor = FVector2D::ZeroVector;
	/** A resizable frame's size in layout units. */
	bool bHasSize = false;
	FVector2D Size = FVector2D::ZeroVector;
	/**
	 * A detached chat tab (`Chat.<tab id>`, `Chat.Combat` included): the tab is its own window. A
	 * contextual window (Vendor, ExternalContainer, ...): the player dragged it away from its dock.
	 */
	bool bHasDetached = false;
	bool bDetached = false;
	/** The `Chat` entry only: its tab list, in strip order. Absent (false): the default tabs. */
	bool bHasChatTabs = false;
	TArray<FAcLayoutChatTab> ChatTabs;
	/** #2190: the `EffectPins` entry only: its pinned effects, in pin order. Absent (false): none pinned. */
	bool bHasEffectPins = false;
	TArray<FAcLayoutEffectPin> EffectPins;
	/**
	 * ADR 0046 P5-3, a HUD element's look, kept as read (the panel clamps what it applies:
	 * AcLayoutProfileFormat::ClampElementScale and ClampElementOpacity). `visible` false hides it;
	 * absent, it is shown at scale 1 and opacity 1.
	 */
	bool bHasVisible = false;
	bool bVisible = true;
	bool bHasScale = false;
	double Scale = 1.0;
	bool bHasOpacity = false;
	double Opacity = 1.0;
	/**
	 * #2402: a HUD element's options (`options`), each member the chosen value of one option the element declares
	 * (UAcHudPanel::GetElementOptions), kept as read, in file order: a member this build does not know, or whose
	 * value is not a string, is kept and written back. Empty: absent (every option at its default). Never null.
	 */
	TSharedRef<FJsonObject> Options = MakeShared<FJsonObject>();
	/**
	 * Unknown fields, in file order. Never null. #2590: the `ActionBar` entry's `spellBarMode` and `spellTabs` live
	 * here too, kept exactly as read (they are read leniently, never a reason to reject a file) and read through
	 * GetSpellBarMode and FindSpellTabs; so does the `Magic` entry's `spellFilters` (FindSpellFilters).
	 */
	TSharedRef<FJsonObject> Extra = MakeShared<FJsonObject>();

	/** A deep copy (Options and Extra are not shared with the source). */
	FAcLayoutEntry Clone() const;
	/** #2590: `spellBarMode` as held: Split when it is the string "split" (ignoring case), else Single. */
	EAcSpellBarMode GetSpellBarMode() const;
	/**
	 * #2590: `spellTabs` as held, when it reads as a valid list (AcLayoutProfileFormat::ParseSpellTabs). False, with
	 * OutTabs empty, when it is absent or malformed: the default arrangement is used and the value is kept unchanged.
	 */
	bool FindSpellTabs(TArray<FAcLayoutSpellTab>& OutTabs) const;
	/**
	 * The Spellbook's `spellFilters` as held: the schools and levels whose check boxes the player cleared. False, both
	 * empty, when it is absent or not an object; a malformed list reads empty on its own (hiding nothing), the other
	 * still read. Either way the value is kept as held.
	 */
	bool FindSpellFilters(TArray<int32>& OutHiddenSchools, TArray<int32>& OutHiddenLevels) const;
	/**
	 * #9857: the Spellbook's `spellFilters.target` as held: Self, Other, or CombatAndUtility when it holds that token
	 * (ignoring case), else All. Malformed or unknown values read as All and are kept as held until changed.
	 */
	EAcSpellTargetFilter GetSpellTargetFilter() const;
	/** #2402: option Key's value when `options` holds it as a string, else empty (the option's default). */
	FString FindOption(const FString& Key) const;
	/** The entry carries a place or a look of its own (`anchor`, `size`, `visible`, `scale`, `opacity`, `options`). */
	bool HasPlaceOrLook() const;
	/** Drop the place and the look (`anchor`, `size`, `visible`, `scale`, `opacity`, `options`), keeping the rest. */
	void ClearPlaceAndLook();
};

/** One profile file: the account default, or one character's profile. */
struct ACBRIDGE_API FAcLayoutDocument
{
	/** The file's version; a version above AcLayoutProfileFormat::Version loads read-only. */
	int32 Version = 1;
	/** Panels this document has no entry for follow the account default (character files). */
	bool bInherits = true;
	/** Keyed by panel id (FString keys compare case-insensitively, like panel FNames). */
	TMap<FString, FAcLayoutEntry> Panels;
	/**
	 * ADR 0046 P5-4: the additive top-level `character` field, the character's name as the game gives it
	 * ("Ander"), so another character's Settings can offer this file by name (Copy layout from). A
	 * character file only; empty: absent (an older file, or a name not known yet).
	 */
	FString Character;
	/** Unknown top-level fields, kept. Never null. */
	TSharedRef<FJsonObject> Extra = MakeShared<FJsonObject>();

	bool IsReadOnly() const;
	FAcLayoutDocument Clone() const;
};

/** Where a panel's placement comes from. */
enum class EAcLayoutSource : uint8
{
	/** No entry: the panel's authored layout. */
	Game,
	/** The account default (the character follows it for this panel). */
	Account,
	/** The character's own entry. */
	Character,
};

/** The versioned JSON format of docs/ui/layout-profile-format.md. Pure. */
namespace AcLayoutProfileFormat
{
	inline constexpr const TCHAR* Schema = TEXT("mattekar.ui.layout");
	inline constexpr int32 Version = 1;
	inline constexpr int32 MaxPanels = 256;
	inline constexpr int32 MaxBytes = 256 * 1024;
	/** Anchor axes are fractions; sizes are layout units up to this bound. */
	inline constexpr double MaxSize = 16384.0;

	/** The `Chat` entry's tab list: 1-8 tabs; ids and names 1-24 characters. */
	inline constexpr int32 MaxChatTabs = 8;
	inline constexpr int32 MaxChatTabIdLength = 24;
	inline constexpr int32 MaxChatTabNameLength = 24;
	/** `floatingWindow` is 1 to this: one per Toggle Chat Window key (#10035). */
	inline constexpr int32 MaxFloatingChatWindows = 4;
	/** The panel whose entry carries `tabs`. */
	inline constexpr const TCHAR* ChatPanelKey = TEXT("Chat");

	/** An account token the store will name a directory by: 1-64 of [A-Za-z0-9_-]. */
	ACBRIDGE_API bool IsSafeAccountToken(const FString& Token);

	/** #2190: the `EffectPins` entry's pin list: 0-8 pins, names up to 64 characters. */
	inline constexpr int32 MaxEffectPins = 8;
	inline constexpr int32 MaxEffectPinNameLength = 64;
	inline constexpr int64 MaxEffectPinSpellId = 65535;
	/** The panel whose entry carries `pins`. */
	inline constexpr const TCHAR* EffectPinsPanelKey = TEXT("EffectPins");

	/**
	 * ADR 0046 P5-3: a HUD element's scale and opacity as applied, in steps of 0.05. The file may hold any
	 * finite scale >= 0 and opacity in [0, 1] (the reader's rule since v1); the panel applies them clamped.
	 */
	inline constexpr double MinElementScale = 0.75;
	inline constexpr double MaxElementScale = 1.5;
	inline constexpr double MinElementOpacity = 0.25;
	inline constexpr double MaxElementOpacity = 1.0;
	inline constexpr double ElementStep = 0.05;
	/** Value clamped to [0.75, 1.5] and rounded to the nearest step; a non-finite one is 1. */
	ACBRIDGE_API double ClampElementScale(double Value);
	/** Value clamped to [0.25, 1] and rounded to the nearest step; a non-finite one is 1. */
	ACBRIDGE_API double ClampElementOpacity(double Value);
	/**
	 * #2402: an element option's key (a member of `options`): 1-32 of [A-Za-z0-9_], starting with a letter; its
	 * value as the game writes it: 1-32 of [A-Za-z0-9_-]. The reader keeps any member as read.
	 */
	inline constexpr int32 MaxElementOptionLength = 32;
	ACBRIDGE_API bool IsValidElementOptionKey(const FString& Key);
	ACBRIDGE_API bool IsValidElementOptionValue(const FString& Value);

	/**
	 * #2590: the spell bar's entry, which carries `spellBarMode` and `spellTabs`; each split window is the panel
	 * `ActionBar.<n>`, n its main tab (1-8). A tab's `cells` hold at most MaxSpellTabCells slots of spell ids
	 * 0-MaxSpellTabSpellId (0 is a gap).
	 */
	inline constexpr const TCHAR* SpellBarPanelKey = TEXT("ActionBar");
	inline constexpr const TCHAR* SpellBarModeField = TEXT("spellBarMode");
	inline constexpr const TCHAR* SpellTabsField = TEXT("spellTabs");
	inline constexpr int32 MaxSpellTabs = 8;
	/**
	 * Every cell of the largest spell bar (AcActionBarMetrics' 64x64 bound; AcActionBarGrid.cpp checks the two agree),
	 * so a spell dropped in any well it shows is saved. 256 when the bar was at most 16x8.
	 */
	inline constexpr int32 MaxSpellTabCells = 4096;
	inline constexpr int32 MaxSpellTabSpellId = 65535;
	/**
	 * The Spellbook's check boxes the player cleared, on the Magic window's entry (`spellFilters`: `hiddenSchools` and
	 * `hiddenLevels`, each integers 1-MaxSpellFilterValue). Read leniently, as `spellBarMode` is.
	 */
	inline constexpr const TCHAR* MagicPanelKey = TEXT("Magic");
	inline constexpr const TCHAR* SpellFiltersField = TEXT("spellFilters");
	inline constexpr int32 MaxSpellFilterValue = 255;
	/** `ActionBar.<n>` for n in 1-8 (the split window whose main tab is n); none otherwise. */
	ACBRIDGE_API FString SpellBarWindowKey(int32 MainTab);
	/** Key is `ActionBar.<n>`, n in 1-8 (ignoring case); OutMainTab is n. */
	ACBRIDGE_API bool ParseSpellBarWindowKey(const FString& Key, int32& OutMainTab);
	/**
	 * A spell tab list the writer emits: 1-8 tabs, each `tab` 1-8 and unique, `window` 0 or 1-8, `cells` at most
	 * MaxSpellTabCells ids in 0-MaxSpellTabSpellId.
	 */
	ACBRIDGE_API bool AreSpellTabsValid(TConstArrayView<FAcLayoutSpellTab> Tabs, FString& OutError);
	/** Parse a `spellTabs` value (AcLayoutProfileSpellTabs.cpp). False, with OutError, when malformed. */
	ACBRIDGE_API bool ParseSpellTabs(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutSpellTab>& OutTabs,
		FString& OutError);
	/** The `spellTabs` value: each tab's `tab`, `window` and `cells` when it has them, then its unknown fields. */
	ACBRIDGE_API TSharedRef<FJsonValue> SpellTabsToJson(TConstArrayView<FAcLayoutSpellTab> Tabs);

	/** ADR 0046 P5-4: a `character` name is 1-64 characters. */
	inline constexpr int32 MaxCharacterNameLength = 64;

	/** A panel id usable as a key: 1-64 of [A-Za-z0-9_.-], starting with a letter. */
	ACBRIDGE_API bool IsValidPanelKey(const FString& Id);
	/** A chat tab id: 1-24 of [A-Za-z0-9_-], starting with a letter. */
	ACBRIDGE_API bool IsValidChatTabId(const FString& Id);
	/**
	 * A tab list the reader accepts: 1-8 tabs, valid ids unique ignoring case, names of 1-24
	 * characters. Filters are free (an unknown key is not malformed).
	 */
	ACBRIDGE_API bool AreChatTabsValid(TConstArrayView<FAcLayoutChatTab> Tabs, FString& OutError);
	/** Parse a `tabs` value (AcLayoutProfileChatTabs.cpp). False, with OutError, when malformed. */
	bool ParseChatTabs(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutChatTab>& OutTabs, FString& OutError);
	/** The `tabs` value: each tab's id, name and filters, then its unknown fields. */
	TSharedRef<FJsonValue> ChatTabsToJson(TConstArrayView<FAcLayoutChatTab> Tabs);
	/**
	 * #2190: a pin list the reader accepts: 0-8 pins, spells 1-65535, categories and icons 0-0xFFFFFFFF,
	 * names of 0-64 characters, and no two pins with one key (FAcLayoutEffectPin::HasSameKey).
	 */
	ACBRIDGE_API bool AreEffectPinsValid(TConstArrayView<FAcLayoutEffectPin> Pins, FString& OutError);
	/** Parse a `pins` value (AcLayoutProfileEffectPins.cpp). False, with OutError, when malformed. */
	bool ParseEffectPins(const TSharedPtr<FJsonValue>& Value, TArray<FAcLayoutEffectPin>& OutPins, FString& OutError);
	/** The `pins` value: each pin's category, spell, name and icon, then its unknown fields. */
	TSharedRef<FJsonValue> EffectPinsToJson(TConstArrayView<FAcLayoutEffectPin> Pins);
	/**
	 * Parse a document. Rejects a file over MaxBytes, anything that is not a "mattekar.ui.layout"
	 * object with an integer version >= 1, more than MaxPanels panels, an invalid key, and (in a
	 * version this build writes) any malformed or non-finite known field. A higher version is
	 * parsed leniently (a malformed entry is skipped) and loads read-only.
	 */
	ACBRIDGE_API bool Parse(TArrayView<const uint8> Bytes, FAcLayoutDocument& OutDocument, FString& OutError);
	/**
	 * Serialize a version-1 document as UTF-8 JSON within the reader's caps. Over a cap, the
	 * entries of ids that are neither registered panels nor in KeptIds are dropped first (each
	 * logged); if it is still over, nothing is produced and false is returned.
	 */
	ACBRIDGE_API bool Serialize(const FAcLayoutDocument& Document, const TSet<FString>& KeptIds,
		TArray<uint8>& OutBytes, FString& OutError);
}

/** ADR 0046 P5-4: another character's saved layout, as Settings' Copy layout from offers it. */
struct ACBRIDGE_API FAcLayoutCharacterProfile
{
	uint32 Gid = 0u;
	/** Its file's `character` name; never empty. */
	FString Name;
	/**
	 * #8052: the account the profile belongs to, empty for the active account. Only the copy reads it: the
	 * token is never shown, nor logged.
	 */
	FString AccountToken;
	/** #8052: the account's name to show (AccountNames given to ListOtherAccountProfiles); empty when unknown. */
	FString AccountName;
};

/**
 * The per-character layout profiles of one account (ADR 0046 section 5), under
 * <Root>/Accounts/<token>/Layout/: default.json (the account default) and <GID %08X>.json, each
 * with a .lkg companion the store writes itself. A character follows the account default per
 * panel (copy-on-write) until it moves that panel. Plain C++: the window manager owns one.
 */
class ACBRIDGE_API FAcLayoutProfileStore
{
public:
	/** Seconds a changed character profile waits before it is written (one write per second). */
	static constexpr double WriteDebounceSeconds = 1.0;
	/**
	 * A debounced write that fails (antivirus or an indexer holding the file) is retried by Tick
	 * this many times, 1, 2, 4... seconds apart, before the change is given up (logged).
	 */
	static constexpr int32 MaxWriteRetries = 5;

	/** <ProjectSaved>/Mattekar. */
	static FString DefaultRoot();
	/** The legacy [Mattekar.HudLayout] seed: <Root>/Layout/legacy_hud_layout.json. */
	static FString SeedPath(const FString& Root);
	/**
	 * #8052: the machine's layout for new accounts, <Root>/Layout/new_account_default.json. An account activated for
	 * the first time on this machine (no <Root>/Accounts/<token> yet) starts from it (its default.json is written
	 * from it, once), ahead of the legacy seed.
	 */
	static FString NewAccountDefaultPath(const FString& Root);

	FAcLayoutProfileStore();

	/** Tests point the store somewhere else; only while inactive. */
	void SetRoot(const FString& InRoot);
	const FString& GetRoot() const { return Root; }

	/**
	 * Activate Gid's profile in Scope's account: flushes and replaces any active profile, seeds
	 * the account default from the legacy seed on the account's first activation once the seed
	 * exists, loads the
	 * account default and the character file (recovering either from its .lkg), and bumps the
	 * generation. A read-only scope uses the seed in memory as its account default and writes
	 * nothing. Gid 0 deactivates.
	 */
	void Activate(const FAcLocalAccountScope& Scope, uint32 Gid);
	/** Flush any pending write and forget the profile. The generation is unchanged. */
	void Deactivate();

	bool IsActive() const { return ActiveGid != 0u; }
	uint32 GetGid() const { return ActiveGid; }
	/**
	 * Bumped whenever the resolved layout may change under the panels: activation, reset, revert,
	 * copy, and the end of a session read-only scope.
	 */
	int32 GetGeneration() const { return Generation; }
	/**
	 * Changes to the active character are written (the scope is writable, no file is read-only,
	 * and no session read-only scope is on).
	 */
	bool IsWritable() const;

	/**
	 * ADR 0046 tooling (ac_ui profile op=readonly): while on, the store writes and deletes no file.
	 * Changes still apply in memory (a drag, a reset, a revert, a copy, a new account default) and
	 * the panels follow them, but nothing is published and no write is queued, activation included
	 * (the account is not seeded). Turning it on writes a change already waiting for its debounce
	 * first: that one is the player's. Turning it off reads the active profile's files again, so
	 * nothing the scope changed in memory is ever written later; the generation moves, and the
	 * owner pushes it. It lasts until turned off: the window manager turns it off at the end of play.
	 * Returns false, and stays writable, when the player's waiting change could not be written yet
	 * (a held file): it stays queued for its retry, which read-only would drop; try again later.
	 */
	bool SetSessionReadOnly(bool bReadOnly);
	bool IsSessionReadOnly() const { return bSessionReadOnly; }
	const FString& GetAccountToken() const { return AccountToken; }
	const FString& GetDiagnostic() const { return Diagnostic; }

	/** The resolved entry: the character's, else the account default's if it inherits, else null. */
	const FAcLayoutEntry* Find(FName Id) const;
	EAcLayoutSource FindSource(FName Id) const;
	/** Character when the character has its own file, Account when it has an account default only, else Game. */
	EAcLayoutSource GetProfileSource() const;

	/**
	 * A drag or resize commit: the character's entry for Id (copied from the resolved one first).
	 * bDetach also sets `detached` (a contextual window dragged away from its dock host, ADR 0046 P3).
	 */
	bool SetPanelPlacement(FName Id, const FVector2D& Anchor, const FVector2D* Size, double Now, bool bDetach = false);
	/** A docked contextual window's resize: its size only; the entry's other fields stay as they are. */
	bool SetPanelSize(FName Id, const FVector2D& Size, double Now);
	/**
	 * A contextual window re-docked by the player: its entry keeps only its size (Size when given), its
	 * `anchor` and `detached` dropped (ADR 0046 P3: a docked window saves only its size).
	 */
	bool RedockPanel(FName Id, const FVector2D* Size, double Now);
	/** A chat tab's (or Chat.Combat's) detached flag, copy-on-write like a placement. */
	bool SetPanelDetached(FName Id, bool bDetached, double Now);
	/**
	 * The `Chat` entry's tab list, copy-on-write like a placement (its anchor, size and unknown
	 * fields kept). False, changing nothing, when inactive or the list is not valid.
	 */
	bool SetChatTabs(TConstArrayView<FAcLayoutChatTab> Tabs, double Now);
	/**
	 * #2190: the `EffectPins` entry's pin list, copy-on-write like a placement (the entry's other fields
	 * kept). An empty list is kept as an empty `pins`. False, changing nothing, when inactive or the list is
	 * not valid.
	 */
	bool SetEffectPins(TConstArrayView<FAcLayoutEffectPin> Pins, double Now);
	/**
	 * (AcLayoutProfileMagicFilters.cpp) the Spellbook's cleared school and level check boxes, on the `Magic` entry,
	 * copy-on-write like a placement (the entry's other fields kept). None hidden drops the field. True when it applied,
	 * changed or not; false when inactive or a value is outside 1-MaxSpellFilterValue.
	 */
	bool SetSpellFilters(TConstArrayView<int32> HiddenSchools, TConstArrayView<int32> HiddenLevels, double Now);
	/**
	 * #9857 (AcLayoutProfileMagicFilters.cpp): the Spellbook's target filter, on the `Magic` entry's `spellFilters.target`,
	 * copy-on-write like a placement (the entry's and `spellFilters`'s other fields kept). All drops `target`, and drops
	 * `spellFilters` when nothing else remains. True when it applied, changed or not; false when inactive.
	 */
	bool SetSpellTargetFilter(EAcSpellTargetFilter Filter, double Now);
	/**
	 * #2590 (AcLayoutProfileSpellTabs.cpp): the character's spell bar mode, on the `ActionBar` entry, copy-on-write like
	 * a placement (the entry's other fields kept, `spellTabs` and the split windows' entries included: back in Single
	 * they wait unused). Single, the default, drops the field. True when it applied, changed or not; false when
	 * inactive.
	 */
	bool SetSpellBarMode(EAcSpellBarMode Mode, double Now);
	/** #2590: the `ActionBar` entry's spell tab list, copy-on-write. False, changing nothing, when inactive or invalid. */
	bool SetSpellTabs(TConstArrayView<FAcLayoutSpellTab> Tabs, double Now);
	/**
	 * Remove Id's entry from the character file (a removed chat tab's `Chat.<id>`); the account
	 * default is never changed. False when the character file had no entry for it.
	 */
	bool RemovePanelEntry(FName Id, double Now);
	/**
	 * A chat tab id is in use, ignoring case: in a tab list or as a `Chat.<id>` entry, in the
	 * character file or the account default.
	 */
	bool IsChatTabIdTaken(const FString& Id) const;
	/** Ids presented this session are kept when the writer must drop unknown ids. */
	void NotePresented(FName Id);

	/** The character's file becomes {"inherits":false,"panels":{}}: every panel at its authored layout. */
	bool ResetToGameDefault(FString& OutError);
	/** Delete the character's file: every panel follows the account default again. */
	bool RevertToAccountDefault(FString& OutError);
	/**
	 * The character's profile becomes a copy of SourceGid's. #8052: SourceAccountToken names another account on
	 * this machine (empty: this one). A copy from another account takes the panels the source followed from its
	 * account default too and stops inheriting, so it resolves exactly as the source did; the source is never
	 * changed.
	 */
	bool CopyFromCharacter(uint32 SourceGid, FString& OutError, const FString& SourceAccountToken = FString());
	/**
	 * #8052: the machine's layout for new accounts (NewAccountDefaultPath) becomes the character's resolved layout,
	 * as Save as account default builds it. Nothing is written in a session read-only scope.
	 */
	bool SaveAsNewAccountDefault(FString& OutError);
	/** #8052: new accounts start from the game default again (the file goes). */
	bool ClearNewAccountDefault(FString& OutError);
	/** #8052: a layout for new accounts is set on this machine (a file check). */
	bool HasNewAccountDefault() const;
	/**
	 * The account default becomes the character's current (resolved) layout, keeping the
	 * default's unknown top-level fields. Refused while the account default is a newer version.
	 */
	bool SaveAsAccountDefault(FString& OutError);
	/** The account default is a newer version's: Save as account default is refused. */
	bool IsAccountDefaultReadOnly() const { return IsActive() && bHasAccountDefault && AccountDefault.IsReadOnly(); }

	/**
	 * ADR 0046 P5-4 (AcLayoutProfileCharacters.cpp): the active character's name. Kept for this activation and
	 * written as the character file's `character` field: a file that lacks it, or names it otherwise, is changed
	 * like a placement (debounced; held by an Edit HUD session; nothing written read-only). A character with no
	 * file of its own gets none for its name: it follows the account default, so there is nothing to copy from
	 * it; its first change names the file it makes. The reset and the copy write it too. False (nothing kept) when inactive or Name is not 1-64 characters.
	 */
	bool SetCharacterName(const FString& Name, double Now);
	/** The name SetCharacterName gave this activation; empty until then. */
	const FString& GetCharacterName() const { return CharacterName; }
	/** The character file's `character` field as held; empty without a file of its own or before it is named. */
	FString GetCharacterFileName() const { return bHasCharacter ? Character.Character : FString(); }
	/**
	 * ADR 0046 P5-4: the account's other characters that have a saved layout and a name, by name (ignoring case;
	 * of two files with one name, the newer). Skips the active character, default.json, any file that does not
	 * read as a profile (no .lkg recovery here), and one with no `character` name: a hex id is never shown.
	 * Empty when inactive or in a read-only account scope.
	 */
	TArray<FAcLayoutCharacterProfile> ListCharacterProfiles() const;
	/**
	 * #8052: the named character layouts of this machine's other accounts (every <Root>/Accounts/<token>/Layout but
	 * the active one), by the same rules, each with its AccountToken and, from AccountNames (token to name), its
	 * AccountName; sorted by account name, then name. Empty when inactive or in a read-only account scope.
	 */
	TArray<FAcLayoutCharacterProfile> ListOtherAccountProfiles(const TMap<FString, FString>& AccountNames) const;

	/**
	 * ADR 0046 P5 Edit HUD: open a session over the active profile. A change still waiting for its debounce
	 * is written first (it is the player's), then the character's document is snapshotted and every later
	 * change is held in memory: Tick writes nothing until the session ends. False when inactive or already
	 * open. A read-only scope opens one too, and still writes nothing.
	 */
	bool BeginEditSession();
	/** Done: end the session and write what it changed now, once (Flush). False when none is open. */
	bool CommitEditSession();
	/**
	 * Cancel: end the session and put the character's document back exactly as Begin found it (`inherits`,
	 * unknown fields and the pending state included). Nothing is written and the generation does not move:
	 * the resolved layout is the one before the session, so the owner pushes it to the panels itself.
	 */
	bool CancelEditSession();
	bool IsEditSessionOpen() const { return bEditSession; }
	/**
	 * #2316: the open session has changed the character's document since it opened (a drag, a look, a Reset), so
	 * Cancel would undo something. False when none is open. A change put back by hand still counts.
	 */
	bool HasEditSessionChanges() const { return bEditSession && bSessionChanged; }
	/**
	 * Edit HUD's Reset: each of Ids that the profile places goes back to its authored place and look,
	 * copy-on-write: its character entry keeps every other field (chat tabs, effect pins, `detached`, unknown ones) and loses
	 * `anchor`, `size`, `visible`, `scale`, `opacity` (P5-3) and `options` (#2402). True when any entry changed; like a drag, the
	 * generation does not move (the owner pushes).
	 */
	bool ResetPlacements(TConstArrayView<FName> Ids, double Now);
	/**
	 * ADR 0046 P5-2: Id dropped on its home zone in Edit HUD follows its zone again: its character entry loses
	 * `anchor`, copy-on-write, and keeps its size and every other field. False (nothing changes) when the
	 * profile saves no place for it.
	 */
	bool ReturnPanelHome(FName Id, double Now);

	/**
	 * ADR 0046 P5-3 (AcLayoutProfileElements.cpp): a HUD element's look, copy-on-write like a placement (the
	 * entry's other fields kept). The value is clamped (ClampElementScale, ClampElementOpacity); the default
	 * (shown, 1, 1) drops the field. True when it applied, changed or not; false when inactive or the id is
	 * not a panel key. Which elements may be hidden or scaled is the Edit HUD domain's rule, not the store's.
	 */
	bool SetPanelVisible(FName Id, bool bVisible, double Now);
	bool SetPanelScale(FName Id, double Scale, double Now);
	bool SetPanelOpacity(FName Id, double Opacity, double Now);
	/**
	 * #2402 (AcLayoutProfileElements.cpp): set Id's option Key to Value in its `options`, copy-on-write like the
	 * look. An empty Value is the option's default: the member goes (and `options` with its last member). True
	 * when it applied, changed or not; false when inactive, or Id, Key or a nonempty Value is invalid. Which
	 * options an element has, and their values, are the element's (UAcHudPanel::GetElementOptions), not the store's.
	 */
	bool SetPanelOption(FName Id, const FString& Key, const FString& Value, double Now);
	/**
	 * Edit HUD's Reset element: Id's character entry goes, so the element follows the account default again
	 * (or its authored place and look, when the character does not inherit). An entry that also carries
	 * Chat's tabs, effect pins (#2190), a `detached` flag or fields this build does not know (#2402) keeps them, and
	 * its place and look (`options` included) become a copy of the account default's when that is what it follows, else
	 * none. False (nothing changes)
	 * when CanResetPanelElement is false.
	 */
	bool ResetPanelElement(FName Id, double Now);
	/**
	 * Reset element has something to drop: a character entry for Id, other than one it would keep (tabs, pins,
	 * `detached` or unknown fields) whose place and look are already what the reset gives.
	 */
	bool CanResetPanelElement(FName Id) const;
	/** The character file has its own entry for Id. */
	bool HasCharacterEntry(FName Id) const;
	/** What Id follows once its character entry goes: Account when the account default places it, else Game. */
	EAcLayoutSource FindResetSource(FName Id) const;

	/** Write a pending change once its debounce has passed (never during an Edit HUD session). */
	void Tick(double Now);
	/**
	 * Write a pending change now (a GID change, leaving the world, bridge loss, shutdown). A failed
	 * write stays pending for Tick to retry; Deactivate gives it up after this one attempt. An open
	 * Edit HUD session ends here, keeping its changes (the user's Q7(a) on #2304: leaving the world, a
	 * GID change or bridge loss mid-session commits).
	 */
	bool Flush();
	bool HasPendingWrite() const { return bPendingWrite; }

	FString GetLayoutDirectory() const;
	FString GetAccountDefaultPath() const;
	FString GetCharacterPath(uint32 Gid) const;
	FString GetSeedMarkerPath() const;

private:
	FAcLayoutEntry ResolveForEdit(const FString& Key) const;
	/** Reset element keeps Entry for what is not its place or look: Chat's tabs, pins, `detached`, unknown fields. */
	static bool KeepsEntryOnReset(const FAcLayoutEntry& Entry);
	/** The entry Reset element makes Id follow: the account default's when it is the reset source, else none. */
	const FAcLayoutEntry* FindResetTarget(FName Id) const;
	/** Forget the Edit HUD session's snapshot (the session is over). */
	void EndEditSession();
	void MarkCharacterChanged(double Now);
	/** Write Document to Path and its .lkg; false (with OutError) when the main file was not written. */
	bool PublishDocument(const FAcLayoutDocument& Document, const FString& Path, FString& OutError,
		bool bLogFailure = true) const;
	/** Flush, scheduling a retry after Now on failure (Now < 0: after the current deadline). */
	bool FlushPending(double Now);
	void SeedAccountDefault();
	/** The character's resolved layout as one document (Save as account default's), keeping Base's unknown fields. */
	FAcLayoutDocument BuildResolvedDocument(const FAcLayoutDocument* Base) const;
	/** <Root>/Accounts/<Token>/Layout. */
	FString GetAccountLayoutDirectory(const FString& Token) const;
	bool CanWriteCharacter() const;
	/** Files may be written or deleted: a writable scope, and no session read-only scope. */
	bool CanPublishFiles() const { return bScopeWritable && !bSessionReadOnly; }
	/** Load the active GID's account default and character profile, and bump the generation. */
	/** Read the active profile's files. bSeed false: never seed the account default here. */
	void LoadActiveProfile(bool bSeed = true);

	FString Root;
	FString AccountToken;
	/** SetCharacterName's name for the active character (cleared by Deactivate). */
	FString CharacterName;
	/** The activating scope's diagnostic (a read-only scope's reason), for a reload. */
	FString ScopeDiagnostic;
	bool bScopeWritable = false;
	bool bSessionReadOnly = false;
	uint32 ActiveGid = 0u;
	int32 Generation = 0;

	bool bHasAccountDefault = false;
	FAcLayoutDocument AccountDefault;
	bool bHasCharacter = false;
	FAcLayoutDocument Character;

	/** The Edit HUD session (BeginEditSession), and what it found: Cancel puts it all back. */
	bool bEditSession = false;
	bool bSessionHadCharacter = false;
	/** A change was made since BeginEditSession (HasEditSessionChanges). */
	bool bSessionChanged = false;
	FAcLayoutDocument SessionCharacter;
	bool bSessionPendingWrite = false;
	uint32 SessionPendingGid = 0u;
	double SessionPendingDeadline = 0.0;

	bool bPendingWrite = false;
	uint32 PendingGid = 0u;
	double PendingDeadline = 0.0;
	/** Failed attempts at the pending write; the first failure of a streak is logged. */
	int32 WriteFailureStreak = 0;
	TSet<FString> PresentedIds;
	FString Diagnostic;
};

/** The one-way [Mattekar.HudLayout] -> v1 seed conversion (AcLayoutProfileMigration.cpp). */
namespace AcLayoutProfileMigration
{
	inline constexpr const TCHAR* HudLayoutSection = TEXT("Mattekar.HudLayout");

	/**
	 * Pure: the V2 anchor, size and Chat.Combat detached keys of Config's [Mattekar.HudLayout]
	 * as a v1 document. V1 ".Position" keys and anything else are dropped and counted.
	 */
	ACBRIDGE_API FAcLayoutDocument ConvertHudLayoutSection(const FConfigFile& Config,
		int32& OutDroppedPositionKeys, int32& OutDroppedOtherKeys);

	/**
	 * Convert Config's [Mattekar.HudLayout] into the seed at SeedPath (unless a seed already
	 * exists) and remove the section. True when Config changed and must be flushed. A seed that
	 * cannot be written leaves the section in place, to retry next launch.
	 */
	ACBRIDGE_API bool MigrateUserConfig(FConfigFile& Config, const FString& SeedPath, FString& OutLog);
}
