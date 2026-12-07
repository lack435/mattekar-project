#include "AcWeaponElementWorld.h"

#include "CollisionQueryParams.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"

// The ways out of the tip a turn looks, around the wielder's facing: ahead, ahead and to either side, to either side
// and behind, each tipped down toward the ground. Straight down is looked at every turn.
static constexpr int32 AcArcHeadingCount = 6;
static constexpr double AcArcHeadingsDeg[AcArcHeadingCount] = {0.0, 60.0, -60.0, 120.0, -120.0, 180.0};
static constexpr double AcArcDownTilt = 0.6;

FVector AcWeaponElementWorld::GetTip(const UNiagaraComponent& Component, float BladeLengthCm)
{
	return Component.GetComponentTransform().TransformPosition(FVector(BladeLengthCm, 0.0, 0.0));
}

FVector4f AcWeaponElementWorld::FindArcTarget(const UNiagaraComponent& Component, float BladeLengthCm,
	const FVector& Facing, const AActor& Weapon, const AActor* Wielder, int32 Turn)
{
	const UWorld* World = Component.GetWorld();
	if (!World)
	{
		return FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	}
	const FVector Tip = GetTip(Component, BladeLengthCm);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcWeaponElementArc), false, &Weapon);
	if (Wielder)
	{
		Params.AddIgnoredActor(Wielder);
	}
	// Straight down, and two headings that change each turn, so a few calls cover every side.
	const int32 First = ((Turn % AcArcHeadingCount) + AcArcHeadingCount) % AcArcHeadingCount;
	const FVector Directions[] = {
		FVector::DownVector,
		(Facing.RotateAngleAxis(AcArcHeadingsDeg[First], FVector::UpVector) + FVector(0.0, 0.0, -AcArcDownTilt))
			.GetSafeNormal(),
		(Facing.RotateAngleAxis(AcArcHeadingsDeg[(First + 3) % AcArcHeadingCount], FVector::UpVector) +
			FVector(0.0, 0.0, -AcArcDownTilt)).GetSafeNormal(),
	};
	double Nearest = TNumericLimits<double>::Max();
	FVector Found{FVector::ZeroVector};
	for (const FVector& Direction : Directions)
	{
		FHitResult Hit;
		if (World->LineTraceSingleByChannel(Hit, Tip, Tip + Direction * ArcReachCm, ECC_Camera, Params) &&
			Hit.Distance < Nearest)
		{
			Nearest = Hit.Distance;
			Found = Hit.ImpactPoint;
		}
	}
	return Nearest < TNumericLimits<double>::Max()
		? FVector4f(static_cast<float>(Found.X), static_cast<float>(Found.Y), static_cast<float>(Found.Z), 1.0f)
		: FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
}

FVector4f AcWeaponElementWorld::FindContact(const UNiagaraComponent& Component, float BladeLengthCm,
	const AActor& Weapon, const AActor* Wielder, FVector& OutNormal)
{
	OutNormal = FVector::UpVector;
	const UWorld* World = Component.GetWorld();
	if (!World)
	{
		return FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	}
	// From the hand (the weapon actor's origin; the component sits at the blade's start, which can be inside what the
	// blade cuts into), so the first surface met is where the blade enters it.
	const FVector Hand = Weapon.GetActorLocation();
	const FVector End = GetTip(Component, BladeLengthCm) + Component.GetForwardVector() * ContactReachCm;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcWeaponElementContact), false, &Weapon);
	if (Wielder)
	{
		Params.AddIgnoredActor(Wielder);
	}
	FHitResult Hit;
	// The camera channel, as the ground trace: streamed terrain, building shells and floors block it. Only what cannot
	// move is a surface: a mark laid on a door stayed in the air when it opened (user), and a creature is a strike.
	const UPrimitiveComponent* Surface = nullptr;
	if (World->LineTraceSingleByChannel(Hit, Hand, End, ECC_Camera, Params) && !Hit.bStartPenetrating)
	{
		Surface = Hit.GetComponent();
	}
	if (!Surface || Surface->Mobility == EComponentMobility::Movable)
	{
		return FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	}
	OutNormal = Hit.ImpactNormal;
	return FVector4f(static_cast<float>(Hit.ImpactPoint.X), static_cast<float>(Hit.ImpactPoint.Y),
		static_cast<float>(Hit.ImpactPoint.Z), 1.0f);
}

// Without a skeleton a blow lands this far up the struck creature's drawn height: its chest rather than its feet.
static constexpr double AcStrikeHeightFraction = 0.6;
// A blow never lands in the lowest share of the body: its feet.
static constexpr double AcStrikeFeetFraction = 0.2;

