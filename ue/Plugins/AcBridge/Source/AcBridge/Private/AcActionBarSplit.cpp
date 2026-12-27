// #2590 PR3: the action bar as a window of the split spell bar (UAcSpellBarWindows). In Split mode the spell bar and
// each split window `ActionBar.<n>` show a tab of their own: the strip lists the window's tabs (a click shows one, a drag
// moves it between windows, a right-click opens its menu), and the slots' casts, selections and edits go through the
// split dispatch, which opens retail's tab first when it is another. Single mode never reaches any of this: the bar
// shows retail's open tab exactly as before.

#include "AcActionBar.h"

#include "AcActionBarDomain.h"
#include "AcActionBarSpellDrop.h"
#include "AcSpellBarWindows.h"
#include "AcSpellDragOperation.h"
#include "AcUiHudZoneOptions.h"
#include "AcUiHudZones.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Components/HorizontalBox.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiTabStrip.h"

#define LOCTEXT_NAMESPACE "MattekarSpellBar"

static const FName GAcSpellTabMenuPopOut(TEXT("SpellTabPopOut"));
static const FName GAcSpellTabMenuReturn(TEXT("SpellTabReturn"));

void UAcActionBarWidget::ConfigureSpellBarWindow(FName PanelId, const FString& MainTabId)
{
	HudPanelId = PanelId;
	bSpellBarWindow = true;
	WindowMainTabId = MainTabId;
}

UAcSpellBarWindows* UAcActionBarWidget::GetSpellBarWindows() const
{
	return ActionBarDomain != nullptr ? ActionBarDomain->GetSpellBarWindows() : nullptr;
}

bool UAcActionBarWidget::IsSplitView() const
{
	if (bSpellBarWindow)
	{
		return true;
	}
	const UAcSpellBarWindows* Windows = GetSpellBarWindows();
	return Windows != nullptr && Windows->IsSplit();
}

int32 UAcActionBarWidget::ResolveShownTab(const FAcUiActionBarState& Bar) const
{
	if (const UAcSpellBarWindows* Windows = GetSpellBarWindows())
	{
		const int32 Shown = Windows->GetShownTab(GetWindowKey());
		if (Shown != INDEX_NONE)
		{
			return Shown;
		}
	}
	// A drag's window (not yet one of the arrangement's) shows its tab.
	return bSpellBarWindow ? UAcSpellBarWindows::TabIndex(WindowMainTabId) : Bar.ActiveTab;
}

void UAcActionBarWidget::RefreshSplitView()
{
	const FAcUiActionBarState* Bar = ActionBarDomain != nullptr ? ActionBarDomain->GetActionBarState() : nullptr;
	if (Bar == nullptr && BoundModel != nullptr)
	{
		Bar = &BoundModel->GetActionBar();
	}
	// A copy: the split view is rebuilt from it.
	const FAcUiActionBarState Current = Bar != nullptr ? *Bar : FAcUiActionBarState();
	ApplyActionBar(Current);
}

int32 UAcActionBarWidget::TabOfStripIndex(int32 StripIndex) const
{
	return StripTabs.IsValidIndex(StripIndex) ? StripTabs[StripIndex] : INDEX_NONE;
}

int32 UAcActionBarWidget::StripIndexOfTab(int32 Tab) const
{
	return Tab == INDEX_NONE ? INDEX_NONE : StripTabs.IndexOfByKey(Tab);
}

