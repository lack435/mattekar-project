// UAcActionBarDomain for a gamepad in the magic stance (#9506): the D-pad moves the selected spell along the tab in use
// and on into the next one that has spells. Every step is a selection the mouse could make by a click.

#include "AcActionBarDomain.h"

#include "AcActionBar.h"
#include "AcActionBarSpellDrop.h"
#include "AcSpellBarWindows.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END
#include "HAL/PlatformTime.h"

static const FAcUiActionBarState* FindShownSpells(const UAcActionBarDomain& Domain)
{
	const FAcUiActionBarState* Bar = Domain.GetActionBarState();
	return Bar && Bar->bValid && Bar->bSpellsValid && Bar->Presentation == EAcUiActionBarPresentation::Spell ? Bar : nullptr;
}

int32 UAcActionBarDomain::GetTabInUse() const
{
	const FAcUiActionBarState* Bar = GetActionBarState();
	const int32 Tab = SpellBarWindows && SpellBarWindows->IsSplit()
		? SpellBarWindows->GetShownTab(SpellBarWindows->GetLastUsedWindow()) : Bar ? Bar->ActiveTab : INDEX_NONE;
	return Bar && Bar->Tabs.IsValidIndex(Tab) ? Tab : INDEX_NONE;
}

UAcActionBarDomain::FSpellInUse UAcActionBarDomain::FindSpellInUse() const
{
	FSpellInUse Found;
	const FAcUiActionBarState* Bar = FindShownSpells(*this);
	Found.Tab = Bar ? GetTabInUse() : INDEX_NONE;
	const UAcActionBarWidget* Window = GetLastUsedSpellBarWindow();
	if (Found.Tab == INDEX_NONE || !Window)
	{
		return Found;
	}
	Found.Spells = Window->ReadSpells(*Bar, Found.Tab);
	Found.bHasEndowment = Window->IsEndowmentShown();
	const FAcUiActionBarTab& Tab = Bar->Tabs[Found.Tab];
	if (Found.bHasEndowment && Bar->Endowment.IsSelectedOn(Found.Tab))
	{
		Found.Spell = &Bar->Endowment.Spell;
		Found.bEndowment = true;
		return Found;
	}
	Found.Place = Tab.SelectedSpellId > 0 ? Found.Spells.IndexOfByKey(Tab.SelectedSpellId) : INDEX_NONE;
	Found.Spell = Found.Place == INDEX_NONE ? nullptr : Tab.Spells.FindByPredicate(
		[&Tab](const FAcUiActionBarSpell& Each) { return Each.SpellId == Tab.SelectedSpellId; });
	return Found;
}

int64 UAcActionBarDomain::FindOpeningSpell() const
{
	// The spell table's flags, and the target type of a creature.
	constexpr uint32 BeneficialOrSelf = 0x4u | 0x8u;
	constexpr uint32 Creature = 0x10u;
	const FAcUiActionBarState* Bar = GetActionBarState();
	const int32 TabInUse = Bar && Bar->bValid && Bar->bSpellsValid ? GetTabInUse() : INDEX_NONE;
	if (TabInUse == INDEX_NONE || (Bar->Endowment.bPresent && Bar->Endowment.IsSelectedOn(TabInUse)))
	{
		return 0;
	}
	const FAcUiActionBarTab& Tab = Bar->Tabs[TabInUse];
	const FAcUiActionBarSpell* Spell = Tab.SelectedSpellId > 0 ? Tab.Spells.FindByPredicate(
		[&Tab](const FAcUiActionBarSpell& Each) { return Each.SpellId == Tab.SelectedSpellId; }) : nullptr;
	return Spell && Spell->bMetadataValid && !(static_cast<uint32>(Spell->Bitfield) & BeneficialOrSelf) &&
		(static_cast<uint32>(Spell->TargetType) & Creature) ? Spell->SpellId : 0;
}

bool UAcActionBarDomain::SelectSpellInUse(int32 Tab, int64 SpellId)
{
	const bool bEndowment = SpellId == 0;
	if (SpellBarWindows && SpellBarWindows->IsSplit())
	{
		return bEndowment ? SpellBarWindows->SelectEndowmentOnTab(Tab) : SpellBarWindows->SelectOnTab(Tab, SpellId);
	}
	return bEndowment ? SendEndowmentSelection(Tab) : SendSpellSelection(SpellId);
}

