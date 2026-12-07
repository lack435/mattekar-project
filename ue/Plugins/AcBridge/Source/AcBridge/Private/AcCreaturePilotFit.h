#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "AcCreaturePilotFitSettings.h"

/**
 * Which Local part plays each humanoid role. Retail has two 17-part humanoid orders: the
 * Drudge's (arms 2-7, legs 8-13, head 14; Drudge, Mosswart, Banderling, Moarsman) and the
 * human's (legs 1-8, chest 9, arms 10-15, head 16; Lich, Tumerok, Aun, Viamontian).
 */
struct FAcCreaturePilotLayout
{
	enum ERole : int32
	{
		Pelvis, Chest, Head,
		LeftArm, LeftForeArm, LeftHand, RightArm, RightForeArm, RightHand,
		LeftUpLeg, LeftLeg, LeftFoot, LeftToe, RightUpLeg, RightLeg, RightFoot, RightToe,
		RoleCount
	};
	const TCHAR* Name = TEXT("");
	int32 Parts[RoleCount] = {};

	static const FAcCreaturePilotLayout& Drudge();
	static const FAcCreaturePilotLayout& Human();
	/** The layout whose rest pose Bind shows (head on top, feet at the floor, legs at the pelvis,
	 *  left at -X), or null when none or both fit: the pilot refuses rather than swap limbs. */
	static const FAcCreaturePilotLayout* Detect(TConstArrayView<FTransform> Bind);
	bool Fits(TConstArrayView<FTransform> Bind) const;
};

/** How one fitted hand sits against its Local hand, in the fit's (unscaled Local rig) space (#4386). */
struct FAcCreaturePilotHandMeasure
{
	/** Fitted hand bone minus its Local hand part. */
	FVector Offset = FVector::ZeroVector;
	/** Angle between the fitted hand and the rotation its Local part gives it, before the solver's
	 *  wrist limit and tilt (so a deliberate wrist correction shows here too). */
	double RotationDegrees = 0;
	/** Posed centroid of the vertices the hand bones carry: the curled fist's centre. */
	FVector FistCentre = FVector::ZeroVector;
	bool bHaveFist = false;
};

/**
 * How the fit carried the parts retail threw loose (#4491) for one solved pose. The fit solves an attached body, so a
 * part still near its socket moves from there by Motion. A part whose joint has opened rides its own retail part
 * rigidly instead: a standing body's reach, aim and leg solve do not hold a limb lying on the floor, and turned
 * thrown limbs upright (#4521 follow-up). Rigid is the share of that, ramping with the joint's opening so nothing pops.
 */
struct FAcCreaturePilotPartMotion
{
	/** Every authored bone as the attached solve placed it. */
	TArray<FTransform> Attached;
	/** Every authored bone's rest in the Local rig's space, which Carry moves rigidly. */
	TArray<FTransform> Rest;
	/** Per Local part: the rigid motion from its attached place to where retail has it. */
	TArray<FTransform> Motion;
	/** Per Local part: its bind to retail's part, which a part ridden rigidly follows exactly. */
	TArray<FTransform> Carry;
	/** Per Local part: 0 for the attached solve moved by Motion, 1 for riding retail's part rigidly. */
	TArray<double> Rigid;

	/** True when every joint holds and every bone stays where the attached solve put it. */
	bool IsEmpty() const { return Motion.IsEmpty(); }
	/** Authored bone Bone posed as if it rode Local part Part: its own part's for the bone, another's for a seam ghost. */
	FTransform Pose(int32 Bone, int32 Part) const;
};

/**
 * What the fit reads from an authored body's surface, measured once from its vertices (ADR 0057). A payload bakes it into
 * mesh.bin, so a pilot binds the authored skeleton and these facts, never the vertex arrays. Indices are authored bones.
 */