void UAcActionBarWidget::SyncStripTabs()
{
	if (SpellTabs == nullptr)
	{
		return;
	}
	const bool bSplit = IsSplitView();
	TArray<FString> Ids;
	if (const UAcSpellBarWindows* Windows = bSplit ? GetSpellBarWindows() : nullptr)
	{
		Ids = Windows->GetWindowTabIds(GetWindowKey());
	}
	if (Ids.IsEmpty())
	{
		// Single mode: retail's eight; a drag's window: its tab alone.
		if (bSpellBarWindow)
		{
			Ids.Add(WindowMainTabId);
		}
		else
		{
			for (int32 Tab = 0; Tab < AcLayoutProfileFormat::MaxSpellTabs; ++Tab)
			{
				Ids.Add(UAcSpellBarWindows::TabId(Tab));
			}
		}
	}
	if (Ids != StripTabIds)
	{
		StripTabIds = Ids;
		StripTabs.Reset();
		TArray<FText> Labels;
		for (const FString& Id : StripTabIds)
		{
			const int32 Tab = UAcSpellBarWindows::TabIndex(Id);
			StripTabs.Add(Tab);
			Labels.Add(FText::AsNumber(Tab + 1));
		}
		SpellTabs->SetLabels(Labels);
		// The strip's width decides the header's layout (#2528 S2).
		MeasureTabStrip();
		ApplyGridShape();
	}
	if (bSplit != bStripSplitBound)
	{
		bStripSplitBound = bSplit;
		SpellTabs->OnTabDragStarted().RemoveAll(this);
		SpellTabs->OnTabDragMoved().RemoveAll(this);
		SpellTabs->OnTabDragReleased().RemoveAll(this);
		SpellTabs->OnTabDragCancelled().RemoveAll(this);
		SpellTabs->OnTabContextRequested().RemoveAll(this);
		if (bSplit)
		{
			SpellTabs->OnTabDragStarted().AddUObject(this, &UAcActionBarWidget::HandleStripTabDragStarted);
			SpellTabs->OnTabDragMoved().AddUObject(this, &UAcActionBarWidget::HandleStripTabDragMoved);
			SpellTabs->OnTabDragReleased().AddUObject(this, &UAcActionBarWidget::HandleStripTabDragReleased);
			SpellTabs->OnTabDragCancelled().AddUObject(this, &UAcActionBarWidget::HandleStripTabDragCancelled);
			SpellTabs->OnTabContextRequested().AddUObject(this, &UAcActionBarWidget::HandleStripTabContext);
		}
		SyncTabDragUnlock();
		// The compact stepper's number takes a right press (its tab's menu) only in the split view.
		if (TabNumberBox != nullptr)
		{
			if (bSplit)
			{
				RegisterHudPointerBlocker(TabNumberBox);
			}
			else
			{
				UnregisterHudPointerBlocker(TabNumberBox);
			}
			if (AppliedLayout.bCompact)
			{
				TabNumberBox->SetVisibility(bSplit ? ESlateVisibility::Visible : ESlateVisibility::HitTestInvisible);
			}
		}
	}
}

//~ The split view's requests

bool UAcActionBarWidget::CastSplitSlot(int32 SlotIndex)
{
	if (!bSplitViewShown)
	{
		RefreshSplitView();
	}
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	const FAcUiActionBarTab* Tab = SplitView.Tabs.IsValidIndex(SplitView.ActiveTab) ? &SplitView.Tabs[SplitView.ActiveTab]
		: nullptr;
	return Windows != nullptr && Tab != nullptr && Tab->Spells.IsValidIndex(SlotIndex) &&
		Windows->CastOnTab(SplitView.ActiveTab, Tab->Spells[SlotIndex].SpellId);
}

bool UAcActionBarWidget::SelectSplitSlot(int32 SlotIndex)
{
	if (!bSplitViewShown)
	{
		RefreshSplitView();
	}
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	const FAcUiActionBarTab* Tab = SplitView.Tabs.IsValidIndex(SplitView.ActiveTab) ? &SplitView.Tabs[SplitView.ActiveTab]
		: nullptr;
	return Windows != nullptr && Tab != nullptr && Tab->Spells.IsValidIndex(SlotIndex) &&
		Windows->SelectOnTab(SplitView.ActiveTab, Tab->Spells[SlotIndex].SpellId);
}

