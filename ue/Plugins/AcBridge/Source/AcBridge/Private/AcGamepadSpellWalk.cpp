#include "AcGamepadSpellWalk.h"

void FAcGamepadSpellWalk::Press(const FKey& Key, bool bNext)
{
	Taken.Add(Key);
	Held = Key;
	bHeldNext = bNext;
	Repeat.Start();
	Steps.Add({bNext, true});
}

bool FAcGamepadSpellWalk::Release(const FKey& Key)
{
	if (Held == Key)
	{
		Held = FKey();
	}
	return Taken.Remove(Key) > 0;
}

void FAcGamepadSpellWalk::LetGo()
{
	Held = FKey();
	Steps.Reset();
}

TOptional<FAcGamepadSpellWalk::FStep> FAcGamepadSpellWalk::TakeStep(float DeltaSeconds)
{
	if (!Steps.IsEmpty())
	{
		const FStep Step = Steps[0];
		Steps.RemoveAt(0);
		return Step;
	}
	if (Held.IsValid() && Repeat.Advance(DeltaSeconds))
	{
		return FStep{bHeldNext, false};
	}
	return {};
}