struct FAcCreaturePilotSurface
{
	struct FSoleInfluence
	{
		int32 Bone = 0;
		/** The vertex in the bone's rest space, times the influence's weight, and the weight. */
		FVector4 WeightedPosition = FVector4(0,0,0,0);
	};
	/** A vertex over 90% on one foot's bones (foot, toe base, toe end): what its sole stands on. */
	struct FSoleSample
	{
		FSoleInfluence Influences[4];
		int32 Count = 0;
	};
	/** A vertex the hand bone or one of its children carries most: the curled fist, posed by that bone. */
	struct FFistSample
	{
		int32 Bone = 0;
		FVector3f Position = FVector3f::ZeroVector;
	};
	/** A humanoid's, per side (0 left, 1 right): its sole and its fist. */
	TArray<FSoleSample> Soles[2];
	TArray<FFistSample> Fists[2];
	/** A rigid creature's (bones.json), per authored bone: a vertex weighs it; a vertex blends it with its parent's part;
	 *  and the Local part bones.json gave it when these were measured, so a load can tell they still hold. */
	TBitArray<> Skinned;
	TBitArray<> Blended;
	TArray<int32> PartOfBone;

	/** Mesh's surface: the rigid flags under PartOfBone when it has a part for every bone, else a humanoid's soles and
	 *  fists (empty for a side whose bones it does not name). */
	static FAcCreaturePilotSurface Measure(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<int32> PartOfBone);
	/** The sole samples of the foot bones FootBones (foot, toe base, toe end), each vertex in Rest's space. */
	static void MeasureSole(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> Rest, const int32 (&FootBones)[3],
		TArray<FSoleSample>& OutSamples);
};

