#include "AcFaithfulVoiceRing.h"

#include "Components/AudioComponent.h"

void FAcFaithfulVoiceRing::Refresh()
{
	// Free any slot whose tracked one-shot has finished: bAutoDestroy reaps the component (the weak ref
	// goes stale) or IsPlaying() (== IsActive()) reports it stopped. Mirrors the Modern PruneBus policy so
	// the rotating scan's pass-1 "empty/inactive slot" reflects real occupancy.
	for (FSlot& S : Slots)
	{
		if (!S.bOccupied)
		{
			continue;
		}
		const UAudioComponent* const Comp = S.Comp.Get();
		if (Comp == nullptr || !Comp->IsPlaying())
		{
			S.bOccupied = false;
			S.Priority = 0.0f;
			S.Comp = nullptr;
		}
	}
}
