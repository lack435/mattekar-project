#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "NiagaraComponent.h"

// The strike and flight tuning shared by the UAcWeaponElementDomain translation units: the presentation core
// (AcWeaponElementDomain.cpp) records each blade's recent poses and flight, and the strike unit
// (AcWeaponElementDomainStrikes.cpp) matches the player's blows and ranged hits against them.

// User.Hit (#3276): a struck creature farther than this from a weapon was not struck by it (a bow's target), cm; and
// where ac.WeaponElementHit puts its pretend creature, ahead of the wielder (and a ranged blow's effect, back along the
// shot from the wound), cm.
inline constexpr double AcStrikeReachCm = 600.0;
inline constexpr double AcPlayHitAheadCm = 90.0;
// User.Hit's W while the weapon has struck nothing yet: long enough ago that nothing still plays.
inline constexpr double AcNoHitSeconds = 1.0e6;
// A blow's point follows its bone as the creature moves for this long, longer than any look plays it (acid's beads
// run down the body for up to 3 s).
inline constexpr double AcFollowHitSeconds = 3.0;
// How many of the blade's last poses a blow looks back through for where it crossed the creature: the combat message
// comes a moment after the swing, when the tip has moved on (about half a second at PIE's frame rates).
inline constexpr int32 AcStrikeRecentPoses = 24;
// A blade whose start moves farther than this in a frame teleported: its history starts afresh, cm.
inline constexpr double AcStrikeJumpCm = 150.0;
// A ranged blow (#3276). An effect nobody holds whose start moved at least this far in its last frame is a projectile in
// the air, cm (a dropped weapon lies still; an arrow covers tens of centimetres a frame).
inline constexpr double AcFlightStepCm = 10.0;
// How long a projectile that vanished is kept for the hit it may have landed, which is often reported after it is
// gone; and how long a reported hit waits for a projectile still in the air, seconds.
inline constexpr double AcFlightMemorySeconds = 1.5;
inline constexpr double AcFlightWaitSeconds = 1.0;
// A projectile struck a creature when it was loosed within this of the shooter, cm (an arrow is first placed a frame
// or two after it leaves the bow), and its line, run on past its head, passes within this of the creature's drawn
// bounds, cm.
inline constexpr double AcFlightLaunchCm = 400.0;
inline constexpr double AcFlightNearCm = 50.0;
// Its line runs on past where its head was last seen by this much, into the creature it was about to enter, cm.
inline constexpr double AcFlightPastCm = 100.0;
// A ranged blow's system plays this long before it retires: a critical fire blow climbs the creature for 3 s, then its
// smoke clears, seconds.
inline constexpr double AcImpactSeconds = 4.5;

/** True while a blade's recent poses (Hands, oldest first, recorded in RecentHolder's hand) still describe the blade
 *  that is now in Holder's hand with its start at BladeStart: the same holder, and no jump since the last pose. */
inline bool AcBladeHistoryHolds(const TArray<FVector>& Hands, uint32 RecentHolder, uint32 Holder,
	const FVector& BladeStart)
{
	return Holder == RecentHolder &&
		(Hands.IsEmpty() || FVector::DistSquared(Hands.Last(), BladeStart) <= AcStrikeJumpCm * AcStrikeJumpCm);
}

// Asleep under its effect type's scalability (#4568): stopped, yet still with the scalability manager, which wakes it
// when it passes again. A component deactivated by the domain itself leaves the manager. One just culled still counts as
// active until its last particles have died; woken in that time it would resume bare, so it is asleep already (#9748).
inline bool AcIsAsleep(const UNiagaraComponent& Component)
{
	return Component.IsRegisteredWithScalabilityManager() &&
		(!Component.IsActive() || Component.GetRequestedExecutionState() != ENiagaraExecutionState::Active);
}

// Starts an effect again on a fresh system instance. Niagara restarts a stopped system on its live instance
// (EResetMode::ResetSystem), which keeps counting Particles.UniqueID from where it stopped. The layers that live as long
// as the effect take their place on the weapon from that ID (singularity's six sheen halos at (ID + 0.5) / 6 along the
// blade, quiddity's and others' slots), so after a restart they stood past the tip in a line (#7369). Toggling Effects
// rebuilt the component, which is why that cleared it.
inline void AcRestart(UNiagaraComponent& Component)
{
	Component.ReinitializeSystem();
}
