#include "AcCreaturePilotFit.h"
#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "Stats/Stats.h"

static TAutoConsoleVariable<int32> CVarCreaturePilotSeams(
	TEXT("ac.CreaturePilot.Seams"),
	1,
	TEXT("Remastered creatures follow retail parts that leave their sockets (#4491): 1 on (default), 0 off (the body ")
	TEXT("stays whole and stretches, for A/B), 2 on and log each joint carried past 15% of the rig's size."),
	ECVF_Default);

/** A joint opens once retail carries its parts this share of the rig's size apart, and is fully open at the second.
 *  Measured over every retail creature clip (datpipe probe-part-detach): ordinary motion stays under about 0.2, and
 *  clips that throw parts loose reach 0.3 and well past. */
static constexpr double AcSeamOpenStart = 0.22;
static constexpr double AcSeamOpenFull = 0.35;

static double PilotAngle(const FVector& A, const FVector& B)
{
	return FMath::Acos(FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0));
}

const FAcCreaturePilotLayout& FAcCreaturePilotLayout::Drudge()
{
	static const FAcCreaturePilotLayout Layout{TEXT("drudge"),{0,1,14, 2,3,4, 5,6,7, 8,9,10,15, 11,12,13,16}};
	return Layout;
}

const FAcCreaturePilotLayout& FAcCreaturePilotLayout::Human()
{
	static const FAcCreaturePilotLayout Layout{TEXT("human"),{0,9,16, 10,11,12, 13,14,15, 1,2,3,4, 5,6,7,8}};
	return Layout;
}

bool FAcCreaturePilotLayout::Fits(TConstArrayView<FTransform> Bind) const
{
	if (Bind.Num() != 17) { return false; }
	double Low = TNumericLimits<double>::Max(), High = -TNumericLimits<double>::Max();
	for (const FTransform& Part : Bind) { Low = FMath::Min(Low,Part.GetTranslation().Z); High = FMath::Max(High,Part.GetTranslation().Z); }
	const double Height = High - Low;
	if (Height <= 0) { return false; }
	auto At = [this,&Bind](ERole Role) { return Bind[Parts[Role]].GetTranslation(); };
	// Checked over every retail 17-part creature rig: these separate the two orders exactly
	// and reject the non-humanoid one.
	const bool bHeadOnTop = At(Head).Z >= High - 0.05 * Height;
	bool bFeetDown = true;
	for (const ERole Role : {LeftFoot,RightFoot,LeftToe,RightToe}) { bFeetDown &= At(Role).Z - Low < 0.2 * Height; }
	const bool bHipsAtPelvis = FMath::Abs(At(LeftUpLeg).Z - At(Pelvis).Z) < 0.25 * Height &&
		FMath::Abs(At(RightUpLeg).Z - At(Pelvis).Z) < 0.25 * Height;
	const bool bChains = At(Chest).Z > At(Pelvis).Z && At(LeftArm).Z > At(LeftHand).Z && At(RightArm).Z > At(RightHand).Z &&
		At(LeftUpLeg).Z > At(LeftFoot).Z && At(RightUpLeg).Z > At(RightFoot).Z;
	const bool bSides = At(LeftArm).X < At(RightArm).X && At(LeftUpLeg).X < At(RightUpLeg).X;
	return bHeadOnTop && bFeetDown && bHipsAtPelvis && bChains && bSides;
}

const FAcCreaturePilotLayout* FAcCreaturePilotLayout::Detect(TConstArrayView<FTransform> Bind)
{
	const bool bDrudge = Drudge().Fits(Bind), bHuman = Human().Fits(Bind);
	return bDrudge == bHuman ? nullptr : bDrudge ? &Drudge() : &Human();
}

int32 FAcCreaturePilotFit::HumanoidRole(FName Bone)
{
	using ERole = FAcCreaturePilotLayout::ERole;
	static const TMap<FName, ERole> Mapping = {
		{TEXT("Hips"), ERole::Pelvis}, {TEXT("Spine"), ERole::Chest}, {TEXT("Spine01"), ERole::Chest}, {TEXT("Spine02"), ERole::Chest},
		{TEXT("neck"), ERole::Head}, {TEXT("Head"), ERole::Head}, {TEXT("head_end"), ERole::Head}, {TEXT("headfront"), ERole::Head},
		{TEXT("LeftShoulder"), ERole::Chest}, {TEXT("LeftArm"), ERole::LeftArm}, {TEXT("LeftForeArm"), ERole::LeftForeArm},
		{TEXT("LeftHand"), ERole::LeftHand}, {TEXT("LeftHand_End"), ERole::LeftHand},
		{TEXT("RightShoulder"), ERole::Chest}, {TEXT("RightArm"), ERole::RightArm}, {TEXT("RightForeArm"), ERole::RightForeArm},
		{TEXT("RightHand"), ERole::RightHand}, {TEXT("RightHand_End"), ERole::RightHand},
		{TEXT("LeftUpLeg"), ERole::LeftUpLeg}, {TEXT("LeftLeg"), ERole::LeftLeg}, {TEXT("LeftFoot"), ERole::LeftFoot},
		{TEXT("LeftToeBase"), ERole::LeftToe}, {TEXT("LeftToe_end"), ERole::LeftToe},
		{TEXT("RightUpLeg"), ERole::RightUpLeg}, {TEXT("RightLeg"), ERole::RightLeg}, {TEXT("RightFoot"), ERole::RightFoot},
		{TEXT("RightToeBase"), ERole::RightToe}, {TEXT("RightToe_end"), ERole::RightToe}};
	const ERole* Role = Mapping.Find(Bone);
	return Role ? static_cast<int32>(*Role) : INDEX_NONE;
}

double FAcCreaturePilotFit::SeamOpening(double SeparationShare)
{
	const double Open = FMath::Clamp((SeparationShare - AcSeamOpenStart) / (AcSeamOpenFull - AcSeamOpenStart), 0.0, 1.0);
	return Open * Open * (3.0 - 2.0 * Open);
}

bool FAcCreaturePilotFit::AreSeamsEnabled()
{
	return CVarCreaturePilotSeams.GetValueOnAnyThread() != 0;
}

