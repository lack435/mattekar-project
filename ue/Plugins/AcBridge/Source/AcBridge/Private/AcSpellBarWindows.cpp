#include "AcSpellBarWindows.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Kit/AcUiTabGroups.h"
#include "Kit/AcUiTabGroupWindow.h"

// #2590 PR3: the split spell bar's windows. Every spell tab sits in a window that is a group of tabs, as Chat's do (the
// kit's AcUiTabGroups arithmetic and FAcUiTabGroupDrag): the spell bar itself (the primary window, which keeps a tab
// and the combat pane) and windows `ActionBar.<n>` keyed by their main tab, shown only in magic stance. The dispatch
// that casts and edits on a tab that is not retail's open tab is AcSpellBarDispatch.cpp.

#define LOCTEXT_NAMESPACE "MattekarSpellBar"

/** CommitArrangement's key for the one new window an edit makes (never a tab id: ids are digits). */
static const TCHAR* const GAcSpellBarNewWindowKey = TEXT("+window");

/** The gap between a window's top and a tab moved to a new window above it (layout units, roughly). */
static constexpr float GAcSpellBarPopOutGap = 8.0f;

void UAcSpellBarWindows::Bind(UAcActionBarDomain& InDomain)
{
	Domain = &InDomain;
}

void UAcSpellBarWindows::BindForTesting(UWorld* World, UAcUiWindowManager* WindowManager)
{
	TestWorld = World;
	TestWindowManager = WindowManager;
}

UAcUiWindowManager* UAcSpellBarWindows::GetWindowManager() const
{
	if (UAcBridgeSubsystem* Subsystem = Domain != nullptr ? Domain->GetBridgeSubsystem() : nullptr)
	{
		return Subsystem->GetDomain<UAcUiWindowManager>();
	}
	return TestWindowManager;
}

UWorld* UAcSpellBarWindows::GetWidgetWorld() const
{
	UAcBridgeSubsystem* Subsystem = Domain != nullptr ? Domain->GetBridgeSubsystem() : nullptr;
	return Subsystem != nullptr ? Subsystem->GetWorld() : TestWorld.Get();
}

FString UAcSpellBarWindows::TabId(int32 Tab)
{
	return Tab >= 0 && Tab < AcLayoutProfileFormat::MaxSpellTabs ? FString::FromInt(Tab + 1) : FString();
}

int32 UAcSpellBarWindows::TabIndex(const FString& Id)
{
	// One digit, 1-8 (the profile's tab numbers).
	if (Id.Len() != 1 || Id[0] < TEXT('1') || Id[0] > static_cast<TCHAR>(TEXT('0') + AcLayoutProfileFormat::MaxSpellTabs))
	{
		return INDEX_NONE;
	}
	return Id[0] - TEXT('1');
}

FName UAcSpellBarWindows::WindowPanelId(const FString& MainTabId)
{
	return FName(*AcLayoutProfileFormat::SpellBarWindowKey(TabIndex(MainTabId) + 1));
}

bool UAcSpellBarWindows::ReadSplitMode() const
{
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	return WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsActive() &&
		WindowManager->GetSpellBarMode() == EAcSpellBarMode::Split;
}

