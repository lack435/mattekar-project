#include "AcDungeonRevealFade.h"

#include "AcDungeonMapService.h"
#include "Math/UnrealMathUtility.h"

void FAcDungeonRevealFade::Start(uint64 InShownThrough)
{
	Fades.Reset();
	ShownThrough = InShownThrough;
	bStarted = true;
	bCatchingUp = true;
}

void FAcDungeonRevealFade::Update(const FAcDungeonMapView& View, double NowSeconds)
{
	Now = NowSeconds;
	Reveals = View.bRevealAll ? nullptr : View.Reveals;
	Fades.RemoveAll([this](const FFade& Fade) { return Now - Fade.StartSeconds >= Fade.Seconds; });
	if (!bStarted)
	{
		bStarted = true; // the radar's first paint: what is explored already is simply there
		ShownThrough = View.RevealCount;
		return;
	}
	if (View.RevealCount > ShownThrough)
	{
		if (Reveals)
		{
			Fades.Add({ ShownThrough, View.RevealCount, Now, bCatchingUp ? CatchUpSeconds : LiveSeconds });
		}
		ShownThrough = View.RevealCount;
	}
	bCatchingUp = false;
	if (!Reveals)
	{
		Fades.Reset(); // the whole dungeon is drawn: nothing fades
	}
}

FAcDungeonRevealAlpha FAcDungeonRevealFade::GetAlpha(uint16 Cell) const
{
	const FAcDungeonReveal* Reveal = Reveals && !Fades.IsEmpty() ? Reveals->Find(Cell) : nullptr;
	if (!Reveal)
	{
		return FAcDungeonRevealAlpha();
	}
	for (const FFade& Fade : Fades)
	{
		if (Reveal->Order > Fade.After && Reveal->Order <= Fade.Through)
		{
			const float Share = static_cast<float>(FMath::Clamp((Now - Fade.StartSeconds) / Fade.Seconds, 0.0, 1.0));
			return { Share * Share * (3.0f - 2.0f * Share), Reveal->bWasGlimpsed };
		}
	}
	return FAcDungeonRevealAlpha();
}
