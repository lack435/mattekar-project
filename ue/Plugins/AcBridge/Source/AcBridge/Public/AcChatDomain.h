#pragma once

#include "CoreMinimal.h"
#include "AcBackgroundSave.h"
#include "AcChatColors.h"
#include "AcChatCombatOptions.h"
#include "AcChatHistory.h"
#include "AcChatLogFile.h"
#include "AcChatScript.h"
#include "AcChatTabs.h"
#include "AcDomain.h"
#include "AcOriginalViewTextRun.h"
#include "AcRetailUserPreferences.h"
#include "AcUiChatTypes.h"
#include "AcUiModel.h"
#include "Kit/AcUiTabGroupDrag.h"
#include "Templates/SubclassOf.h"
#include "InputCoreTypes.h"
#include "AcChatDomain.generated.h"

class FConfigFile;
class IInputProcessor;
struct FKeyEvent;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcChatSettingsWidget;
class UAcChatWidget;
class UAcNotificationsDomain;
class UAcUiChat;
class UAcUiWindowManager;
class FAcChatTabGroupOwner;
struct AcRetailChatSnapshot;
struct FAcUiChatFileRequest;
class FAcBridgeReader;

/** A line added to the chat log (after it is in the log, and counted unread). */
DECLARE_MULTICAST_DELEGATE_OneParam(FAcOnChatLogLine, const FAcChatLogLine&);
/** The tabs, their order, names, filters, selection or detached state changed. */
DECLARE_MULTICAST_DELEGATE(FAcOnChatTabsChanged);
/** A kind's colour changed (the player's own, or back to its theme colour). */
DECLARE_MULTICAST_DELEGATE(FAcOnChatColorsChanged);