bool UAcActionBarWidget::RequestRemoveSpell(int64 SpellId)
{
	if (bSplitViewShown)
	{
		UAcSpellBarWindows* Windows = GetSpellBarWindows();
		return Windows != nullptr && Windows->RemoveFromTab(SplitView.ActiveTab, SpellId);
	}
	return ActionBarDomain != nullptr && ActionBarDomain->RequestRemoveFavorite(SpellId);
}

EAcUiItemSlotDrop UAcActionBarWidget::DeliverSplitSpellTabDrop(UAcSpellDragOperation& Drag, int32 Tab,
	EAcUiItemSlotDrop Verdict)
{
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	if (Verdict == EAcUiItemSlotDrop::Accept)
	{
		// Appended to that tab, which stays as it is shown; a spell dragged off a tab moves (one v133 PLACE_IN_TAB).
		const bool bFromBar = Drag.Source == EAcSpellDragSource::ActionBar && Drag.SourceTab != Tab &&
			!UAcSpellBarWindows::TabId(Drag.SourceTab).IsEmpty();
		const bool bQueued = Windows != nullptr && (bFromBar
			? Windows->MoveSpellBetweenTabs(Drag.SourceTab, Tab, Drag.SpellId, INDEX_NONE)
			: Windows->AppendToTab(Tab, Drag.SpellId));
		if (!bQueued)
		{
			Verdict = EAcUiItemSlotDrop::Reject;
		}
	}
	if (Verdict == EAcUiItemSlotDrop::Reject && ActionBarDomain != nullptr)
	{
		const bool bPending = ActionBarDomain->IsFavoriteEditPending() || (Windows != nullptr && Windows->IsEditPending());
		ActionBarDomain->PostFavoriteRefusal(AcActionBarSpellTabDropRefusal(SplitView, Tab, &Drag, bPending,
			ActionBarDomain->GetSpellLearnedState(Drag.SpellId)));
	}
	return Verdict;
}

//~ The strip's drag and menu (the split view)

void UAcActionBarWidget::HandleStripTabDragStarted(int32 StripIndex, const FVector2D& ScreenPosition)
{
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	if (Windows != nullptr && TabOfStripIndex(StripIndex) != INDEX_NONE)
	{
		Windows->BeginTabDrag(*this, TabOfStripIndex(StripIndex), ScreenPosition);
	}
}

void UAcActionBarWidget::HandleStripTabDragMoved(int32 StripIndex, const FVector2D& ScreenPosition)
{
	(void)StripIndex;
	if (UAcSpellBarWindows* Windows = GetSpellBarWindows())
	{
		Windows->UpdateTabDrag(ScreenPosition);
	}
}

void UAcActionBarWidget::HandleStripTabDragReleased(int32 StripIndex, const FVector2D& ScreenPosition, int32 InsertIndex)
{
	// The service reads where it landed itself: any window's strip is a target, whichever strip it left.
	(void)StripIndex;
	(void)InsertIndex;
	if (UAcSpellBarWindows* Windows = GetSpellBarWindows())
	{
		Windows->EndTabDrag(ScreenPosition);
	}
}

void UAcActionBarWidget::HandleStripTabDragCancelled(int32 StripIndex)
{
	(void)StripIndex;
	if (UAcSpellBarWindows* Windows = GetSpellBarWindows())
	{
		Windows->CancelTabDrag();
	}
}

void UAcActionBarWidget::HandleStripTabContext(int32 StripIndex, const FVector2D& ScreenPosition)
{
	OpenSpellTabMenu(TabOfStripIndex(StripIndex), ScreenPosition);
}

