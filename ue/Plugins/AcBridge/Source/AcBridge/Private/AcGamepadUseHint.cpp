#include "AcGamepadUseHint.h"

#include "Math/UnrealMathUtility.h"

bool FAcGamepadUseHint::Tick(bool bWanted, float DeltaSeconds)
{
	constexpr float AskSeconds = 0.15f;
	constexpr float FadeInSeconds = 0.15f;
	constexpr float FadeOutSeconds = 0.12f;
	// Nothing for a moment, as while the last use is on its way, is no reason to blink.
	constexpr float HoldSeconds = 0.25f;
	GoneSeconds = bGone ? GoneSeconds + DeltaSeconds : 0.0f;
	const bool bShows = bWanted && Shown.ObjectId != 0 && GoneSeconds < HoldSeconds;
	const float Step = bShows ? DeltaSeconds / FadeInSeconds : -DeltaSeconds / FadeOutSeconds;
	MarkOpacity = FMath::Clamp(MarkOpacity + Step, 0.0f, 1.0f);
	LineOpacity = FMath::Clamp(LineOpacity + Step, 0.0f, 1.0f);
	if (!bShows && LineOpacity <= 0.0f)
	{
		Shown.ObjectId = 0;
	}
	if (!bWanted)
	{
		// Asked again at once when the pad is back in the world; an answer from before does not count.
		bGone = true;
		AskAfter = 0.0f;
		return false;
	}
	AskAfter -= DeltaSeconds;
	if (AskAfter > 0.0f)
	{
		return false;
	}
	AskAfter = AskSeconds;
	return true;
}

void FAcGamepadUseHint::Answer(const FAcNativeUseHint& Answer)
{
	bGone = Answer.ObjectId == 0;
	if (bGone)
	{
		return;
	}
	if (Answer.ObjectId != Shown.ObjectId)
	{
		MarkOpacity = 0.0f;
	}
	GoneSeconds = 0.0f;
	Shown = Answer;
}

TArray<uint32> FAcGamepadUseHint::FindBehindWalls(TConstArrayView<uint32> Corpses, const FVector& PlayerAt, double Now,
	TFunctionRef<bool(uint32)> IsBehindWall)
{
	constexpr int32 MostLooks = 6;
	constexpr double StepCm = 40.0;
	constexpr double LookSeconds = 2.0;
	for (auto Each = Looks.CreateIterator(); Each; ++Each)
	{
		if (!Corpses.Contains(Each.Key()))
		{
			Each.RemoveCurrent();
		}
	}
	// The one looked at longest ago first; of those never looked at, the nearest.
	TArray<uint32> Due;
	for (const uint32 Id : Corpses)
	{
		const FLook* Look = Looks.Find(Id);
		if (!Look || Now - Look->At >= LookSeconds || FVector::DistSquared(Look->PlayerAt, PlayerAt) > FMath::Square(StepCm))
		{
			Due.Add(Id);
		}
	}
	Due.StableSort([this](uint32 A, uint32 B)
	{
		const FLook* LookA = Looks.Find(A);
		const FLook* LookB = Looks.Find(B);
		return (LookA ? LookA->At : 0.0) < (LookB ? LookB->At : 0.0);
	});
	for (int32 Index = 0; Index < FMath::Min(Due.Num(), MostLooks); ++Index)
	{
		Looks.Add(Due[Index], {IsBehindWall(Due[Index]), PlayerAt, Now});
	}
	TArray<uint32> Hidden;
	for (const uint32 Id : Corpses)
	{
		if (const FLook* Look = Looks.Find(Id); !Look || Look->bHidden)
		{
			Hidden.Add(Id);
		}
	}
	return Hidden;
}