bool FAcCreaturePilotFit::Initialize(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones,
	const TSharedRef<const FAcCreaturePilotSurface>& InSurface, TConstArrayView<FTransform> LocalBind, FString& OutError,
	const FAcCreaturePilotLayout& Layout, bool bFootSurfaceRequired)
{
	if (LocalBind.Num() != 17 || AuthoredBones.Num() != 28)
	{
		OutError = TEXT("pilot requires its 28 authored bones and 17 Local parts");
		return false;
	}
	Skeleton = TArray<FAcRuntimeSkeletalBone>(AuthoredBones);
	Surface = InSurface;
	const TArray<FAcRuntimeSkeletalBone>& Bones = Skeleton;
	bRigid = false;
	RigidScale = 1;
	Bind = TArray<FTransform>(LocalBind);
	Rest.Reset(); Parts.Reset(); Aim.Reset(); Joints.Reset();
	TipBones.Init(false, Bones.Num());
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		const FString Name = Bones[Index].Name.ToString();
		TipBones[Index] = Name.EndsWith(TEXT("_End")) || Name.EndsWith(TEXT("_end")) || Name == TEXT("headfront");
	}
	using ERole = FAcCreaturePilotLayout::ERole;
	PelvisPart = Layout.Parts[ERole::Pelvis];
	ChestPart = Layout.Parts[ERole::Chest];
	HeadPart = Layout.Parts[ERole::Head];
	const TMap<FName, TPair<ERole, ERole>> Aims = {
		{TEXT("LeftArm"), {ERole::LeftArm,ERole::LeftForeArm}}, {TEXT("LeftForeArm"), {ERole::LeftForeArm,ERole::LeftHand}},
		{TEXT("RightArm"), {ERole::RightArm,ERole::RightForeArm}}, {TEXT("RightForeArm"), {ERole::RightForeArm,ERole::RightHand}},
		{TEXT("LeftUpLeg"), {ERole::LeftUpLeg,ERole::LeftLeg}}, {TEXT("LeftLeg"), {ERole::LeftLeg,ERole::LeftFoot}},
		{TEXT("LeftFoot"), {ERole::LeftFoot,ERole::LeftToe}},
		{TEXT("RightUpLeg"), {ERole::RightUpLeg,ERole::RightLeg}}, {TEXT("RightLeg"), {ERole::RightLeg,ERole::RightFoot}},
		{TEXT("RightFoot"), {ERole::RightFoot,ERole::RightToe}}};
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		const FAcRuntimeSkeletalBone& Bone = Bones[Index];
		const int32 Role = HumanoidRole(Bone.Name);
		if (Role == INDEX_NONE || Bone.ParentIndex >= Index || Bone.ParentIndex < INDEX_NONE)
		{
			OutError = TEXT("unsupported authored correspondence or hierarchy"); return false;
		}
		Parts.Add(Layout.Parts[Role]);
		const TPair<ERole, ERole>* Pair = Aims.Find(Bone.Name);
		Aim.Add(Pair ? FIntPoint(Layout.Parts[Pair->Key],Layout.Parts[Pair->Value]) : FIntPoint(-1,-1));
		Rest.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Rest[Bone.ParentIndex] : Bone.Pose);
		if (Bone.Name == TEXT("Hips")) { Hips = Index; }
	}
	if (Hips == INDEX_NONE) { OutError = TEXT("missing authored pelvis"); return false; }
	SkinRest = Rest;
	RootBasis = Rest[Hips].GetRotation().Inverse() * Bind[PelvisPart].GetRotation();
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FString Prefix = Side == 0 ? TEXT("Left") : TEXT("Right");
		const TCHAR* ArmSuffixes[] = {TEXT("Arm"),TEXT("ForeArm"),TEXT("Hand")};
		for (int32 Joint = 0; Joint < 3; ++Joint)
		{
			ArmBones[Side][Joint] = Bones.IndexOfByPredicate([&](const FAcRuntimeSkeletalBone& Bone)
				{ return Bone.Name == FName(*(Prefix + ArmSuffixes[Joint])); });
			const int32 Bone = ArmBones[Side][Joint];
			if (Bone == INDEX_NONE || (Joint > 0 &&
				(Bones[Bone].ParentIndex != ArmBones[Side][Joint-1] ||
				FVector::Distance(Rest[Bone].GetTranslation(),Rest[ArmBones[Side][Joint-1]].GetTranslation()) < 0.001)))
			{ OutError = TEXT("missing or degenerate independent arm chain"); return false; }
		}
		const TCHAR* Suffixes[] = {TEXT("UpLeg"),TEXT("Leg"),TEXT("Foot"),TEXT("ToeBase"),TEXT("Toe_end")};
		const int32 Hand = ArmBones[Side][2];
		const int32 HandEnd = Bones.IndexOfByPredicate([&](const FAcRuntimeSkeletalBone& Bone)
			{ return Bone.Name == FName(*(Prefix + TEXT("Hand_End"))); });
		if (HandEnd == INDEX_NONE || Bones[HandEnd].ParentIndex != Hand)
		{ OutError = TEXT("missing independent hand axis"); return false; }
		HandAxes[Side] = Rest[Hand].InverseTransformVectorNoScale(
			Rest[HandEnd].GetTranslation()-Rest[Hand].GetTranslation()).GetSafeNormal();
		if (HandAxes[Side].IsNearlyZero())
		{ OutError = TEXT("degenerate independent hand axis"); return false; }
		for (int32 Joint = 0; Joint < 5; ++Joint)
		{
			LegBones[Side][Joint] = Bones.IndexOfByPredicate([&](const FAcRuntimeSkeletalBone& Bone)
				{ return Bone.Name == FName(*(Prefix + Suffixes[Joint])); });
			if (LegBones[Side][Joint] == INDEX_NONE) { OutError = TEXT("missing authored leg joint"); return false; }
		}
		const int32 Upper = LegBones[Side][0], Lower = LegBones[Side][1], Foot = LegBones[Side][2];
		const FVector First = Rest[Lower].GetTranslation() - Rest[Upper].GetTranslation();
		const FVector Second = Rest[Foot].GetTranslation() - Rest[Lower].GetTranslation();
		const double LocalLength = FVector::Distance(Bind[Parts[Upper]].GetTranslation(), Bind[Parts[Lower]].GetTranslation()) +
			FVector::Distance(Bind[Parts[Lower]].GetTranslation(), Bind[Parts[Foot]].GetTranslation());
		if (LocalLength < 0.001 || First.Size() < 0.001 || Second.Size() < 0.001)
		{ OutError = TEXT("degenerate leg chain"); return false; }
		MotionScale[Side] = (First.Size() + Second.Size()) / LocalLength;
		// The leg may straighten to a small bend, as the arm does, whatever its rest bend: a rest authored in a
		// hunched creature's bent-knee bind (the Drudge's) would otherwise cap every clip at that bend.
		MinimumFlexion[Side] = FMath::Min(PilotAngle(First, Second), FMath::DegreesToRadians(5.0));
		AnchorOffset[Side] = Rest[Hips].InverseTransformPosition(Rest[Foot].GetTranslation()) -
			MotionScale[Side] * RootBasis.RotateVector(Bind[PelvisPart].InverseTransformPosition(Bind[Parts[Foot]].GetTranslation()));
		if (Surface->Soles[Side].IsEmpty() && bFootSurfaceRequired) { OutError = TEXT("missing weighted foot surface"); return false; }
	}
	Head = Bones.IndexOfByPredicate([](const FAcRuntimeSkeletalBone& Bone) { return Bone.Name == TEXT("Head"); });
	UpperBodyRoot = Head;
	while (UpperBodyRoot != INDEX_NONE && Bones[UpperBodyRoot].ParentIndex != Hips)
	{ UpperBodyRoot = Bones[UpperBodyRoot].ParentIndex; }
	if (Head == INDEX_NONE || UpperBodyRoot == INDEX_NONE)
	{ OutError = TEXT("missing independent head-to-pelvis chain"); return false; }
	// The rest must solve at the Local bind, as every frame's pose will.
	TArray<FTransform> BindPose;
	if (!SolveAttached(Bind, BindPose, OutError, true, true, FAcCreaturePilotFitSettings())) { return false; }
	// A humanoid's joints are measured at retail's own pivots, as the survey that set the opening thresholds measured
	// them (datpipe probe-part-detach). Its arms and legs are solved to retail's hands and feet, so its elbows and
	// knees never stretch when retail bends them; at an authored elbow off retail's pivot (a longer upper arm) an
	// ordinary bend would read as a part thrown loose (the armoured banderling's idle, card 140).
	BuildJoints({});
	return true;
}

