#include "AcCreatureWaterPose.h"

#include "Math/UnrealMathUtility.h"

// The water narrows as it falls and pools as it recoils. Keep volume
// constant even when the fit already supplies a scale.
static void StretchWater(FTransform& InOutBone, double Length)
{
	const double Radius = 1.0 / FMath::Sqrt(Length);
	InOutBone.MultiplyScale3D(FVector(Radius, Radius, Length));
}

bool FAcCreatureWaterPose::Initialize(TConstArrayView<FName> Bones)
{
	Pelvis = Bones.IndexOfByKey(FName(TEXT("pelvis")));
	Thighs[0] = Bones.IndexOfByKey(FName(TEXT("thigh_l")));
	Thighs[1] = Bones.IndexOfByKey(FName(TEXT("thigh_r")));
	Shins[0] = Bones.IndexOfByKey(FName(TEXT("shin_l")));
	Shins[1] = Bones.IndexOfByKey(FName(TEXT("shin_r")));
	Torso = Bones.IndexOfByKey(FName(TEXT("torso")));
	Arms[0].Shoulder = Bones.IndexOfByKey(FName(TEXT("shoulder_l")));
	Arms[0].Forearm = Bones.IndexOfByKey(FName(TEXT("forearm_l")));
	Arms[1].Shoulder = Bones.IndexOfByKey(FName(TEXT("shoulder_r")));
	Arms[1].Forearm = Bones.IndexOfByKey(FName(TEXT("forearm_r")));
	LastSeconds = -1.0;
	return Pelvis != INDEX_NONE && Thighs[0] != INDEX_NONE && Thighs[1] != INDEX_NONE
		&& Shins[0] != INDEX_NONE && Shins[1] != INDEX_NONE
		&& Torso != INDEX_NONE && Arms[0].Shoulder != INDEX_NONE && Arms[0].Forearm != INDEX_NONE
		&& Arms[1].Shoulder != INDEX_NONE && Arms[1].Forearm != INDEX_NONE;
}

