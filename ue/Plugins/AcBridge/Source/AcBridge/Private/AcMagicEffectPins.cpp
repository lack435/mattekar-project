#include "AcMagicEffectPins.h"

/** A's time left beats B's: an untimed effect has the most; timed, the larger remainder. */
static bool AcEffectPinOutlasts(const FAcMagicEffectValue& A, const FAcMagicEffectValue& B)
{
	const bool bTimedA = A.Lifetime == EAcMagicEffectLifetime::Timed;
	const bool bTimedB = B.Lifetime == EAcMagicEffectLifetime::Timed;
	if (bTimedA != bTimedB)
	{
		return !bTimedA;
	}
	return bTimedA && A.RemainingSeconds > B.RemainingSeconds;
}

bool AcMagicEffectPins::Matches(const FAcLayoutEffectPin& Pin, const FAcMagicEffectValue& Effect)
{
	// The key the pin was made from: a category pin matches every level of the line, a spell pin its spell.
	return Pin.Category != 0 ? Effect.Category == Pin.Category : Effect.SpellId == Pin.SpellId;
}

FAcLayoutEffectPin AcMagicEffectPins::MakePin(const FAcMagicEffectValue& Effect)
{
	FAcLayoutEffectPin Pin;
	Pin.Category = Effect.Category;
	Pin.SpellId = Effect.SpellId;
	Pin.Name = Effect.Name.Left(AcLayoutProfileFormat::MaxEffectPinNameLength);
	Pin.IconId = Effect.IconId;
	return Pin;
}

int32 AcMagicEffectPins::FindPin(TConstArrayView<FAcLayoutEffectPin> Pins, const FAcMagicEffectValue& Effect)
{
	for (int32 Index = 0; Index < Pins.Num(); ++Index)
	{
		if (Matches(Pins[Index], Effect))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

int32 AcMagicEffectPins::FindWinner(const FAcLayoutEffectPin& Pin, TConstArrayView<FAcMagicEffectValue> Effects,
	float ElapsedSeconds)
{
	(void)ElapsedSeconds; // every timed effect counts down by the same elapsed time: it never changes the winner
	int32 Winner = INDEX_NONE;
	for (int32 Index = 0; Index < Effects.Num(); ++Index)
	{
		const FAcMagicEffectValue& Effect = Effects[Index];
		if (!Matches(Pin, Effect))
		{
			continue;
		}
		if (Winner == INDEX_NONE)
		{
			Winner = Index;
			continue;
		}
		const FAcMagicEffectValue& Best = Effects[Winner];
		if (Effect.PowerLevel != Best.PowerLevel ? Effect.PowerLevel > Best.PowerLevel : AcEffectPinOutlasts(Effect, Best))
		{
			Winner = Index;
		}
	}
	return Winner;
}

TArray<AcMagicEffectPins::FResolvedPin> AcMagicEffectPins::Resolve(TConstArrayView<FAcLayoutEffectPin> Pins,
	TConstArrayView<FAcMagicEffectValue> Effects, TConstArrayView<FAcMagicSpellValue> Spells, float ElapsedSeconds)
{
	const auto FindSpell = [Spells](int64 SpellId) -> const FAcMagicSpellValue*
	{
		return Spells.FindByPredicate([SpellId](const FAcMagicSpellValue& Spell) { return Spell.SpellId == SpellId; });
	};
	TArray<FResolvedPin> Resolved;
	Resolved.Reserve(Pins.Num());
	for (const FAcLayoutEffectPin& Pin : Pins)
	{
		FResolvedPin& Out = Resolved.AddDefaulted_GetRef();
		Out.Category = Pin.Category;
		Out.SpellId = Pin.SpellId;
		Out.EffectIndex = FindWinner(Pin, Effects, ElapsedSeconds);
		if (Out.IsActive())
		{
			const FAcMagicEffectValue& Effect = Effects[Out.EffectIndex];
			Out.ShownSpellId = Effect.SpellId;
			Out.Name = Effect.Name;
			Out.Description = Effect.Description;
			Out.IconId = Effect.IconId;
			Out.ScarabLevel = Effect.ScarabLevel;
			Out.Bitfield = Effect.Bitfield;
			Out.Classification = Effect.Classification;
			Out.Lifetime = Effect.Lifetime;
			if (Effect.Lifetime == EAcMagicEffectLifetime::Timed)
			{
				Out.RemainingSeconds = FMath::Max(0.0f, Effect.RemainingSeconds - ElapsedSeconds);
				// That cast's own duration: a recast refills the pin. A duration the client gave as 0 reads full.
				Out.Fill = Effect.DurationSeconds > 0.0f
					? FMath::Clamp(Out.RemainingSeconds / Effect.DurationSeconds, 0.0f, 1.0f) : 1.0f;
			}
			else
			{
				// Sustained (or of unknown lifetime): always full.
				Out.Fill = 1.0f;
			}
		}
		else
		{
			Out.ShownSpellId = Pin.SpellId;
			Out.Name = Pin.Name;
			Out.IconId = Pin.IconId;
		}
		if (const FAcMagicSpellValue* Spell = FindSpell(Pin.SpellId))
		{
			Out.bLearned = Spell->bLearned;
			if (!Out.IsActive())
			{
				// The catalog's definition wins over the cache: it is the game's current word.
				Out.Name = Spell->Name.IsEmpty() ? Out.Name : Spell->Name;
				Out.Description = Spell->Description;
				Out.IconId = Spell->IconId != 0 ? Spell->IconId : Out.IconId;
				Out.ScarabLevel = Spell->ScarabLevel;
				Out.Bitfield = Spell->Bitfield;
			}
		}
	}
	return Resolved;
}
