#pragma once

#include "AcActionBarSpellDrop.h"
#include "AcLayoutProfileStore.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Kit/AcUiTabGroupDrag.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcSpellBarWindows.generated.h"

class UAcActionBarDomain;
struct FAcUiActionBarState;
struct FAcUiActionBarTab;
class UAcActionBarWidget;
class UAcUiWindowManager;
class UWorld;

/**
 * #2590: one retail spell tab in the split arrangement, in the kit's tab-group form (AcUiTabGroups): Id is the tab's
 * number as the profile writes it ("1"-"8"), Window the window it sits in (empty: the spell bar itself, or a window's
 * main tab; else that window's main tab's Id).
 */
struct FAcSpellBarTabRef
{
	FString Id;
	FString Window;
};

/**
 * #2590 (ADR 0010: a sub-service of UAcActionBarDomain, so the spell-favorite channel keeps one owner): the split
 * spell bar. In Split mode (the character's `spellBarMode`) the eight retail spell tabs are arranged into windows as
 * Chat's tabs are (the kit's tab groups): the spell bar (`ActionBar`, the primary window, which keeps the combat pane)
 * and windows `ActionBar.<n>` (n: its main tab), shown only in magic stance. Each window shows one of its tabs, chosen
 * here (session only); retail's open tab is only the cursor the bar's requests act on.
 *
 * Owns the arrangement (read from and recorded to the profile's `spellTabs` and the windows' `detached` entries), the
 * extra windows, a tab's drag between them (the kit's FAcUiTabGroupDrag), and the Split dispatch: a cast, selection or
 * removal on a tab that is not retail's open tab is sequenced as a tab switch (v116) and, once that answered and the
 * bar shows the tab open, the request itself, failing closed when the open tab moved meanwhile; a place, or a move
 * between tabs, is one PLACE_IN_TAB (v133) on any tab. Single mode never reaches any of it but a slot key's cast
 * (PR6: CastSlotKey), the one sequence it runs.
 */
