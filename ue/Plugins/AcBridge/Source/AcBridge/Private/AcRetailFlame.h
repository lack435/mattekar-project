#pragma once

class AActor;
class UActorComponent;

/**
 * A fire owner that draws its actor's retail flame itself (the kit's fire in place of retail's) says so here, and the
 * client's native particle rows for that actor give way to it (UAcEffectsDomain's native walk), as a placed twin's
 * program emitters give way through UAcParticleComponent::SetPresentationReplaced. A server object's emitters are
 * drawn only as native rows once the client's census owns them, so this is how its owner hides retail's flame (#4615).
 */
namespace AcRetailFlame
{
	/** Presenter starts or stops drawing its actor's flame; the native rows give way or come back on the next tick. A
	 *  presenter stops before it goes (OnComponentDestroyed). */
	void SetPresenting(UActorComponent& Presenter, bool bPresenting);
	/** True while some component on Actor draws its flame. */
	bool IsPresented(const AActor& Actor);
	/** True while Presenter draws its actor's flame. */
	bool IsPresenting(const UActorComponent& Presenter);
}