bool FAcCreaturePilotFit::InitializeRigid(TConstArrayView<FAcRuntimeSkeletalBone> AuthoredBones,
	const TSharedRef<const FAcCreaturePilotSurface>& InSurface, TConstArrayView<FTransform> LocalBind,
	TConstArrayView<int32> PartOfBone, FString& OutError)
{
	if (AuthoredBones.IsEmpty() || PartOfBone.Num() != AuthoredBones.Num() || LocalBind.IsEmpty())
	{ OutError = TEXT("rigid binding needs a Local part for every authored bone"); return false; }
	if (InSurface->Skinned.Num() != AuthoredBones.Num() || InSurface->Blended.Num() != AuthoredBones.Num())
	{ OutError = TEXT("rigid binding needs its surface measured under its bone map"); return false; }
	Skeleton = TArray<FAcRuntimeSkeletalBone>(AuthoredBones);
	Surface = InSurface;
	const TArray<FAcRuntimeSkeletalBone>& Bones = Skeleton;
	Bind = TArray<FTransform>(LocalBind);
	Parts = TArray<int32>(PartOfBone);
	Rest.Reset(); Aim.Init(FIntPoint(-1,-1),Bones.Num()); Joints.Reset(); TwistChild.Reset(); TwistShare.Reset();
	bRigid = true;
	for (int32 Side = 0; Side < 2; ++Side) { for (int32& Bone : ArmBones[Side]) { Bone = INDEX_NONE; } }
	TArray<FTransform> Source;
	TArray<FVector> From, To;
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		const FAcRuntimeSkeletalBone& Bone = Bones[Index];
		if (Bone.ParentIndex >= Index || Bone.ParentIndex < INDEX_NONE || !Bind.IsValidIndex(Parts[Index]))
		{ OutError = TEXT("unsupported authored hierarchy or Local part"); return false; }
		Source.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Source[Bone.ParentIndex] : Bone.Pose);
		// A joint where the map changes part stands for that part's pivot.
		if (Bone.ParentIndex < 0 || Parts[Bone.ParentIndex] != Parts[Index])
		{ From.Add(Source.Last().GetTranslation()); To.Add(Bind[Parts[Index]].GetTranslation()); }
	}
	if (From.Num() < 2) { OutError = TEXT("rigid binding needs joints on at least two Local parts"); return false; }
	// Yaw, uniform scale and offset only: both rigs stand upright on the ground.
	FVector FromCentroid = FVector::ZeroVector, ToCentroid = FVector::ZeroVector;
	for (int32 Pair = 0; Pair < From.Num(); ++Pair) { FromCentroid += From[Pair]; ToCentroid += To[Pair]; }
	FromCentroid /= From.Num(); ToCentroid /= To.Num();
	double FromSpread = 0, ToSpread = 0, Cross = 0, Dot = 0;
	for (int32 Pair = 0; Pair < From.Num(); ++Pair)
	{
		const FVector A = From[Pair] - FromCentroid, B = To[Pair] - ToCentroid;
		FromSpread += A.SizeSquared(); ToSpread += B.SizeSquared();
		Cross += A.X * B.Y - A.Y * B.X; Dot += A.X * B.X + A.Y * B.Y;
	}
	// Facing comes from the anchors' horizontal layout; a column of joints has none.
	if (FMath::Sqrt(Cross * Cross + Dot * Dot) <= 1e-6 * FMath::Max(FMath::Sqrt(FromSpread * ToSpread), 1.0))
	{ OutError = TEXT("rigid binding anchors give no facing (they lie on one vertical line)"); return false; }
	const FQuat Yaw(FVector::UpVector, FMath::Atan2(Cross, Dot));
	// Least-squares scale for the corresponding anchors after the yaw.
	double Correlation = 0;
	for (int32 Pair = 0; Pair < From.Num(); ++Pair)
	{ Correlation += FVector::DotProduct(Yaw.RotateVector(From[Pair] - FromCentroid), To[Pair] - ToCentroid); }
	RigidScale = FromSpread > 0 ? Correlation / FromSpread : 0;
	if (!FMath::IsFinite(RigidScale) || RigidScale <= 0.01 || RigidScale > 100)
	{ OutError = TEXT("degenerate authored-to-Local alignment"); return false; }
	for (const FTransform& Bone : Source)
	{
		Rest.Add(FTransform((Yaw * Bone.GetRotation()).GetNormalized(),
			Yaw.RotateVector(Bone.GetTranslation() - FromCentroid) * RigidScale + ToCentroid));
	}
	// A rigid creature's hands, for seating what it holds (an armed Lugian): the bones named as a humanoid's are.
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FName HandName(Side == 0 ? TEXT("LeftHand") : TEXT("RightHand"));
		ArmBones[Side][2] = Bones.IndexOfByPredicate([&HandName](const FAcRuntimeSkeletalBone& Bone) { return Bone.Name == HandName; });
	}
	SkinRest = MoveTemp(Source);
	// A joint where the part changes and no vertex blends the two parts is a split seam. Nothing
	// stretches across it, so the bone rides its own part exactly: retail can move that part to
	// another socket (the Olthoi fidget trades its scythe blades between forearms, #4343), and the
	// halfway split would leave it floating between the two. Skinless bones keep the split.
	const TBitArray<>& Skinned = Surface->Skinned;
	const TBitArray<>& Blended = Surface->Blended;
	FreeJoints.Init(false, Bones.Num());
	int32 FreeCount = 0;
	for (int32 Index = 0; Index < Bones.Num(); ++Index)
	{
		const int32 Parent = Bones[Index].ParentIndex;
		if (Parent >= 0 && Parts[Parent] != Parts[Index] && Skinned[Index] && !Blended[Index])
		{
			FreeJoints[Index] = true;
			++FreeCount;
		}
	}
	// Fit quality for the bone map's author: a map that crosses left and right limbs shows as
	// a shrunken scale and joints tens of centimetres off their pivots.
	double GapSquares = 0, WorstGap = 0;
	int32 Anchors = 0, Worst = 0;
	for (int32 Index = 0; Index < Rest.Num(); ++Index)
	{
		const int32 Parent = Bones[Index].ParentIndex;
		if (Parent < 0 || Parts[Parent] != Parts[Index])
		{
			const double Gap = FVector::Distance(Rest[Index].GetTranslation(), Bind[Parts[Index]].GetTranslation());
			GapSquares += Gap * Gap;
			++Anchors;
			if (Gap > WorstGap) { WorstGap = Gap; Worst = Index; }
		}
	}
	UE_LOG(LogAcCharacter, Display, TEXT("AC_CREATURE_PILOT rigid fit scale=%.3f joint-to-pivot rms=%.1f cm worst=%s (part %d) %.1f cm free seams=%d"),
		RigidScale, FMath::Sqrt(GapSquares / FMath::Max(Anchors, 1)), *Bones[Worst].Name.ToString(), Parts[Worst], WorstGap, FreeCount);
	// The rigid rest is already placed in the Local rig's frame.
	BuildJoints(Rest);
	return true;
}

bool FAcCreaturePilotFit::ShareTwist(TConstArrayView<double> ShareOfBone, FString& OutError)
{
	TwistChild.Reset(); TwistShare.Reset();
	if (ShareOfBone.IsEmpty()) { return true; }
	if (!bRigid || ShareOfBone.Num() != Skeleton.Num())
	{ OutError = TEXT("twist shares need a rigid fit and a share for every authored bone"); return false; }
	TwistChild.Init(INDEX_NONE, Skeleton.Num());
	TwistShare = TArray<double>(ShareOfBone);
	for (int32 Bone = 0; Bone < Skeleton.Num(); ++Bone)
	{
		if (TwistShare[Bone] <= 0.0) { continue; }
		int32 Children = 0;
		for (int32 Child = Bone + 1; Child < Skeleton.Num(); ++Child)
		{
			if (Skeleton[Child].ParentIndex == Bone && Parts[Child] != Parts[Bone])
			{
				TwistChild[Bone] = Child;
				++Children;
			}
		}
		if (Children != 1)
		{
			OutError = FString::Printf(TEXT("%s shares a twist but has %d child bones on other parts (it needs one)"),
				*Skeleton[Bone].Name.ToString(), Children);
			TwistChild.Reset(); TwistShare.Reset();
			return false;
		}
	}
	return true;
}

void FAcCreaturePilotFit::BuildJoints(TConstArrayView<FTransform> AnchorPose)
{
	Joints.Reset();
	FBox Extent(ForceInit);
	for (const FTransform& Part : Bind) { Extent += Part.GetTranslation(); }
	JointScale = Extent.GetSize().GetMax();
	if (JointScale <= UE_KINDA_SMALL_NUMBER) { return; }
	// A part that holds a root bone is a root; every other part joins the part of the first bone it is carried from.
	TBitArray<> Joined(false, Bind.Num());
	for (int32 Bone = 0; Bone < Parts.Num(); ++Bone)
	{
		if (Skeleton[Bone].ParentIndex < 0) { Joined[Parts[Bone]] = true; }
	}
	TArray<FJoint> Candidates;
	for (int32 Bone = 0; Bone < Parts.Num(); ++Bone)
	{
		const int32 Parent = Skeleton[Bone].ParentIndex;
		if (Parent < 0 || Parts[Parent] == Parts[Bone] || Joined[Parts[Bone]]) { continue; }
		Joined[Parts[Bone]] = true;
		Candidates.Add({Parts[Bone], Parts[Parent], AnchorPose.IsEmpty() ? Bind[Parts[Bone]].GetTranslation() : AnchorPose[Bone].GetTranslation()});
	}
	// Parent parts first, so a repair walks down the body. A part whose chain loops back to itself stays out.
	TBitArray<> Placed(true, Bind.Num());
	for (const FJoint& Joint : Candidates) { Placed[Joint.Part] = false; }
	for (bool bProgress = true; bProgress;)
	{
		bProgress = false;
		for (const FJoint& Joint : Candidates)
		{
			if (!Placed[Joint.Part] && Placed[Joint.ParentPart])
			{
				Joints.Add(Joint);
				Placed[Joint.Part] = true;
				bProgress = true;
			}
		}
	}
	if (Joints.Num() != Candidates.Num())
	{
		UE_LOG(LogAcCharacter, Warning, TEXT("AC_CREATURE_PILOT %d part joints loop back on themselves; those parts never open"),
			Candidates.Num() - Joints.Num());
	}
}

