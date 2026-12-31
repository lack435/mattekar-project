#include "AcGarmentSeams.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotSeams.h"
#include "Engine/SkeletalMesh.h"

int32 AcRigBoneCount(const USkeletalMesh& Mesh)
{
	int32 Bones = Mesh.GetRefSkeleton().GetNum();
	if (const TArray<UAssetUserData*>* UserData = Mesh.GetAssetUserDataArray())
	{
		for (const UAssetUserData* Each : *UserData)
		{
			if (const UAcGarmentSeamData* SeamData = Cast<UAcGarmentSeamData>(Each))
			{
				if (const TSharedPtr<const FAcGarmentSeams> Seams = SeamData->GetSeams())
				{
					Bones -= Seams->Hinges.Num() + Seams->Ghosts.Num();
				}
			}
		}
	}
	return Bones;
}

// The lift eases in from this many degrees before its slack to as many past it, so a plate never starts with a jerk, and
// hangs exactly at rest (closed against its neighbour) over a leg that stands.
static constexpr double AcHingeEaseDegrees = 6.0;

// How far (radians) a plate turns for a thigh Degrees past its slack, by its share.
static double AcHingeTurn(double Degrees, double Gain)
{
	const double Into = FMath::Clamp(Degrees + AcHingeEaseDegrees, 0.0, 2.0 * AcHingeEaseDegrees);
	return FMath::DegreesToRadians(Gain * (Into * Into / (4.0 * AcHingeEaseDegrees) + FMath::Max(Degrees - AcHingeEaseDegrees, 0.0)));
}

// A plate that has been lifted falls back to its thigh over about this long.
static constexpr double AcHingeFallSeconds = 0.09;
// The most one pose moves them on: a wearer held still or unseen for longer carries on from there.
static constexpr double AcHingeMostSeconds = 0.1;
// Closer to rest than this (radians, radians a second) a plate or its mail has settled.
static constexpr double AcHingeSettled = 0.002;
static constexpr double AcHingeSettledSpeed = 0.02;

// The way a plate faces and its thigh's side, seen from the pelvis at rest.
static void AcHingeAxes(const FAcGarmentHinge& Hinge, const FTransform& PelvisRest, const FTransform& ThighRest, FVector& OutDown,
	FVector& OutFacing, FVector& OutOutward)
{
	OutDown = Hinge.Shaft.GetSafeNormal();
	OutFacing = FVector::VectorPlaneProject(Hinge.Anchor - PelvisRest.GetTranslation(), OutDown).GetSafeNormal();
	const FVector Across = FVector::VectorPlaneProject(ThighRest.GetTranslation() - PelvisRest.GetTranslation(), OutDown);
	OutOutward = FVector::VectorPlaneProject(Across, OutFacing).GetSafeNormal();
}

static FTransform AcTurnAbout(const FVector& Pivot, const FVector& Axis, double Angle)
{
	return FTransform(-Pivot) * FTransform(FQuat(Axis.GetSafeNormal(), Angle)) * FTransform(Pivot);
}

FTransform FAcGarmentHinge::PoseJoint(const FTransform& UpperRest, const FTransform& LowerRest, const FTransform& Upper,
	const FTransform& Lower) const
{
	const FTransform UpperMove = UpperRest.Inverse() * Upper;
	const FTransform LowerMove = LowerRest.Inverse() * Lower;
	// Retail's elbow slides a little on its pivot: the cap keeps to the same share of that.
	// A shoulder is thrown 10 cm in a bow draw: what hangs on it goes with the arm's end of the joint.
	const FVector Pivot = FMath::Lerp(UpperMove.TransformPosition(Anchor), LowerMove.TransformPosition(Anchor),
		JointTwistShare > 0.0 ? JointLagShare : JointShare);
	FQuat Rotation = FQuat::Slerp(UpperMove.GetRotation(), LowerMove.GetRotation(), JointShare);
	if (JointTwistShare > 0.0 && !Shaft.IsNearlyZero())
	{
		FQuat Swing = FQuat::Identity, Twist = FQuat::Identity;
		(LowerMove.GetRotation().Inverse() * UpperMove.GetRotation()).GetNormalized().ToSwingTwist(Shaft.GetSafeNormal(), Swing, Twist);
		Rotation = LowerMove.GetRotation() * FQuat::Slerp(Swing, FQuat::Identity, JointShare) *
			FQuat::Slerp(Twist, FQuat::Identity, JointTwistShare);
	}
	return UpperRest * FTransform(-Anchor) * FTransform(Rotation.GetNormalized(), Pivot);
}