void UAcSpellBarWindows::TickWindows(bool bInShowSpell)
{
	bShowSpell = bInShowSpell;
	if (TabDrag.IsSourceLost())
	{
		CancelTabDrag();
	}
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	const int32 Generation = WindowManager != nullptr ? WindowManager->GetLayoutGeneration() : INDEX_NONE;
	const bool bNowSplit = ReadSplitMode();
	if (bNowSplit != bSplit)
	{
		// The mode is the character's (Settings writes it at once): Split reads the saved arrangement, Single keeps it.
		bSplit = bNowSplit;
		LastLayoutGeneration = Generation;
		if (bSplit)
		{
			UE_LOG(LogAcUi, Log, TEXT("Spell bar: Split mode"));
			SyncFromProfile();
		}
		else
		{
			UE_LOG(LogAcUi, Log, TEXT("Spell bar: Single mode"));
			LeaveSplit();
		}
	}
	else if (bSplit && Generation != LastLayoutGeneration)
	{
		// A reset, revert or copy pushed another profile: follow its arrangement.
		LastLayoutGeneration = Generation;
		SyncFromProfile();
	}
	if (bSplit)
	{
		// #2590 PR5: each tab's cells follow its server order (a spell removed elsewhere leaves a gap).
		if (const FAcUiActionBarState* Bar = Domain != nullptr ? Domain->GetActionBarState() : nullptr)
		{
			ReconcileCells(*Bar);
		}
	}
	if (bSplit && bShowSpell)
	{
		EnsureWindows();
	}
}

void UAcSpellBarWindows::SyncFromProfile()
{
	CancelTabDrag();
	ProfileTabs.Reset();
	Tabs.Reset();
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	const FAcLayoutEntry* Entry = WindowManager != nullptr
		? WindowManager->GetLayoutProfiles().Find(AcLayoutProfileFormat::SpellBarPanelKey) : nullptr;
	TArray<FAcLayoutSpellTab> Read;
	if (Entry != nullptr && Entry->FindSpellTabs(Read))
	{
		for (const FAcLayoutSpellTab& Tab : Read)
		{
			const FString Id = TabId(Tab.Tab - 1);
			Tabs.Add(FAcSpellBarTabRef{Id, Tab.Window != 0 ? TabId(Tab.Window - 1) : FString()});
			ProfileTabs.Add(Id, Tab.Clone());
		}
	}
	ReadCellsFromProfile();
	// A tab missing from the list is on the spell bar, after the listed ones, in retail's order.
	for (int32 Tab = 0; Tab < AcLayoutProfileFormat::MaxSpellTabs; ++Tab)
	{
		const FString Id = TabId(Tab);
		if (!Tabs.ContainsByPredicate([&Id](const FAcSpellBarTabRef& Ref) { return Ref.Id == Id; }))
		{
			Tabs.Add(FAcSpellBarTabRef{Id, FString()});
		}
	}
	TSet<FString> DetachedEntries;
	for (const FAcSpellBarTabRef& Tab : Tabs)
	{
		if (WindowManager != nullptr && WindowManager->IsPanelDetached(WindowPanelId(Tab.Id)))
		{
			DetachedEntries.Add(Tab.Id);
		}
	}
	ResolveTabWindows(DetachedEntries);
	NormalizeShownTabs();
	TArray<FString> Open;
	Windows.GetKeys(Open);
	for (const FString& Key : Open)
	{
		if (!Mains.Contains(Key))
		{
			CloseWindow(Key);
		}
	}
	NotifyWindows();
}

void UAcSpellBarWindows::ResolveTabWindows(const TSet<FString>& DetachedEntries)
{
	TArray<FString> Named;
	for (const FAcSpellBarTabRef& Tab : Tabs)
	{
		Named.Add(Tab.Window);
	}
	TSet<FString> Entries = DetachedEntries;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		Mains.Reset();
		bool bBarHasTab = false;
		for (int32 Index = 0; Index < Tabs.Num(); ++Index)
		{
			FAcSpellBarTabRef& Tab = Tabs[Index];
			Tab.Window.Reset();
			if (!Named[Index].IsEmpty())
			{
				// Docked to an earlier main tab; a `window` naming no such tab reads as the spell bar's.
				if (Mains.Contains(Named[Index]))
				{
					Tab.Window = Named[Index];
				}
				else
				{
					bBarHasTab = true;
				}
			}
			else if (Entries.Contains(Tab.Id))
			{
				Mains.Add(Tab.Id);
			}
			else
			{
				bBarHasTab = true;
			}
		}
		if (bBarHasTab || Tabs.IsEmpty())
		{
			return;
		}
		// Every tab would be off the spell bar: its first tab stays on it (tabs docked to it read as the bar's).
		Entries.Remove(Tabs[0].Id);
	}
}