void UAcActionBarWidget::OpenSpellTabMenu(int32 Tab, const FVector2D& ScreenPosition)
{
	const UAcSpellBarWindows* Windows = GetSpellBarWindows();
	if (SpellTabMenu == nullptr || Windows == nullptr || !IsSplitView() || UAcSpellBarWindows::TabId(Tab).IsEmpty())
	{
		return;
	}
	MenuTab = Tab;
	TArray<FAcUiMenuItem> Items;
	// The compact "< n >" header has no strip to drag a tab from: this is its way out (a disabled entry says why not).
	FAcUiMenuItem& PopOut = Items.AddDefaulted_GetRef();
	PopOut.Label = LOCTEXT("MenuPopOut", "Move to New Window");
	PopOut.Payload.Key = GAcSpellTabMenuPopOut;
	// #2655: rearranging the bars is Edit HUD's, as the tabs' drag is.
	const FText Locked = IsTabRearrangeUnlocked() ? FText::GetEmpty()
		: LOCTEXT("MenuNeedsEditHud", "Open Edit HUD to rearrange spell bars.");
	PopOut.DisabledReason = !Locked.IsEmpty() ? Locked : Windows->WhyCannotDetachTab(Tab);
	PopOut.bEnabled = PopOut.DisabledReason.IsEmpty();
	if (bSpellBarWindow)
	{
		FAcUiMenuItem& Return = Items.AddDefaulted_GetRef();
		Return.Label = LOCTEXT("MenuReturn", "Return to Spell Bar");
		Return.Payload.Key = GAcSpellTabMenuReturn;
		Return.DisabledReason = Locked;
		Return.bEnabled = Locked.IsEmpty();
	}
	SpellTabMenu->SetItems(Items);
	SpellTabMenu->OpenAt(ScreenPosition);
}

void UAcActionBarWidget::HandleSpellTabMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	const int32 Tab = MenuTab;
	MenuTab = INDEX_NONE;
	if (Windows == nullptr || Tab == INDEX_NONE || !IsTabRearrangeUnlocked())
	{
		return;
	}
	if (Payload.Key == GAcSpellTabMenuPopOut)
	{
		Windows->DetachTab(Tab, nullptr);
	}
	else if (Payload.Key == GAcSpellTabMenuReturn)
	{
		Windows->ReturnTab(Tab);
	}
}

