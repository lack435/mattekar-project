#include "AcChatDomain.h"

#include "AcChat.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiTabGroups.h"

// ADR 0046 P3-27c: chat windows as tab groups. Every chat window is a group of tabs whose first tab is its
// main tab: the Chat window's, and each detached window (keyed by its main tab's id, panel `Chat.<id>`).
// Every edit that moves tabs between windows lands in CommitArrangement, which also hands a window over to
// its next tab when its main tab leaves (the list's arithmetic is the kit's: AcUiTabGroups). And the tab drag
// (the kit's FAcUiTabGroupDrag, through FAcChatTabGroupOwner): a tab dragged alone docks on any strip or becomes
// a window of its own; a main tab moves its window, and merges it into another window's strip.

#define LOCTEXT_NAMESPACE "MattekarChat"

/** The gap between a window's top and a tab popped out above it (layout units, roughly). */
static constexpr float GAcChatPopOutGap = 8.0f;

/** CommitArrangement's key for the one new window an edit makes (never a tab id: ids have no '+'). */
static const TCHAR* const GAcChatNewWindowKey = TEXT("+window");

TArray<FAcLayoutChatTab> UAcChatDomain::GetTabsByWindow() const
{
	TArray<FAcLayoutChatTab> ByWindow = Tabs;
	for (FAcLayoutChatTab& Tab : ByWindow)
	{
		if (DetachedTabIds.Contains(Tab.Id))
		{
			Tab.Window = Tab.Id;
		}
	}
	return ByWindow;
}

FAcLayoutEntry UAcChatDomain::CaptureWindowPlacement(const FString& MainTabId) const
{
	FAcLayoutEntry Entry;
	if (const UAcUiWindowManager* WindowManager = GetWindowManager())
	{
		if (const FAcLayoutEntry* Saved = WindowManager->GetLayoutProfiles().Find(TabPanelId(MainTabId)))
		{
			Entry.bHasAnchor = Saved->bHasAnchor;
			Entry.Anchor = Saved->Anchor;
			Entry.bHasSize = Saved->bHasSize;
			Entry.Size = Saved->Size;
		}
	}
	// The window as it is now wins: this session's place and size (a tooling move's included).
	if (const UAcChatWidget* Window = FindWindow(MainTabId))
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

bool UAcChatDomain::CommitArrangement(TArray<FAcLayoutChatTab> Next, UAcChatWidget* Adopt)
{
	AcUiTabGroups::FArrangement Arrangement;
	if (!AcUiTabGroups::ResolveArrangement(Next, FString(GAcChatNewWindowKey), Arrangement))
	{
		// The Chat window keeps a tab.
		return false;
	}
	TSet<FString>& NextMains = Arrangement.Mains;
	const TMap<FString, FString>& Successors = Arrangement.Successors;
	const FString& NewWindowMain = Arrangement.NewWindowMain;
	AcChatTabs::NumberWindows(Next, NextMains);
	const bool bMainsChanged = AcUiTabGroups::HaveMainsChanged(NextMains, DetachedTabIds);
	const bool bListChanged = AcUiTabGroups::HasListChanged(Next, Tabs) ||
		(bMainsChanged && NeedsWindowNumbersSaved(Next, NextMains));
	if (!bListChanged && !bMainsChanged)
	{
		return false;
	}

	// A window whose main tab changed is the new main tab's now, where it was and at its size: read before
	// anything is recorded.
	TMap<FString, FAcLayoutEntry> Handed;
	for (const TPair<FString, FString>& Successor : Successors)
	{
		if (!Successor.Key.Equals(Successor.Value, ESearchCase::CaseSensitive))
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
				WindowManager->RecordPanelPlacement(TabPanelId(Entry.Key), Entry.Value.Anchor,
					Entry.Value.bHasSize ? &Entry.Value.Size : nullptr, true);
			}
			else if (Entry.Value.bHasSize)
			{
				// A size with no place of its own (the window stood at its default place): the size alone.
				WindowManager->RecordPanelSize(TabPanelId(Entry.Key), Entry.Value.Size);
			}
		}
		for (const FString& Main : DetachedTabIds)
		{
			if (!NextMains.Contains(Main))
			{
				WindowManager->RecordPanelDetached(TabPanelId(Main), false);
			}
		}
		for (const FString& Main : NextMains)
		{
			if (!DetachedTabIds.Contains(Main))
			{
				WindowManager->RecordPanelDetached(TabPanelId(Main), true);
			}
		}
	}

	// Each window shows what it showed, under its new key.
	TMap<FString, FString> Shown;
	Shown.Add(FString(), GetShownTabId(FString()));
	for (const TPair<FString, FString>& Successor : Successors)
	{
		if (const FString* Showing = ShownTabIds.Find(Successor.Key))
		{
			Shown.Add(Successor.Value, *Showing);
		}
	}
	ShownTabIds = MoveTemp(Shown);
	// A window keeps its widget while its main tab stays; a handed-over one gets a new window (its panel id
	// changes) where the old one was; the others close.
	TMap<FString, TObjectPtr<UAcChatWidget>> OldWindows = MoveTemp(DetachedWindows);
	DetachedWindows.Reset();
	for (const TPair<FString, FString>& Successor : Successors)
	{
		TObjectPtr<UAcChatWidget> Kept = nullptr;
		if (Successor.Key.Equals(Successor.Value, ESearchCase::CaseSensitive) &&
			OldWindows.RemoveAndCopyValue(Successor.Key, Kept) && Kept != nullptr)
		{
			DetachedWindows.Add(Successor.Value, Kept);
		}
	}
	if (Adopt != nullptr && !NewWindowMain.IsEmpty())
	{
		DetachedWindows.Add(NewWindowMain, Adopt);
	}
	Tabs = MoveTemp(Next);
	DetachedTabIds = MoveTemp(NextMains);
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Old : OldWindows)
	{
		if (Old.Value != nullptr)
		{
			Old.Value->RemoveFromParent();
		}
	}
	NormalizeSessionState();
	EnsureWindows();
	for (const TPair<FString, FAcLayoutEntry>& Entry : Handed)
	{
		UAcChatWidget* Window = FindWindow(Entry.Key);
		if (Window != nullptr && (Entry.Value.bHasAnchor || Entry.Value.bHasSize))
		{
			// This session too (tooling's edit is recorded nowhere): the window stays where it was.
			Window->ApplyLayoutEntry(&Entry.Value);
		}
	}
	if (bListChanged)
	{
		if (UAcUiWindowManager* WindowManager = GetWindowManager())
		{
			WindowManager->RecordChatTabs(Tabs);
		}
	}
	TabsChanged.Broadcast();
	return true;
}