void UAcSpellBarWindows::NormalizeShownTabs()
{
	TArray<FString> Keys = {FString()};
	Keys.Append(GetWindowKeys());
	TMap<FString, FString> Shown;
	for (const FString& Key : Keys)
	{
		const TArray<FString> WindowTabs = GetWindowTabIds(Key);
		if (WindowTabs.IsEmpty())
		{
			continue;
		}
		const FString* Current = ShownTabs.Find(Key);
		const int32 Kept = Current != nullptr ? WindowTabs.IndexOfByKey(*Current) : INDEX_NONE;
		Shown.Add(Key, WindowTabs[Kept != INDEX_NONE ? Kept : 0]);
	}
	ShownTabs = MoveTemp(Shown);
}

void UAcSpellBarWindows::LeaveSplit()
{
	CancelTabDrag();
	Steps.Reset();
	SentSeq = 0u;
	PendingCellsTab = INDEX_NONE;
	PendingCells.Reset();
	TArray<FString> Open;
	Windows.GetKeys(Open);
	for (const FString& Key : Open)
	{
		CloseWindow(Key);
	}
	NotifyWindows();
}

void UAcSpellBarWindows::Teardown()
{
	CancelTabDrag();
	Steps.Reset();
	SentSeq = 0u;
	PendingCellsTab = INDEX_NONE;
	PendingCells.Reset();
	SeenOrders.Reset();
	TArray<FString> Open;
	Windows.GetKeys(Open);
	for (const FString& Key : Open)
	{
		CloseWindow(Key);
	}
	// Read again (and the windows made again) when the bar comes back.
	bSplit = false;
	LastLayoutGeneration = INDEX_NONE;
}

void UAcSpellBarWindows::RefreshKeyLabels()
{
	for (const TPair<FString, TObjectPtr<UAcActionBarWidget>>& Window : Windows)
	{
		if (Window.Value != nullptr && Domain != nullptr)
		{
			Domain->ApplyKeyLabels(*Window.Value);
		}
	}
}

void UAcSpellBarWindows::RefreshSpellIcons()
{
	for (const TPair<FString, TObjectPtr<UAcActionBarWidget>>& Window : Windows)
	{
		if (Window.Value != nullptr)
		{
			Window.Value->RefreshSpellIcons();
		}
	}
}

TArray<FString> UAcSpellBarWindows::GetWindowTabIds(const FString& WindowKey) const
{
	TArray<FString> Ids;
	for (const FAcSpellBarTabRef& Tab : Tabs)
	{
		// A main tab's own Window is empty: it is its window's by its id.
		const FString Key = Mains.Contains(Tab.Id) ? Tab.Id : Tab.Window;
		if (Key == WindowKey)
		{
			Ids.Add(Tab.Id);
		}
	}
	return Ids;
}

TArray<int32> UAcSpellBarWindows::GetWindowTabs(const FString& WindowKey) const
{
	TArray<int32> Indices;
	for (const FString& Id : GetWindowTabIds(WindowKey))
	{
		Indices.Add(TabIndex(Id));
	}
	return Indices;
}

FString UAcSpellBarWindows::GetTabWindow(int32 Tab) const
{
	const FString Id = TabId(Tab);
	const FAcSpellBarTabRef* Ref = Tabs.FindByPredicate([&Id](const FAcSpellBarTabRef& Candidate) { return Candidate.Id == Id; });
	if (Ref == nullptr)
	{
		return FString();
	}
	return Mains.Contains(Id) ? Id : Ref->Window;
}

TArray<FString> UAcSpellBarWindows::GetWindowKeys() const
{
	TArray<FString> Keys;
	for (const FAcSpellBarTabRef& Tab : Tabs)
	{
		if (Mains.Contains(Tab.Id))
		{
			Keys.Add(Tab.Id);
		}
	}
	return Keys;
}