FVector2D FAcGarmentHinge::Turn(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis,
	const FTransform& Thigh) const
{
	// The thigh's shaft as the pelvis sees it, against its rest: only its swing toward the plate, and out to its side, count.
	const FTransform Seen = Thigh * Pelvis.Inverse() * PelvisRest;
	const FVector Swung = Seen.TransformVectorNoScale(ThighRest.InverseTransformVectorNoScale(Shaft));
	FVector Down, Facing, Outward;
	AcHingeAxes(*this, PelvisRest, ThighRest, Down, Facing, Outward);
	const double Swing = FMath::RadiansToDegrees(FMath::Atan2(Swung | Facing, Swung | Down)) - SlackDegrees;
	const double Spread = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Swung.GetSafeNormal() | Outward, -1.0, 1.0))) - SpreadSlackDegrees;
	return FVector2D(AcHingeTurn(Swing, Gain), SpreadGain > 0.0 && !Outward.IsZero() ? AcHingeTurn(Spread, SpreadGain) : 0.0);
}

FTransform FAcGarmentHinge::PoseAt(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis,
	const FVector2D& Turned, double Swing, const FVector& SwingAnchor) const
{
	FVector Down, Facing, Outward;
	AcHingeAxes(*this, PelvisRest, ThighRest, Down, Facing, Outward);
	FTransform Moved = AcTurnAbout(SwingAnchor, Down ^ Facing, Swing) * AcTurnAbout(Anchor, Down ^ Facing, Turned.X);
	if (Turned.Y != 0.0)
	{
		Moved *= AcTurnAbout(Anchor + Outward * SpreadOutCm, Down ^ Outward, Turned.Y);
	}
	return PelvisRest * Moved * PelvisRest.Inverse() * Pelvis;
}

FTransform FAcGarmentHinge::Pose(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis,
	const FTransform& Thigh) const
{
	return PoseAt(PelvisRest, ThighRest, Pelvis, Turn(PelvisRest, ThighRest, Pelvis, Thigh));
}

TSharedPtr<const FAcGarmentSeams> FAcGarmentSeams::Build(const FAcRuntimeSkeletalMeshData& Outfit, const FAcCreaturePilotSplit& Split,
	TConstArrayView<FAcGarmentHinge> Hinges)
{
	if (((!Split.bSplit || Split.Ghosts.IsEmpty()) && Hinges.IsEmpty()) || Outfit.Bones.IsEmpty())
	{
		return nullptr;
	}
	TSharedRef<FAcGarmentSeams> Seams = MakeShared<FAcGarmentSeams>();
	Seams->Hinges = Hinges;
	for (int32 Bone = 0; Bone < Outfit.Bones.Num(); ++Bone)
	{
		// Every part hangs off the root, so a part's own pose is its pose against the root.
		Seams->Reference.Add(Bone == 0 ? FTransform::Identity : Outfit.Bones[Bone].Pose);
	}
	FBox Extent(ForceInit);
	for (int32 Bone = 1; Bone < Seams->Reference.Num(); ++Bone) { Extent += Seams->Reference[Bone].GetTranslation(); }
	Seams->Scale = Extent.IsValid ? Extent.GetSize().GetMax() : 0.0;
	const FTransform& Root = Outfit.Bones[0].Pose;
	for (int32 Index = 0; Index < Split.Ghosts.Num(); ++Index)
	{
		const FIntPoint& Ghost = Split.Ghosts[Index];
		const int32 A = FMath::Min(Ghost.X, Ghost.Y), B = FMath::Max(Ghost.X, Ghost.Y);
		int32 Joint = Seams->Joints.IndexOfByPredicate([A, B](const FJoint& Each) { return Each.BoneA == A && Each.BoneB == B; });
		if (Joint == INDEX_NONE)
		{
			// Where the garment blends the two parts: the mean rest position of the vertices weighted to both.
			FVector Sum = FVector::ZeroVector;
			int32 Count = 0;
			for (const FAcRuntimeSkinnedVertex& Vertex : Outfit.Vertices)
			{
				bool bA = false, bB = false;
				for (int32 Slot = 0; Slot < 4; ++Slot)
				{
					if (Vertex.BoneWeights[Slot] <= 0.0f) { continue; }
					bA |= Vertex.InfluenceBone(Slot) == A;
					bB |= Vertex.InfluenceBone(Slot) == B;
				}
				if (bA && bB)
				{
					Sum += Root.InverseTransformPosition(FVector(Vertex.Position));
					++Count;
				}
			}
			// A joint with a cap, between any two of its parts and the cap itself: what the cap carries turns far about the
			// joint and lies well off it, so only the joint itself tells a hard turn from a part thrown loose.
			const FAcGarmentHinge* Cap = Hinges.FindByPredicate([A, B](const FAcGarmentHinge& Each)
			{
				const int32 Bones[] = {Each.Bone, Each.PelvisBone, Each.ThighBone};
				return Each.JointShare > 0.0 && MakeArrayView(Bones).Contains(A) && MakeArrayView(Bones).Contains(B);
			});
			Joint = Seams->Joints.Add({A, B, Cap ? Cap->Anchor : Count > 0 ? Sum / Count : Seams->Reference[A].GetTranslation()});
		}
		Seams->Ghosts.Add({Split.AuthoredBones + Index, Ghost.X, Ghost.Y, Joint});
	}
	return Seams;
}