FTransform FAcCreaturePilotPartMotion::Pose(int32 Bone, int32 Part) const
{
	const FTransform Moved = Attached[Bone] * Motion[Part];
	const double Weight = Rigid[Part];
	if (Weight <= 0.0)
	{
		return Moved;
	}
	const FTransform Carried = Rest[Bone] * Carry[Part];
	return FTransform(FQuat::Slerp(Moved.GetRotation(), Carried.GetRotation(), Weight).GetNormalized(),
		FMath::Lerp(Moved.GetTranslation(), Carried.GetTranslation(), Weight), Moved.GetScale3D());
}

bool FAcCreaturePilotFit::RepairDetachedParts(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutRepaired,
	FAcCreaturePilotPartMotion& OutPartMotion) const
{
	const int32 Mode = CVarCreaturePilotSeams.GetValueOnAnyThread();
	if (Mode == 0 || Joints.IsEmpty()) { return false; }
	// How far each joint is open. Once a part leaves the body's root (the chest or a leg off the pelvis) the body has
	// collapsed, and the root and every part still on it ride retail's heap as well.
	TArray<FVector> Separations;
	TArray<double> Openings;
	double Collapse = 0.0;
	for (const FJoint& Joint : Joints)
	{
		// Where each part carries the joint: together while it holds, apart once retail throws the child loose.
		const FVector Carried = LocalPose[Joint.ParentPart].TransformPosition(Bind[Joint.ParentPart].InverseTransformPosition(Joint.Anchor));
		const FVector Ridden = LocalPose[Joint.Part].TransformPosition(Bind[Joint.Part].InverseTransformPosition(Joint.Anchor));
		const double Share = (Ridden - Carried).Size() / JointScale;
		Separations.Add(Ridden - Carried);
		Openings.Add(SeamOpening(Share));
		if (Mode == 2 && Share > 0.15)
		{
			UE_LOG(LogAcCharacter, Display, TEXT("[creature-seams] part %d <- %d separation %.1f%% open %.2f"),
				Joint.Part, Joint.ParentPart, Share * 100.0, Openings.Last());
		}
		if (!Joints.ContainsByPredicate([&Joint](const FJoint& Each) { return Each.Part == Joint.ParentPart; }))
		{
			Collapse = FMath::Max(Collapse, Openings.Last());
		}
	}
	TArray<FTransform> Repaired;
	TBitArray<> Moved(false, LocalPose.Num());
	// Per part: how rigidly it rides its own retail part (the most open joint above it, or the collapse). A part ridden
	// fully lies exactly where retail's does, even under a joint that has not opened itself: retail's parts are separate
	// meshes, and a heap of them is not held together at its sockets. A rigid creature's solve already gives each bone
	// its part's rotation; only a fitted body is ridden.
	TArray<double> Rigid;
	Rigid.Init(bRigid ? 0.0 : Collapse, LocalPose.Num());
	for (int32 Index = 0; Index < Joints.Num(); ++Index)
	{
		const FJoint& Joint = Joints[Index];
		const FTransform& Parent = LocalPose[Joint.ParentPart];
		const FTransform& Child = LocalPose[Joint.Part];
		const FVector& Separation = Separations[Index];
		const double Open = Openings[Index];
		if (!bRigid) { Rigid[Joint.Part] = FMath::Max(Rigid[Joint.ParentPart], Open); }
		if (Open <= 0.0 && !Moved[Joint.ParentPart]) { continue; }
		if (Repaired.IsEmpty()) { Repaired = TArray<FTransform>(LocalPose.GetData(), LocalPose.Num()); }
		// The child keeps its pose against its parent part, less the open share of the separation, and follows
		// wherever the repair moved that parent.
		const FQuat Relative = Parent.GetRotation().Inverse() * Child.GetRotation();
		const FVector Offset = Parent.GetRotation().UnrotateVector(Child.GetTranslation() - Open * Separation - Parent.GetTranslation());
		const FTransform& NewParent = Repaired[Joint.ParentPart];
		Repaired[Joint.Part] = FTransform((NewParent.GetRotation() * Relative).GetNormalized(),
			NewParent.GetTranslation() + NewParent.GetRotation().RotateVector(Offset), Child.GetScale3D());
		Moved[Joint.Part] = true;
	}
	if (Repaired.IsEmpty()) { return false; }
	OutPartMotion.Motion.Init(FTransform::Identity, LocalPose.Num());
	OutPartMotion.Carry.Init(FTransform::Identity, LocalPose.Num());
	for (int32 Part = 0; Part < LocalPose.Num(); ++Part)
	{
		OutPartMotion.Carry[Part] = FTransform(Bind[Part].GetRotation(), Bind[Part].GetTranslation()).Inverse() *
			FTransform(LocalPose[Part].GetRotation(), LocalPose[Part].GetTranslation());
		if (!Moved[Part]) { continue; }
		// The rigid motion that takes the repaired part back to where retail has it.
		const FQuat Rotation = (LocalPose[Part].GetRotation() * Repaired[Part].GetRotation().Inverse()).GetNormalized();
		OutPartMotion.Motion[Part] = FTransform(Rotation, LocalPose[Part].GetTranslation() - Rotation.RotateVector(Repaired[Part].GetTranslation()));
	}
	OutPartMotion.Rigid = MoveTemp(Rigid);
	OutRepaired = MoveTemp(Repaired);
	return true;
}

bool FAcCreaturePilotFit::SolveRigid(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutComponentPose, FString& OutError) const
{
	TArray<FTransform> Targets;
	Targets.Reserve(Rest.Num());
	for (int32 Index = 0; Index < Rest.Num(); ++Index)
	{
		const int32 Part = Parts[Index], Parent = Skeleton[Index].ParentIndex;
		FQuat Delta = LocalPose[Part].GetRotation() * Bind[Part].GetRotation().Inverse();
		if (const int32 Child = TwistChild.IsValidIndex(Index) ? TwistChild[Index] : INDEX_NONE; Child != INDEX_NONE)
		{
			// Turn about this bone's own axis (toward its child joint, so the child keeps its place) by a share of
			// the twist the child's part carries against this one; the swing stays at the joint.
			const FVector Axis = (Rest[Child].GetTranslation() - Rest[Index].GetTranslation()).GetSafeNormal();
			const FQuat ChildDelta = LocalPose[Parts[Child]].GetRotation() * Bind[Parts[Child]].GetRotation().Inverse();
			const double Twist = (Delta.Inverse() * ChildDelta).GetNormalized().GetTwistAngle(Axis);
			Delta = Delta * FQuat(Axis, Twist * TwistShare[Index]);
		}
		const FQuat Rotation = (Delta * Rest[Index].GetRotation()).GetNormalized();
		// Bones keep their authored offsets from their parent. Where the map changes part, the
		// two retail parts carry the authored joint to different places whenever it is not on
		// their true hinge; the joint goes halfway, splitting that separation between the parts.
		// Chaining alone kept the model compact where retail limbs unfold (a rearing Mattekar
		// stands far above its rest height); riding the child part alone stretched the skin
		// between parts; measuring at the retail part origin (not a hinge) stretched it most.
		// Halfway read best in review.
		FVector Position;
		if (Parent < 0 || FreeJoints[Index])
		{
			Position = LocalPose[Part].TransformPosition(Bind[Part].InverseTransformPosition(Rest[Index].GetTranslation()));
		}
		else
		{
			Position = Targets[Parent].GetTranslation() + (Targets[Parent].GetRotation() * Rest[Parent].GetRotation().Inverse()).RotateVector(
				Rest[Index].GetTranslation() - Rest[Parent].GetTranslation());
			if (const int32 ParentPart = Parts[Parent]; ParentPart != Part)
			{
				const FVector Joint = Rest[Index].GetTranslation();
				const FVector Carried = LocalPose[ParentPart].TransformPosition(Bind[ParentPart].InverseTransformPosition(Joint));
				const FVector Ridden = LocalPose[Part].TransformPosition(Bind[Part].InverseTransformPosition(Joint));
				Position += 0.5 * (Ridden - Carried);
			}
		}
		Targets.Add(FTransform(Rotation, Position, FVector(RigidScale)));
		if (Targets.Last().ContainsNaN()) { OutError = TEXT("nonfinite rigid fit result"); return false; }
	}
	OutComponentPose = MoveTemp(Targets);
	return true;
}