bool UAcActionBarDomain::OpenTabForGamepad(int32 Tab)
{
	if (Tab == GetTabInUse())
	{
		return true;
	}
	if (SpellBarWindows && SpellBarWindows->IsSplit())
	{
		const FString Window = SpellBarWindows->GetTabWindow(Tab);
		if (!SpellBarWindows->ShowTab(Window, Tab))
		{
			return false;
		}
		SpellBarWindows->NoteWindowUsed(Window);
		return true;
	}
	return RequestSelectSpellTab(Tab);
}

bool UAcActionBarDomain::SelectSpellAhead(int32 Tab, int64 SpellId)
{
	const bool bOpen = Tab == GetTabInUse();
	if (bOpen && !SelectSpellInUse(Tab, SpellId))
	{
		return false;
	}
	SpellAhead = FSpellAhead{Tab, SpellId, bOpen, FPlatformTime::Seconds()};
	return true;
}

bool UAcActionBarDomain::SettleSpellForGamepad()
{
	// Longer than any answer takes: what has not come by then was refused.
	constexpr double AnswerSeconds = 1.0;
	// Any change still on its way: a tab asked for meanwhile would only be queued. It has its own time limit.
	const bool bAnswered = !FavoriteEdit.IsPending();
	if (!SpellAhead)
	{
		return bAnswered;
	}
	const FSpellInUse Now = FindSpellInUse();
	if (Now.Tab == SpellAhead->Tab && !SpellAhead->bSent)
	{
		SpellAhead->bSent = true;
		if (!SelectSpellInUse(SpellAhead->Tab, SpellAhead->SpellId))
		{
			SpellAhead.Reset();
			return bAnswered;
		}
	}
	const FSpellInUse Shown = FindSpellInUse();
	const bool bShown = Shown.Tab == SpellAhead->Tab && (SpellAhead->SpellId == INDEX_NONE || (SpellAhead->SpellId == 0 ? Shown.bEndowment : Shown.Spell && !Shown.bEndowment && Shown.Spell->SpellId == SpellAhead->SpellId));
	if (bShown || FPlatformTime::Seconds() - SpellAhead->AskedSeconds > AnswerSeconds)
	{
		SpellAhead.Reset();
	}
	return !SpellAhead && bAnswered;
}

bool UAcActionBarDomain::StepSpellForGamepad(bool bNext, bool bMayCross)
{
	const FSpellInUse Now = FindSpellInUse();
	if (Now.Tab == INDEX_NONE)
	{
		return false;
	}
	if (!Now.Spell && !Now.Spells.IsEmpty())
	{
		return SelectSpellAhead(Now.Tab, Now.Spells[0]);
	}
	// The caster's own spell is the place before the first.
	const int32 Place = !Now.Spell || Now.bEndowment ? INDEX_NONE : Now.Place;
	if (bNext && Now.Spells.IsValidIndex(Place + 1))
	{
		return SelectSpellAhead(Now.Tab, Now.Spells[Place + 1]);
	}
	if (!bNext && Place > 0)
	{
		return SelectSpellAhead(Now.Tab, Now.Spells[Place - 1]);
	}
	if (Now.bHasEndowment && !Now.bEndowment && (!bNext || !Now.Spell))
	{
		return SelectSpellAhead(Now.Tab, 0);
	}
	if (!bMayCross)
	{
		return false;
	}
	const FAcUiActionBarState& Bar = *GetActionBarState();
	const int32 Count = FMath::Min<int32>(Bar.Tabs.Num(), AC_ACTION_BAR_TAB_COUNT);
	for (int32 Step = 1; Step <= Count; ++Step)
	{
		const int32 Tab = (Now.Tab + (bNext ? Step : Count - Step)) % Count;
		if (Bar.Tabs[Tab].Spells.IsEmpty())
		{
			continue;
		}
		if (!OpenTabForGamepad(Tab))
		{
			return false;
		}
		const UAcActionBarWidget* Window = GetLastUsedSpellBarWindow();
		const TArray<int64> Spells = Window ? Window->ReadSpells(Bar, Tab) : TArray<int64>();
		return !Spells.IsEmpty() && SelectSpellAhead(Tab, bNext ? Spells[0] : Spells.Last());
	}
	return false;
}