/**
 * Chat (ADR 0046 P3): the chat log, the tabs and the chat windows. The tabs are the layout profile's
 * `Chat` tab list (else AcChatTabs::Defaults()), followed on every profile generation. Every chat
 * window is a group of tabs whose first tab is its main tab (P3-27c): the Chat window's, and one window
 * per detached tab (its `Chat.<id>` entry is detached) with the tabs docked to it (their `window` names
 * it). The player's edits (add, rename, remove, move, filters, pop out, dock, return) are recorded through
 * the window manager, which records nothing while a tooling op runs, so an ac_ui edit lasts the session
 * only. The Chat window always keeps one tab.
 */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcChatDomain : public UAcDomain
{
	GENERATED_BODY()
	/** The domain as the kit's tab drag sees it (AcChatDomainGroups.cpp). */
	friend class FAcChatTabGroupOwner;

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	bool IsChatPresent() const { return MainChatWidget != nullptr; }
	/** The default Combat tab is its own window (Chat.Combat is presented). */
	bool IsCombatWindowPresent() const { return DetachedWindows.Contains(AcChatTabs::CombatTabId); }
	FString GetResolvedChatClassPath() const;
	bool ConsumeInputAction(FName ActionId);
	/** Chat catalog chords run before Slate text navigation, including the entry's second toggle. */
	bool HandleChatActionKeyDown(const FKeyEvent& Event);
	/** End a catalog key press, so only repeats of a claimed down are consumed. */
	void HandleChatActionKeyUp(const FKeyEvent& Event);
	/**
	 * #8565: `ui.chat_window_toggle` (unbound by default): hide the Chat window, or show it again, as Edit HUD's "Show on
	 * the HUD" does, saved in the layout profile. Refused while Edit HUD is open (its session holds Chat's look until
	 * Done). Incoming lines still reach the log and RynthLink; Enter still opens the entry (UAcChatWidget::RevealForCompose).
	 */
	bool ToggleChatWindowShown();
	/**
	 * #10035: `ui.floating_chat.1`-`.4` in Remastered: show or hide chat window Number (the window holding the tab with
	 * that `floatingWindow`), saved as ToggleChatWindowShown saves; pop the tab out again when it is back on the Chat
	 * window; make the window when there is none (AddWindow). A refusal is said in chat. Refused with Edit HUD open, and
	 * under Original View, whose own floating windows take the keys. True: the key was used.
	 */
	bool ToggleNumberedWindow(int32 Number);
	/** Select the first attached tab that shows tells (else one that shows chat) and prefill a tell. */
	bool BeginTellRecipient(const FString& Recipient, bool bFromRetailLog = false);
	/**
	 * #8433: prefill a tell to a chat line's speaker. A nearby speaker that is not a player (an NPC) is selected too,
	 * as a tell to an NPC goes to the selected object by IID: ACE hears a tell by name only for a player.
	 */
	bool BeginTellSpeaker(const FString& Name, uint32 Iid);
	/** The Chat window's entry takes the keyboard, on a tab that has one; false when no tab does. */
	bool OpenEntryForGamepad();
	/** A tab on the Chat window's strip shows chat, so BeginTellRecipient has an entry to fill. */
	bool CanBeginTell() const { return !FindTellTab().IsEmpty(); }
	/**
	 * ADR 0046 P4-8: the speaker Iid of a chat line is in the world around the player (the object mirror
	 * shows them), so a Select from their name can reach them. False for 0.
	 */
	bool IsSpeakerNearby(uint32 Iid) const;
	/** Select the speaker Iid (the client's own selection); false (nothing sent) unless IsSpeakerNearby. */
	bool SelectSpeaker(uint32 Iid);
	/**
	 * A click on a chat link (#5489), for the Decal plugins that wrote it; false when nothing takes it. Coordinates
	 * that no plugin host takes open the Map there (#10473), so a click never does both.
	 */
	bool ClickLink(const FAcChatLink& Link);
	/** Tests: where a link's click goes, in place of the session (unset: the session again). */
	void SetLinkClickForTests(TFunction<bool(const FAcChatLink&)> Handler) { LinkClickForTests = MoveTemp(Handler); }
	/** Tests: whether a plugin host takes a click on coordinates (north-south, east-west), and the Map, in place of the game's. */
	void SetCoordinateClickForTests(TFunction<bool(double, double)> Handler, class UMattekarMapSubsystem* Map);
	/** Tests: who is nearby, in place of the object mirror (empty: the mirror again). */
	void SetNearbyForTesting(TFunction<bool(uint32)> InIsNearby) { NearbyForTesting = MoveTemp(InIsNearby); }
	/** Tests: mod chat command dispatcher when running without a live UAcBridgeSubsystem. */
	void SetModChatForTesting(UAcUiChat* InModChat) { TestModChat = InModChat; }
	UAcUiChat* GetModChatForTesting() const { return TestModChat; }
	/**
	 * ADR 0046 P3: every line Chat can show, fed by the model's chat, system and combat events in
	 * arrival order and cleared on bridge loss. The chat windows are views of it.
	 */
	const FAcChatLog& GetChatLog() const { return ChatLog; }
	/** Broadcast once per line added to the log. */
	FAcOnChatLogLine& OnChatLine() { return ChatLineAdded; }
	/** Follow Model's events into the log (Initialize binds the bridge's model; tests a bare one). */
	void BindUiModel(UAcUiModel* Model);
	/** Log Notifications' own lines as screen lines (Initialize binds the bridge's; tests a bare one). */
	void BindNotifications(UAcNotificationsDomain* Notifications);
	/** #10581: append a mod-attributed local line to Chat and Original View main chat (never sent to the server). */
	void AddModLocalLine(const FString& Line, EAcUiChatLineTone Tone);

	/**
	 * A key-down no other preprocessor claimed (the start-key watcher, review C9-3), pressed while the game viewport
	 * has the keyboard (no text field, the console closed, no modal, review panel or legacy view owning the keys),
	 * opens the Chat window's entry for a start action (#8569: ui.chat_start_slash, ui.chat_start_at; a Chat window
	 * showing a tab with no chat, Combat, shows its first tab that has chat first):
	 * - the key that types "/" or "@" on the player's keyboard layout, while that action is bound to its layout key
	 *   and the chord is bound exactly to no other action: the entry opens now and the key types the character there;
	 * - a key bound to the action: the entry opens when the key is released (HandleStartKeyUp), with the character
	 *   added, so a character the key itself types never lands there.
	 * Unbound, a start key reaches the game. True: claimed, the game never sees it (nor a held key's repeats).
	 */
	bool HandleStartKeyDown(const FKeyEvent& Event);
	/** The release of a bound start key (HandleStartKeyDown) opens the entry with its character. */
	void HandleStartKeyUp(const FKeyEvent& Event);
	/**
	 * Ctrl+C while a chat window has a log selection copies it (the start-key watcher sees it first), unless a
	 * text field with selected text has the keyboard (its own copy), a modal or the console owns the keys, or the
	 * chord is bound to an action. True: claimed, the game never sees it.
	 */
	bool HandleCopyKeyDown(const FKeyEvent& Event);
	/** A press outside the Original View talk menu and its popup dismisses it. */
	void DismissRetailTalkFocusOutside(const FVector2D& ScreenPosition);
	/** A selection started in Keep: every other chat window's selection goes (one selection at a time). */
	void ClearOtherLogSelections(const UAcChatWidget& Keep);
	/** The chat window holding a log selection, or null. */
	UAcChatWidget* FindLogSelectionWindow() const;
	bool IsChatEntryFocused() const;
	/** The chat window whose entry has the keyboard, or null. */
	UAcChatWidget* FindFocusedEntryWindow() const;

	//~ The entry's command history (review C9-5)
	/**
	 * The player sent Line from the entry, as typed: it joins the history (AcChatHistory's rules) and,
	 * when that changed it, is saved to the account's chat-history.json, except while tooling acts
	 * (FAcUiToolingLayoutScope), the layout session is read-only, or the account has no writable folder.
	 * A line sent while saving is blocked is recalled until the next saved line, which starts again from
	 * the file, so it never reaches the file.
	 * The file is written on a worker (#9446), one write at a time: the next line, an account switch and the domain's
	 * end wait for a write still running.
	 */
	void RecordSentChat(const FString& Line);
	/** Up (bOlder) or Down in the entry, whose text is Current: the text it shows next; false when it stays. */
	bool RecallChatHistory(bool bOlder, const FString& Current, FString& OutText);
	/** The entry was sent, cleared or left: the next Up starts from the newest line. */
	void EndChatHistoryRecall() { ChatHistory.EndRecall(); }
	const FAcChatHistory& GetChatHistory() const { return ChatHistory; }
	/** The account's chat-history.json, or empty while no writable account is active. */
	const FString& GetChatHistoryPath() const { return ChatHistoryPath; }

	//~ Tabs
	FAcOnChatTabsChanged& OnTabsChanged() { return TabsChanged; }
	const TArray<FAcLayoutChatTab>& GetTabs() const { return Tabs; }
	const FAcLayoutChatTab* FindTab(const FString& TabId) const;
	/**
	 * The window a tab sits in (P3-27c): empty for the Chat window, else the id of its window's main tab
	 * (the tab itself, for a main tab). Empty for an unknown tab.
	 */
	FString GetTabWindow(const FString& TabId) const;
	/** The tab is not on the Chat window's strip: a window's main tab, or docked to one. */
	bool IsTabDetached(const FString& TabId) const { return !GetTabWindow(TabId).IsEmpty(); }
	/** The tab is its window's first (its main tab): dragging it moves the window. */
	bool IsMainTab(const FString& TabId) const;
	/** The tabs of the window WindowKey (empty: the Chat window's; else a main tab's), in strip order. */
	TArray<FString> GetWindowTabIds(const FString& WindowKey) const;
	/** The tabs on the Chat window's strip, in strip order. */
	TArray<FString> GetAttachedTabIds() const { return GetWindowTabIds(FString()); }
	/** The tab the window WindowKey shows (session only), or empty for no such window. */
	FString GetShownTabId(const FString& WindowKey) const;
	/** The Chat window's shown tab. */
	FString GetSelectedTabId() const { return GetShownTabId(FString()); }
	/** Lines the tab would show since it was last looked at (a tab its window does not show). */
	int32 GetUnreadCount(const FString& TabId) const;
	/** A tell is among the tab's unread lines: its strip tab shows the alert mark until it is viewed. */
	bool HasTellAlert(const FString& TabId) const { return TellAlertTabIds.Contains(TabId); }
	/** `Chat.<id>`: the tab's own window's panel id. */
	static FName TabPanelId(const FString& TabId);

	/** Its window shows the tab. */
	void SelectTab(const FString& TabId);
	/** A new tab ("New tab", showing chat) after the others, selected; its id, or empty when refused. */
	FString AddTab();
	/**
	 * #10035: a new tab in a window of its own, beside the Chat window: number Number (0: the lowest free), named for it
	 * ("Window 2") and showing AcChatTabs::FiltersForWindow. The Chat window keeps the tab it shows. The tab's id, or
	 * empty when refused (WhyCannotAddTab).
	 */
	FString AddWindow(int32 Number = 0);
	/** The tab with this `floatingWindow` number, or null. */
	const FAcLayoutChatTab* FindNumberedTab(int32 Number) const;
	bool RenameTab(const FString& TabId, const FString& EnteredName);
	/** The tab goes; a main tab's window passes to its next tab (MoveTabToWindow's hand-over). */
	bool RemoveTab(const FString& TabId);
	/** Move the tab one place left (-1) or right (+1) on its window's strip. */
	bool MoveTab(const FString& TabId, int32 Direction);
	bool SetTabFilter(const FString& TabId, EAcChatKind Kind, bool bOn);
	/**
	 * #2621: the tab counts unread lines, or not (its count and tell mark go at once). Recorded as the
	 * player's choice; turned back on, it counts lines from then on. False if nothing changes.
	 */
	bool SetTabCountsUnread(const FString& TabId, bool bOn);
	/**
	 * #7805: the tab shows each line's local arrival time before it, or not, at once. Turned on, it stamps
	 * the lines that arrive from then on (the lines it already shows stay unstamped). False if nothing changes.
	 */
	bool SetTabShowsTimestamps(const FString& TabId, bool bOn);
	/**
	 * The tab becomes a window of its own: at ScreenPosition (a drag's drop) or, with none (the menu's
	 * Pop out), at its saved place (a main tab's window keeps that place for the tabs it leaves), else
	 * just above the window it leaves.
	 */
	bool DetachTab(const FString& TabId, const FVector2D* ScreenPosition);
	/**
	 * The tab goes to the window WindowKey (empty: the Chat window; else a window's main tab), into its
	 * strip's gap StripGap (0 before its first tab ... its tab count after the last: a drop at the insert
	 * bar), else at its place in the list. A window whose first tab changes keeps its place and size for
	 * the tab now first: that tab becomes its main tab and inherits its `Chat.<id>` placement. False if
	 * nothing changes or the Chat window would be left empty.
	 */
	bool MoveTabToWindow(const FString& TabId, const FString& WindowKey, int32 StripGap = INDEX_NONE);
	/** The tab returns to the Chat window (MoveTabToWindow to Chat's strip). */
	bool ReattachTab(const FString& TabId, int32 StripGap = INDEX_NONE) { return MoveTabToWindow(TabId, FString(), StripGap); }
	/** Move a tab into its own window strip's gap StripGap (a drop at the insert bar); false if it stays. */
	bool MoveTabToStripGap(const FString& TabId, int32 StripGap) { return MoveTabToWindow(TabId, GetTabWindow(TabId), StripGap); }
	/**
	 * Every tab of the window MainTabId goes, in its order, into the window WindowKey's strip gap StripGap
	 * (a main tab dropped on a strip), else to its places in the list; its window closes.
	 */
	bool MergeWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap = INDEX_NONE);
	/** The window MainTabId's close control: every tab of it returns to the Chat window. */
	bool ReturnWindow(const FString& MainTabId) { return MergeWindow(MainTabId, FString(), INDEX_NONE); }

	//~ A tab's drag (ADR 0046 P3-27c; the kit's FAcUiTabGroupDrag runs it): the tab's window follows the pointer;
	//~ over a chat window's strip the insert bar shows where it lands instead. A main tab's drag moves its whole window.
	/**
	 * Source's tab TabId was grabbed at PressPosition (absolute) and moved the drag distance. Until the
	 * drag ends, the tab list does not change under it: an edit, a profile push or a teardown cancels it.
	 * A main tab (its window's first) moves its window; any other tab drags alone.
	 */
	void BeginTabDrag(UAcChatWidget& Source, const FString& TabId, const FVector2D& PressPosition);
	/**
	 * The pointer moved to ScreenPosition. A tab dragged alone: over any chat window's strip its insert bar
	 * shows the gap (none at the dragged tab's own two gaps, where a drop changes nothing) and the tab's
	 * window hides; off every strip, a tab that may pop out shows its window with the tab under the
	 * pointer (a new window, placed but recorded nowhere, over every other window). A main tab: its window
	 * follows with the tab under the pointer (unrecorded, over every window); over another window's strip
	 * that window hides and the bar shows where the whole group lands (never for the Chat window's).
	 */
	void UpdateTabDrag(const FVector2D& ScreenPosition);
	/**
	 * Released at ScreenPosition. A tab dragged alone: on a strip it lands in the gap (docks, or moves
	 * there on its own strip); off every strip it becomes a window of its own where its window was shown.
	 * A main tab: on another window's strip its whole window merges there; else its window stays where it
	 * was shown. The player's result is recorded. True if anything changed.
	 */
	bool EndTabDrag(const FVector2D& ScreenPosition);
	/** The drag ends with nothing changed: the tab's window goes, a moved window goes back, nothing is recorded. */
	void CancelTabDrag();
	bool IsTabDragActive() const { return TabDrag.IsActive(); }
	/** The window following the drag, or null (tests). */
	UAcChatWidget* GetTabDragPreview() const;

	/** Why the edit is refused, player-facing, or empty when it is allowed. */
	FText WhyCannotAddTab() const;
	FText WhyCannotRemoveTab(const FString& TabId) const;
	FText WhyCannotDetachTab(const FString& TabId) const;

	UAcChatWidget* GetPrimaryWindow() const { return MainChatWidget; }
	/** The detached window showing TabId (its main tab's window), or null. */
	UAcChatWidget* FindTabWindow(const FString& TabId) const;
	/** The window WindowKey (empty: the Chat window), or null. */
	UAcChatWidget* FindWindow(const FString& WindowKey) const;
	/** #10364: some chat window shows Line, the log's newest, to the player now. */
	bool IsNewestLineInView(const FAcChatLogLine& Line) const;

	//~ Chat colours and Chat Settings (ADR 0046 P3-27c; AcChatDomainColors.cpp)
	/**
	 * The colour a line of Kind (with retail's ChatType, -1 for none) is drawn in: the player's colour
	 * for its kind, in both contrasts, else its theme token's (AcChatColors::TokenFor) for the contrast.
	 */
	FLinearColor GetLineColor(EAcChatKind Kind, int32 ChatType, bool bHighContrast) const;
	/** The player's colour for Kind, or null (its theme colour). */
	const FColor* FindKindColor(EAcChatKind Kind) const { return ColorOverrides.Find(Kind); }
	/** Any kind has the player's own colour. */
	bool HasKindColors() const { return !ColorOverrides.IsEmpty(); }
	/** Kind has a displayed or saved override that the player's Reset can clear. */
	bool HasKindColorToReset(EAcChatKind Kind) const;
	/** Any kind has a displayed or saved override that the player's Reset all can clear. */
	bool HasKindColorsToReset() const;
	/**
	 * Kind's lines take Color (the System messages colour covers every system sub-colour) now, in every
	 * chat window. With bCommit (a press's end, Enter) this kind is saved with the player's other UI
	 * settings, except while tooling acts (FAcUiToolingLayoutScope) or the layout session is read-only:
	 * then they last the session. Without it (a drag under way) they only show. False when Kind already
	 * had Color.
	 */
	bool SetKindColor(EAcChatKind Kind, const FColor& Color, bool bCommit = true);
	/** Kind back to its theme colour, saved as SetKindColor saves. */
	bool ResetKindColor(EAcChatKind Kind);
	/** Every kind back to its theme colour, saved as SetKindColor saves. */
	bool ResetAllKindColors();
	/** Tooling: read the saved colours and combat options again, dropping any this session changed without saving. */
	void RestoreSavedKindColors();
	/** Chat Settings' combat options (#2114): which combat records on the character Chat leaves out. */
	const FAcChatCombatOptions& GetCombatOptions() const { return CombatOptions; }
	/**
	 * Chat leaves out what Options hide from the next combat record on (lines already in the log stay),
	 * saved as SetKindColor saves. False when nothing changed.
	 */
	bool SetCombatOptions(const FAcChatCombatOptions& Options);
	FAcOnChatColorsChanged& OnChatColorsChanged() { return ChatColorsChanged; }
	/** Open Chat Settings (panel id ChatSettings), showing Kind's colour when one is given. */
	bool OpenChatSettings(const EAcChatKind* Kind = nullptr);
	void CloseChatSettings();
	bool IsChatSettingsOpen() const;
	/** The Chat Settings window, once it has been opened. */
	UAcChatSettingsWidget* GetChatSettingsWindow() const { return SettingsWindow; }
	/** Register Chat Settings' open, close and toggle with the window manager (Initialize; tests). */
	void RegisterChatSettingsHooks(UAcUiWindowManager& WindowManager);
	/**
	 * Tests: the colours are read from File now, and saved to it instead of MattekarUser.ini (null: saved
	 * nowhere). Without it and without a bridge subsystem the domain saves nothing.
	 */
	void SetColorConfigForTesting(FConfigFile* File);

	/**
	 * Tests: the domain has no bridge subsystem, so it creates its windows in World, presents them
	 * through WindowManager and records its edits there.
	 */
	void BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager);
	/** Tests: create the windows now, as the in-world tick does. */
	void EnsureWindowsForTesting() { EnsureWindows(); }
	/**
	 * Tooling (ac_ui chat op=sample_lines): add a line to this session's log as if the game had shown it,
	 * counted and shown as any line. Nothing reaches the game, and the log is not kept.
	 */
	void AddToolingLine(EAcChatKind Kind, int32 ChatType, FString Line);
	/** Tooling: as AddToolingLine, a chat record as the model delivers one (its speaker's name acts, P4-8). */
	void AddToolingChat(const FAcUiChatMessage& Message);
	/** A native chat command whose work is a file: /loadfile runs a chat script (#5983), /log (#5984). */
	void HandleChatFileRequest(const FAcUiChatFileRequest& Request);
	/**
	 * `/log` (#5984; re/wire/ui-chat.md, "Logging chat to a file"): an empty Argument stops copying chat to a file, any
	 * other starts appending it to the named file, a relative name in the installed client's folder as on stock.
	 */
	void HandleLogCommand(const FString& Argument);
	/** Tests: take Folder as the installed client's folder for /log's names. */
	void SetLogFolderForTesting(const FString& Folder) { LogFolderForTesting = Folder; }
	/**
	 * #8743, #8790: a line the client writes itself (Find Target's alert), never sent: a game line of type 0 (green),
	 * shown only in the tab ResolveNoticeTab(TabId) names, whatever its filters say, and in retail's main chat window.
	 */
	void PostTabNotice(const FString& Text, const FString& TabId);
	/** Main Chat: the Chat window's main tab (the first on its strip), or empty with no tabs. */
	FString GetMainChatTabId() const;
	/**
	 * Where a notice for TabId goes: that tab while it exists and its window is shown, else Main Chat (an empty TabId
	 * is Main Chat).
	 */
	FString ResolveNoticeTab(const FString& TabId) const;

