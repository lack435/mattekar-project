#include "AcRetailFlame.h"

#include "AcEffectsDomain.h"
#include "Algo/AnyOf.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"

// On the presenter itself, so a presenter that goes takes its claim with it.
static const FName PresentingTag(TEXT("MattekarPresentsRetailFlame"));

void AcRetailFlame::SetPresenting(UActorComponent& Presenter, bool bPresenting)
{
	if (IsPresenting(Presenter) == bPresenting) { return; }
	if (bPresenting) { Presenter.ComponentTags.Add(PresentingTag); }
	else { Presenter.ComponentTags.Remove(PresentingTag); }
	// The walk that reads this is skipped while the client frame stands still (#4327).
	UAcEffectsDomain::InvalidateNativePresentationFor(Presenter);
}

bool AcRetailFlame::IsPresented(const AActor& Actor)
{
	return Algo::AnyOf(Actor.GetComponents(), [](const UActorComponent* Component)
	{
		return Component && IsPresenting(*Component);
	});
}

bool AcRetailFlame::IsPresenting(const UActorComponent& Presenter)
{
	return Presenter.ComponentHasTag(PresentingTag);
}