bool UAcChatDomain::MoveTabToWindow(const FString& TabId, const FString& WindowKey, int32 StripGap)
{
	CancelTabDrag();
	const int32 Index = IndexOfTab(TabId);
	const FString* Main = WindowKey.IsEmpty() ? nullptr : DetachedTabIds.Find(WindowKey);
	if (!Tabs.IsValidIndex(Index) || (!WindowKey.IsEmpty() && Main == nullptr))
	{
		return false;
	}
	const FString Key = Main != nullptr ? *Main : FString();
	TArray<FAcLayoutChatTab> Next = GetTabsByWindow();
	if (StripGap == INDEX_NONE)
	{
		Next[Index].Window = Key;
	}
	else
	{
		AcUiTabGroups::PlaceInGap(Next, {Tabs[Index].Id}, Key, GetWindowTabIds(Key), StripGap);
	}
	return CommitArrangement(MoveTemp(Next));
}

bool UAcChatDomain::MergeWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap)
{
	CancelTabDrag();
	const FString* Main = DetachedTabIds.Find(MainTabId);
	const FString* Target = WindowKey.IsEmpty() ? nullptr : DetachedTabIds.Find(WindowKey);
	if (Main == nullptr || (!WindowKey.IsEmpty() && Target == nullptr) || (Target != nullptr && *Target == *Main))
	{
		return false;
	}
	const FString From = *Main;
	const FString Key = Target != nullptr ? *Target : FString();
	TArray<FAcLayoutChatTab> Next = GetTabsByWindow();
	if (StripGap == INDEX_NONE)
	{
		for (FAcLayoutChatTab& Tab : Next)
		{
			if (Tab.Window.Equals(From, ESearchCase::IgnoreCase))
			{
				Tab.Window = Key;
			}
		}
	}
	else
	{
		AcUiTabGroups::PlaceInGap(Next, GetWindowTabIds(From), Key, GetWindowTabIds(Key), StripGap);
	}
	return CommitArrangement(MoveTemp(Next));
}

