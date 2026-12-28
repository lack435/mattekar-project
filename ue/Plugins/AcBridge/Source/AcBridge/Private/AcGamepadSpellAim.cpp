#include "AcGamepadSpellAim.h"

#include "AcGamepadWheel.h"

void FAcGamepadSpellAim::Hold(const FKey& Key, int64 SpellId)
{
	Held = FHeld{Key, SpellId};
}

TOptional<int64> FAcGamepadSpellAim::Release(const FKey& Key)
{
	if (!Held || Held->Key != Key)
	{
		return {};
	}
	const int64 SpellId = Held->SpellId;
	Held.Reset();
	return SpellId;
}

TOptional<int64> FAcGamepadSpellAim::Tick(float DeltaSeconds)
{
	if (!Held || (Held->Seconds += DeltaSeconds) < FAcGamepadWheel::HoldSeconds)
	{
		return {};
	}
	const int64 SpellId = Held->SpellId;
	Held.Reset();
	return SpellId;
}

void FAcGamepadSpellAim::Choose(int64 SpellId, TArray<uint32> NewChoices)
{
	Spell = SpellId;
	Choices = MoveTemp(NewChoices);
	Target = GetCaster();
}

void FAcGamepadSpellAim::Follow(int64 SpellId, TArray<uint32> NewChoices)
{
	if (!IsChoosing())
	{
		return;
	}
	if (SpellId != Spell || NewChoices.Num() < 2)
	{
		Stop();
		return;
	}
	Choices = MoveTemp(NewChoices);
	if (!Choices.Contains(Target))
	{
		// Taken off meanwhile.
		Target = GetCaster();
	}
}

void FAcGamepadSpellAim::Step(bool bNext)
{
	if (IsChoosing())
	{
		const int32 Place = Choices.IndexOfByKey(Target);
		Target = Choices[(Place + (bNext ? 1 : Choices.Num() - 1)) % Choices.Num()];
	}
}

void FAcGamepadSpellAim::Stop()
{
	Held.Reset();
	Spell = 0;
	Choices.Reset();
	Target = 0;
}