AcWeaponElementWorld::FStrikeSpot AcWeaponElementWorld::PickStrikeSpot(const AActor& Target,
	TConstArrayView<FVector> Hands, TConstArrayView<FVector> Tips)
{
	FStrikeSpot Spot;
	const USkeletalMeshComponent* Skeleton = Target.FindComponentByClass<USkeletalMeshComponent>();
	const int32 Count = Skeleton ? Skeleton->GetNumBones() : 0;
	const int32 Poses = FMath::Min(Hands.Num(), Tips.Num());
	if (Count == 0 || Poses == 0)
	{
		return Spot;
	}
	const FBox Bounds = Target.GetComponentsBoundingBox(true, true);
	const double Feet = Bounds.IsValid ? FMath::Lerp(Bounds.Min.Z, Bounds.Max.Z, AcStrikeFeetFraction)
		: TNumericLimits<double>::Lowest();
	// An AC creature's skeleton is flat: every part hangs from a root at its feet, so a part's stretch from its parent's
	// joint ran through the air between its legs and a blow landed there (frost's crystals stood off the mesh, user).
	// On such a rig a part is its joint alone; an ordinary hierarchy keeps every stretch.
	bool bFlat = true;
	for (int32 Index = 1; Index < Count && bFlat; ++Index)
	{
		const FName Parent = Skeleton->GetParentBone(Skeleton->GetBoneName(Index));
		bFlat = !Parent.IsNone() && Skeleton->GetParentBone(Parent).IsNone();
	}
	double Nearest = TNumericLimits<double>::Max();
	int32 BestIndex = INDEX_NONE;
	FVector BestOnBone{FVector::ZeroVector};
	FVector BestOnBlade{FVector::ZeroVector};
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FName Bone = Skeleton->GetBoneName(Index);
		const FName Parent = Skeleton->GetParentBone(Bone);
		const FVector End = Skeleton->GetBoneLocation(Bone);
		const FVector Start = Parent.IsNone() || bFlat ? End : Skeleton->GetBoneLocation(Parent);
		for (int32 Pose = 0; Pose < Poses; ++Pose)
		{
			FVector OnBone{FVector::ZeroVector};
			FVector OnBlade{FVector::ZeroVector};
			FMath::SegmentDistToSegmentSafe(Start, End, Hands[Pose], Tips[Pose], OnBone, OnBlade);
			const double Distance = FVector::DistSquared(OnBone, OnBlade);
			if (OnBone.Z >= Feet && Distance < Nearest)
			{
				Nearest = Distance;
				BestIndex = Index;
				BestOnBone = OnBone;
				BestOnBlade = OnBlade;
			}
		}
	}
	if (BestIndex != INDEX_NONE)
	{
		// Out toward the blade, both points held in the bone's own frame so they move and turn with the limb.
		const FVector Out = (BestOnBlade - BestOnBone).GetClampedToMaxSize(StrikeOutCm);
		const FTransform Frame = Skeleton->GetBoneTransform(BestIndex);
		Spot.Bone = Skeleton->GetBoneName(BestIndex);
		Spot.Local = Frame.InverseTransformPosition(BestOnBone + Out);
		Spot.LocalBone = Frame.InverseTransformPosition(BestOnBone);
	}
	return Spot;
}

FVector AcWeaponElementWorld::GetStrikeBonePoint(const AActor& Target, const FStrikeSpot& Spot)
{
	return GetStrikePoint(Target, {Spot.Bone, Spot.LocalBone, Spot.LocalBone});
}

FVector AcWeaponElementWorld::GetStrikePoint(const AActor& Target, const FStrikeSpot& Spot)
{
	if (!Spot.Bone.IsNone())
	{
		if (const USkeletalMeshComponent* Skeleton = Target.FindComponentByClass<USkeletalMeshComponent>())
		{
			const int32 Index = Skeleton->GetBoneIndex(Spot.Bone);
			if (Index != INDEX_NONE)
			{
				return Skeleton->GetBoneTransform(Index).TransformPosition(Spot.Local);
			}
		}
	}
	// Every drawn component, colliding or not: a mirrored creature's meshes do not collide, and without them the box
	// is empty and the blow landed at its origin, its feet.
	const FBox Bounds = Target.GetComponentsBoundingBox(true, true);
	if (!Bounds.IsValid)
	{
		return Target.GetActorLocation();
	}
	const FVector Centre = Bounds.GetCenter();
	return FVector(Centre.X, Centre.Y, FMath::Lerp(Bounds.Min.Z, Bounds.Max.Z, AcStrikeHeightFraction));
}