FReply UAcActionBarWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// The compact stepper's number: a right press opens the shown tab's menu (it has no strip to right-click).
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && IsSplitView() && AppliedLayout.bCompact &&
		TabNumberBox != nullptr && TabNumberBox->GetCachedWidget().IsValid())
	{
		const FGeometry& Number = TabNumberBox->GetCachedGeometry();
		if (Number.IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
		{
			OpenSpellTabMenu(ShownSpellTab, InMouseEvent.GetScreenSpacePosition());
			return FReply::Handled();
		}
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

void UAcActionBarWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// #2590: a split window follows a tab's drag and is placed where it was released.
	TickWindowFollow();
	// #2655: Edit HUD came or went: the tabs drag only in it, and an "Only in Edit HUD" strip shows only in it.
	SyncTabDragUnlock();
	if (AreSpellTabsShown() != AppliedLayout.bTabs)
	{
		ApplyGridShape();
	}
	// #7443: the combat ticks follow the options screen, and Repeat Attacks pulses while a repeat runs.
	if (CombatPane && CombatPane->IsVisible())
	{
		const double NowSeconds = FPlatformTime::Seconds();
		RefreshCombatOptions(NowSeconds);
		// #8553: the band follows the character's skill and the option, and the flashes fade.
		RefreshCombatMeter(NowSeconds);
	}
	SyncActionBarExtentAbove();
}

void UAcActionBarWidget::SyncActionBarExtentAbove(bool bWithdraw)
{
	// A split window is not the bar the jump meter stands on.
	if (bSpellBarWindow)
	{
		return;
	}
	UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (!WindowManager)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	if (!WindowManager)
	{
		return;
	}
	// Only while the bar sits at its own zone (a moved or resized bar no longer stands under the meter's place) and
	// shows; a collapsed widget does not tick, so the hide and the teardown call this themselves.
	double Extent = 0.0;
	if (!bWithdraw && ActionBarFrame && GetPlacementOrigin() == EAcHudPlacementOrigin::Authored &&
		GetVisibility() != ESlateVisibility::Collapsed && !IsElementCollapsed())
	{
		Extent = AcUiHudZones::GetActionBarExtentAbove(ActionBarFrame->GetDesiredSize().Y, GetAppliedElementScale());
	}
	FAcUiHudZoneOptions Options = WindowManager->GetHudZoneOptions();
	if (Extent == LastActionBarExtentAbove && Options.ActionBarExtentAbove == Extent)
	{
		return;
	}
	LastActionBarExtentAbove = Extent;
	if (Options.ActionBarExtentAbove != Extent)
	{
		Options.ActionBarExtentAbove = Extent;
		WindowManager->SetHudZoneOptions(Options);
	}
}

bool UAcActionBarWidget::IsTabRearrangeUnlocked() const
{
	return IsSplitView() && IsHudLayoutUnlocked();
}

void UAcActionBarWidget::SyncTabDragUnlock()
{
	// #2655 (review 31: "unlike chat, i think should only be able to move spell bars around in edit hud mode"): a tab's
	// drag (off into a window, onto another strip, a window by its first tab) is a layout edit, so it is Edit HUD's
	// alone; outside it a press on a tab only shows that tab. Dragging spells is not affected.
	const bool bDraggable = IsTabRearrangeUnlocked();
	if (SpellTabs == nullptr || SpellTabs->AreTabsDraggable() == bDraggable)
	{
		return;
	}
	SpellTabs->SetTabsDraggable(bDraggable);
	UAcSpellBarWindows* Windows = GetSpellBarWindows();
	if (!bDraggable && Windows != nullptr && Windows->IsTabDragActive())
	{
		Windows->CancelTabDrag();
	}
}

//~ IAcUiTabGroupWindow

bool UAcActionBarWidget::GetTabScreenOrigin(const FString& TabId, FVector2D& OutOrigin) const
{
	const UWidget* Tab = SpellTabs != nullptr ? SpellTabs->GetTabButton(StripTabIds.IndexOfByKey(TabId)) : nullptr;
	if (Tab == nullptr || !Tab->GetCachedWidget().IsValid())
	{
		return false;
	}
	const FGeometry& Geometry = Tab->GetCachedGeometry();
	OutOrigin = FVector2D(Geometry.GetAbsolutePosition());
	return Geometry.GetLocalSize().X > 0.0;
}

bool UAcActionBarWidget::GetFollowGrabOrigin(FVector2D& OutOrigin) const
{
	return StripTabIds.Num() > 0 && GetTabScreenOrigin(StripTabIds[0], OutOrigin);
}

int32 UAcActionBarWidget::FindTabInsertIndex(const FVector2D& ScreenPosition) const
{
	// The compact stepper has no strip to drop on (its menu moves tabs instead); a hidden window takes nothing.
	const bool bStripShown = SpellTabs != nullptr && IsSplitView() && !AppliedLayout.bCompact &&
		GetVisibility() != ESlateVisibility::Collapsed && TabIndicators != nullptr && TabIndicators->IsVisible();
	return bStripShown ? SpellTabs->FindInsertIndex(ScreenPosition) : INDEX_NONE;
}

int32 UAcActionBarWidget::UpdateTabInsertMarker(const FVector2D& ScreenPosition)
{
	return FindTabInsertIndex(ScreenPosition) != INDEX_NONE ? SpellTabs->UpdateInsertMarker(ScreenPosition) : INDEX_NONE;
}

void UAcActionBarWidget::ClearTabInsertMarker()
{
	if (SpellTabs != nullptr)
	{
		SpellTabs->ClearInsertMarker();
	}
}

void UAcActionBarWidget::BeginTabDragFeedback(const FString& TabId)
{
	if (SpellTabs != nullptr)
	{
		SpellTabs->BeginTabDragFeedback(StripTabIds.IndexOfByKey(TabId));
	}
}

void UAcActionBarWidget::EndTabDragFeedback()
{
	if (SpellTabs != nullptr)
	{
		SpellTabs->EndTabDragFeedback();
	}
}

#undef LOCTEXT_NAMESPACE