bool FAcGarmentSeams::PoseHinges(TFunctionRef<FTransform(int32 Bone)> PoseOf, double SinceLast, TArray<FAcGarmentHingeMotion>& InOutMotions,
	TArray<FTransform>& OutHinges) const
{
	const double Seconds = FMath::Min(SinceLast, AcHingeMostSeconds);
	const bool bRest = InOutMotions.Num() != Hinges.Num();
	bool bMoving = false;
	if (bRest)
	{
		InOutMotions.Reset();
		InOutMotions.SetNum(Hinges.Num());
	}
	OutHinges.Reset(Hinges.Num());
	for (int32 Index = 0; Index < Hinges.Num(); ++Index)
	{
		const FAcGarmentHinge& Hinge = Hinges[Index];
		FAcGarmentHingeMotion& Motion = InOutMotions[Index];
		const FTransform& PelvisRest = Reference[Hinge.PelvisBone];
		const FTransform& ThighRest = Reference[Hinge.ThighBone];
		const FTransform Pelvis = PoseOf(Hinge.PelvisBone);
		if (Hinge.JointShare > 0.0)
		{
			OutHinges.Add(Hinge.PoseJoint(PelvisRest, ThighRest, Pelvis, PoseOf(Hinge.ThighBone)));
			continue;
		}
		if (Hinge.BetweenA != INDEX_NONE && Hinge.BetweenB != INDEX_NONE && FMath::Max(Hinge.BetweenA, Hinge.BetweenB) < Index)
		{
			Motion.Turn = FVector2D(FMath::Min(InOutMotions[Hinge.BetweenA].Turn.X, InOutMotions[Hinge.BetweenB].Turn.X), 0.0);
			OutHinges.Add(Hinge.PoseAt(PelvisRest, ThighRest, Pelvis, Motion.Turn));
			continue;
		}
		if (!Hinges.IsValidIndex(Hinge.Hangs) || Hinge.Hangs >= Index)
		{
			// A leg lifts its plate at once, so it never comes through; the plate falls back in its own time.
			const FVector2D Turn = Hinge.Turn(PelvisRest, ThighRest, Pelvis, PoseOf(Hinge.ThighBone));
			const double Keep = bRest ? 0.0 : FMath::Exp(-Seconds / AcHingeFallSeconds);
			Motion.Turn.X = FMath::Max(Turn.X, FMath::Lerp(Turn.X, Motion.Turn.X, Keep));
			Motion.Turn.Y = FMath::Max(Turn.Y, FMath::Lerp(Turn.Y, Motion.Turn.Y, Keep));
			bMoving |= Motion.Turn.X - Turn.X > AcHingeSettled || Motion.Turn.Y - Turn.Y > AcHingeSettled;
			OutHinges.Add(Hinge.PoseAt(PelvisRest, ThighRest, Pelvis, Motion.Turn));
			continue;
		}
		// Mail never swings in through its plate's line (the leg is there); pushed out, it carries on, falls and settles.
		const FVector2D& Turned = InOutMotions[Hinge.Hangs].Turn;
		const double Plate = Turned.X + Turned.Y;
		if (bRest)
		{
			Motion.Angle = Plate;
			Motion.Turn.X = Plate;
		}
		const int32 Steps = FMath::CeilToInt32(Seconds * 120.0);
		const double Step = Steps > 0 ? Seconds / Steps : 0.0;
		const double Rate = 2.0 * UE_DOUBLE_PI * Hinge.SwingHertz;
		const double PlateSpeed = Seconds > 0.0 ? (Plate - Motion.Turn.X) / Seconds : 0.0;
		for (int32 At = 1; At <= Steps; ++At)
		{
			const double Line = FMath::Lerp(Motion.Turn.X, Plate, static_cast<double>(At) / Steps);
			Motion.Speed += Step * (Rate * Rate * (Line - Motion.Angle) - 2.0 * Hinge.SwingDamping * Rate * Motion.Speed);
			Motion.Angle += Step * Motion.Speed;
			if (Motion.Angle < Line)
			{
				Motion.Angle = Line;
				Motion.Speed = FMath::Max(Motion.Speed, PlateSpeed);
			}
			else if (const double Limit = Line + FMath::DegreesToRadians(Hinge.SwingLimitDegrees); Motion.Angle > Limit)
			{
				Motion.Angle = Limit;
				Motion.Speed = FMath::Min(Motion.Speed, PlateSpeed);
			}
		}
		Motion.Turn.X = Plate;
		bMoving |= Motion.Angle - Plate > AcHingeSettled || FMath::Abs(Motion.Speed) > AcHingeSettledSpeed;
		OutHinges.Add(Hinges[Hinge.Hangs].PoseAt(PelvisRest, ThighRest, Pelvis, Turned, FMath::Max(Motion.Angle - Plate, 0.0), Hinge.Anchor));
	}
	return bMoving;
}

