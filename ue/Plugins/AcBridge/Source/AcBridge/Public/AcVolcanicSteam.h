#pragma once

#include "CoreMinimal.h"

struct FAcVolcanicSteamVent
{
	FVector Anchor = FVector::ZeroVector;
	float Visibility = 0.0f;
	bool bOccupied = false;
};

// Preserve slot identity across distance sorting. Reuse a slot only at zero opacity.
inline void AdvanceVolcanicSteamVents(TArray<FAcVolcanicSteamVent>& Vents,
	const TArray<FVector>& Desired, float Dt)
{
	Vents.SetNum(3);
	for (FAcVolcanicSteamVent& Vent : Vents)
	{
		const bool bKeep = Vent.bOccupied && Desired.Contains(Vent.Anchor);
		Vent.Visibility = FMath::FInterpConstantTo(Vent.Visibility, bKeep ? 1.0f : 0.0f,
			FMath::Max(0.0f, Dt), 0.5f);
		if (!bKeep && Vent.Visibility == 0.0f) { Vent.bOccupied = false; }
	}
	for (const FVector& Anchor : Desired)
	{
		if (Vents.ContainsByPredicate([&](const FAcVolcanicSteamVent& V)
			{ return V.bOccupied && V.Anchor == Anchor; })) { continue; }
		FAcVolcanicSteamVent* Empty = Vents.FindByPredicate(
			[](const FAcVolcanicSteamVent& V) { return !V.bOccupied; });
		if (!Empty) { break; }
		Empty->Anchor = Anchor;
		Empty->bOccupied = true;
		Empty->Visibility = 0.0f;
	}
}