bool UAcChatDomain::FindPopOutPlace(const FString& FromKey, FVector2D& OutPlace) const
{
	const UAcChatWidget* From = FindWindow(FromKey);
	FVector2D Origin = FVector2D::ZeroVector;
	FVector2D Size = FVector2D::ZeroVector;
	if (From == nullptr || !From->GetFrameScreenRect(Origin, Size))
	{
		return false;
	}
	const FGeometry& Screen = From->GetCachedGeometry();
	const double Gap = GAcChatPopOutGap * Screen.GetAccumulatedLayoutTransform().GetScale();
	const FVector2D ScreenMin(Screen.GetAbsolutePosition());
	const FVector2D ScreenMax = ScreenMin + FVector2D(Screen.GetAbsoluteSize());
	TArray<FBox2D> Taken;
	const auto AddTaken = [&Taken, Size](const UAcChatWidget* Window, const FVector2D* Pending)
	{
		FVector2D At = FVector2D::ZeroVector;
		FVector2D Extent = Size;
		if (Pending != nullptr)
		{
			// Made this frame and not laid out yet: where it is going, at the size every chat window starts with.
			At = *Pending;
		}
		else if (Window == nullptr || Window->IsElementHidden() || !Window->GetFrameScreenRect(At, Extent))
		{
			return;
		}
		Taken.Add(FBox2D(At, At + Extent));
	};
	AddTaken(MainChatWidget, nullptr);
	for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : DetachedWindows)
	{
		FVector2D Pending = FVector2D::ZeroVector;
		const bool bPending = Window.Value != nullptr && Window.Value->GetPendingWindowScreenPosition(Pending);
		AddTaken(Window.Value, bPending ? &Pending : nullptr);
	}
	OutPlace = AcChatTabs::FindWindowPlace(FBox2D(ScreenMin, ScreenMax), FBox2D(Origin, Origin + Size), Gap, Taken);
	return true;
}

bool UAcChatDomain::NeedsWindowNumbersSaved(const TArray<FAcLayoutChatTab>& Next, const TSet<FString>& Mains) const
{
	// The saved list, numbered as the next start would number it: where that gives the same numbers, the list stays as it
	// is (a character whose Combat tab is popped out keeps following the default tabs).
	TArray<FAcLayoutChatTab> Saved;
	const UAcUiWindowManager* WindowManager = GetWindowManager();
	if (WindowManager == nullptr || !WindowManager->GetChatTabs(Saved))
	{
		Saved = AcChatTabs::Defaults();
	}
	AcChatTabs::NumberWindows(Saved, Mains);
	for (const FAcLayoutChatTab& Tab : Next)
	{
		const FAcLayoutChatTab* Read = Saved.FindByPredicate([&Tab](const FAcLayoutChatTab& Candidate)
		{
			return Candidate.Id.Equals(Tab.Id, ESearchCase::IgnoreCase);
		});
		if (Read == nullptr || Read->FloatingWindow != Tab.FloatingWindow)
		{
			return true;
		}
	}
	return false;
}

const FAcLayoutChatTab* UAcChatDomain::FindNumberedTab(int32 Number) const
{
	return Number > 0 ? Tabs.FindByPredicate([Number](const FAcLayoutChatTab& Tab) { return Tab.FloatingWindow == Number; })
		: nullptr;
}

FString UAcChatDomain::AddWindow(int32 Number)
{
	CancelTabDrag();
	if (!WhyCannotAddTab().IsEmpty() || FindNumberedTab(Number) != nullptr)
	{
		return FString();
	}
	const FString Id = MakeNewTabId();
	if (Id.IsEmpty())
	{
		return FString();
	}
	FAcLayoutChatTab Tab;
	Tab.Id = Id;
	Tab.FloatingWindow = Number != 0 ? Number : AcChatTabs::FindFreeWindowNumber(Tabs);
	Tab.Name = Tab.FloatingWindow != 0
		? FText::Format(LOCTEXT("NumberedWindow", "Window {0}"), Tab.FloatingWindow).ToString()
		: LOCTEXT("NewTab", "New Tab").ToString();
	Tab.Filters = AcChatTabs::FiltersForWindow(Tab.FloatingWindow);
	Tab.Window = GAcChatNewWindowKey;
	TArray<FAcLayoutChatTab> Next = GetTabsByWindow();
	Next.Add(MoveTemp(Tab));
	FVector2D Place = FVector2D::ZeroVector;
	if (FindPopOutPlace(FString(), Place))
	{
		PendingPlacements.Add(Id, Place);
	}
	if (!CommitArrangement(MoveTemp(Next)))
	{
		PendingPlacements.Remove(Id);
		return FString();
	}
	return Id;
}

bool UAcChatDomain::DetachTab(const FString& TabId, const FVector2D* ScreenPosition)
{
	CancelTabDrag();
	return DetachTabInto(TabId, ScreenPosition, nullptr);
}