bool FAcCreaturePilotFit::HandBasis(int32 Part, int32& OutSide, int32& OutBone, FQuat& OutPartFromBone) const
{
	if (Rest.IsEmpty()) { return false; }
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Hand = ArmBones[Side][2];
		if (Hand == INDEX_NONE || !Parts.IsValidIndex(Hand) || Parts[Hand] != Part) { continue; }
		OutSide = Side;
		OutBone = Hand;
		OutPartFromBone = (Rest[Hand].GetRotation().Inverse() * Bind[Part].GetRotation()).GetNormalized();
		return true;
	}
	return false;
}

bool FAcCreaturePilotFit::MeasureHands(TConstArrayView<FTransform> LocalPose, TConstArrayView<FTransform> Fitted,
	FAcCreaturePilotHandMeasure (&OutHands)[2], double& OutSpreadError) const
{
	if (Rest.IsEmpty() || Fitted.Num() != Rest.Num() || LocalPose.Num() != Bind.Num() || SkinRest.Num() != Rest.Num() ||
		ArmBones[0][2] == INDEX_NONE || ArmBones[1][2] == INDEX_NONE) { return false; }
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Hand = ArmBones[Side][2];
		const int32 Part = Parts[Hand];
		FAcCreaturePilotHandMeasure& Measure = OutHands[Side];
		Measure = {};
		Measure.Offset = Fitted[Hand].GetTranslation() - LocalPose[Part].GetTranslation();
		// The rotation MatchHandPositions starts from: the Local part's motion carried onto the authored hand.
		const FQuat Target = (LocalPose[Part].GetRotation() * Bind[Part].GetRotation().Inverse() * Rest[Hand].GetRotation()).GetNormalized();
		Measure.RotationDegrees = FMath::RadiansToDegrees(Target.AngularDistance(Fitted[Hand].GetRotation()));
		// The pilot rig has no finger bones: a curled hand's fingers ride the hand bone (and its end
		// bone), so the centroid of what those bones carry is the middle of the fist. Each vertex is
		// posed by its dominant influence, as the hand is effectively rigid (FAcCreaturePilotSurface::Fists).
		FVector Sum = FVector::ZeroVector;
		int32 Count = 0;
		for (const FAcCreaturePilotSurface::FFistSample& Sample : Surface->Fists[Side])
		{
			if (!SkinRest.IsValidIndex(Sample.Bone)) { continue; }
			Sum += (SkinRest[Sample.Bone].Inverse() * Fitted[Sample.Bone]).TransformPosition(FVector(Sample.Position));
			++Count;
		}
		if (Count > 0)
		{
			Measure.FistCentre = Sum / Count;
			Measure.bHaveFist = true;
		}
	}
	const int32 Left = ArmBones[0][2], Right = ArmBones[1][2];
	OutSpreadError = FVector::Distance(Fitted[Left].GetTranslation(), Fitted[Right].GetTranslation()) -
		FVector::Distance(LocalPose[Parts[Left]].GetTranslation(), LocalPose[Parts[Right]].GetTranslation());
	return true;
}

void FAcCreaturePilotFit::RotateSubtree(TArray<FTransform>& Pose, int32 Root,
	const FVector& Pivot, const FQuat& Rotation) const
{
	for (int32 Index = 0; Index < Pose.Num(); ++Index)
	{
		int32 Ancestor = Index;
		while (Ancestor != INDEX_NONE && Ancestor != Root) { Ancestor = Skeleton[Ancestor].ParentIndex; }
		if (Ancestor != Root) { continue; }
		Pose[Index].SetTranslation(Pivot + Rotation.RotateVector(Pose[Index].GetTranslation()-Pivot));
		Pose[Index].SetRotation((Rotation * Pose[Index].GetRotation()).GetNormalized());
	}
}

void FAcCreaturePilotFit::TranslateSubtree(TArray<FTransform>& Pose, int32 Root, const FVector& Offset) const
{
	for (int32 Index = 0; Index < Pose.Num(); ++Index)
	{
		int32 Ancestor = Index;
		while (Ancestor != INDEX_NONE && Ancestor != Root) { Ancestor = Skeleton[Ancestor].ParentIndex; }
		if (Ancestor == Root) { Pose[Index].AddToTranslation(Offset); }
	}
}

bool FAcCreaturePilotFit::MatchHeadPosition(TArray<FTransform>& Pose, TConstArrayView<FTransform> LocalPose, FString& OutError) const
{
	const FVector Pivot = Pose[Hips].GetTranslation();
	// Aim along the live Local pelvis-to-head direction, without baking a target or
	// bind offset. Measuring it from the Local pelvis, not ours, keeps a rig whose
	// pelvis rides higher or lower than the Local one from pitching over to reach a
	// head that sits at Local height.
	const FVector Current = Pose[Head].GetTranslation() - Pivot;
	const FVector Target = LocalPose[HeadPart].GetTranslation() - LocalPose[PelvisPart].GetTranslation();
	if (Target.ContainsNaN() || Current.IsNearlyZero() || Target.IsNearlyZero())
	{ OutError = TEXT("undefined head-target direction"); return false; }
	const FQuat HeadRotation = Pose[Head].GetRotation();
	// Swing only the independent upper-body branch about the pelvis. Different
	// head-to-pelvis lengths leave a residual distance; never stretch to erase it.
	RotateSubtree(Pose,UpperBodyRoot,Pivot,FQuat::FindBetweenVectors(Current,Target));
	// Retain the existing animation-driven gaze instead of pitching the face down.
	const FVector HeadPivot = Pose[Head].GetTranslation();
	RotateSubtree(Pose,Head,HeadPivot,(HeadRotation * Pose[Head].GetRotation().Inverse()).GetNormalized());
	return true;
}

