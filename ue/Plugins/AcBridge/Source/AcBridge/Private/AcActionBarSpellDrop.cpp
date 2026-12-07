#include "AcActionBarSpellDrop.h"

#include "AcHudVisibility.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "MattekarCursorSubsystem.h"
#include "Kit/AcUiItemSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

EAcUiItemSlotDrop AcActionBarSpellDropVerdict(const FAcUiActionBarState& Bar, int32 InsertIndex,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned)
{
	if (!Drag || Drag->SpellId <= 0)
	{
		return EAcUiItemSlotDrop::None;
	}
	const bool bSpellBar = Bar.bValid && Bar.bSpellsValid &&
		Bar.Presentation == EAcUiActionBarPresentation::Spell && Bar.Tabs.IsValidIndex(Bar.ActiveTab);
	if (!bSpellBar)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	const FAcUiActionBarTab& Tab = Bar.Tabs[Bar.ActiveTab];
	const int32 Count = Tab.Spells.Num();
	// A truncated tab shows fewer spells than the client holds: an index here would not be the
	// client's index, so the bar refuses rather than guess.
	if (Bar.bTruncated || Tab.SourceCount != Count)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	if (InsertIndex < 0 || InsertIndex > Count)
	{
		return EAcUiItemSlotDrop::None;
	}
	// A spell already on the tab moves; dropped just before or just after itself, it stays put.
	const int32 Existing = Tab.Spells.IndexOfByPredicate(
		[Drag](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == Drag->SpellId; });
	if (Existing != INDEX_NONE && (InsertIndex == Existing || InsertIndex == Existing + 1))
	{
		return EAcUiItemSlotDrop::None;
	}
	if (bEditPending || Learned == 0)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	return EAcUiItemSlotDrop::Accept;
}

FText AcActionBarSpellDropRefusal(const FAcUiActionBarState& Bar, bool bEditPending, int32 Learned)
{
	const bool bSpellBar = Bar.bValid && Bar.bSpellsValid &&
		Bar.Presentation == EAcUiActionBarPresentation::Spell && Bar.Tabs.IsValidIndex(Bar.ActiveTab);
	if (!bSpellBar)
	{
		return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_STALE, false);
	}
	const FAcUiActionBarTab& Tab = Bar.Tabs[Bar.ActiveTab];
	if (Bar.bTruncated || Tab.SourceCount != Tab.Spells.Num())
	{
		return NSLOCTEXT("MattekarActionBar", "DropTruncated",
			"This tab holds more spells than the bar can show, so it can't be changed here.");
	}
	if (bEditPending)
	{
		return NSLOCTEXT("MattekarActionBar", "DropPending", "Wait for your last change to the spell bar.");
	}
	if (Learned == 0)
	{
		return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_NOT_LEARNED, false);
	}
	return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_UNAVAILABLE, false);
}

static bool IsSpellBar(const FAcUiActionBarState& Bar)
{
	return Bar.bValid && Bar.bSpellsValid && Bar.Presentation == EAcUiActionBarPresentation::Spell &&
		Bar.Tabs.IsValidIndex(Bar.ActiveTab);
}

/**
 * The target tab shows fewer spells than it holds: whether it already has one is not known here. The bar's
 * own TRUNCATED flag is the whole transport's (every tab's), so a complete target tab is judged by itself.
 */
static bool IsTabTruncated(const FAcUiActionBarTab& Tab)
{
	return Tab.SourceCount != Tab.Spells.Num();
}

static bool TabHoldsSpell(const FAcUiActionBarTab& Tab, int64 SpellId)
{
	return Tab.Spells.ContainsByPredicate([SpellId](const FAcUiActionBarSpell& Spell) { return Spell.SpellId == SpellId; });
}

