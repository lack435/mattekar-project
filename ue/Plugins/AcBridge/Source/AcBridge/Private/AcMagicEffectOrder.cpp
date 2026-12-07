#include "AcMagicEffectOrder.h"

#include "AcMagicModel.h"
#include "Algo/StableSort.h"

static int32 AcEffectGroupRank(EAcMagicEffectClassification Classification)
{
	switch (Classification)
	{
	case EAcMagicEffectClassification::Beneficial: return 0;
	case EAcMagicEffectClassification::Harmful: return 1;
	default: return 2;
	}
}

static int32 AcEffectLifetimeRank(EAcMagicEffectLifetime Lifetime)
{
	switch (Lifetime)
	{
	case EAcMagicEffectLifetime::Timed: return 0;
	case EAcMagicEffectLifetime::Unknown: return 1;
	default: return 2;
	}
}

/** A comes before B in the display order. */
static bool AcEffectPrecedes(const FAcMagicEffectValue& A, const FAcMagicEffectValue& B)
{
	const int32 GroupA = AcEffectGroupRank(A.Classification);
	const int32 GroupB = AcEffectGroupRank(B.Classification);
	if (GroupA != GroupB)
	{
		return GroupA < GroupB;
	}
	const int32 LifetimeA = AcEffectLifetimeRank(A.Lifetime);
	const int32 LifetimeB = AcEffectLifetimeRank(B.Lifetime);
	if (LifetimeA != LifetimeB)
	{
		return LifetimeA < LifetimeB;
	}
	if (A.Lifetime == EAcMagicEffectLifetime::Timed && A.RemainingSeconds != B.RemainingSeconds)
	{
		return A.RemainingSeconds < B.RemainingSeconds;
	}
	const int32 Names = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
	if (Names != 0)
	{
		return Names < 0;
	}
	return A.RawEnchantmentId < B.RawEnchantmentId;
}

void AcMagicEffectOrder::Sort(const TArray<FAcMagicEffectValue>& Effects, TArray<int32>& OutOrder)
{
	OutOrder.Reset(Effects.Num());
	for (int32 Index = 0; Index < Effects.Num(); ++Index)
	{
		OutOrder.Add(Index);
	}
	// Stable, so two effects equal on every key keep the snapshot's order.
	Algo::StableSort(OutOrder, [&Effects](int32 A, int32 B) { return AcEffectPrecedes(Effects[A], Effects[B]); });
}

AcMagicEffectOrder::FCounts AcMagicEffectOrder::Count(const TArray<FAcMagicEffectValue>& Effects)
{
	FCounts Counts;
	for (int32 Index = 0; Index < Effects.Num(); ++Index)
	{
		const FAcMagicEffectValue& Effect = Effects[Index];
		int32* Soonest = nullptr;
		if (Effect.Classification == EAcMagicEffectClassification::Beneficial)
		{
			++Counts.Beneficial;
			Soonest = &Counts.SoonestBeneficial;
		}
		else if (Effect.Classification == EAcMagicEffectClassification::Harmful)
		{
			++Counts.Harmful;
			Soonest = &Counts.SoonestHarmful;
		}
		if (Soonest && Effect.Lifetime == EAcMagicEffectLifetime::Timed &&
			(*Soonest == INDEX_NONE || AcEffectPrecedes(Effect, Effects[*Soonest])))
		{
			*Soonest = Index;
		}
	}
	return Counts;
}