private:
	friend class UAcChatWidget;
	friend class FAcChatEntryToggleTest;
	friend class FAcChatHistoryTest;
	friend class FAcChatStartKeyActionsTest;
	friend struct FAcChatRetailTestAccess;
	const TArray<FAcOriginalViewTextRun>* FindRetailHistory(int32 FloatingIndex) const;
	bool IsRetailLineAfterHistory(const FAcChatLogLine& Line) const;
	bool IsRetailLineVisible(const FAcChatLogLine& Line, int32 FloatingIndex) const;
	TArray<FAcChatLogLine> SelectChatLines(const FString& TabId, TConstArrayView<FString> Filters) const;
	/** #7805: end the Remastered log selection of every chat window showing TabId (null: every window). */
	void ClearLogSelections(const FString* TabId);
	void ClearChatView(const FString& TabId, TOptional<int32> RetailWindowIndex, bool bAll);
	void AddLocalCommandText(const FString& Text, int32 FloatingIndex, const FString& TabId);
	/** The attached tab a tell shows in: the first that shows tells, else one that shows chat; empty for none. */
	FString FindTellTab() const;
	UFUNCTION() void HandleChatMessage(const FAcUiChatMessage& Message);
	UFUNCTION() void HandleSystemMessage(const FAcUiSystemMessage& Message);
	UFUNCTION() void HandleCombatHit(const FAcUiCombatHit& Hit);
	void HandleNotificationPosted(const FText& Text);
	/** Run the chat script's next line, if one waits (AcChatDomainScripts.cpp). */
	void TickChatScript(bool bInWorld);
	/** /loadfile <Name>: retail's DoLoadFile. */
	void StartChatScript(const FString& Name);
	/** Count the newest line unread where it belongs, then tell the windows. */
	void AnnounceNewestLine(TOptional<uint32> RetailSequence = {}, TOptional<uint8> RetailRoutes = {});
	/** Copy a line just shown to the /log file, as retail's scroll writes what it prints (AcChatDomainLogFile.cpp). */
	void WriteToLogFile(const FAcChatLogLine& Line);
	/** Close the /log file; with bAnnounce its closing line shows in chat (and is the file's last), else it is only written. */
	void CloseLogFile(bool bAnnounce);
	/** A /log notice: a game line of type 0, shown and (while a file is open) written. */
	void PostLogNotice(const FString& Text);
	void TickRetailHistory(const FAcFrameContextV2& Ctx, bool bHosted);
	void ApplyRetailHistory(const AcRetailChatSnapshot& Snapshot);
	void ResetRetailHistory();
	TOptional<uint8> ResolveRetailWindowRoutes(const FAcBridgeReader& Reader, int32 TextType);
	static TOptional<uint8> ResolveDecalChatTarget(uint32 Target);
	UAcUiWindowManager* GetWindowManager() const;
	UWorld* GetWidgetWorld() const;
	void EnsureWindows();
	void EnsureChat();
	void EnsureTabWindow(const FString& TabId);
	void CloseTabWindow(const FString& TabId);
	void TeardownChat();
	UAcChatWidget* CreateChatWindow(FName PanelId, bool bPrimary, const FString& TabId);
	/**
	 * DetachTab, with Adopt (a drag's window) as the tab's window when given; ScreenPosition is then
	 * the release point, and the window stays where it followed it to.
	 */
	bool DetachTabInto(const FString& TabId, const FVector2D* ScreenPosition, UAcChatWidget* Adopt);
	/** The tabs, each tab's `Window` its window's key (a main tab's is its own id; Chat's is empty). */
	TArray<FAcLayoutChatTab> GetTabsByWindow() const;
	/**
	 * THE one place a tab edit that moves tabs between windows lands (P3-27c). Next is the tab list in its
	 * new order, each tab's `Window` the key of the window it goes to AS IT WAS before the edit (empty:
	 * Chat's; a main tab's id: that window, even if that tab left it), or GAcChatNewWindowKey for the one
	 * new window, which Adopt (a drag's window) becomes when given. Each window's first tab in the list is
	 * its main tab: a window whose main tab changes keeps its window for the new one, whose `Chat.<id>`
	 * inherits the old one's anchor and size; a main tab no longer one is recorded not detached. Records
	 * the list (the player's edit), opens and closes the windows, and tells them. False, changing nothing,
	 * when nothing moved or the Chat window would be empty.
	 */
	bool CommitArrangement(TArray<FAcLayoutChatTab> Next, UAcChatWidget* Adopt = nullptr);
	/** The window MainTabId's placement now: its window's anchor and own size, else its saved entry's. */
	FAcLayoutEntry CaptureWindowPlacement(const FString& MainTabId) const;
	/** Read the tabs and each tab's detached state from the active layout profile. */
	void SyncTabsFromProfile();
	/**
	 * The tabs' windows as read (docs/ui/layout-profile-format.md "Chat tabs"): a tab whose `window`
	 * names an earlier main tab is docked there; a tab with no `window` whose Chat.<id> is detached
	 * (DetachedEntries) is a main tab; anything else, a dangling `window` included, is the Chat window's.
	 * The Chat window keeps a tab: the first tab stays on it when none would.
	 */
	void ResolveTabWindows(const TSet<FString>& DetachedEntries);
	/** The window manager pushed a profile generation: follow it now, in the same frame. */
	void HandleLayoutProfilePushed();
	/** Follow the active account's chat-history.json: a new account's (or none) is read now. */
	void SyncChatHistoryPath();
	/** Logs a history write that failed, once it is done; bWait waits for one still running. */
	void FinishChatHistorySave(bool bWait);
	/** Next's window numbers are not the ones the saved list reads back with (AcChatTabs::NumberWindows). */
	bool NeedsWindowNumbersSaved(const TArray<FAcLayoutChatTab>& Next, const TSet<FString>& Mains) const;
	/** An id no tab or saved entry uses, or empty when every try was taken. */
	FString MakeNewTabId() const;
	/**
	 * Where a window popped out of From's window goes with no place of its own (its top-left, absolute): just above that
	 * window at its left edge, or the nearest place in line with it that is on the screen and on no chat window: along
	 * that row, the rows above, its own row, then below.
	 * False before From's first layout.
	 */
	bool FindPopOutPlace(const FString& FromKey, FVector2D& OutPlace) const;
	/** Keep each window's shown tab one of its own; forget counts of gone or shown tabs. */
	void NormalizeSessionState();
	/** Record the tab list (the player's edit) and tell the windows. */
	void CommitTabs();
	int32 IndexOfTab(const FString& TabId) const;
	int32 CountAttachedTabs() const;
	/** The tab is the one its window shows. */
	bool IsShownTab(const FAcLayoutChatTab& Tab) const;
	TSubclassOf<UAcChatWidget> ResolveChatClass();
	/** The file the colours are read from and saved to: MattekarUser.ini, a test's, or none. */
	FConfigFile* GetColorConfig() const;
	/** Read the colours (with a warning per malformed key) and the combat options. */
	void LoadKindColors();
	/** Save the colours and the combat options, unless tooling acts or the session is read-only; then tell the windows. */
	void CommitKindColors();
	/** Tooling acts or the layout session is read-only: the Chat Settings and the chat history are not saved. */
	bool IsColorWriteBlocked() const;
	void CloseSettingsWindow();

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	// Native is the shipped layout so its tab strip, scroll region, and persisted resizing cannot be
	// bypassed by the legacy minimal widget tree. Projects may still configure a child class.
	TSoftClassPtr<UAcChatWidget> ChatWidgetClass;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatWidget> MainChatWidget;
	/** Each detached window, by its main tab's id. */
	UPROPERTY(Transient) TMap<FString, TObjectPtr<UAcChatWidget>> DetachedWindows;
	UPROPERTY(Transient) TSubclassOf<UAcChatWidget> ResolvedChatClass;
	UPROPERTY(Transient) TObjectPtr<UWorld> TestWorld = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowManager> TestWindowManager = nullptr;
	bool bChatClassResolved = false;
	/** The tabs; a tab's `Window` is its window's main tab id when docked to one, else empty. */
	TArray<FAcLayoutChatTab> Tabs;
	/** The detached windows' main tabs. */
	TSet<FString> DetachedTabIds;
	/** Each window's shown tab, by window key (empty: the Chat window). Session only. */
	TMap<FString, FString> ShownTabIds;
	TMap<FString, int32> UnreadCounts;
	/** Tabs with an unread tell (always a subset of UnreadCounts' tabs). */
	TSet<FString> TellAlertTabIds;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> BoundNotifications = nullptr;
	FDelegateHandle NotificationPostedHandle;
	/** A detached tab's first placement (its drop, or above the Chat window), for its window. */
	TMap<FString, FVector2D> PendingPlacements;
	/** A tab's drag (the kit's), its following window kept alive through it. */
	UPROPERTY(Transient) FAcUiTabGroupDrag TabDrag;
	/** The layout-profile generation the tabs were last read from. */
	int32 LastLayoutGeneration = INDEX_NONE;
	FDelegateHandle LayoutPushedHandle;
	FAcChatLog ChatLog;
	/** The running /loadfile scripts' lines (#5983). */
	FAcChatScript ChatScript;
	TMap<FString, uint64> ClearedTabSerials;
	/**
	 * #7805: a tab whose timestamps were turned on this session stamps lines from this Serial on (one read on
	 * with them on stamps every line it shows).
	 */
	TMap<FString, uint64> TimestampTabSerials;
	TMap<int32, uint64> ClearedRetailSerials;
	uint64 AllTabsClearedSerial = 0;
	FAcRetailPreferenceReader RetailFontPreferences;
	FString RetailLogFontFace;
	TMap<int32, TArray<FAcOriginalViewTextRun>> RetailHistory;
	uint32 RetailHistoryRequest = 0;
	uint32 RetailHistoryPlayer = 0;
	uint32 RetailHistoryEpoch = 0;
	uint32 RetailHistoryBridgeEpoch = 0;
	uint32 RetailHistoryNextEvent = 0;
	bool bReceivedRetailHistory = false;
	uint32 NativeChatFilterRevision = 0;
	uint32 NativeChatFilterPlayer = 0;
	TArray<TOptional<uint64>> NativeChatFilters;
	/** "/" and "@" open the entry (AcChatStartKeys), registered while the domain is. */
	TSharedPtr<IInputProcessor> StartKeyWatcher;
	TSet<FName> ClaimedChatActionKeys;
	/** #8569: a bound start key held down (HandleStartKeyDown), and the character its release types into the entry. */
	FKey PendingStartKey;
	TCHAR PendingStartCharacter = 0;
	/** Bring a tab that shows chat forward and open the entry for a start key, Character added when not 0. */
	bool OpenEntryForStart(TCHAR Character);
	/** Why a start key, pressed or released now, stays the game's (the keyboard is elsewhere); nullptr when chat may take it. */
	const TCHAR* FindStartKeyDeclineReason(const UAcBridgeInput& Input) const;
	FAcChatHistory ChatHistory;
	FString ChatHistoryPath;
	/** The write of the last sent line. */
	FAcBackgroundSave ChatHistorySave;
	/** Lines sent while saving was blocked are in ChatHistory: the next save reads the file again first. */
	bool bChatHistoryHasUnsavedLines = false;
	FAcOnChatLogLine ChatLineAdded;
	FAcOnChatTabsChanged TabsChanged;
	/** The player's own colours (MattekarUser.ini [Mattekar.ChatColors]). */
	FAcChatColorOverrides ColorOverrides;
	/** Colours as read or explicitly committed by the player; session overrides never enter a later save. */
	FAcChatColorOverrides SavedColorOverrides;
	/** Chat Settings' combat options (MattekarUser.ini [Mattekar.ChatCombat]). */
	FAcChatCombatOptions CombatOptions;
	/** The combat options as read or last saved by the player's own change: what a commit writes. */
	FAcChatCombatOptions SavedCombatOptions;
	FAcOnChatColorsChanged ChatColorsChanged;
	FConfigFile* TestColorConfig = nullptr;
	/** A colour shows that is not saved yet (a drag under way). */
	bool bColorsUnsaved = false;
	bool bUseTestColorConfig = false;
	UPROPERTY(Transient) TObjectPtr<UAcChatSettingsWidget> SettingsWindow = nullptr;
	TFunction<bool(uint32)> NearbyForTesting;
	TFunction<bool(const FAcChatLink&)> LinkClickForTests;
	TFunction<bool(double, double)> CoordinateClickForTests;
	UPROPERTY(Transient) TObjectPtr<UMattekarMapSubsystem> TestMap = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiChat> TestModChat = nullptr;
	/** The /log file and the name it was opened by (as the player typed it, with retail's ".txt"). */
	FAcChatLogFile LogFile;
	FString LogFileName;
	FString LogFolderForTesting;
};