bool FAcCreaturePilotFit::MatchHandPositions(TArray<FTransform>& Pose,
	TConstArrayView<FTransform> LocalPose, FString& OutError, const FAcCreaturePilotFitSettings& Settings) const
{
	// Where the left hand landed against its target: the right hand follows it on a launcher.
	FVector LeftShortfall = FVector::ZeroVector;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Upper = ArmBones[Side][0], Lower = ArmBones[Side][1], Hand = ArmBones[Side][2];
		const FVector Shoulder = Pose[Upper].GetTranslation(), Elbow = Pose[Lower].GetTranslation(), Wrist = Pose[Hand].GetTranslation();
		FVector Target = LocalPose[Parts[Hand]].GetTranslation()+Settings.HandOffset[Side];
		if (Side == 1 && Settings.bKeepHandSpread) { Target += LeftShortfall; }
		FVector Direction = Target-Shoulder;
		if (Direction.ContainsNaN() || Direction.IsNearlyZero())
		{ OutError = TEXT("undefined hand-target direction"); return false; }
		const double First = FVector::Distance(Rest[Lower].GetTranslation(),Rest[Upper].GetTranslation());
		const double Second = FVector::Distance(Rest[Hand].GetTranslation(),Rest[Lower].GetTranslation());
		// Retain a small elbow bend at the reach limit. Far targets leave a residual,
		// rather than stretching the independent arm or dragging the fitted torso.
		const double Reach = FMath::Sqrt(First*First + Second*Second + 2*First*Second*FMath::Cos(FMath::DegreesToRadians(5.0)));
		// Soften the last part of the reach so small source movements still bend
		// the elbow instead of pinning it against a hard extension limit.
		const double SoftZone = 0.15 * Reach, SoftStart = Reach-SoftZone;
		double Distance = Direction.Size();
		// How far the arm hangs (1 straight down, 0 level or raised). A hanging arm is not a grip
		// pose: retail's hangs straight, so it keeps its target and its retail bend plane.
		double Hanging = FMath::Clamp((-Direction.GetSafeNormal().Z-0.5)/0.4,0.0,1.0);
		Hanging = Hanging*Hanging*(3.0-2.0*Hanging);
		// Authored grip-position adjustment: relax nearby hands toward the shoulder.
		// Fade smoothly for long reaches so extended actions keep their old targets.
		double ReachFade = FMath::Clamp((Distance/Reach-1.0)/0.35,0.0,1.0);
		ReachFade = ReachFade*ReachFade*(3.0-2.0*ReachFade);
		Distance -= Settings.HandPullIn*Reach*(1.0-ReachFade)*(1.0-Hanging);
		if (Distance > SoftStart)
		{ Distance = SoftStart + SoftZone * (1.0-FMath::Exp(-(Distance-SoftStart)/SoftZone)); }
		Distance = FMath::Clamp(Distance,FMath::Abs(First-Second)+0.0001,Reach);
		const FVector Axis = Direction.GetSafeNormal(), Wanted = Shoulder+Axis*Distance;
		if (Side == 0) { LeftShortfall = Wanted-Target; }
		const FVector OldAxis = (Wrist-Shoulder).GetSafeNormal();
		FVector Pole = FVector::VectorPlaneProject(Elbow-Shoulder,OldAxis);
		const FVector RestAxis = (Rest[Hand].GetTranslation()-Rest[Upper].GetTranslation()).GetSafeNormal();
		const FVector RestPole = FVector::VectorPlaneProject(Rest[Lower].GetTranslation()-Rest[Upper].GetTranslation(),RestAxis);
		FVector AuthoredPole = (Pose[Upper].GetRotation()*Rest[Upper].GetRotation().Inverse()).RotateVector(RestPole);
		AuthoredPole = FVector::VectorPlaneProject(AuthoredPole,OldAxis);
		const double Flex = FMath::RadiansToDegrees(PilotAngle(Elbow-Shoulder,Wrist-Elbow));
		double Confidence = FMath::Clamp((Flex-4.0)/12.0,0.0,1.0);
		Confidence = Confidence*Confidence*(3-2*Confidence);
		if (!AuthoredPole.IsNearlyZero() && Confidence < 1.0)
		{ Pole = FMath::Lerp(AuthoredPole.GetSafeNormal(),Pole.GetSafeNormal(),Confidence); }
		if (OldAxis.IsNearlyZero() || Pole.IsNearlyZero())
		{ OutError = TEXT("ambiguous arm bend plane"); return false; }
		// Transport the bend plane with the arm's swing, avoiding a pole flip when
		// the target crosses the old elbow projection.
		Pole = FQuat::FindBetweenNormals(OldAxis,Axis).RotateVector(Pole.GetSafeNormal());
		Pole = FVector::VectorPlaneProject(Pole,Axis).GetSafeNormal();
		// The swivel corrects how a hanging arm bends: an authored arm split unlike retail's (a short
		// upper arm, a long forearm) bends its elbow out where retail's hangs straight. A raised arm
		// keeps retail's bend plane, or the forearm, and the held weapon with it, turns off retail's.
		Pole = FQuat(Axis,FMath::DegreesToRadians(Settings.ElbowSwivelDegrees[Side]*Hanging)).RotateVector(Pole);
		const double Along = (First*First-Second*Second+Distance*Distance)/(2*Distance);
		const double Height = FMath::Sqrt(FMath::Max(0.0,First*First-Along*Along));
		const FVector NewElbow = Shoulder+Axis*Along+Pole*Height;
		Pose[Upper].SetRotation((FQuat::FindBetweenVectors(Elbow-Shoulder,NewElbow-Shoulder)*Pose[Upper].GetRotation()).GetNormalized());
		Pose[Lower].SetRotation((FQuat::FindBetweenVectors(Wrist-Elbow,Wanted-NewElbow)*Pose[Lower].GetRotation()).GetNormalized());
		Pose[Lower].SetTranslation(NewElbow);
		FQuat HandRotation = LocalPose[Parts[Hand]].GetRotation()*Bind[Parts[Hand]].GetRotation().Inverse()*Rest[Hand].GetRotation();
		// The independent forearm has moved during fitting. Keep the wrist close
		// to its new axis, preserving palm roll through a minimal swing correction.
		// A soft angular limit retains small wrist motion without a hard clamp.
		const FVector HandAxis = HandRotation.RotateVector(HandAxes[Side]);
		const FVector ForearmAxis = (Wanted-NewElbow).GetSafeNormal();
		const double WristAngle = PilotAngle(HandAxis,ForearmAxis);
		// The open left hand needs a straighter line; retain the approved right grip (fit-4 sets both).
		const double WristLimit = FMath::DegreesToRadians(Settings.WristLimitDegrees[Side]);
		// On a launcher both hands keep the Local rotation: the bow and the nocked arrow take their angles
		// from them, and a wrist held to the authored forearm turned the arrow off the bow in a deep draw.
		if (WristAngle > 0.000001 && !Settings.bKeepHandSpread)
		{
			const double Allowed = WristLimit*(1.0-FMath::Exp(-WristAngle/WristLimit));
			const FQuat Correction = FQuat::Slerp(FQuat::Identity,
				FQuat::FindBetweenNormals(HandAxis,ForearmAxis),1.0-Allowed/WristAngle);
			HandRotation = (Correction*HandRotation).GetNormalized();
		}
		// Authored wrist bias, in the independent hand's local axes. Apply after fitting so the
		// soft limit does not erase the requested pose. The arm never depends on what the hand
		// holds: the client drops and re-wields items mid-motion (a throw), and a held item's
		// placement is corrected in grips.json instead, so the pose cannot jump when it comes and goes.
		if (Side == 0 && !Settings.bKeepHandSpread)
		{
			HandRotation = (HandRotation*FQuat(FVector(-1,0,0),FMath::DegreesToRadians(Settings.LeftTiltDegrees))).GetNormalized();
		}
		RotateSubtree(Pose,Hand,Wrist,(HandRotation*Pose[Hand].GetRotation().Inverse()).GetNormalized());
		for (int32 Index = 0; Index < Pose.Num(); ++Index)
		{
			int32 Ancestor = Index;
			while (Ancestor != INDEX_NONE && Ancestor != Hand) { Ancestor = Skeleton[Ancestor].ParentIndex; }
			if (Ancestor == Hand) { Pose[Index].AddToTranslation(Wanted-Wrist); }
		}
	}
	return true;
}

void FAcCreaturePilotSurface::MeasureSole(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> Rest,
	const int32 (&FootBones)[3], TArray<FSoleSample>& OutSamples)
{
	OutSamples.Reset();
	for (const FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices)
	{
		double FootWeight = 0;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			for (const int32 Foot : FootBones)
			{
				if (Vertex.InfluenceBone(Influence) == Foot) { FootWeight += Vertex.BoneWeights[Influence]; }
			}
		}
		if (FootWeight <= 0.9) { continue; }
		FSoleSample& Sample = OutSamples.AddDefaulted_GetRef();
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			const double Weight = Vertex.BoneWeights[Influence];
			if (Weight == 0) { continue; }
			const int32 Bone = Vertex.InfluenceBone(Influence);
			const FVector Local = Rest[Bone].InverseTransformPosition(FVector(Vertex.Position));
			Sample.Influences[Sample.Count++] = {Bone,FVector4(Local.X*Weight,Local.Y*Weight,Local.Z*Weight,Weight)};
		}
	}
}

/** The fist samples of hand bone Hand: the pilot rig has no finger bones, so a curled hand's fingers ride the hand bone
 *  and its children, each vertex by its dominant influence (FAcCreaturePilotFit::MeasureHands). */
static void MeasureFist(const FAcRuntimeSkeletalMeshData& Mesh, int32 Hand, TArray<FAcCreaturePilotSurface::FFistSample>& OutSamples)
{
	const TArray<FAcRuntimeSkeletalBone>& Bones = Mesh.Bones;
	for (const FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices)
	{
		int32 Dominant = 0;
		for (int32 Influence = 1; Influence < 4; ++Influence)
		{
			if (Vertex.BoneWeights[Influence] > Vertex.BoneWeights[Dominant]) { Dominant = Influence; }
		}
		const int32 Bone = Vertex.InfluenceBone(Dominant);
		if (Bone != Hand && !(Bones.IsValidIndex(Bone) && Bones[Bone].ParentIndex == Hand)) { continue; }
		OutSamples.Add({Bone, Vertex.Position});
	}
}

