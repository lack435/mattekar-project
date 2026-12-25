#include "AcGamepadCross.h"

#include "AcInputActionCatalog.h"

FKey FAcGamepadCrosses::ButtonKey(int32 Button)
{
	static const FKey Keys[] = {
		EKeys::Gamepad_DPad_Left, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Right, EKeys::Gamepad_DPad_Down,
		EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Top, EKeys::Gamepad_FaceButton_Right,
		EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_LeftShoulder, EKeys::Gamepad_RightShoulder};
	static_assert(UE_ARRAY_COUNT(Keys) == NextTab + 1, "a key for each slot and tab step");
	return Button >= 0 && Button <= NextTab ? Keys[Button] : FKey();
}

FAcGamepadCrossPlace FAcGamepadCrosses::PlaceOf(EAcGamepadCrossSet Set, int32 Slot, bool bMagicStance)
{
	if (Set == EAcGamepadCrossSet::None || Slot < 0 || Slot >= SlotCount)
	{
		return {};
	}
	const bool bSpell = bMagicStance && Set != EAcGamepadCrossSet::Left;
	const int32 Page = Set == EAcGamepadCrossSet::Left ? 0 : (Set == EAcGamepadCrossSet::Both ? 2 : 1) - (bSpell ? 1 : 0);
	const int32 Index = Page * SlotCount + Slot;
	return {bSpell, bSpell || Index < AcInputActionCatalog::ItemShortcutKeyCount ? Index : INDEX_NONE};
}

void FAcGamepadCrosses::HoldTrigger(EAcGamepadCrossTrigger Trigger, const FKey& Key)
{
	(Trigger == EAcGamepadCrossTrigger::Left ? LeftTriggers : RightTriggers).Add(Key);
}

EAcGamepadCrossSet FAcGamepadCrosses::GetSet() const
{
	return LeftTriggers.IsEmpty() ? (RightTriggers.IsEmpty() ? EAcGamepadCrossSet::None : EAcGamepadCrossSet::Right)
		: (RightTriggers.IsEmpty() ? EAcGamepadCrossSet::Left : EAcGamepadCrossSet::Both);
}

bool FAcGamepadCrosses::Press(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return Taken.Contains(Key);
	}
	// A new press: the release of an older one was lost (the window was inactive).
	Taken.Remove(Key);
	if (bAsking)
	{
		Taken.Add(Key);
		Answer(Key);
		return true;
	}
	const EAcGamepadCrossSet Set = GetSet();
	if (Set == EAcGamepadCrossSet::None)
	{
		return false;
	}
	const int32 Buttons = bMagicStance && Set != EAcGamepadCrossSet::Left ? NextTab + 1 : SlotCount;
	for (int32 Button = 0; Button < Buttons; ++Button)
	{
		if (ButtonKey(Button) == Key)
		{
			// An empty slot takes its button too: with a set open the button means that slot and nothing else.
			Taken.Add(Key);
			Presses.Add({Set, Button});
			return true;
		}
	}
	return false;
}

void FAcGamepadCrosses::Answer(const FKey& Key)
{
	const EAcGamepadCrossSet Set = GetSet();
	const bool bSpells = Set == EAcGamepadCrossSet::Right || Set == EAcGamepadCrossSet::Both;
	for (int32 Button = bSpells ? 0 : SlotCount; Button <= NextTab; ++Button)
	{
		if (ButtonKey(Button) == Key)
		{
			Presses.Add({Set, Button});
			return;
		}
	}
	if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		Presses.Add({Set, Cancel});
	}
}

void FAcGamepadCrosses::Ask()
{
	LetGo();
	bAsking = true;
	bAnswered = false;
}

void FAcGamepadCrosses::StopAsking()
{
	bAsking = false;
	LetGo();
}

bool FAcGamepadCrosses::EndAnswerWith(const FKey& Key)
{
	const bool bSteps = Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down ||
		Key == EKeys::Gamepad_DPad_Left || Key == EKeys::Gamepad_DPad_Right;
	const bool bEaten = !bSteps && Press(Key, false);
	StopAsking();
	return bEaten;
}

bool FAcGamepadCrosses::Release(const FKey& Key)
{
	LeftTriggers.Remove(Key);
	RightTriggers.Remove(Key);
	return Taken.Remove(Key) > 0;
}

TArray<FAcGamepadCrosses::FPress> FAcGamepadCrosses::TakePresses()
{
	return MoveTemp(Presses);
}

void FAcGamepadCrosses::LetGo()
{
	LeftTriggers.Reset();
	RightTriggers.Reset();
	Presses.Reset();
}
