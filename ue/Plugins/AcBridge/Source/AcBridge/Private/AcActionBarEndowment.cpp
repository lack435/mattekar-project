// #3209: the spell bar's endowment. Retail's spell bar (gmSpellcastingUI) shows one more icon beside the open tab's
// favorites while the player wields a caster whose Use casts a spell: the spell's icon with the caster's over it. A
// click makes it the tab's selection (each tab keeps its own), a double-click or the cast key casts it with the
// caster's Use, which leaves the caster wielded (a double-click on the worn caster in the Inventory takes it off,
// #2613), and the spell-selection keys step through it before the tab's first spell. Mattekar shows it in a fixed
// slot at the row's left: on every tab of the spell bar, or in Split mode in the window holding tab 1.

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcSpellBarWindows.h"
#include "AcUiModel.h"
#include "Components/SizeBox.h"
#include "Kit/AcUiItemSlot.h"

static bool AcIsSpellPaneShown(const FAcUiActionBarState& Bar)
{
	return Bar.bValid && Bar.bSpellsValid && Bar.Presentation == EAcUiActionBarPresentation::Spell &&
		Bar.Tabs.IsValidIndex(Bar.ActiveTab);
}

bool UAcActionBarWidget::IsEndowmentShown() const
{
	const FAcUiActionBarState* Bar = GetShownBar();
	if (Bar == nullptr || !Bar->Endowment.bPresent || !AcIsSpellPaneShown(*Bar))
	{
		return false;
	}
	if (!IsSplitView())
	{
		return !bSpellBarWindow;
	}
	// Split mode: with tab 1, wherever it sits (the user's decision, #3209).
	const UAcSpellBarWindows* Windows = GetSpellBarWindows();
	return Windows != nullptr && Windows->GetTabWindow(0) == GetWindowKey();
}

bool UAcActionBarWidget::SelectEndowment()
{
	const FAcUiActionBarState* Bar = GetShownBar();
	if (ActionBarDomain == nullptr || Bar == nullptr || !IsEndowmentShown())
	{
		return false;
	}
	if (IsSplitView())
	{
		// The tab this window shows, which may not be retail's open tab: the dispatch opens it first.
		NoteSplitWindowUsed();
		UAcSpellBarWindows* Windows = GetSpellBarWindows();
		return Windows != nullptr && Windows->SelectEndowmentOnTab(Bar->ActiveTab);
	}
	return ActionBarDomain->SendEndowmentSelection(Bar->ActiveTab);
}

bool UAcActionBarWidget::CastEndowment()
{
	if (ActionBarDomain == nullptr || !IsEndowmentShown())
	{
		return false;
	}
	if (IsSplitView())
	{
		NoteSplitWindowUsed();
	}
	// The caster's Use needs no open tab, so the split view casts it without a tab switch.
	return ActionBarDomain->SendEndowmentCast();
}

void UAcActionBarWidget::ApplyEndowment(const FAcUiActionBarState& View)
{
	if (EndowmentBox == nullptr || EndowmentSlot == nullptr)
	{
		return;
	}
	const bool bShown = IsEndowmentShown();
	if (bShown)
	{
		const FAcUiSpellEndowment& Endowment = View.Endowment;
		const FAcUiItemArt Art = ActionBarDomain != nullptr ? ActionBarDomain->EndowmentArt(Endowment) : FAcUiItemArt();
		const FString ItemName = ActionBarDomain != nullptr ? ActionBarDomain->GetEndowmentItemName(Endowment.ItemIid)
			: FString();
		EndowmentSlot->ApplyEndowment(Endowment.Spell, ItemName, Endowment.IsSelectedOn(View.ActiveTab), Art);
	}
	EndowmentBox->SetVisibility(bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	// The row makes room for it (or gives the room back) in the same paint.
	ApplyGridShape();
}

int32 UAcActionBarWidget::StepWithEndowment(TConstArrayView<int32> Order, int32 Current, bool bEndowmentSelected,
	bool bNext)
{
	// Retail's NextSpellSelection / PrevSpellSelection: the endowment sits before the first spell, and the step wraps.
	TArray<int32, TInlineAllocator<64>> Places;
	Places.Add(UAcActionBarSlotWidget::EndowmentSlotIndex);
	Places.Append(Order.GetData(), Order.Num());
	const int32 At = Places.IndexOfByKey(bEndowmentSelected ? UAcActionBarSlotWidget::EndowmentSlotIndex : Current);
	if (At == INDEX_NONE)
	{
		// Nothing selected: the first place, as retail's FirstSpellSelection selects the endowment first.
		return Places[0];
	}
	const int32 Count = Places.Num();
	return Places[bNext ? (At + 1) % Count : (At + Count - 1) % Count];
}