EAcUiItemSlotDrop AcActionBarSpellTabDropVerdict(const FAcUiActionBarState& Bar, int32 Tab,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned)
{
	if (!Drag || Drag->SpellId <= 0)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (!IsSpellBar(Bar))
	{
		return EAcUiItemSlotDrop::Reject;
	}
	if (!Bar.Tabs.IsValidIndex(Tab) || Tab >= AC_ACTION_BAR_TAB_COUNT)
	{
		return EAcUiItemSlotDrop::None;
	}
	const FAcUiActionBarTab& Target = Bar.Tabs[Tab];
	if (Tab == Bar.ActiveTab || IsTabTruncated(Target) || TabHoldsSpell(Target, Drag->SpellId) || bEditPending ||
		Learned == 0)
	{
		return EAcUiItemSlotDrop::Reject;
	}
	return EAcUiItemSlotDrop::Accept;
}

FText AcActionBarSpellTabDropRefusal(const FAcUiActionBarState& Bar, int32 Tab,
	const UAcSpellDragOperation* Drag, bool bEditPending, int32 Learned)
{
	if (!IsSpellBar(Bar))
	{
		return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_STALE, false);
	}
	if (!Bar.Tabs.IsValidIndex(Tab))
	{
		return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_INVALID, false);
	}
	const FAcUiActionBarTab& Target = Bar.Tabs[Tab];
	if (Tab == Bar.ActiveTab)
	{
		return NSLOCTEXT("MattekarActionBar", "TabDropOpen", "That tab is open. Drop the spell on the bar instead.");
	}
	if (IsTabTruncated(Target))
	{
		return NSLOCTEXT("MattekarActionBar", "DropTruncated",
			"This tab holds more spells than the bar can show, so it can't be changed here.");
	}
	if (Drag != nullptr && TabHoldsSpell(Target, Drag->SpellId))
	{
		return FText::Format(NSLOCTEXT("MattekarActionBar", "TabDropDuplicate", "Tab {0} already has that spell."),
			FText::AsNumber(Tab + 1));
	}
	if (bEditPending)
	{
		return NSLOCTEXT("MattekarActionBar", "DropPending", "Wait for your last change to the spell bar.");
	}
	if (Learned == 0)
	{
		return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_NOT_LEARNED, false);
	}
	return AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_UNAVAILABLE, false);
}

FText AcActionBarSpellTabDropFeedback(uint32 Result, bool bTimedOut)
{
	if (!bTimedOut && Result == AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB)
	{
		return NSLOCTEXT("MattekarActionBar", "TabDropAlreadyThere", "That tab already has that spell.");
	}
	return AcActionBarSpellFeedback(Result, bTimedOut);
}

FText AcActionBarSpellFeedback(uint32 Result, bool bTimedOut)
{
	if (bTimedOut)
	{
		return NSLOCTEXT("MattekarActionBar", "EditNoAnswer", "The game didn't answer. Try again.");
	}
	switch (Result)
	{
	case AC_SPELL_FAVORITE_RESULT_STALE:
		return NSLOCTEXT("MattekarActionBar", "EditStale", "Your spell bar changed. Try again.");
	case AC_SPELL_FAVORITE_RESULT_NOT_LEARNED:
		return NSLOCTEXT("MattekarActionBar", "EditNotLearned", "You haven't learned that spell.");
	case AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB:
		return NSLOCTEXT("MattekarActionBar", "EditNotInTab", "That spell isn't on this tab.");
	case AC_SPELL_FAVORITE_RESULT_INVALID:
		return NSLOCTEXT("MattekarActionBar", "EditInvalid", "That spell can't go there.");
	case AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD:
		return NSLOCTEXT("MattekarActionBar", "EditNotInWorld", "Your spell bar can't change until you're in the world.");
	case AC_SPELL_FAVORITE_RESULT_FAULTED:
		return NSLOCTEXT("MattekarActionBar", "EditFaulted",
			"Couldn't change your spell bar. Restart the game to edit it again.");
	case AC_SPELL_FAVORITE_RESULT_UNAVAILABLE:
		return NSLOCTEXT("MattekarActionBar", "EditUnavailable", "Your spell bar can't be changed right now.");
	default:
		return FText::GetEmpty();
	}
}