UCLASS()
class ACBRIDGE_API UAcSpellBarWindows final : public UObject
{
	GENERATED_BODY()
	/** The service as the kit's tab drag sees it (AcSpellBarWindows.cpp). */
	friend class FAcSpellBarTabGroupOwner;

public:
	void Bind(UAcActionBarDomain& InDomain);
	/** Tests: no bridge subsystem, so windows are made in World and presented and recorded through WindowManager. */
	void BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager);

	//~ The domain's tick
	/** Run the dispatch's next step once the request before it settled. */
	void TickDispatch(double Now);
	/** Follow the character's mode and arrangement; make the split windows while the spell bar shows (bShowSpell). */
	void TickWindows(bool bShowSpell);
	void RefreshSpellIcons();
	/** PR6: every split window shows the keys bound now (the domain's ApplyKeyLabels). */
	void RefreshKeyLabels();
	/** Close every split window, end a drag and drop the dispatch (the bar is torn down, or the bridge is lost). */
	void Teardown();

	//~ The arrangement
	/** The character is in Split mode (read each tick from the layout profile). */
	bool IsSplit() const { return bSplit; }
	/** "1"-"8" for retail tab 0-7 (empty outside), and back (INDEX_NONE for no such tab). */
	static FString TabId(int32 Tab);
	static int32 TabIndex(const FString& Id);
	/** `ActionBar.<n>`: the window whose main tab is Id. */
	static FName WindowPanelId(const FString& MainTabId);
	/** The tabs of the window WindowKey (empty: the spell bar's), in strip order, as retail tab indices / ids. */
	TArray<int32> GetWindowTabs(const FString& WindowKey) const;
	TArray<FString> GetWindowTabIds(const FString& WindowKey) const;
	/** The window retail tab Tab sits in: empty for the spell bar, else its main tab's id. */
	FString GetTabWindow(int32 Tab) const;
	/** The split windows' main tabs (not the spell bar's), in list order. */
	TArray<FString> GetWindowKeys() const;
	/** The retail tab the window WindowKey shows (INDEX_NONE for no such window). */
	int32 GetShownTab(const FString& WindowKey) const;
	/** The window WindowKey shows Tab, one of its own (the strip's click); false if it is not. */
	bool ShowTab(const FString& WindowKey, int32 Tab);
	/** Step the window's shown tab through its strip, wrapping as retail's tab keys do. */
	bool StepShownTab(const FString& WindowKey, EAcSpellTabStep Step);
	/** The window WindowKey (empty: the domain's spell bar), or null. */
	UAcActionBarWidget* FindWindow(const FString& WindowKey) const;
	/** Why Tab cannot become a window of its own, player-facing, or empty when it can. */
	FText WhyCannotDetachTab(int32 Tab) const;
	/**
	 * Tab goes to the window WindowKey (empty: the spell bar) into its strip's gap StripGap, else after its tabs. A
	 * window whose main tab changes passes its place and size to the tab now first. False if nothing changes or the spell
	 * bar would be left without a tab.
	 */
	bool MoveTabToWindow(int32 Tab, const FString& WindowKey, int32 StripGap = INDEX_NONE);
	/** Every tab of the window MainTabId goes, in order, into WindowKey's strip gap StripGap; its window closes. */
	bool MergeWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap = INDEX_NONE);
	/** Tab becomes a window of its own: at ScreenPosition, else (the tab menu) just above the window it leaves. */
	bool DetachTab(int32 Tab, const FVector2D* ScreenPosition);
	/** Tab returns to the spell bar, after its tabs. */
	bool ReturnTab(int32 Tab) { return MoveTabToWindow(Tab, FString()); }

	//~ A tab's drag (the kit's FAcUiTabGroupDrag): a tab dragged off every strip becomes a window of its own, onto a
	//~ strip it docks there; a split window's main tab moves its window (and merges it into a strip it is dropped on).
	//~ The spell bar's own first tab drags alone: the bar is a HUD element placed in Edit HUD.
	void BeginTabDrag(UAcActionBarWidget& Source, int32 Tab, const FVector2D& PressPosition);
	void UpdateTabDrag(const FVector2D& ScreenPosition);
	bool EndTabDrag(const FVector2D& ScreenPosition);
	void CancelTabDrag();
	bool IsTabDragActive() const { return TabDrag.IsActive(); }
	/** The window following the drag, or null (tests). */
	UAcActionBarWidget* GetTabDragPreview() const;

	//~ Split dispatch: each queues the tab switch it needs first (nothing while Tab is already open). False when
	//~ nothing was queued: not in Split mode, another sequence still running, or no such tab.
	/** Cast SpellId from Tab as a favorite (v34), as a slot's double-click or key does. */
	bool CastOnTab(int32 Tab, int64 SpellId);
	/** Select SpellId on Tab, as a slot's click does. */
	bool SelectOnTab(int32 Tab, int64 SpellId);
	/** #3209: make the endowment Tab's selection, as a click on its slot does. */
	bool SelectEndowmentOnTab(int32 Tab);
	/**
	 * Insert SpellId before Position of Tab (a spell the tab holds moves there): one PLACE_IN_TAB, no tab switch (v133).
	 * Cells (PR5; empty: none) are the tab's cells the drop makes, shown while the request waits and kept once APPLIED.
	 */
	bool PlaceOnTab(int32 Tab, int64 SpellId, int32 Position, TArray<int32> Cells = TArray<int32>());
	/** Append SpellId to Tab without opening it (v119; a PLACE at its end when it is the open tab). */
	bool AppendToTab(int32 Tab, int64 SpellId);
	/** Take SpellId off Tab (a spell dragged off its window). */
	bool RemoveFromTab(int32 Tab, int64 SpellId);
	/**
	 * A spell moves from FromTab to ToTab (another window's tab): placed there before Position (INDEX_NONE: appended) and
	 * taken off FromTab by one PLACE_IN_TAB request with FromTab as its source (v133): the bridge removes and places in
	 * one client frame, or refuses before either, so the spell never ends on both tabs or on neither.
	 */
	bool MoveSpellBetweenTabs(int32 FromTab, int32 ToTab, int64 SpellId, int32 Position,
		TArray<int32> Cells = TArray<int32>());
	/**
	 * #2590 PR6: a slot key (`spell_bar.<Tab+1>.<Slot+1>`) casts the spell in that slot of Tab: in Split mode its cell
	 * (a gap, or a cell past the last spell, casts nothing), in Single mode its Slot-th spell; through the tab switch
	 * when Tab is not retail's open tab (in Single mode the bar then shows it, as the tab keys do). False when nothing
	 * was cast or queued.
	 */
	bool CastSlotKey(int32 Tab, int32 Slot);
	/**
	 * #2590 PR6 (the user's decision): the window the spell-selection keys and the cast-selected key act on, the one last
	 * cast from or clicked (a slot, an arrow, a tab), by its key: empty for the spell bar, which it is in Single mode and
	 * when that window has gone.
	 */
	FString GetLastUsedWindow() const;
	/** The window WindowKey was used (a click on it, or a cast from one of its tabs). */
	void NoteWindowUsed(const FString& WindowKey) { LastUsedWindow = WindowKey; }
	/** A sequence is still running (its steps wait for the request before them). */
	bool IsDispatchPending() const { return !Steps.IsEmpty(); }
	/** The last switch-then-cast: milliseconds from the request to the cast leaving (negative: none yet). */
	double GetLastCastLatencyMs() const { return LastCastLatencyMs; }

	//~ #2590 PR5: gaps (AcSpellBarGaps.cpp). Each tab's cells (AcSpellBarCells: spell ids in fill order, 0 a gap), kept
	//~ in the profile's `spellTabs[].cells` while the tab has a gap, and reconciled with the server's order whenever that
	//~ changes (a spell removed elsewhere leaves a gap). Split mode only.
	/**
	 * The cells a window shows for Tab: its cells (or a drop's, while its request waits) merged with ServerTab's spells
	 * as the bar holds them now. False (no cells: the dense bar) outside Split mode, or when the tab's spells are not all
	 * shown or an id is past the profile's range.
	 */
	bool GetTabCells(int32 Tab, const FAcUiActionBarTab& ServerTab, TArray<int32>& OutCells) const;
	/** Follow the bar: a tab whose server order changed has its cells merged with it, and recorded when that changed. */
	void ReconcileCells(const FAcUiActionBarState& Bar);
	/** A drop that keeps the server's order (a slide into a gap): Tab's cells are Cells now, recorded; nothing is sent. */
	bool SetTabCells(int32 Tab, TArray<int32> Cells);
	/**
	 * An order asked of the native session, which answers only through the bar: Tab's cells are Cells once the bar shows
	 * the order they say, and dropped when it does not in time.
	 */
	void ExpectTabCells(int32 Tab, TArray<int32> Cells);
	/** An order asked for is not on the bar yet, nor given up. */
	bool AwaitsCells() const { return PendingCellsTab != INDEX_NONE; }
	/** The tab whose drop's cells wait for its request (INDEX_NONE: none). */
	int32 GetPendingCellsTab() const { return PendingCellsTab; }