int32 UAcSpellBarWindows::GetShownTab(const FString& WindowKey) const
{
	const FString* Shown = ShownTabs.Find(WindowKey);
	return Shown != nullptr ? TabIndex(*Shown) : INDEX_NONE;
}

bool UAcSpellBarWindows::ShowTab(const FString& WindowKey, int32 Tab)
{
	const FString Id = TabId(Tab);
	if (!GetWindowTabIds(WindowKey).Contains(Id))
	{
		return false;
	}
	ShownTabs.Add(WindowKey, Id);
	if (UAcActionBarWidget* Window = FindWindow(WindowKey))
	{
		Window->RefreshSplitView();
	}
	return true;
}

bool UAcSpellBarWindows::StepShownTab(const FString& WindowKey, EAcSpellTabStep Step)
{
	const TArray<int32> WindowTabs = GetWindowTabs(WindowKey);
	const int32 Current = WindowTabs.IndexOfByKey(GetShownTab(WindowKey));
	// Retail's tab keys wrap through its eight; a window's strip wraps through its own.
	const int32 Target = AcActionBarSpellTabTarget(Current, WindowTabs.Num(), Step);
	return WindowTabs.IsValidIndex(Target) && Target != Current && ShowTab(WindowKey, WindowTabs[Target]);
}

UAcActionBarWidget* UAcSpellBarWindows::FindWindow(const FString& WindowKey) const
{
	if (WindowKey.IsEmpty())
	{
		return Domain != nullptr ? Domain->GetActionBarWidget() : nullptr;
	}
	const TObjectPtr<UAcActionBarWidget>* Window = Windows.Find(WindowKey);
	return Window != nullptr ? Window->Get() : nullptr;
}

void UAcSpellBarWindows::NotifyWindows()
{
	if (UAcActionBarWidget* Bar = FindWindow(FString()))
	{
		Bar->RefreshSplitView();
	}
	for (const TPair<FString, TObjectPtr<UAcActionBarWidget>>& Window : Windows)
	{
		if (Window.Value != nullptr)
		{
			Window.Value->RefreshSplitView();
		}
	}
}

FText UAcSpellBarWindows::WhyCannotDetachTab(int32 Tab) const
{
	const FString Id = TabId(Tab);
	if (!bSplit || Id.IsEmpty())
	{
		return LOCTEXT("NotSplit", "Spell tabs move into windows of their own in Split mode.");
	}
	const FString Window = GetTabWindow(Tab);
	const TArray<FString> WindowTabs = GetWindowTabIds(Window);
	if (WindowTabs.Num() <= 1)
	{
		return Window.IsEmpty() ? LOCTEXT("BarKeepsTab", "The spell bar keeps at least one tab.")
			: LOCTEXT("AlreadyOwnWindow", "This tab is already in a window of its own.");
	}
	return FText::GetEmpty();
}

//~ Edits

TArray<FAcSpellBarTabRef> UAcSpellBarWindows::GetTabsByWindow() const
{
	TArray<FAcSpellBarTabRef> ByWindow = Tabs;
	for (FAcSpellBarTabRef& Tab : ByWindow)
	{
		if (Mains.Contains(Tab.Id))
		{
			Tab.Window = Tab.Id;
		}
	}
	return ByWindow;
}

