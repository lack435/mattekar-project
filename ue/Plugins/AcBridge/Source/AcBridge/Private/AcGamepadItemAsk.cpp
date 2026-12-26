#include "AcGamepadItemAsk.h"

#include "AcItemShortcutDomain.h"
#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarGamepadCross"

static int32 FindSlot(EAcGamepadCrossSet Set, int32 Button)
{
	return FAcGamepadCrosses::ShortcutOf(Set, Button);
}

void FAcGamepadItemAsk::Start(int64 InIid, const FString& InName, EAcGamepadCrossSet InFirstSet)
{
	*this = FAcGamepadItemAsk();
	Iid = InIid;
	Name = InName;
	FirstSet = InFirstSet;
}

bool FAcGamepadItemAsk::IsOffered(EAcGamepadCrossSet Set, int32 Slot, const UAcItemShortcutDomain& Shortcuts)
{
	const TArray<FAcItemShortcutSlotState>& Slots = Shortcuts.GetState().Slots;
	const int32 Index = FindSlot(Set, Slot);
	return Slots.IsValidIndex(Index) && Slots[Index].Kind != AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
}

void FAcGamepadItemAsk::Press(const FAcGamepadCrosses::FPress& Pressed, UAcItemShortcutDomain& Shortcuts, double Now)
{
	if (Pressed.Button == FAcGamepadCrosses::Cancel)
	{
		bCancelled = true;
	}
	if (bCancelled || IsAnswered() || Pressed.Button >= FAcGamepadCrosses::SlotCount ||
		!IsOffered(Pressed.Set, Pressed.Button, Shortcuts))
	{
		return;
	}
	const int32 Index = FindSlot(Pressed.Set, Pressed.Button);
	const int64 Replaced = static_cast<int64>(Shortcuts.GetState().Slots[Index].ObjectIid);
	FAcUiInventoryItem Item;
	const FText ReplacedName = Replaced != 0 && Shortcuts.FindItem(static_cast<uint32>(Replaced), Item)
		? FText::FromString(Item.Name) : FText::GetEmpty();
	if (Replaced == Iid)
	{
		Note = LOCTEXT("AlreadyThere", "It is already on this button");
	}
	else if (!Shortcuts.AssignItem(Index, static_cast<uint32>(Iid)))
	{
		Note = LOCTEXT("ItemNotSent", "The item couldn't be put on that button");
		return;
	}
	else
	{
		Note = ReplacedName.IsEmpty() ? LOCTEXT("Added", "Added")
			: FText::Format(LOCTEXT("Replaces", "Replaces {0}"), ReplacedName);
	}
	Answer = Pressed;
	AnsweredAt = Now;
}

EAcGamepadCrossSet FAcGamepadItemAsk::FindShownSet(EAcGamepadCrossSet Held) const
{
	return IsAnswered() ? Answer.Set : Held != EAcGamepadCrossSet::None ? Held : FirstSet;
}

FText FAcGamepadItemAsk::GetTitle() const
{
	return FText::Format(LOCTEXT("Ask", "Put {0} on a Button"), FText::FromString(Name));
}

#undef LOCTEXT_NAMESPACE