private:
	enum class EStep : uint8
	{
		SelectTab,
		Remove,
		Append,
		/** v133 PLACE_IN_TAB on Tab (open or not, no switch), out of SourceTab when it is set. */
		PlaceInTab,
		Cast,
		Select,
		/** #3209: the endowment becomes the open tab's selection. */
		SelectEndowment,
	};
	struct FStep
	{
		EStep Kind = EStep::SelectTab;
		int32 Tab = INDEX_NONE;
		int64 SpellId = 0;
		int32 Position = 0;
		/** PlaceInTab: the tab the spell moves out of (INDEX_NONE: none). */
		int32 SourceTab = INDEX_NONE;
	};

	UAcUiWindowManager* GetWindowManager() const;
	UWorld* GetWidgetWorld() const;
	bool ReadSplitMode() const;
	/** Read the arrangement from the profile (docs/ui/layout-profile-format.md "Spell bar mode and tabs"). */
	void SyncFromProfile();
	/** Chat's rule: a tab naming an earlier main tab is docked there; one with no `window` and a detached entry is a main. */
	void ResolveTabWindows(const TSet<FString>& DetachedEntries);
	/** Each window shows one of its own tabs: the one it showed, else its first. */
	void NormalizeShownTabs();
	/** Back to Single: the windows close; the arrangement stays in the profile, unused. */
	void LeaveSplit();
	/** The tabs, each tab's `Window` its window's key (a main tab's is its own id). */
	TArray<FAcSpellBarTabRef> GetTabsByWindow() const;
	/** THE one place an edit that moves tabs between windows lands (Chat's CommitArrangement, on the kit's arithmetic). */
	bool CommitArrangement(TArray<FAcSpellBarTabRef> Next, UAcActionBarWidget* Adopt = nullptr);
	FAcLayoutEntry CaptureWindowPlacement(const FString& MainTabId) const;
	bool DetachTabInto(int32 Tab, const FVector2D* ScreenPosition, UAcActionBarWidget* Adopt);
	void RecordTabs() const;
	UAcActionBarWidget* CreateWindow(const FString& MainTabId);
	void EnsureWindows();
	void CloseWindow(const FString& MainTabId);
	/** Every window shows its strip and tab again. */
	void NotifyWindows();

	/**
	 * Queue Kind on Tab (after the tab switch it needs) and start it now when nothing waits. Split mode only, unless
	 * bSingleMode (PR6: a slot key's cast in Single mode, the one sequence Single mode runs).
	 */
	bool Enqueue(EStep Kind, int32 Tab, int64 SpellId, int32 Position, bool bSingleMode = false);
	/** The queued sequence starts (its latency is measured from here), its first steps now when nothing waits. */
	void StartDispatch();
	/** One step: true when it finished and the next may run now. */
	bool AdvanceStep(double Now);
	/** The sequence ends here: nothing more is sent. Text (when not empty) says why, centre-screen. */
	void FailDispatch(const FText& Text);

	/** PR5: the cells the profile held (SyncFromProfile), each tab's cells as read; the server orders are read again. */
	void ReadCellsFromProfile();
	/** A drop's cells wait for its request on Tab; APPLIED keeps them, anything else drops them. */
	void SetPendingCells(int32 Tab, TArray<int32> Cells);
	void SettlePendingCells(int32 Tab, bool bApplied);
	/** Each tab's cells into ProfileTabs (only while it has a gap) and, when that changed, the profile. */
	void RecordCells();

	UPROPERTY(Transient) TObjectPtr<UAcActionBarDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWorld> TestWorld = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowManager> TestWindowManager = nullptr;
	/** The split windows, by main tab id. */
	UPROPERTY(Transient) TMap<FString, TObjectPtr<UAcActionBarWidget>> Windows;
	/** A tab's drag, its following window kept alive through it. */
	UPROPERTY(Transient) FAcUiTabGroupDrag TabDrag;

	bool bSplit = false;
	bool bShowSpell = false;
	int32 LastLayoutGeneration = INDEX_NONE;
	/** The eight tabs in strip order; a tab's Window is its window's main tab when docked to one, else empty. */
	TArray<FAcSpellBarTabRef> Tabs;
	/** The split windows' main tabs. */
	TSet<FString> Mains;
	/** Each window's shown tab id, by window key (empty: the spell bar). Session only. */
	TMap<FString, FString> ShownTabs;
	/** Each tab as the profile last held it (its `cells` and unknown fields are written back unchanged). */
	TMap<FString, FAcLayoutSpellTab> ProfileTabs;
	/** A new window's first placement (its drop, or above the window it left). */
	TMap<FString, FVector2D> PendingPlacements;

	TArray<FStep> Steps;
	/** The request a step sent and waits on (0: none). */
	uint32 SentSeq = 0u;
	/** The open tab before the last switch, and when it settled (a step waits there for the bar to show the tab). */
	int32 TabBeforeSwitch = INDEX_NONE;
	double SwitchSettledAt = 0.0;
	/** When the running sequence started (its cast's latency), and the last one measured. */
	double SequenceStartedAt = 0.0;
	bool bSequenceSwitched = false;
	/** The mode the running sequence started in: it ends, unsent, once the character's mode is another. */
	bool bSequenceSplit = false;
	double LastCastLatencyMs = -1.0;
	/** PR6: the window last cast from or clicked (empty: the spell bar). Session only. */
	FString LastUsedWindow;

	/** PR5: each retail tab's cells as last reconciled (by tab index), and the server order each was reconciled with. */
	TMap<int32, TArray<int32>> TabCells;
	TMap<int32, TArray<int32>> SeenOrders;
	/** A drop's cells waiting for its request, and their tab (INDEX_NONE: none). */
	int32 PendingCellsTab = INDEX_NONE;
	TArray<int32> PendingCells;
	/** ExpectTabCells: when they are dropped (0: they wait for a request's answer). */
	double ExpectedCellsUntil = 0.0;
};
