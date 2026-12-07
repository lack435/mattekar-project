#pragma once

#include "Containers/Set.h"
#include "HAL/Platform.h"

/**
 * One Remastered spell projectile's rules (#4890), apart from the systems and actors that carry them out: when its
 * look's flight draws, which impacts play, when the retail body is hidden and shown again, when its own light gives
 * way, and how long it is kept. UAcSpellEffectDomain::TickDomain reads the census each frame, asks these, does what
 * they say (places the flight, plays an impact, hides or shows the mirrored actor) and reports back what it managed.
 * Plain data, so the rules run without a client (AcSpellProjectileRulesTests.cpp).
 *
 * The body rule: a look is the whole projectile, its body too (the Frost Bolt's Setup is a star of ice, not only
 * emitters). The body gives way from when the flight first draws, and stays away once the bolt has struck (the spent
 * bolt lingers where it hit) or its flight has ended any other way (a bolt that expires in the air lingers there too,
 * 27 s seen). Once hidden, a body is shown again only when the look lets go of the projectile: spell effects off, a
 * new census, the object id reused, or the mirror retiring the actor it hid. A look with no flight system keeps the
 * retail body with its retail flight.
 */
class FAcSpellProjectileRules
{
public:
	/** The census names a new incarnation under this object id (another owner serial): nothing the old projectile
	 *  did carries over, so its body is shown again and it starts afresh. */
	bool IsNewIncarnation(uint32 OwnerSerial) const
	{
		return OwnerSerial != Serial;
	}

	/** This frame's sighting while its owner is in the census: whether a claimed emitter of any phase runs on it, and
	 *  whether a claimed flight emitter that has not stopped does. True when the look's flight should draw: a flight
	 *  emitter runs and the bolt has not struck. A struck bolt lingers where it hit a moment with its flight emitter
	 *  still running; retail draws nothing then (it emits by distance moved), so the look's flight ends with its
	 *  impact, including a strike rendered by retail. */
	bool Sight(uint32 OwnerSerial, bool bClaimed, bool bFlightRunning, bool bRetailImpact = false)
	{
		Serial = OwnerSerial;
		bClaimedNow = bClaimed;
		bSpent |= bRetailImpact;
		return bFlightRunning && !bSpent;
	}

	/** Whether the flight drew this frame (it was placed and its system runs), or was retired. */
	void Flew(bool bDrawn)
	{
		bFlying = bDrawn;
	}

	/** Each claimed impact emitter instance plays its impact once; one not yet placed is tried again next frame. */
	bool WantsImpact(uint32 ImpactSerial) const
	{
		return !ImpactsPlayed.Contains(ImpactSerial);
	}

	/** An impact played: the bolt has struck. */
	void Struck(uint32 ImpactSerial)
	{
		ImpactsPlayed.Add(ImpactSerial);
		bSpent = true;
	}

	/** Whether the body should be hidden now (the class comment's body rule). */
	bool WantsBodyHidden() const
	{
		return bBodyHidden || bFlying || bSpent;
	}

	/** What was done with the body: hidden, or shown again. */
	void SetBodyHidden(bool bHidden)
	{
		bBodyHidden = bHidden;
	}

	bool IsBodyHidden() const
	{
		return bBodyHidden;
	}

	/** Its owner is not in the census this frame: no emitter runs on it, and its flight is retired. */
	void LeftCensus()
	{
		bClaimedNow = false;
		bFlying = false;
	}

	/** Out of the census, whether it is kept: while spell effects are on and the body it hid is still the mirror's.
	 *  The client keeps an expired bolt in its table where it stopped, its emitters gone, until it removes the object;
	 *  dropped, the body would be shown and the retail star would hang in the sky where the look's flight ended. */
	bool KeepsAfterCensus(bool bSpellEffectsOn, bool bHiddenBodyStillMirrored) const
	{
		return bSpellEffectsOn && bBodyHidden && bHiddenBodyStillMirrored;
	}

	/** Whether its own light stays dark: while a claimed emitter runs on it (the look carries its own), once its
	 *  impact has played (the spent bolt lingers with its light on where it struck, which the impact's flash
	 *  replaces), and while its body is hidden (a body that is not drawn lights nothing). */
	bool ReplacesLights() const
	{
		return bClaimedNow || bSpent || bBodyHidden;
	}

private:
	/** The census owner's incarnation (FAcNativeParticleOwner::Serial). */
	uint32 Serial = 0;
	/** The impact emitter instances already played, by instance serial. */
	TSet<uint32> ImpactsPlayed;
	/** A claimed emitter runs on it this frame. */
	bool bClaimedNow = false;
	/** Its impact has played. */
	bool bSpent = false;
	/** Its look's flight drew this frame. */
	bool bFlying = false;
	/** Its mirrored actor is hidden. */
	bool bBodyHidden = false;
};