FAcLayoutEntry UAcSpellBarWindows::CaptureWindowPlacement(const FString& MainTabId) const
{
	FAcLayoutEntry Entry;
	if (const UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		if (const FAcLayoutEntry* Saved = WindowManager->GetLayoutProfiles().Find(WindowPanelId(MainTabId)))
		{
			Entry.bHasAnchor = Saved->bHasAnchor;
			Entry.Anchor = Saved->Anchor;
			Entry.bHasSize = Saved->bHasSize;
			Entry.Size = Saved->Size;
		}
	}
	// The window as it is now wins: this session's place and size.
	if (const UAcActionBarWidget* Window = FindWindow(MainTabId))
	{
		FVector2D Anchor = FVector2D::ZeroVector;
		if (Window->GetSavedLayoutAnchor(Anchor))
		{
			Entry.bHasAnchor = true;
			Entry.Anchor = Anchor;
		}
		const FVector2D Size = Window->GetDockOwnSize();
		if (Size.X > 0.0 && Size.Y > 0.0)
		{
			Entry.bHasSize = true;
			Entry.Size = Size;
		}
	}
	Entry.bHasDetached = true;
	Entry.bDetached = true;
	return Entry;
}

void UAcSpellBarWindows::RecordTabs() const
{
	UAcUiWindowManager* WindowManager = GetWindowManager();
	if (WindowManager == nullptr)
	{
		return;
	}
	TArray<FAcLayoutSpellTab> List;
	for (const FAcSpellBarTabRef& Tab : Tabs)
	{
		// A tab's `cells` and unknown fields as the profile held them; its place and window are the edit's.
		const FAcLayoutSpellTab* Held = ProfileTabs.Find(Tab.Id);
		FAcLayoutSpellTab& Written = List.Add_GetRef(Held != nullptr ? Held->Clone() : FAcLayoutSpellTab());
		Written.Tab = TabIndex(Tab.Id) + 1;
		Written.Window = Tab.Window.IsEmpty() ? 0 : TabIndex(Tab.Window) + 1;
	}
	WindowManager->RecordSpellTabs(List);
}