FText AcActionBarSpellTabFeedback(uint32 Result, bool bTimedOut)
{
	if (bTimedOut)
	{
		return NSLOCTEXT("MattekarActionBar", "TabNoAnswer", "The game didn't answer. Try again.");
	}
	switch (Result)
	{
	case AC_SPELL_FAVORITE_RESULT_APPLIED:
	case AC_SPELL_FAVORITE_RESULT_UNCHANGED:
	case AC_SPELL_FAVORITE_RESULT_NONE:
		return FText::GetEmpty();
	case AC_SPELL_FAVORITE_RESULT_STALE:
		return NSLOCTEXT("MattekarActionBar", "TabStale", "Spell tabs change only in magic stance.");
	case AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD:
		return NSLOCTEXT("MattekarActionBar", "TabNotInWorld", "Your spell tabs can't change until you're in the world.");
	case AC_SPELL_FAVORITE_RESULT_FAULTED:
		return NSLOCTEXT("MattekarActionBar", "TabFaulted",
			"Couldn't switch spell tabs. Restart the game to switch them again.");
	default:
		return NSLOCTEXT("MattekarActionBar", "TabUnavailable", "Your spell tabs can't be switched right now.");
	}
}

int32 AcActionBarSpellTabTarget(int32 ActiveTab, int32 TabCount, EAcSpellTabStep Step)
{
	if (ActiveTab < 0 || ActiveTab >= TabCount)
	{
		return INDEX_NONE;
	}
	switch (Step)
	{
	case EAcSpellTabStep::Next:
		return (ActiveTab + 1) % TabCount;
	case EAcSpellTabStep::Previous:
		return (ActiveTab + TabCount - 1) % TabCount;
	case EAcSpellTabStep::First:
		return 0;
	case EAcSpellTabStep::Last:
		return TabCount - 1;
	}
	return INDEX_NONE;
}

bool FAcSpellFavoriteEditTracker::Begin(uint32 Seq, double Now)
{
	if (IsPending() || Seq == 0u)
	{
		return false;
	}
	PendingSeq = Seq;
	StartedSeconds = Now;
	return true;
}

bool FAcSpellFavoriteEditTracker::Settle(bool bAckValid, uint32 AckSeq, uint32 AckResult, double Now,
	uint32& OutResult, bool& bOutTimedOut)
{
	if (!IsPending())
	{
		return false;
	}
	if (bAckValid && AckSeq == PendingSeq)
	{
		OutResult = AckResult;
		bOutTimedOut = false;
		Reset();
		return true;
	}
	if (Now - StartedSeconds >= TimeoutSeconds)
	{
		OutResult = AC_SPELL_FAVORITE_RESULT_NONE;
		bOutTimedOut = true;
		Reset();
		return true;
	}
	return false;
}

UAcSpellDragOperation* AcSpellDrag::MakeOperation(UObject& Outer, const UWorld* World, int64 SpellId,
	int64 IconId, int32 IconPowerLevel, const FString& Name, const FAcUiItemArt& Art)
{
	UAcSpellDragOperation* Operation = NewObject<UAcSpellDragOperation>(&Outer);
	Operation->SpellId = SpellId;
	Operation->IconId = IconId;
	Operation->IconPowerLevel = IconPowerLevel;
	Operation->Name = Name;
	if (Art.Base && !AcHudVisibility::IsOriginalViewPresented(World))
	{
		// The spell as its slot shows it (#2334): bubble, filled icon and mark, on a borderless kit slot.
		UAcUiItemSlot* Picture = NewObject<UAcUiItemSlot>(Operation);
		Picture->SetTileSize(static_cast<int32>(PictureSize));
		Picture->SetArtInset(0);
		Picture->SetArt(Art);
		Picture->SetVisibility(ESlateVisibility::HitTestInvisible);
		Operation->DefaultDragVisual = Picture;
		// The hotspot 75% across and down the picture, as every item drag's (the design call, review S6).
		Operation->Pivot = EDragPivot::BottomRight;
		Operation->Offset = FVector2D(0.25f, 0.25f);
	}
	if (UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr)
	{
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Operation->BeginCursorLease(*Cursor, TEXT("spell_drag"));
		}
	}
	return Operation;
}
