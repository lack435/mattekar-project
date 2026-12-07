#include "AcSpellEffectDomain.h"

#include "AcSpellAuraSheen.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

// UAcSpellEffectDomain's aura sheens (docs/spell-effects.md "Auras"): the overlay a look keeps on the body its aura
// plays on, and the sheens left to play out after their auras went.

void UAcSpellEffectDomain::PresentAuraSheen(FAura& Aura, AActor& Actor, UMaterialInterface& Material,
	const FLinearColor& Tint, float Level, bool bLaidOver, float AgeSeconds) const
{
	if (AgeSeconds > AcSpellAuraSheen::Seconds)
	{
		ClearAuraSheen(Aura);
		return;
	}
	UMaterialInstanceDynamic* Sheen = Aura.Sheen.Get();
	if (!Sheen || Aura.SheenActor != &Actor)
	{
		// The first frame of it, or the object's actor was respawned (a rendition change) while it played.
		ClearAuraSheen(Aura);
		Sheen = AcSpellAuraSheen::Create(Material, Actor, Tint, Level,
			static_cast<float>(AcSpellAuraSheen::GetBodyHeightCm(Actor)), bLaidOver);
		if (!Sheen)
		{
			return;
		}
		Aura.Sheen = Sheen;
		Aura.SheenActor = &Actor;
	}
	AcSpellAuraSheen::Drive(*Sheen, Actor.GetActorLocation(), AgeSeconds);
	AcSpellAuraSheen::Apply(Actor, *Sheen, AuraSheens);
}

void UAcSpellEffectDomain::ClearAuraSheen(FAura& Aura)
{
	const UMaterialInstanceDynamic* Sheen = Aura.Sheen.Get();
	AActor* Actor = Aura.SheenActor.Get();
	if (Sheen && Actor)
	{
		AcSpellAuraSheen::Clear(*Actor, *Sheen);
	}
	Aura.Sheen.Reset();
	Aura.SheenActor.Reset();
}

void UAcSpellEffectDomain::LetAuraSheenFinish(FAura& Aura)
{
	if (Aura.Sheen.IsValid() && Aura.SheenActor.IsValid())
	{
		FinishingSheens.Add(FFinishingSheen{Aura.Sheen, Aura.SheenActor, Aura.StartedSeconds});
	}
	// No longer the aura's to clear.
	Aura.Sheen.Reset();
	Aura.SheenActor.Reset();
}

void UAcSpellEffectDomain::TickFinishingSheens(double Now)
{
	for (int32 Index = FinishingSheens.Num() - 1; Index >= 0; --Index)
	{
		const FFinishingSheen& Finishing = FinishingSheens[Index];
		UMaterialInstanceDynamic* Sheen = Finishing.Sheen.Get();
		AActor* Actor = Finishing.Actor.Get();
		const double Age = Now - Finishing.StartedSeconds;
		if (Sheen && Actor && Age <= AcSpellAuraSheen::Seconds)
		{
			// Driven only: a mesh a newer spell's sheen has taken stays that spell's.
			AcSpellAuraSheen::Drive(*Sheen, Actor->GetActorLocation(), static_cast<float>(Age));
			continue;
		}
		if (Sheen && Actor)
		{
			AcSpellAuraSheen::Clear(*Actor, *Sheen);
		}
		FinishingSheens.RemoveAtSwap(Index);
	}
}