bool UAcSpellBarWindows::CommitArrangement(TArray<FAcSpellBarTabRef> Next, UAcActionBarWidget* Adopt)
{
	AcUiTabGroups::FArrangement Arrangement;
	if (!AcUiTabGroups::ResolveArrangement(Next, FString(GAcSpellBarNewWindowKey), Arrangement))
	{
		// The spell bar keeps a tab.
		return false;
	}
	const bool bListChanged = AcUiTabGroups::HasListChanged(Next, Tabs);
	const bool bMainsChanged = AcUiTabGroups::HaveMainsChanged(Arrangement.Mains, Mains);
	if (!bListChanged && !bMainsChanged)
	{
		return false;
	}
	// A window whose main tab changed is the new main tab's now, where it was and at its size.
	TMap<FString, FAcLayoutEntry> Handed;
	for (const TPair<FString, FString>& Successor : Arrangement.Successors)
	{
		if (Successor.Key != Successor.Value)
		{
			Handed.Add(Successor.Value, CaptureWindowPlacement(Successor.Key));
		}
	}
	// The player's edit (the window manager records nothing while tooling runs).
	if (UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		for (const TPair<FString, FAcLayoutEntry>& Entry : Handed)
		{
			if (Entry.Value.bHasAnchor)
			{
				WindowManager->RecordPanelPlacement(WindowPanelId(Entry.Key), Entry.Value.Anchor,
					Entry.Value.bHasSize ? &Entry.Value.Size : nullptr, true);
			}
			else
			{
				// The window stood at its default place: the successor's own old place (an earlier window of its own,
				// its character entry's or an inherited one) goes, copy-on-write, its options and other fields kept, so
				// the window it inherits reopens where it stood.
				WindowManager->RecordPanelHome(WindowPanelId(Entry.Key));
				if (Entry.Value.bHasSize)
				{
					WindowManager->RecordPanelSize(WindowPanelId(Entry.Key), Entry.Value.Size);
				}
			}
		}
		for (const FString& Main : Mains)
		{
			if (!Arrangement.Mains.Contains(Main))
			{
				WindowManager->RecordPanelDetached(WindowPanelId(Main), false);
			}
		}
		for (const FString& Main : Arrangement.Mains)
		{
			if (!Mains.Contains(Main))
			{
				WindowManager->RecordPanelDetached(WindowPanelId(Main), true);
			}
		}
	}
	// Each window shows what it showed, under its new key.
	TMap<FString, FString> Shown;
	if (const FString* Bar = ShownTabs.Find(FString()))
	{
		Shown.Add(FString(), *Bar);
	}
	for (const TPair<FString, FString>& Successor : Arrangement.Successors)
	{
		if (const FString* Showing = ShownTabs.Find(Successor.Key))
		{
			Shown.Add(Successor.Value, *Showing);
		}
	}
	ShownTabs = MoveTemp(Shown);
	// A window keeps its widget while its main tab stays; a handed-over one gets a new window (its panel id changes)
	// where the old one was; the others close.
	TMap<FString, TObjectPtr<UAcActionBarWidget>> OldWindows = MoveTemp(Windows);
	Windows.Reset();
	for (const TPair<FString, FString>& Successor : Arrangement.Successors)
	{
		TObjectPtr<UAcActionBarWidget> Kept = nullptr;
		if (Successor.Key == Successor.Value && OldWindows.RemoveAndCopyValue(Successor.Key, Kept) && Kept != nullptr)
		{
			Windows.Add(Successor.Value, Kept);
		}
	}
	if (Adopt != nullptr && !Arrangement.NewWindowMain.IsEmpty())
	{
		Windows.Add(Arrangement.NewWindowMain, Adopt);
	}
	Tabs = MoveTemp(Next);
	Mains = MoveTemp(Arrangement.Mains);
	for (const TPair<FString, TObjectPtr<UAcActionBarWidget>>& Old : OldWindows)
	{
		if (Old.Value != nullptr)
		{
			Old.Value->RemoveFromParent();
		}
	}
	NormalizeShownTabs();
	if (bShowSpell)
	{
		EnsureWindows();
	}
	for (const TPair<FString, FAcLayoutEntry>& Entry : Handed)
	{
		UAcActionBarWidget* Window = FindWindow(Entry.Key);
		if (Window != nullptr && (Entry.Value.bHasAnchor || Entry.Value.bHasSize))
		{
			// This session too (tooling's edit is recorded nowhere): the window stays where it was.
			Window->ApplyLayoutEntry(&Entry.Value);
		}
	}
	// The whole list, whenever a tab or a window changed: the profile may hold none yet (every tab on the bar), and Edit
	// HUD finds the windows through it.
	RecordTabs();
	NotifyWindows();
	return true;
}

bool UAcSpellBarWindows::MoveTabToWindow(int32 Tab, const FString& WindowKey, int32 StripGap)
{
	CancelTabDrag();
	const FString Id = TabId(Tab);
	const int32 Index = Tabs.IndexOfByPredicate([&Id](const FAcSpellBarTabRef& Ref) { return Ref.Id == Id; });
	if (!bSplit || !Tabs.IsValidIndex(Index) || (!WindowKey.IsEmpty() && !Mains.Contains(WindowKey)))
	{
		return false;
	}
	TArray<FAcSpellBarTabRef> Next = GetTabsByWindow();
	// No gap (the tab menu's Return): after the window's own tabs.
	const TArray<FString> Strip = GetWindowTabIds(WindowKey);
	AcUiTabGroups::PlaceInGap(Next, {Id}, WindowKey, Strip, StripGap == INDEX_NONE ? Strip.Num() : StripGap);
	return CommitArrangement(MoveTemp(Next));
}

bool UAcSpellBarWindows::MergeWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap)
{
	CancelTabDrag();
	if (!bSplit || !Mains.Contains(MainTabId) || (!WindowKey.IsEmpty() && !Mains.Contains(WindowKey)) ||
		WindowKey == MainTabId)
	{
		return false;
	}
	TArray<FAcSpellBarTabRef> Next = GetTabsByWindow();
	AcUiTabGroups::PlaceInGap(Next, GetWindowTabIds(MainTabId), WindowKey,
		GetWindowTabIds(WindowKey), StripGap == INDEX_NONE ? GetWindowTabIds(WindowKey).Num() : StripGap);
	return CommitArrangement(MoveTemp(Next));
}