/** Pilot-only presentation solver. Local inputs stay in memory; there is no writer. */
class FAcCreaturePilotFit
{
public:
	/** bFootSurfaceRequired: a body plants its feet from its sole (vertices over 90% on a foot bone), so it must have
	 *  one; a garment (ADR 0056) is only bind-fitted and may cover the feet without weighting any surface to them. */
	bool Initialize(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> LocalBind, FString& OutError,
		const FAcCreaturePilotLayout& Layout = FAcCreaturePilotLayout::Drudge(), bool bFootSurfaceRequired = true)
	{
		return Initialize(Mesh.Bones, MakeShared<const FAcCreaturePilotSurface>(FAcCreaturePilotSurface::Measure(Mesh, {})),
			LocalBind, OutError, Layout, bFootSurfaceRequired);
	}
	/** As above, from the authored skeleton and its measured surface: every pilot of a payload shares its one load's. */
	bool Initialize(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, const TSharedRef<const FAcCreaturePilotSurface>& Surface,
		TConstArrayView<FTransform> LocalBind, FString& OutError, const FAcCreaturePilotLayout& Layout = FAcCreaturePilotLayout::Drudge(),
		bool bFootSurfaceRequired = true);
	/**
	 * Rigid binding for a non-humanoid creature (GitHub #2021): each authored bone takes
	 * its mapped Local part's rotation and keeps its authored offset from its parent; the joint
	 * where each part begins also moves halfway toward where its own retail part carries it, so
	 * limbs that unfold in retail unfold here without stretching one side. A joint no vertex blends
	 * across (a split seam) rides its own part exactly instead: no skin spans it, and retail can move
	 * that part to another socket (#4343). The authored rest is placed
	 * in the Local rig's frame by a yaw/scale/offset fit of the joints where the map changes part
	 * to those parts' pivots.
	 */
	bool InitializeRigid(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> LocalBind,
		TConstArrayView<int32> PartOfBone, FString& OutError)
	{
		return InitializeRigid(Mesh.Bones, MakeShared<const FAcCreaturePilotSurface>(FAcCreaturePilotSurface::Measure(Mesh, PartOfBone)),
			LocalBind, PartOfBone, OutError);
	}
	/** As above, from the authored skeleton and its surface measured under PartOfBone. */
	bool InitializeRigid(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones, const TSharedRef<const FAcCreaturePilotSurface>& Surface,
		TConstArrayView<FTransform> LocalBind, TConstArrayView<int32> PartOfBone, FString& OutError);
	/** Bind another holder of the same measured surface (another tier's load of the payload: every tier reads the one
	 *  the payload measured), so the fit keeps only the load its pilot draws alive (#4799). */
	void RebindSurface(const TSharedRef<const FAcCreaturePilotSurface>& InSurface) { Surface = InSurface; }
	/** Rigid creatures have no arm constants; their hands are only the bones named LeftHand and RightHand. */
	bool IsRigid() const { return bRigid; }
	/**
	 * The authored pose for LocalPose. A retail joint the pose carries apart (#4491: the Undead death scatters its
	 * parts, the Olthoi trade blades between forearms) is closed first, so the fit solves an attached body; each part
	 * then moves back to where retail has it, riding its retail part rigidly once its joint is open. OutPartMotion,
	 * when given, receives how each part moved (the seam ghosts follow it), or comes back empty when every joint holds.
	 */
	bool Solve(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutComponentPose, FString& OutError,
		bool bMatchHeadPosition = true, bool bMatchHandPositions = true,
		const FAcCreaturePilotFitSettings& Settings = FAcCreaturePilotFitSettings(),
		FAcCreaturePilotPartMotion* OutPartMotion = nullptr) const;
	/** The humanoid role (FAcCreaturePilotLayout::ERole) an authored humanoid bone plays, INDEX_NONE for a bone the
	 *  humanoid fit does not map: the bone groups a humanoid payload's seams split by (AcCreaturePilotSeams). */
	static int32 HumanoidRole(FName Bone);
	/** Keep every retail joint closed: for a body drawn whole, whose blended vertices would stretch across an open joint. */
	void KeepPartsAttached() { Joints.Reset(); }
	/**
	 * After InitializeRigid: each bone with a share above 0 (indexed like the authored bones; empty shares none) also
	 * turns by that share of the twist its one child bone on another part carries about the bone's own axis (bones-3),
	 * as a forearm shares a hand's turn, so the skin across that joint does not pinch. False when such a bone has no
	 * child on another part, or more than one.
	 */
	bool ShareTwist(TConstArrayView<double> ShareOfBone, FString& OutError);
	/** How far one retail joint is open in LocalPose (#4491): 0 while it holds, 1 once its parts are fully apart. */
	static double SeamOpening(double SeparationShare);
	/** Whether bodies follow retail parts that leave their sockets (ac.CreaturePilot.Seams, on unless 0; any thread). */
	static bool AreSeamsEnabled();
	/**
	 * The independent hand that stands in for Local part Part (issue #1504): OutSide is 0 left /
	 * 1 right, OutBone the authored hand bone, OutPartFromBone the constant rotation that turns
	 * the fitted hand frame back into that Local part frame (the inverse of the calibration the
	 * solver applies, Rest^-1 * Bind). False for any part that is not a hand: those children keep
	 * the client's own presentation. A rigid creature's hand is its LeftHand or RightHand bone,
	 * which takes its part's rotation, so the same rotation holds.
	 */
	bool HandBasis(int32 Part, int32& OutSide, int32& OutBone, FQuat& OutPartFromBone) const;
	/**
	 * Measure both fitted hands (index 0 left, 1 right) of Fitted, the solved pose for LocalPose,
	 * against their Local hand parts. OutSpreadError is the fitted hand-to-hand distance minus the
	 * Local one. False when either hand is missing (a rigid creature without both hand bones).
	 */
	bool MeasureHands(TConstArrayView<FTransform> LocalPose, TConstArrayView<FTransform> Fitted,
		FAcCreaturePilotHandMeasure (&OutHands)[2], double& OutSpreadError) const;
	/** The fitted authored pose at the Local rig's own bind: one pose per rig, so what is built against
	 *  it (the markings' correspondence, #3240) is the same for every instance. */
	bool SolveBind(TArray<FTransform>& OutComponentPose, FString& OutError, const FAcCreaturePilotFitSettings& Settings) const
	{
		return Solve(Bind, OutComponentPose, OutError, true, true, Settings);
	}
	/** The Local part each authored bone rides. */
	TConstArrayView<int32> GetBoneParts() const { return Parts; }

private:
	friend class FAcCreaturePilotSoleTest;
	friend class FAcCreatureReviewFacingTest;
	/** The authored skeleton the fit poses. */
	TArray<FAcRuntimeSkeletalBone> Skeleton;
	/** Shared with the payload load and every other pilot of it; never null once initialized. */
	TSharedRef<const FAcCreaturePilotSurface> Surface = MakeShared<const FAcCreaturePilotSurface>();
	TArray<FTransform> Rest;
	/** The authored bones' component reference the mesh is skinned against: Rest for a humanoid; a rigid fit's Rest
	 *  is that reference placed in the Local rig's frame. */
	TArray<FTransform> SkinRest;
	TArray<FTransform> Bind;
	TArray<int32> Parts;
	/** Rigid bones whose joint to their parent's part no vertex blends across. */
	TBitArray<> FreeJoints;
	/** Per rigid bone (empty when none share): the child whose twist it shares, INDEX_NONE for none, and the share. */
	TArray<int32> TwistChild;
	TArray<double> TwistShare;
	TArray<FIntPoint> Aim;
	/** Authored bones that end a chain (a "_End" tip, the head's front): they keep their parent's rotation. */
	TBitArray<> TipBones;
	int32 Hips = INDEX_NONE;
	int32 LegBones[2][5] = {};
	int32 ArmBones[2][3] = {};
	FVector HandAxes[2] = {FVector::ZeroVector, FVector::ZeroVector};
	int32 Head = INDEX_NONE;
	int32 UpperBodyRoot = INDEX_NONE;
	int32 PelvisPart = 0;
	int32 ChestPart = 1;
	int32 HeadPart = 14;
	bool bRigid = false;
	double RigidScale = 1;
	/** A retail joint between two Local parts (Anchor, in the Local rig's bind space): a rigid fit's authored bone where
	 *  the bone map changes part, a humanoid's retail pivot (the child part's origin). Ordered so a part's joint follows
	 *  its parent part's. */
	struct FJoint
	{
		int32 Part = 0;
		int32 ParentPart = 0;
		FVector Anchor = FVector::ZeroVector;
	};
	TArray<FJoint> Joints;
	/** The Local rig's size at bind (its part origins' largest extent): a joint's separation is measured against it. */
	double JointScale = 0;
	/** AnchorPose places each authored bone in the Local bind; empty anchors every joint at its retail pivot instead. */
	void BuildJoints(TConstArrayView<FTransform> AnchorPose);
	bool RepairDetachedParts(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutRepaired,
		FAcCreaturePilotPartMotion& OutPartMotion) const;
	bool SolveAttached(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutComponentPose, FString& OutError,
		bool bMatchHeadPosition, bool bMatchHandPositions, const FAcCreaturePilotFitSettings& Settings) const;
	bool SolveRigid(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutComponentPose, FString& OutError) const;
	double MotionScale[2] = {};
	double MinimumFlexion[2] = {};
	FVector AnchorOffset[2] = {FVector::ZeroVector, FVector::ZeroVector};
	FQuat RootBasis = FQuat::Identity;
	double SoleHeight(int32 Side, TConstArrayView<FTransform> Pose) const;
	void RotateSubtree(TArray<FTransform>& Pose, int32 Root, const FVector& Pivot, const FQuat& Rotation) const;
	void TranslateSubtree(TArray<FTransform>& Pose, int32 Root, const FVector& Offset) const;
	bool MatchHeadPosition(TArray<FTransform>& Pose, TConstArrayView<FTransform> LocalPose, FString& OutError) const;
	bool MatchHandPositions(TArray<FTransform>& Pose, TConstArrayView<FTransform> LocalPose, FString& OutError,
		const FAcCreaturePilotFitSettings& Settings) const;
};