bool UAcActionBarDomain::ChooseNextTabForGamepad()
{
	const FAcUiActionBarState* Bar = FindShownSpells(*this);
	const int32 Now = FindSpellInUse().Tab;
	const int32 Count = Bar ? FMath::Min<int32>(Bar->Tabs.Num(), AC_ACTION_BAR_TAB_COUNT) : 0;
	for (int32 Step = 1; Now != INDEX_NONE && Step < Count; ++Step)
	{
		if (const int32 Tab = (Now + Step) % Count; !Bar->Tabs[Tab].Spells.IsEmpty())
		{
			return ChooseTabForGamepad(Tab);
		}
	}
	return false;
}

bool UAcActionBarDomain::ChooseTabForGamepad(int32 Tab)
{
	const FAcUiActionBarState* Bar = FindShownSpells(*this);
	if (!Bar || !Bar->Tabs.IsValidIndex(Tab) || !OpenTabForGamepad(Tab))
	{
		return false;
	}
	const UAcActionBarWidget* Window = GetLastUsedSpellBarWindow();
	const TArray<int64> Spells = Window ? Window->ReadSpells(*Bar, Tab) : TArray<int64>();
	if (!Spells.IsEmpty() && !Spells.Contains(Bar->Tabs[Tab].SelectedSpellId) && !Bar->Endowment.IsSelectedOn(Tab))
	{
		// Never used yet: the cast button has something to cast.
		SelectSpellAhead(Tab, Spells[0]);
	}
	else
	{
		SpellAhead = FSpellAhead{Tab, INDEX_NONE, true, FPlatformTime::Seconds()};
	}
	return true;
}

void UAcActionBarDomain::SetShownForPlacing(bool bShown)
{
	if (bShown == bShownForPlacing)
	{
		return;
	}
	bShownForPlacing = bShown;
	PlacingBar.Reset();
	if (SpellBarWindows)
	{
		SpellBarWindows->NotifyWindows();
	}
	else if (ActionBarWidget)
	{
		ActionBarWidget->RefreshSplitView();
	}
}

const FAcUiActionBarState& UAcActionBarDomain::AsShown(const FAcUiActionBarState& Bar) const
{
	if (!bShownForPlacing || Bar.Presentation == EAcUiActionBarPresentation::Spell)
	{
		return Bar;
	}
	if (!PlacingBar)
	{
		PlacingBar = MakePimpl<FAcUiActionBarState>();
	}
	*PlacingBar = Bar;
	PlacingBar->Presentation = EAcUiActionBarPresentation::Spell;
	PlacingFrame = GFrameCounter;
	return *PlacingBar;
}

bool UAcActionBarDomain::AwaitsSpellBar() const
{
	return FavoriteEdit.IsPending() || (SpellBarWindows && SpellBarWindows->IsEditPending());
}

EAcUiItemSlotDrop UAcActionBarDomain::PutSpellForGamepad(UAcSpellDragOperation& Drag, int32 Place)
{
	UAcActionBarWidget* Window = GetLastUsedSpellBarWindow();
	const FAcUiActionBarState* Bar = FindShownSpells(*this);
	const int32 Tab = Bar ? GetTabInUse() : INDEX_NONE;
	if (!Window || Tab == INDEX_NONE)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	const bool bSplit = SpellBarWindows && SpellBarWindows->IsSplit();
	if (bSplit || Drag.Source != EAcSpellDragSource::ActionBar || Drag.SourceTab == Tab)
	{
		return Window->DeliverSpellDrop(Drag, Place);
	}
	// A mouse can't carry a spell from one tab of a single bar to a place on another.
	if (Bar->Tabs[Tab].Spells.ContainsByPredicate([&Drag](const FAcUiActionBarSpell& Each) { return Each.SpellId == Drag.SpellId; }))
	{
		PostFavoriteRefusal(AcActionBarSpellTabDropFeedback(AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB, false));
		return EAcUiItemSlotDrop::Reject;
	}
	// Nor one that is forgotten.
	if (GetSpellLearnedState(Drag.SpellId) == 0 || !RequestPlaceInTab(Drag.SpellId, Tab, Place, Drag.SourceTab))
	{
		PostFavoriteRefusal(AcActionBarSpellDropRefusal(*Bar, AwaitsSpellBar(), GetSpellLearnedState(Drag.SpellId)));
		return EAcUiItemSlotDrop::Reject;
	}
	return EAcUiItemSlotDrop::Accept;
}