bool UAcSpellBarWindows::DetachTab(int32 Tab, const FVector2D* ScreenPosition)
{
	CancelTabDrag();
	return DetachTabInto(Tab, ScreenPosition, nullptr);
}

bool UAcSpellBarWindows::DetachTabInto(int32 Tab, const FVector2D* ScreenPosition, UAcActionBarWidget* Adopt)
{
	const FString Id = TabId(Tab);
	const int32 Index = Tabs.IndexOfByPredicate([&Id](const FAcSpellBarTabRef& Ref) { return Ref.Id == Id; });
	if (!Tabs.IsValidIndex(Index) || !WhyCannotDetachTab(Tab).IsEmpty())
	{
		return false;
	}
	const FString FromKey = GetTabWindow(Tab);
	if (Adopt != nullptr)
	{
		// The drag's window is the tab's window: where it was shown is where it stays.
		Adopt->EndDragPreview();
		UAcUiWindowManager::LiftPanel(*Adopt, false);
	}
	else if (ScreenPosition != nullptr)
	{
		PendingPlacements.Add(Id, *ScreenPosition);
	}
	else if (const UAcActionBarWidget* From = FindWindow(FromKey))
	{
		// The tab menu's move: just above the window it leaves, at its left edge.
		FVector2D Origin = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		if (From->GetFrameScreenRect(Origin, Size))
		{
			const float Scale = From->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
			PendingPlacements.Add(Id, FVector2D(Origin.X, Origin.Y - Size.Y - GAcSpellBarPopOutGap * Scale));
		}
	}
	TArray<FAcSpellBarTabRef> Next = GetTabsByWindow();
	Next[Index].Window = GAcSpellBarNewWindowKey;
	if (!CommitArrangement(MoveTemp(Next), Adopt))
	{
		PendingPlacements.Remove(Id);
		return false;
	}
	if (Adopt != nullptr && ScreenPosition != nullptr)
	{
		// The release point: the window stays where it followed the pointer to.
		Adopt->SetInitialDropPointer(*ScreenPosition);
	}
	return true;
}

//~ Windows

UAcActionBarWidget* UAcSpellBarWindows::CreateWindow(const FString& MainTabId)
{
	UWorld* World = GetWidgetWorld();
	if (World == nullptr || Domain == nullptr ||
		(TestWorld == nullptr && (GEngine == nullptr || GEngine->GameViewport == nullptr)))
	{
		return nullptr;
	}
	UAcActionBarWidget* Window = CreateWidget<UAcActionBarWidget>(World, UAcActionBarWidget::StaticClass());
	if (Window == nullptr)
	{
		return nullptr;
	}
	Window->ConfigureSpellBarWindow(WindowPanelId(MainTabId), MainTabId);
	Window->SetActionBarDomain(Domain);
	// PR6: its slots show their slot keys, as the spell bar's do.
	Domain->ApplyKeyLabels(*Window);
	if (TestWindowManager != nullptr)
	{
		TestWindowManager->Present(Window);
	}
	else
	{
		UAcUiWindowManager::PresentIn(Domain->GetBridgeSubsystem(), Window);
	}
	// Built now: it shows its tab from the bar the domain holds.
	Window->RefreshSplitView();
	return Window;
}

void UAcSpellBarWindows::EnsureWindows()
{
	for (const FString& Main : GetWindowKeys())
	{
		if (Windows.Contains(Main))
		{
			continue;
		}
		// Placed by Present from its saved entry; a drop or a menu's move places it once laid out.
		if (UAcActionBarWidget* Window = CreateWindow(Main))
		{
			Windows.Add(Main, Window);
			FVector2D Placement = FVector2D::ZeroVector;
			if (PendingPlacements.RemoveAndCopyValue(Main, Placement))
			{
				Window->SetInitialWindowScreenPosition(Placement);
			}
			Window->RefreshSplitView();
		}
	}
}

