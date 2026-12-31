#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "Engine/AssetUserData.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcGarmentSeams.generated.h"

struct FAcCreaturePilotSplit;
class USkeletalMesh;

/**
 * A stiff plate hung from the belt (a skirt's or a tasset, #4486): it rides the pelvis and turns about its hinge line only
 * when the thigh behind it would come through. The thigh's turn out and sideways never moves it, so plates stay flat and
 * closed in a stance. Each has a mesh bone of its own, appended after the rig's and before the seam ghosts. Everything is
 * in the root's space at the reference pose.
 */
struct FAcGarmentHinge
{
	int32 Bone = INDEX_NONE;
	/** The part it rides: the pelvis, or a joint cap's upper part (JointShare). */
	int32 PelvisBone = INDEX_NONE;
	/** The thigh that lifts it, or a joint cap's lower part. */
	int32 ThighBone = INDEX_NONE;
	/** Over 0: the cap of a joint (a knee, an elbow). It turns this share of the way from the upper part to the lower about
	 *  Anchor, the joint's pivot, so it covers the gap on both sides of it at every bend. */
	double JointShare = 0;
	/** Over 0: the lower part's share of the turn about the upper part's own length (Shaft), JointShare then being its share of the
	 *  swing alone. A pauldron goes up with its arm, or the arm comes out through its side, yet turns over less than it. Anchor
	 *  then rides the upper part, wherever retail moves it, less JointLagShare of the way back to the lower part's. */
	double JointTwistShare = 0;
	double JointLagShare = 0;
	/** From the hip to the knee; from the shoulder to the elbow for a JointTwistShare. */
	FVector Shaft = FVector::ZeroVector;
	/** A point on the hinge line; the plate faces from the pelvis toward it. */
	FVector Anchor = FVector::ZeroVector;
	/** How far (degrees) the thigh swings toward the plate before it lifts, and how much of the rest it follows. */
	double SlackDegrees = 0;
	double Gain = 1;
	/** The plate also leans out with a thigh that spreads sideways: about a point of the belt this far (cm) to the thigh's
	 *  side of Anchor, past its own slack, by its own share (0: it does not). */
	double SpreadOutCm = 0;
	double SpreadSlackDegrees = 0;
	double SpreadGain = 0;

	/** Mail below a plate: the index of the plate's hinge it hangs from (INDEX_NONE for a plate). It rides that plate and, as
	 *  the plate moves, swings on past it about Anchor: a spring of SwingHertz and SwingDamping, up to SwingLimitDegrees. */
	int32 Hangs = INDEX_NONE;
	/** Mail behind the split of two plates: their hinges' indices (INDEX_NONE for the rest). It lifts only as far as the
	 *  lower of the two, so it comes through neither. */
	int32 BetweenA = INDEX_NONE;
	int32 BetweenB = INDEX_NONE;
	double SwingHertz = 0;
	double SwingDamping = 1;
	double SwingLimitDegrees = 0;

	/** A joint cap's pose, from its two parts' poses. */
	FTransform PoseJoint(const FTransform& UpperRest, const FTransform& LowerRest, const FTransform& Upper, const FTransform& Lower) const;
	/** How far the plate turns (radians): X up toward the thigh in front of it, Y out to the side. */
	FVector2D Turn(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis, const FTransform& Thigh) const;
	/** The hinge bone's pose for a turn, with mail swung on by Swing radians about SwingAnchor. */
	FTransform PoseAt(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis, const FVector2D& Turned,
		double Swing = 0, const FVector& SwingAnchor = FVector::ZeroVector) const;
	/** The hinge bone's pose, from the pelvis's and the thigh's, whose reference poses are PelvisRest and ThighRest. */
	FTransform Pose(const FTransform& PelvisRest, const FTransform& ThighRest, const FTransform& Pelvis, const FTransform& Thigh) const;
};

/** Where one wearer's hinge is between two evaluations: a plate is lifted at once and falls back softly; mail swings. */
struct FAcGarmentHingeMotion
{
	FVector2D Turn = FVector2D::ZeroVector;
	/** Mail's own angle and speed (radians), against its plate's whole turn. */
	double Angle = 0;
	double Speed = 0;
};