void FAcCreatureWaterPose::Apply(TArrayView<FTransform> InOutPose, const FTransform& World, double Seconds)
{
	const double Delta = Seconds - LastSeconds;
	const double Scale = World.GetScale3D().GetAbsMax();
	const bool bReset = LastSeconds < 0.0 || Delta < 0.0 || Delta > 0.24
		|| FVector::DistSquared(LastOrigin, World.GetLocation()) > FMath::Square(155.0 * Scale);
	LastOrigin = World.GetLocation();
	LastSeconds = Seconds;

	// Constrain the visible pull, not the moving parcel. Clamping its
	// position to the rig every frame wipes out the wake on reversal.
	const auto Follow = [&](FParcel& Parcel, const FVector& Point, float Frequency, double Limit)
	{
		const FVector Target = World.TransformPosition(Point);
		if (bReset)
		{
			Parcel.Position = Target;
			Parcel.Velocity = FVector::ZeroVector;
			return FVector::ZeroVector;
		}
		FMath::SpringDamper(Parcel.Position, Parcel.Velocity, Target, FVector::ZeroVector,
			static_cast<float>(Delta), Frequency, 0.64f);
		const FVector Trail = World.InverseTransformVector(Parcel.Position - Target);
		return Trail / FMath::Sqrt(1.0 + Trail.SizeSquared() / FMath::Square(Limit));
	};

	// Lower the basin without scaling the core or narrowing the stance.
	// Shorten each shin about its sole (68.5 cm below the authored knee)
	// so even a tilted foot follows the original step and splash path.
	constexpr double LegLength = 0.84;
	const FVector BasinDrop = -FVector::UpVector * (128.0 * (1.0 - LegLength));
	InOutPose[Pelvis].AddToTranslation(BasinDrop);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FTransform& Thigh = InOutPose[Thighs[Index]];
		FTransform& Shin = InOutPose[Shins[Index]];
		Thigh.AddToTranslation(BasinDrop);
		Thigh.MultiplyScale3D(FVector(1.0, 1.0, LegLength));
		Shin.AddToTranslation(Shin.TransformVector(FVector(0.0, 0.0, -68.5 * (1.0 - LegLength))));
		Shin.MultiplyScale3D(FVector(1.0, 1.0, LegLength));
	}

	// Close some of the open water above the orb. Move the shoulder
	// inlets with the chest to preserve their span through the swing.
	const FVector UpperDrop = BasinDrop - FVector::UpVector * 13.0;
	// The authored brow faces local +Y. Use the fitted axes so the hunch
	// follows a turning chest, easing away when the attack already folds it.
	FTransform& Chest = InOutPose[Torso];
	const FQuat Facing = Chest.GetRotation();
	const double Upright = FMath::SmoothStep(0.66, 0.98, Facing.GetAxisZ().Z);
	// The same pressure pulse drives the core light and travels up to
	// the brow, out through the shoulders and down to the wrists.
	const double Tide = Seconds * UE_DOUBLE_HALF_PI;
	const double Lift = FMath::Sin(Tide - 0.72);
	const double Slack = FMath::SmoothStep(0.05, 0.94, 0.5 - 0.5 * Lift);
	const double Drift = FMath::Sin(Tide * 0.67 + 0.54 * FMath::Sin(Tide));
	const FVector Carry = (Facing.GetAxisY() * (12.0 - 6.0 * Slack)
		+ Facing.GetAxisX() * (3.5 * Drift) - FVector::UpVector * (7.0 * Slack)) * Upright;
	Chest.AddToTranslation(UpperDrop + Carry);
	const double Lean = (10.0 + 7.0 * Slack) * Upright;
	const FQuat Hunch = Facing * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-Lean))
		* FQuat(FVector::RightVector, FMath::DegreesToRadians(4.0 * Drift * Upright));
	// Leave the lower tip by the core. Let the leading edge of the
	// water tip sideways and compress along the column independently.
	const FVector Crown = Hunch.GetAxisZ() * 82.0;
	const double Rise = 0.085 * Lift * Upright;
	const FVector Crest = Crown * (1.0 + Rise);
	const FVector Lag = Follow(Brow, Chest.GetLocation() + Crest, 1.55f, 19.0);
	Chest.SetRotation(FQuat::FindBetweenVectors(Crest, Crest + Lag) * Hunch);
	StretchWater(Chest, FMath::Clamp((Crest + Lag).Size() / Crown.Size(), 0.87, 1.13));

	for (int32 Index = 0; Index < 2; ++Index)
	{
		FArm& Arm = Arms[Index];
		FTransform& Shoulder = InOutPose[Arm.Shoulder];
		FTransform& Forearm = InOutPose[Arm.Forearm];
		const FVector Upper = Forearm.GetLocation() - Shoulder.GetLocation();
		const double Hanging = FMath::SmoothStep(0.54, 0.95, Shoulder.GetRotation().GetAxisZ().Z)
			* (1.0 - FMath::SmoothStep(78.0, 112.0, Upper.Size()));

		// Sweep the elbow behind the core. Turn the lower fall back toward
		// the player. Keep both halves joined at the displaced elbow.
		const double Side = Index == 0 ? 1.0 : -1.0;
		const double Phase = Tide - 1.05 + Side * (0.53 + 0.42 * Drift);
		const double Swell = FMath::Sin(Phase);
		const double Ebb = FMath::Sin(Phase - 1.55);
		const double Sweep = (35.0 + 2.5 * Side - 7.0 * Swell) * Hanging;
		const FQuat Bend(Shoulder.GetRotation().GetAxisX(), FMath::DegreesToRadians(-Sweep));
		const FVector LocalElbow = Shoulder.InverseTransformVector(Upper);
		Shoulder.AddToTranslation(UpperDrop + Carry * 0.58 + (FVector::UpVector * (6.5 * Swell - 2.0 * Slack)
			+ Facing.GetAxisX() * (3.5 * Side * Ebb)) * Hanging);
		Shoulder.SetRotation(Bend * Shoulder.GetRotation());
		// Only the idle bend depends on the hanging pose. The water keeps
		// its momentum all the way through the horizontal part of a swing.
		StretchWater(Shoulder, 1.0 - 0.08 * Hanging * FMath::Sin(Phase - 0.84));
		const FVector Elbow = Shoulder.TransformVector(LocalElbow);
		const FVector ElbowLag = Follow(Arm.Elbow, Shoulder.GetLocation() + Elbow, 1.42f, 27.0);
		// A little of the pull moves the entire inlet. The rest sweeps
		// the elbow around it, keeping the arm joined at the new bend.
		Shoulder.AddToTranslation(ElbowLag * 0.24);
		const FQuat Swing = FQuat::FindBetweenVectors(Elbow, Elbow + ElbowLag * 0.76);
		Shoulder.SetRotation(Swing * Shoulder.GetRotation());
		Forearm.SetLocation(Shoulder.GetLocation() + Swing.RotateVector(Elbow));
		const double Curl = (26.0 - 4.0 * Side + 9.0 * Ebb) * Hanging;
		Forearm.SetRotation(Forearm.GetRotation() * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(Curl)));

		// Drive the wrist from the moving elbow. Keep the discharge
		// trailing as the arm lifts, then let it pour past the elbow
		// when that motion stops. Limit shortening on a straight punch.
		// Gather the resting fall into a fuller hand, opening it to full
		// reach again when the arm extends.
		const double Reach = 64.0 - 10.0 * Hanging;
		const FVector Fall = -Reach * (1.0 - 0.16 * Ebb * Hanging) * Forearm.GetRotation().GetAxisZ();
		const FVector Offset = Follow(Arm.Wrist, Forearm.GetLocation() + Fall, 1.25f, 48.0);
		Forearm.AddToTranslation(Offset * 0.12);
		const FVector Tail = Fall + Offset * 0.88;
		Forearm.SetRotation(FQuat::FindBetweenVectors(Fall, Tail) * Forearm.GetRotation());
		const double Stretch = FMath::Clamp(Tail.Size() / Reach, 0.91 - 0.19 * Hanging, 1.31);
		StretchWater(Forearm, Stretch * Reach / 64.0);
	}
}