void UAcSpellBarWindows::CloseWindow(const FString& MainTabId)
{
	TObjectPtr<UAcActionBarWidget> Window = nullptr;
	if (Windows.RemoveAndCopyValue(MainTabId, Window) && Window != nullptr)
	{
		Window->RemoveFromParent();
	}
}

//~ A tab's drag

/** The split spell bar as the kit's tab drag sees it: its windows and its edits. */
class FAcSpellBarTabGroupOwner final : public IAcUiTabGroupOwner
{
public:
	explicit FAcSpellBarTabGroupOwner(UAcSpellBarWindows& InWindows) : Owner(InWindows) {}

	void GetTabGroupWindows(TArray<UAcHudPanel*>& OutWindows) const override
	{
		// The split windows first, then the spell bar.
		for (const TPair<FString, TObjectPtr<UAcActionBarWidget>>& Window : Owner.Windows)
		{
			if (Window.Value != nullptr)
			{
				OutWindows.Add(Window.Value.Get());
			}
		}
		if (UAcActionBarWidget* Bar = Owner.FindWindow(FString()))
		{
			OutWindows.Add(Bar);
		}
	}

	FString FindTabGroupTab(const FString& Id) const override
	{
		return Owner.bSplit && UAcSpellBarWindows::TabIndex(Id) != INDEX_NONE ? Id : FString();
	}

	bool CanDetachTabGroupTab(const FString& Id) const override
	{
		return Owner.WhyCannotDetachTab(UAcSpellBarWindows::TabIndex(Id)).IsEmpty();
	}

	UAcHudPanel* CreateTabGroupDragWindow(const FString& Id) override
	{
		return Owner.CreateWindow(Id);
	}

	bool MoveTabGroupTab(const FString& Id, const FString& WindowKey, int32 StripGap) override
	{
		return Owner.MoveTabToWindow(UAcSpellBarWindows::TabIndex(Id), WindowKey, StripGap);
	}

	bool MergeTabGroupWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap) override
	{
		return Owner.MergeWindow(MainTabId, WindowKey, StripGap);
	}

	bool DetachTabGroupTab(const FString& Id, const FVector2D& ScreenPosition, UAcHudPanel* Adopt) override
	{
		return Owner.DetachTabInto(UAcSpellBarWindows::TabIndex(Id), &ScreenPosition, Cast<UAcActionBarWidget>(Adopt));
	}

private:
	UAcSpellBarWindows& Owner;
};

void UAcSpellBarWindows::BeginTabDrag(UAcActionBarWidget& Source, int32 Tab, const FVector2D& PressPosition)
{
	if (!bSplit)
	{
		return;
	}
	FAcSpellBarTabGroupOwner Owner(*this);
	TabDrag.Begin(Owner, Source, TabId(Tab), PressPosition);
}

void UAcSpellBarWindows::UpdateTabDrag(const FVector2D& ScreenPosition)
{
	FAcSpellBarTabGroupOwner Owner(*this);
	TabDrag.Update(Owner, ScreenPosition);
}

bool UAcSpellBarWindows::EndTabDrag(const FVector2D& ScreenPosition)
{
	FAcSpellBarTabGroupOwner Owner(*this);
	return TabDrag.End(Owner, ScreenPosition);
}

void UAcSpellBarWindows::CancelTabDrag()
{
	FAcSpellBarTabGroupOwner Owner(*this);
	TabDrag.Cancel(Owner);
}

UAcActionBarWidget* UAcSpellBarWindows::GetTabDragPreview() const
{
	return Cast<UAcActionBarWidget>(TabDrag.GetPreview());
}

#undef LOCTEXT_NAMESPACE
