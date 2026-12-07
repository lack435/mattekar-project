#pragma once

#include "Containers/ArrayView.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"
#include "UObject/NameTypes.h"

class AActor;
class UNiagaraComponent;

/**
 * What a weapon element effect reads of the world around it (#3276): a surface near the weapon's tip an arc could
 * land on, where the blade touches a surface, and where on a struck creature a blow lands. Presentation only: the
 * client decides every hit.
 */
namespace AcWeaponElementWorld
{
	/** How far from the tip an arc reaches for a surface, cm. */
	inline constexpr double ArcReachCm = 250.0;

	/** The tip of Component's blade (BladeLengthCm along its +X), world space, cm. */
	FVector GetTip(const UNiagaraComponent& Component, float BladeLengthCm);

	/** A surface near the tip of Component's blade (BladeLengthCm along its +X) an arc could land on: the nearest of a
	 *  few traces from the tip, straight down and out along Facing (a level unit vector) and to either side, turning
	 *  with Turn so successive calls look different ways. XYZ is the world point (cm), W 1; W 0 when nothing is in
	 *  reach. The weapon and its Wielder are ignored. */
	FVector4f FindArcTarget(const UNiagaraComponent& Component, float BladeLengthCm, const FVector& Facing,
		const AActor& Weapon, const AActor* Wielder, int32 Turn);

	/** How far past the tip a blade's flame reaches what it passes, cm. */
	inline constexpr double ContactReachCm = 25.0;

	/** Where Component's blade (BladeLengthCm along its +X), or the flame ContactReachCm past its tip, touches a surface
	 *  now: the first a line from the hand out along the blade meets, XYZ the world point (cm) and W 1, or W 0 when it
	 *  touches none; OutNormal is that surface's world unit normal (straight up when none). Only what cannot move is a
	 *  surface (a static or stationary component): not the weapon, its Wielder, a creature (a blade in one is a strike,
	 *  User.Hit) or a door, which would leave a mark hanging where it stood. */
	FVector4f FindContact(const UNiagaraComponent& Component, float BladeLengthCm, const AActor& Weapon,
		const AActor* Wielder, FVector& OutNormal);

	/** Where on a struck creature a blow lands: Local, a point in Bone's own frame (cm, before its scale), so it moves
	 *  and turns rigidly with that bone; and LocalBone, the point on the bone it stands out from. Carried as a fraction
	 *  along the stretch from the parent's joint with an offset, it slid off the limb as it turned: an AC creature's
	 *  parts all hang from a root at its feet, so that stretch runs through the air (user: the crystals "stop being
	 *  attached and just start floating"). No Bone when the creature has no skeleton. */
	struct FStrikeSpot
	{
		FName Bone;
		FVector Local{FVector::ZeroVector};
		FVector LocalBone{FVector::ZeroVector};
	};

	/** How far out from the struck bone, toward where the blade passed, a blow lands at most, cm: about a limb's
	 *  radius. */
	inline constexpr double StrikeOutCm = 15.0;

	/** Where a blade that swept through its last poses (Hands[i] to Tips[i], world cm) struck Target: the point of
	 *  Target's skeleton, each bone's stretch from its parent's joint (on a flat skeleton, an AC creature's with every
	 *  part hung from the root, each part's joint alone), the blade passed closest to, then out toward the blade by
	 *  at most StrikeOutCm, so the blow lands where the blade crossed the limb. On a joint near the tip it landed on an
	 *  elbow well above the blade, and on the bone alone, in the air beside a spindly creature whose bones
	 *  cross open space (user). Never in the lowest share of the body. Empty when Target has no skeleton or there are no
	 *  poses. */
	FStrikeSpot PickStrikeSpot(const AActor& Target, TConstArrayView<FVector> Hands, TConstArrayView<FVector> Tips);

	/** Where on Target a blow lands now, world cm: its Spot (PickStrikeSpot), following the creature as it moves; or,
	 *  without one, its chest, 60 percent up its drawn bounds over their middle. */
	FVector GetStrikePoint(const AActor& Target, const FStrikeSpot& Spot);

	/** The bone under a blow, world cm: GetStrikePoint without the step out toward the blade, so an effect can root on
	 *  the limb itself (frost's crystals hung in the air beside a spindly creature's limb, user). The chest as
	 *  GetStrikePoint's without a skeleton. */
	FVector GetStrikeBonePoint(const AActor& Target, const FStrikeSpot& Spot);
}