FAcCreaturePilotSurface FAcCreaturePilotSurface::Measure(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<int32> PartOfBone)
{
	FAcCreaturePilotSurface Out;
	const TArray<FAcRuntimeSkeletalBone>& Bones = Mesh.Bones;
	const auto Find = [&Bones](const FString& Name)
	{
		return Bones.IndexOfByPredicate([Bone = FName(*Name)](const FAcRuntimeSkeletalBone& Each) { return Each.Name == Bone; });
	};
	if (!Bones.IsEmpty() && PartOfBone.Num() == Bones.Num())
	{
		// The rigid fit's split seams (FAcCreaturePilotFit::InitializeRigid): which bones a vertex weighs, and which it
		// blends with a bone of its parent's part.
		Out.Skinned.Init(false, Bones.Num());
		Out.Blended.Init(false, Bones.Num());
		Out.PartOfBone = TArray<int32>(PartOfBone);
		for (const FAcRuntimeSkinnedVertex& Vertex : Mesh.Vertices)
		{
			for (int32 Slot = 0; Slot < 4; ++Slot)
			{
				const int32 Bone = Vertex.InfluenceBone(Slot);
				if (Vertex.BoneWeights[Slot] <= 0.0f || !Bones.IsValidIndex(Bone)) { continue; }
				Out.Skinned[Bone] = true;
				const int32 Parent = Bones[Bone].ParentIndex;
				for (int32 Other = 0; Other < 4 && PartOfBone.IsValidIndex(Parent); ++Other)
				{
					const int32 OtherBone = Vertex.InfluenceBone(Other);
					if (Other != Slot && Vertex.BoneWeights[Other] > 0.0f && PartOfBone.IsValidIndex(OtherBone)
						&& PartOfBone[OtherBone] == PartOfBone[Parent])
					{
						Out.Blended[Bone] = true;
					}
				}
			}
		}
		// A rigid creature that holds things names its hands as a humanoid does (FAcCreaturePilotFit::InitializeRigid).
		for (int32 Side = 0; Side < 2; ++Side)
		{
			if (const int32 Hand = Find(Side == 0 ? TEXT("LeftHand") : TEXT("RightHand")); Hand != INDEX_NONE)
			{
				MeasureFist(Mesh, Hand, Out.Fists[Side]);
			}
		}
		return Out;
	}
	// A humanoid's (FAcCreaturePilotFit::Initialize): its rest is the authored bones' component reference.
	TArray<FTransform> Rest;
	for (const FAcRuntimeSkeletalBone& Bone : Bones)
	{
		if (Bone.ParentIndex >= Rest.Num()) { return Out; }
		Rest.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Rest[Bone.ParentIndex] : Bone.Pose);
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FString Prefix = Side == 0 ? TEXT("Left") : TEXT("Right");
		const int32 FootBones[3] = {Find(Prefix + TEXT("Foot")), Find(Prefix + TEXT("ToeBase")), Find(Prefix + TEXT("Toe_end"))};
		if (FootBones[0] != INDEX_NONE) { MeasureSole(Mesh, Rest, FootBones, Out.Soles[Side]); }
		if (const int32 Hand = Find(Prefix + TEXT("Hand")); Hand != INDEX_NONE) { MeasureFist(Mesh, Hand, Out.Fists[Side]); }
	}
	return Out;
}

double FAcCreaturePilotFit::SoleHeight(int32 Side, TConstArrayView<FTransform> Pose) const
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilotFit_SoleHeight);
	// Only height is needed. Cache independent rest-space weighted positions at
	// initialization, then form one Z projection per bone per pose. This is the
	// same four-influence skinning sum, without per-vertex inverse transforms or
	// quaternion rotations. No Local pose is retained by this cache.
	TArray<FVector4,TInlineAllocator<32>> HeightRows;
	for (const FTransform& Transform : Pose)
	{
		const FMatrix Matrix = Transform.ToMatrixWithScale();
		HeightRows.Emplace(Matrix.M[0][2],Matrix.M[1][2],Matrix.M[2][2],Matrix.M[3][2]);
	}
	double Minimum = TNumericLimits<double>::Max();
	for (const FAcCreaturePilotSurface::FSoleSample& Sample : Surface->Soles[Side])
	{
		double Height = 0;
		for (int32 Influence = 0; Influence < Sample.Count; ++Influence)
		{
			const FAcCreaturePilotSurface::FSoleInfluence& Entry = Sample.Influences[Influence];
			const FVector4& Row = HeightRows[Entry.Bone];
			const FVector4& Point = Entry.WeightedPosition;
			Height += Row.X*Point.X + Row.Y*Point.Y + Row.Z*Point.Z + Row.W*Point.W;
		}
		Minimum = FMath::Min(Minimum,Height);
	}
	return Minimum;
}

bool FAcCreaturePilotFit::Solve(TConstArrayView<FTransform> LocalPose,
	TArray<FTransform>& OutComponentPose, FString& OutError, bool bMatchHeadPosition, bool bMatchHandPositions,
	const FAcCreaturePilotFitSettings& Settings, FAcCreaturePilotPartMotion* OutPartMotion) const
{
	if (OutPartMotion) { *OutPartMotion = {}; }
	if (LocalPose.Num() != Bind.Num() || Rest.IsEmpty()) { OutError = TEXT("missing Local pose"); return false; }
	for (const FTransform& Part : LocalPose)
	{
		if (!Part.IsValid()) { OutError = TEXT("invalid Local pose transform"); return false; }
	}
	// Solve the body attached (head aim, hand and leg reach and the rigid halfway split never chase a part that has
	// left its socket), then carry each moved part's bones rigidly to where retail has the part.
	TArray<FTransform> Repaired;
	FAcCreaturePilotPartMotion PartMotion;
	bool bOpen;
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilotFit_Repair);
		bOpen = RepairDetachedParts(LocalPose, Repaired, PartMotion);
	}
	if (!SolveAttached(bOpen ? TConstArrayView<FTransform>(Repaired) : LocalPose, OutComponentPose, OutError,
		bMatchHeadPosition, bMatchHandPositions, Settings))
	{
		return false;
	}
	if (!bOpen) { return true; }
	PartMotion.Attached = OutComponentPose;
	PartMotion.Rest = Rest;
	for (int32 Bone = 0; Bone < OutComponentPose.Num(); ++Bone)
	{
		OutComponentPose[Bone] = PartMotion.Pose(Bone, Parts[Bone]);
		if (OutComponentPose[Bone].ContainsNaN()) { OutError = TEXT("nonfinite fit result"); return false; }
	}
	if (OutPartMotion) { *OutPartMotion = MoveTemp(PartMotion); }
	return true;
}