void FAcGarmentSeams::Pose(TFunctionRef<FTransform(int32 Bone)> PoseOf, TArray<FTransform>& OutGhosts) const
{
	TArray<double, TInlineAllocator<16>> Openings;
	const bool bFollowParts = Scale > 0 && FAcCreaturePilotFit::AreSeamsEnabled();
	for (const FJoint& Joint : Joints)
	{
		if (!bFollowParts)
		{
			Openings.Add(0.0);
			continue;
		}
		// Where each part carries the joint: together while it holds, apart once retail throws one loose.
		const FVector Carried = PoseOf(Joint.BoneA).TransformPosition(Reference[Joint.BoneA].InverseTransformPosition(Joint.Anchor));
		const FVector Ridden = PoseOf(Joint.BoneB).TransformPosition(Reference[Joint.BoneB].InverseTransformPosition(Joint.Anchor));
		Openings.Add(FAcCreaturePilotFit::SeamOpening(FVector::Distance(Carried, Ridden) / Scale));
	}
	OutGhosts.Reset(Ghosts.Num());
	for (const FGhost& Ghost : Ghosts)
	{
		const FTransform Source = PoseOf(Ghost.Source);
		const double Open = Openings[Ghost.Joint];
		if (Open <= 0.0)
		{
			OutGhosts.Add(Source);
			continue;
		}
		// The source part kept where it rests against the island's part, carried with that part.
		const FTransform Ridden = Reference[Ghost.Source] * Reference[Ghost.Island].Inverse() * PoseOf(Ghost.Island);
		OutGhosts.Add(FTransform(FQuat::Slerp(Source.GetRotation(), Ridden.GetRotation(), Open).GetNormalized(),
			FMath::Lerp(Source.GetTranslation(), Ridden.GetTranslation(), Open), Source.GetScale3D()));
	}
}