bool UAcChatDomain::DetachTabInto(const FString& TabId, const FVector2D* ScreenPosition, UAcChatWidget* Adopt)
{
	const int32 Index = IndexOfTab(TabId);
	if (!Tabs.IsValidIndex(Index) || !WhyCannotDetachTab(TabId).IsEmpty())
	{
		return false;
	}
	const FString Id = Tabs[Index].Id;
	const FString FromKey = GetTabWindow(Id);
	// A main tab leaving its window leaves it (and its saved place) to the tabs it leaves.
	const bool bLeavesItsWindow = !FromKey.IsEmpty() && FromKey.Equals(Id, ESearchCase::CaseSensitive);
	const UAcUiWindowManager* WindowManager = GetWindowManager();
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
	else
	{
		const FAcLayoutEntry* Saved = WindowManager != nullptr
			? WindowManager->GetLayoutProfiles().Find(TabPanelId(Id)) : nullptr;
		FVector2D Place = FVector2D::ZeroVector;
		if ((bLeavesItsWindow || Saved == nullptr || !Saved->bHasAnchor) && FindPopOutPlace(FromKey, Place))
		{
			PendingPlacements.Add(Id, Place);
		}
	}
	TArray<FAcLayoutChatTab> Next = GetTabsByWindow();
	Next[Index].Window = GAcChatNewWindowKey;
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

//~ A tab's drag

/** The chat domain as the kit's tab drag sees it: its windows and its edits. */
class FAcChatTabGroupOwner final : public IAcUiTabGroupOwner
{
public:
	explicit FAcChatTabGroupOwner(UAcChatDomain& InDomain) : Domain(InDomain) {}

	void GetTabGroupWindows(TArray<UAcHudPanel*>& OutWindows) const override
	{
		// The detached windows first, then the Chat window.
		for (const TPair<FString, TObjectPtr<UAcChatWidget>>& Window : Domain.DetachedWindows)
		{
			if (Window.Value != nullptr)
			{
				OutWindows.Add(Window.Value.Get());
			}
		}
		if (Domain.MainChatWidget != nullptr)
		{
			OutWindows.Add(Domain.MainChatWidget.Get());
		}
	}

	FString FindTabGroupTab(const FString& TabId) const override
	{
		const FAcLayoutChatTab* Tab = Domain.FindTab(TabId);
		return Tab != nullptr ? Tab->Id : FString();
	}

	bool CanDetachTabGroupTab(const FString& TabId) const override
	{
		return Domain.WhyCannotDetachTab(TabId).IsEmpty();
	}

	UAcHudPanel* CreateTabGroupDragWindow(const FString& TabId) override
	{
		return Domain.CreateChatWindow(UAcChatDomain::TabPanelId(TabId), false, TabId);
	}

	bool MoveTabGroupTab(const FString& TabId, const FString& WindowKey, int32 StripGap) override
	{
		return Domain.MoveTabToWindow(TabId, WindowKey, StripGap);
	}

	bool MergeTabGroupWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap) override
	{
		return Domain.MergeWindow(MainTabId, WindowKey, StripGap);
	}

	bool DetachTabGroupTab(const FString& TabId, const FVector2D& ScreenPosition, UAcHudPanel* Adopt) override
	{
		return Domain.DetachTabInto(TabId, &ScreenPosition, Cast<UAcChatWidget>(Adopt));
	}

private:
	UAcChatDomain& Domain;
};

void UAcChatDomain::BeginTabDrag(UAcChatWidget& Source, const FString& TabId, const FVector2D& PressPosition)
{
	FAcChatTabGroupOwner Owner(*this);
	TabDrag.Begin(Owner, Source, TabId, PressPosition);
}

void UAcChatDomain::UpdateTabDrag(const FVector2D& ScreenPosition)
{
	FAcChatTabGroupOwner Owner(*this);
	TabDrag.Update(Owner, ScreenPosition);
}

bool UAcChatDomain::EndTabDrag(const FVector2D& ScreenPosition)
{
	FAcChatTabGroupOwner Owner(*this);
	return TabDrag.End(Owner, ScreenPosition);
}

void UAcChatDomain::CancelTabDrag()
{
	FAcChatTabGroupOwner Owner(*this);
	TabDrag.Cancel(Owner);
}

UAcChatWidget* UAcChatDomain::GetTabDragPreview() const
{
	return Cast<UAcChatWidget>(TabDrag.GetPreview());
}

#undef LOCTEXT_NAMESPACE