bool FAcCreaturePilotFit::SolveAttached(TConstArrayView<FTransform> LocalPose, TArray<FTransform>& OutComponentPose,
	FString& OutError, bool bMatchHeadPosition, bool bMatchHandPositions, const FAcCreaturePilotFitSettings& Settings) const
{
	if (bRigid) { return SolveRigid(LocalPose, OutComponentPose, OutError); }
	TArray<FTransform> Targets;
	Targets.Reserve(Rest.Num());
	for (int32 Index = 0; Index < Rest.Num(); ++Index)
	{
		const int32 Part = Parts[Index], Parent = Skeleton[Index].ParentIndex;
		FQuat Rotation = LocalPose[Part].GetRotation() * Bind[Part].GetRotation().Inverse() * Rest[Index].GetRotation();
		const FIntPoint Pair = Aim[Index];
		if (Pair.X >= 0)
		{
			const FVector Original = (Bind[Pair.Y].GetTranslation() - Bind[Pair.X].GetTranslation()).GetSafeNormal();
			const FVector Current = (LocalPose[Pair.Y].GetTranslation() - LocalPose[Pair.X].GetTranslation()).GetSafeNormal();
			const FQuat Delta = LocalPose[Part].GetRotation() * Bind[Part].GetRotation().Inverse();
			Rotation = FQuat::FindBetweenNormals(Delta.RotateVector(Original), Current) * Rotation;
		}
		else if (Parent >= 0 && TipBones[Index])
		{
			Rotation = Targets[Parent].GetRotation() * Rest[Parent].GetRotation().Inverse() * Rest[Index].GetRotation();
		}
		const FVector Position = Parent >= 0 ? Targets[Parent].GetTranslation() +
			(Targets[Parent].GetRotation() * Rest[Parent].GetRotation().Inverse()).RotateVector(Rest[Index].GetTranslation() - Rest[Parent].GetTranslation()) :
			Rest[Index].GetTranslation() + LocalPose[PelvisPart].GetTranslation() - Bind[PelvisPart].GetTranslation();
		Targets.Add(FTransform(Rotation.GetNormalized(), Position));
	}
	// Retail breathes and bobs by moving the chest part against the pelvis: the human idle drops
	// the chest and head about a centimetre without turning them. The spine takes only the chest's
	// rotation, so carry the chest's offset from its bind onto the upper body as well, or the torso
	// stands still while the hands, which follow the Local hands, move.
	const FVector ChestShift = LocalPose[PelvisPart].GetRotation().RotateVector(
		LocalPose[PelvisPart].InverseTransformPositionNoScale(LocalPose[ChestPart].GetTranslation()) -
		Bind[PelvisPart].InverseTransformPositionNoScale(Bind[ChestPart].GetTranslation()));
	TranslateSubtree(Targets, UpperBodyRoot, ChestShift);
	QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilotFit_Legs);
	FVector Wanted[2] = {FVector::ZeroVector, FVector::ZeroVector};
	double First[2] = {}, Second[2] = {}, ReachSquared[2] = {};
	double Low = -TNumericLimits<double>::Max(), High = TNumericLimits<double>::Max();
	bool bCanShiftPelvis = true;
	// Floor correction is an upright stance aid, not an animation constraint.
	// Fade it out as the animated pelvis falls over; no action or clip IDs needed.
	const FQuat PelvisDelta = Targets[Hips].GetRotation()*Rest[Hips].GetRotation().Inverse();
	double GroundWeight = FMath::Clamp((PelvisDelta.RotateVector(FVector::UpVector).Z-0.5)/0.366025403784,0.0,1.0);
	GroundWeight = GroundWeight*GroundWeight*(3.0-2.0*GroundWeight);
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Upper = LegBones[Side][0], Lower = LegBones[Side][1], Foot = LegBones[Side][2];
		Wanted[Side] = Targets[Hips].TransformPosition(MotionScale[Side] * RootBasis.RotateVector(
			LocalPose[PelvisPart].InverseTransformPosition(LocalPose[Parts[Foot]].GetTranslation())) + AnchorOffset[Side]);
		const double PredictedSole = SoleHeight(Side, Targets) + Wanted[Side].Z - Targets[Foot].GetTranslation().Z;
		Wanted[Side].Z -= GroundWeight*FMath::Min(0.0, PredictedSole);
		First[Side] = FVector::Distance(Rest[Lower].GetTranslation(), Rest[Upper].GetTranslation());
		Second[Side] = FVector::Distance(Rest[Foot].GetTranslation(), Rest[Lower].GetTranslation());
		ReachSquared[Side] = FMath::Square(First[Side]) + FMath::Square(Second[Side]) + 2 * First[Side] * Second[Side] * FMath::Cos(MinimumFlexion[Side]);
		const FVector Difference = Wanted[Side] - Targets[Upper].GetTranslation();
		if (Difference.SizeSquared2D() >= ReachSquared[Side])
		{
			bCanShiftPelvis = false;
			continue;
		}
		const double Vertical = FMath::Sqrt(ReachSquared[Side] - Difference.SizeSquared2D());
		Low = FMath::Max(Low, Difference.Z - Vertical); High = FMath::Min(High, Difference.Z + Vertical);
	}
	// Some valid transitions have no common standing solution. Retain animated
	// root motion and solve each leg to its reachable target instead of disabling
	// the creature. Upright, reachable poses keep their approved fitting behavior.
	double Offset = bCanShiftPelvis && Low <= High ? GroundWeight*FMath::Clamp(0.0, Low, High) : 0.0;
	if (Offset < -5.0)
	{
		Offset = -5.0;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FVector Hip = Targets[LegBones[Side][0]].GetTranslation() + FVector(0,0,Offset);
			const double VerticalSquared = FMath::Square(Wanted[Side].Z - Hip.Z);
			if (VerticalSquared >= ReachSquared[Side]) { continue; }
			FVector Horizontal = Wanted[Side] - Hip; Horizontal.Z = 0;
			const double Reach = FMath::Sqrt(ReachSquared[Side] - VerticalSquared);
			if (Horizontal.Size() > Reach)
			{
				Horizontal = Horizontal.GetSafeNormal() * Reach;
				Wanted[Side].X = Hip.X + Horizontal.X; Wanted[Side].Y = Hip.Y + Horizontal.Y;
			}
		}
	}
	for (FTransform& Target : Targets) { Target.AddToTranslation(FVector(0,0,Offset)); }
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Upper = LegBones[Side][0], Lower = LegBones[Side][1], Foot = LegBones[Side][2];
		const FVector Hip = Targets[Upper].GetTranslation(), PreviousKnee = Targets[Lower].GetTranslation(), PreviousFoot = Targets[Foot].GetTranslation();
		FVector Vector = Wanted[Side] - Hip;
		if (Vector.IsNearlyZero()) { Vector = PreviousFoot-Hip; }
		if (Vector.IsNearlyZero())
		{ Vector = PelvisDelta.RotateVector(Rest[Foot].GetTranslation()-Rest[Upper].GetTranslation()); }
		const FVector Axis = Vector.GetSafeNormal();
		const double Distance = FMath::Clamp(Vector.Size(),FMath::Abs(First[Side]-Second[Side])+0.0001,
			FMath::Sqrt(ReachSquared[Side]));
		Wanted[Side] = Hip+Axis*Distance;
		const double Along = (FMath::Square(First[Side]) - FMath::Square(Second[Side]) + Distance * Distance) / (2 * Distance);
		const double Height = FMath::Sqrt(FMath::Max(0.0, FMath::Square(First[Side]) - Along * Along));
		FVector Pole = FVector::VectorPlaneProject(PreviousKnee - Hip, Axis);
		const double Flex = FMath::RadiansToDegrees(PilotAngle(PreviousKnee - Hip, PreviousFoot - PreviousKnee));
		const double Below = Side == 0 ? 8.0 : 4.0, Above = Side == 0 ? 16.0 : 32.0;
		double Confidence = FMath::Clamp((Flex - Below) / (Above - Below), 0.0, 1.0);
		Confidence = Confidence * Confidence * (3 - 2 * Confidence);
		const FVector RestAxis = (Rest[Foot].GetTranslation() - Rest[Upper].GetTranslation()).GetSafeNormal();
		const FVector RestPole = FVector::VectorPlaneProject(Rest[Lower].GetTranslation() - Rest[Upper].GetTranslation(), RestAxis);
		FVector AuthoredPole = (Targets[Hips].GetRotation() * Rest[Hips].GetRotation().Inverse()).RotateVector(RestPole);
		AuthoredPole = FVector::VectorPlaneProject(AuthoredPole, Axis);
		if (AuthoredPole.IsNearlyZero())
		{
			// Transport the independent bend plane when projection becomes singular.
			const FVector RotatedAxis = PelvisDelta.RotateVector(RestAxis);
			AuthoredPole = FQuat::FindBetweenNormals(RotatedAxis,Axis).RotateVector(PelvisDelta.RotateVector(RestPole));
		}
		if (Confidence < 1) { Pole = FMath::Lerp(AuthoredPole.GetSafeNormal(), Pole.GetSafeNormal(), Confidence); }
		if (Pole.IsNearlyZero()) { Pole = AuthoredPole; }
		if (Pole.IsNearlyZero() || Axis.IsNearlyZero()) { OutError = TEXT("degenerate independent leg bend plane"); return false; }
		const FVector Knee = Hip + Axis * Along + Pole.GetSafeNormal() * Height;
		Targets[Upper].SetRotation((FQuat::FindBetweenVectors(PreviousKnee-Hip, Knee-Hip) * Targets[Upper].GetRotation()).GetNormalized());
		Targets[Lower].SetRotation((FQuat::FindBetweenVectors(PreviousFoot-PreviousKnee, Wanted[Side]-Knee) * Targets[Lower].GetRotation()).GetNormalized());
		Targets[Lower].SetTranslation(Knee); Targets[Foot].SetTranslation(Wanted[Side]);
		for (int32 Joint = 3; Joint < 5; ++Joint) { Targets[LegBones[Side][Joint]].AddToTranslation(Wanted[Side]-PreviousFoot); }
	}
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilotFit_MatchHead);
		if (bMatchHeadPosition && !MatchHeadPosition(Targets,LocalPose,OutError)) { return false; }
	}
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_AcCreaturePilotFit_MatchHands);
		if (bMatchHandPositions && !MatchHandPositions(Targets,LocalPose,OutError,Settings)) { return false; }
	}
	for (const FTransform& Target : Targets)
	{
		if (Target.ContainsNaN()) { OutError = TEXT("nonfinite fit result"); return false; }
	}
	OutComponentPose = MoveTemp(Targets);
	return true;
}
