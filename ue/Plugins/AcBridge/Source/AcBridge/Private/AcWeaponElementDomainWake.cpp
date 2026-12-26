#include "AcWeaponElementDomain.h"
#include "AcWeaponElementDomainInternal.h"

#include "AcWeaponElement.h"
#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "NiagaraComponent.h"

// Bringing back the effects the scalability manager put to sleep out of view (#4568, #9748).

// Warming up effects as they come back into view takes at most this long a frame, past the first (#9748).
static constexpr double AcWarmUpBudgetSeconds = 0.001;
// How long an effect woken because its weapon is on screen is left to the scalability manager before the next try.
static constexpr double AcWakeAgainSeconds = 0.5;

// Whether any mesh of Actor was drawn on screen in the last frame (a shadow alone does not count).
static bool AcIsOnScreen(const AActor& Actor)
{
	const UWorld* World = Actor.GetWorld();
	if (!World)
	{
		return false;
	}
	// Two frames: the domain ticks before this frame is drawn.
	const float Since = World->GetTimeSeconds() - 2.0f * World->GetDeltaSeconds() - UE_KINDA_SMALL_NUMBER;
	TInlineComponentArray<UMeshComponent*> Meshes(&Actor);
	return Meshes.ContainsByPredicate([Since](const UMeshComponent* Mesh)
	{
		return Mesh->GetLastRenderTimeOnScreen() >= Since;
	});
}

// True when Component, asleep at the end of the last tick, has since been woken by the scalability manager; records
// whether it is asleep now.
static bool AcTakeWake(bool& bOutWasAsleep, const UNiagaraComponent* Component)
{
	const bool bWoke = bOutWasAsleep && Component && Component->IsActive() && !AcIsAsleep(*Component);
	bOutWasAsleep = Component && AcIsAsleep(*Component);
	return bWoke;
}

void UAcWeaponElementDomain::Wake(FPresentation& Presentation, const AActor& Actor, double Now)
{
	const auto IsAsleep = [](const TWeakObjectPtr<UNiagaraComponent>& Each)
	{
		return Each.IsValid() && AcIsAsleep(*Each);
	};
	const bool bAsleep = IsAsleep(Presentation.Component) || IsAsleep(Presentation.WorldComponent);
	const bool bWasAsleep = Presentation.bComponentAsleep || Presentation.bWorldComponentAsleep;
	if (!bAsleep && !bWasAsleep)
	{
		return;
	}
	// The scalability manager looks again only every quarter second: a weapon already on screen is not left bare until
	// then (#9748). One woken here that sleeps on regardless is left to the manager for a while.
	const bool bSeen = bAsleep && Presentation.ShownSinceSeconds >= 0.0 && Now >= Presentation.NextWakeSeconds &&
		AcIsOnScreen(Actor);
	// A crowd coming into view at once is spread over a few frames. The sleep noted last tick stays noted, so what the
	// manager woke meanwhile is still started afresh in its turn.
	if (WarmUpSeconds >= AcWarmUpBudgetSeconds && (bSeen || !bAsleep))
	{
		return;
	}
	const bool bComponentWoke = AcTakeWake(Presentation.bComponentAsleep, Presentation.Component.Get());
	const bool bWorldComponentWoke = AcTakeWake(Presentation.bWorldComponentAsleep, Presentation.WorldComponent.Get());
	if (!bSeen && !bComponentWoke && !bWorldComponentWoke)
	{
		return;
	}
	// The manager wakes a sleeping effect on its live instance: start it afresh, with its sibling if that is running so
	// the two stay in step. Off screen, a sibling still asleep is left to its cull (a restart would undo it) and restarts
	// when its own wake is seen; a stopped one is the caller's to activate.
	const int32 WarmUpTicks = Presentation.ShownSinceSeconds < 0.0 ? 0
		: AcWeaponElement::GetWarmUpTicks(Now - Presentation.ShownSinceSeconds);
	const double StartSeconds = FPlatformTime::Seconds();
	Presentation.ForEachComponent([bSeen, WarmUpTicks](UNiagaraComponent& Each)
	{
		if (AcIsAsleep(Each) ? bSeen : Each.IsActive())
		{
			AcRestart(Each);
			Each.AdvanceSimulation(WarmUpTicks, static_cast<float>(AcWeaponElement::WarmUpTickSeconds));
		}
	});
	WarmUpSeconds += FPlatformTime::Seconds() - StartSeconds;
	Presentation.NextWakeSeconds = Now + AcWakeAgainSeconds;
	Presentation.bComponentAsleep = IsAsleep(Presentation.Component);
	Presentation.bWorldComponentAsleep = IsAsleep(Presentation.WorldComponent);
}
