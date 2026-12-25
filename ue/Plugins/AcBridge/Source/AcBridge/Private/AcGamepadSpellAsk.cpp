#include "AcGamepadSpellAsk.h"

#include "AcActionBarDomain.h"
#include "AcUiModel.h"

#define LOCTEXT_NAMESPACE "MattekarGamepadCross"

/** The key of the tab a slot casts from. */
static int32 FindKey(const FAcGamepadCrosses::FPress& Press)
{
	return FAcGamepadCrosses::PlaceOf(Press.Set, Press.Button, true).Index;
}

static int32 FindHeldSpell(const UAcActionBarDomain& Bar, int32 Tab, int32 Key)
{
	TArray<int32> Spells;
	return Bar.GetKeyedSpells(Tab, Spells) && Spells.IsValidIndex(Key) ? Spells[Key] : 0;
}

void FAcGamepadSpellAsk::Start(int64 InSpellId, const FString& InName, const UAcActionBarDomain& Bar)
{
	*this = FAcGamepadSpellAsk();
	SpellId = InSpellId;
	Name = InName;
	Tab = Bar.GetKeyedTab();
}

void FAcGamepadSpellAsk::Press(const FAcGamepadCrosses::FPress& Pressed, UAcActionBarDomain& Bar, double Now)
{
	if (Pressed.Button == FAcGamepadCrosses::Cancel)
	{
		bCancelled = true;
	}
	if (bCancelled || IsAnswered())
	{
		return;
	}
	if (Pressed.Button >= FAcGamepadCrosses::SlotCount)
	{
		Tab = Bar.StepKeyedTab(Tab, Pressed.Button == FAcGamepadCrosses::NextTab ? 1 : -1);
		Note = FText::GetEmpty();
		return;
	}
	const int32 Key = FindKey(Pressed);
	const int32 Replaced = FindHeldSpell(Bar, Tab, Key);
	const FAcUiActionBarSpell* Found = nullptr;
	bool bHeld = false;
	if (const FAcUiActionBarState* State = Bar.GetActionBarState(); State && State->Tabs.IsValidIndex(Tab))
	{
		const TArray<FAcUiActionBarSpell>& Spells = State->Tabs[Tab].Spells;
		Found = Spells.FindByPredicate([Replaced](const FAcUiActionBarSpell& Each) { return Each.SpellId == Replaced; });
		bHeld = Spells.ContainsByPredicate([this](const FAcUiActionBarSpell& Each) { return Each.SpellId == SpellId; });
	}
	const FText ReplacedName = Found ? FText::FromString(Found->Name) : FText::GetEmpty();
	if (Replaced == SpellId)
	{
		Note = LOCTEXT("AlreadyThere", "It is already on this button");
	}
	else if (!Bar.CanPutSpell(SpellId, Tab, Key))
	{
		Note = bHeld ? LOCTEXT("OnlyTrades", "It is on this tab already: choose a button that has a spell")
			: LOCTEXT("NotYet", "Fill the buttons before this one first");
		return;
	}
	else if (!Bar.PutSpell(SpellId, Tab, Key))
	{
		Note = LOCTEXT("NotSent", "The spell couldn't be put on that button");
		return;
	}
	else
	{
		Note = Replaced == 0 ? LOCTEXT("Added", "Added")
			: FText::Format(bHeld ? LOCTEXT("Trades", "Trades places with {0}") : LOCTEXT("Replaces", "Replaces {0}"), ReplacedName);
	}
	Answer = Pressed;
	AnsweredAt = Now;
}

bool FAcGamepadSpellAsk::HasFailed(const UAcActionBarDomain& Bar) const
{
	return IsAnswered() && FindHeldSpell(Bar, Tab, FindKey(Answer)) != SpellId;
}

EAcGamepadCrossSet FAcGamepadSpellAsk::FindShownSet(EAcGamepadCrossSet Held) const
{
	return IsAnswered() ? Answer.Set : Held == EAcGamepadCrossSet::Both ? Held : EAcGamepadCrossSet::Right;
}

bool FAcGamepadSpellAsk::IsOffered(EAcGamepadCrossSet Set, int32 Slot, const UAcActionBarDomain& Bar) const
{
	const int32 Key = FindKey({Set, Slot});
	return FindHeldSpell(Bar, Tab, Key) != 0 || Bar.CanPutSpell(SpellId, Tab, Key);
}

FText FAcGamepadSpellAsk::GetTitle() const
{
	return FText::Format(LOCTEXT("Ask", "Put {0} on a Button"), FText::FromString(Name));
}

#undef LOCTEXT_NAMESPACE