/**
 * A Restored outfit cut at the retail parts it blends across (#4520), as a remastered creature's body is
 * (AcCreaturePilotSeams). Retail's parts are separate rigid meshes, so its body comes apart cleanly when a clip carries a
 * part out of its socket (the Undead death); an outfit vertex blended between two parts -- a garment's, or a body piece's
 * within its joint band (AcRestoredCharacterParts) -- stretched across the gap. Each triangle now belongs to the part its
 * corners weigh most toward, and weight on another part's bone moves to a ghost of that bone: one appended after the
 * rig's, posed each evaluation (AcRetainedPartAnimInstance) where its source part is while their joint holds (so the
 * outfit skins exactly as baked) and, once retail carries the two apart (FAcCreaturePilotFit::SeamOpening), where the
 * source would be if it rode the island's own part. Cut edges stay open: a garment is open cloth, where a cap would span
 * a skirt's hem. ac.CreaturePilot.Seams 0 keeps every joint closed, for A/B.
 */
struct FAcGarmentSeams
{
	struct FGhost
	{
		/** The ghost's mesh bone. */
		int32 Bone = INDEX_NONE;
		/** The part bone it copies. */
		int32 Source = INDEX_NONE;
		/** The part bone of the island it serves. */
		int32 Island = INDEX_NONE;
		/** Its index in Joints. */
		int32 Joint = INDEX_NONE;
	};
	/** Two parts a garment blends across, and where it does (the mean rest position of the vertices it blends there). */
	struct FJoint
	{
		int32 BoneA = INDEX_NONE;
		int32 BoneB = INDEX_NONE;
		FVector Anchor = FVector::ZeroVector;
	};
	/** The outfit's hinged plates; their bones come before the ghosts'. */
	TArray<FAcGarmentHinge> Hinges;
	TArray<FGhost> Ghosts;
	TArray<FJoint> Joints;
	/** Every mesh bone's reference pose against the root (the rig is flat: every part hangs off it). */
	TArray<FTransform> Reference;
	/** The rig's size at rest (its parts' largest extent): a joint's separation is measured against it. */
	double Scale = 0;

	/** The seams of Outfit (before the split) cut as Split, with its hinged plates, or null when nothing in it blends across
	 *  parts and it has no plates. An unsplit Split leaves the plates alone. */
	static TSharedPtr<const FAcGarmentSeams> Build(const FAcRuntimeSkeletalMeshData& Outfit, const FAcCreaturePilotSplit& Split,
		TConstArrayView<FAcGarmentHinge> Hinges = {});
	/** Each hinge's pose against the root, in Hinges' order, from each part bone's (PoseOf, by mesh bone), SinceLast seconds after the
	 *  last one this wearer took (InOutMotions; empty for a first pose, which stands at rest). True while a plate is still
	 *  falling or mail swinging: a wearer who holds still must be posed again until it is not. */
	bool PoseHinges(TFunctionRef<FTransform(int32 Bone)> PoseOf, double SinceLast, TArray<FAcGarmentHingeMotion>& InOutMotions,
		TArray<FTransform>& OutHinges) const;
	/** Each ghost's pose against the root, in Ghosts' order, from each part bone's (PoseOf, by mesh bone). */
	void Pose(TFunctionRef<FTransform(int32 Bone)> PoseOf, TArray<FTransform>& OutGhosts) const;
};

/** The rig's own bones in Mesh (Root and its parts): its reference skeleton less the hinges and seam ghosts a Restored
 *  outfit appends after them. Code that counts parts from a presented mesh reads this, not the skeleton's size. */
int32 AcRigBoneCount(const USkeletalMesh& Mesh);

/** An outfit mesh's garment seams, which its animation poses (AcRetainedPartAnimInstance). */
UCLASS(Transient)
class UAcGarmentSeamData final : public UAssetUserData
{
	GENERATED_BODY()

public:
	void SetSeams(TSharedPtr<const FAcGarmentSeams> InSeams) { Seams = MoveTemp(InSeams); }
	TSharedPtr<const FAcGarmentSeams> GetSeams() const { return Seams; }

private:
	TSharedPtr<const FAcGarmentSeams> Seams;
};
