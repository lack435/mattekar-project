#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotSeams.h"
#include "AcCreaturePilotTestRig.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSeamSplitTest,
	"AcBridge.CreaturePilot.Seams.Split", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSeamHeadTest,
	"AcBridge.CreaturePilot.Seams.DetachedHead", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSeamRigidTest,
	"AcBridge.CreaturePilot.Seams.RigidPart", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSeamCapsTest,
	"AcBridge.CreaturePilot.Seams.Caps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSeamElbowTest,
	"AcBridge.CreaturePilot.Seams.BentElbow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Each bone's component-space reference pose. */
static TArray<FTransform> AcSeamTestReference(const FAcRuntimeSkeletalMeshData& Mesh)
{
	TArray<FTransform> Reference;
	for (const FAcRuntimeSkeletalBone& Bone : Mesh.Bones)
	{
		Reference.Add(Bone.ParentIndex >= 0 ? Bone.Pose * Reference[Bone.ParentIndex] : Bone.Pose);
	}
	return Reference;
}

/** Linear-blend skinning of one vertex, as the GPU draws it. */
static FVector AcSeamTestSkin(const FAcRuntimeSkeletalMeshData& Mesh, TConstArrayView<FTransform> Reference,
	TConstArrayView<FTransform> Pose, uint32 Vertex)
{
	const FAcRuntimeSkinnedVertex& Skinned = Mesh.Vertices[Vertex];
	FVector Sum = FVector::ZeroVector;
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		const int32 Bone = Skinned.InfluenceBone(Slot);
		if (Skinned.BoneWeights[Slot] > 0.0f)
		{
			Sum += Skinned.BoneWeights[Slot] * Pose[Bone].TransformPosition(Reference[Bone].InverseTransformPosition(FVector(Skinned.Position)));
		}
	}
	return Sum;
}

/** Parts moved by Motion from the attached pose Attached, none riding its retail part rigidly. */
static FAcCreaturePilotPartMotion AcSeamTestMotion(TConstArrayView<FTransform> Attached, TConstArrayView<FTransform> Motion)
{
	FAcCreaturePilotPartMotion PartMotion;
	PartMotion.Attached = TArray<FTransform>(Attached.GetData(), Attached.Num());
	PartMotion.Rest = PartMotion.Attached;
	PartMotion.Motion = TArray<FTransform>(Motion.GetData(), Motion.Num());
	PartMotion.Carry.Init(FTransform::Identity, Motion.Num());
	PartMotion.Rigid.Init(0.0, Motion.Num());
	return PartMotion;
}

static FAcRuntimeSkinnedVertex AcSeamTestVertex(const FVector& Position, int32 First, float FirstWeight, int32 Second = 0)
{
	FAcRuntimeSkinnedVertex Vertex;
	Vertex.Position = FVector3f(Position);
	Vertex.BoneIndex = static_cast<uint16>(First);
	Vertex.AdditionalBoneIndices[0] = static_cast<uint16>(Second);
	Vertex.BoneWeights[0] = FirstWeight;
	Vertex.BoneWeights[1] = 1.0f - FirstWeight;
	return Vertex;
}

bool FAcCreaturePilotSeamSplitTest::RunTest(const FString& Parameters)
{
	// A body and a head blended across the neck: two vertices each side, two of them shared by both triangles.
	FAcRuntimeSkeletalMeshData Mesh;
	Mesh.Bones.Add({TEXT("Body"),INDEX_NONE,FTransform(FVector(0,0,100))});
	Mesh.Bones.Add({TEXT("Head"),0,FTransform(FQuat(FVector::UpVector,0.5),FVector(0,0,40))});
	Mesh.Vertices = {AcSeamTestVertex(FVector(0,0,90),0,1.0f), AcSeamTestVertex(FVector(0,0,150),1,1.0f),
		AcSeamTestVertex(FVector(-5,0,130),0,0.6f,1), AcSeamTestVertex(FVector(5,0,135),0,0.3f,1)};
	Mesh.Indices = {0,2,3, 1,3,2};
	FAcCreaturePilotSplit Split;
	FString Error;
	if (!TestTrue(TEXT("split"),AcCreaturePilotSeams::Split(Mesh,{0,1},Split,Error))) { return false; }
	TestEqual(TEXT("one ghost per bone a neighbouring island weighs"),Split.Ghosts.Num(),2);
	TestEqual(TEXT("render bones are the authored ones then the ghosts"),Split.Render.Bones.Num(),4);
	TestEqual(TEXT("each shared seam vertex gains one copy"),Split.Render.Vertices.Num(),6);
	TestEqual(TEXT("triangles keep their count and order"),Split.Render.Indices.Num(),Mesh.Indices.Num());
	TestTrue(TEXT("a split says so"),Split.bSplit);

	const TArray<FTransform> Reference = AcSeamTestReference(Mesh), RenderReference = AcSeamTestReference(Split.Render);
	for (int32 Ghost = 0; Ghost < Split.Ghosts.Num(); ++Ghost)
	{
		TestTrue(TEXT("a ghost rests where its source bone rests"),
			RenderReference[Split.AuthoredBones + Ghost].Equals(Reference[Split.Ghosts[Ghost].X],0.0001));
	}
	// A posed body with every joint holding draws exactly as the authored mesh.
	const TArray<FTransform> Pose = {FTransform(FQuat(FVector::RightVector,0.3),FVector(10,0,100)),
		FTransform(FQuat(FVector::ForwardVector,0.4),FVector(10,5,140))};
	const TArray<int32> BoneParts = {0,1};
	TArray<FTransform> Rendered;
	AcCreaturePilotSeams::PoseRender(Pose,{},BoneParts,Split.Ghosts,Rendered);
	for (int32 Corner = 0; Corner < Mesh.Indices.Num(); ++Corner)
	{
		TestTrue(TEXT("an intact pose draws as the authored mesh"),
			AcSeamTestSkin(Split.Render,RenderReference,Rendered,Split.Render.Indices[Corner]).Equals(
				AcSeamTestSkin(Mesh,Reference,Pose,Mesh.Indices[Corner]),0.001));
	}
	// The head part carried away (and turned): the body triangle stays put and the head triangle moves whole.
	const FTransform HeadMotion(FQuat(FVector::UpVector,1.2),FVector(60,-20,-90));
	TArray<FTransform> Moved = Pose;
	Moved[1] = Moved[1] * HeadMotion;
	AcCreaturePilotSeams::PoseRender(Moved,AcSeamTestMotion(Pose,{FTransform::Identity,HeadMotion}),BoneParts,Split.Ghosts,Rendered);
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		TestTrue(TEXT("the body's triangle keeps its intact shape"),
			AcSeamTestSkin(Split.Render,RenderReference,Rendered,Split.Render.Indices[Corner]).Equals(
				AcSeamTestSkin(Mesh,Reference,Pose,Mesh.Indices[Corner]),0.001));
	}
	for (int32 Corner = 3; Corner < 6; ++Corner)
	{
		TestTrue(TEXT("the head's triangle moves rigidly with its part"),
			AcSeamTestSkin(Split.Render,RenderReference,Rendered,Split.Render.Indices[Corner]).Equals(
				HeadMotion.TransformPosition(AcSeamTestSkin(Mesh,Reference,Pose,Mesh.Indices[Corner])),0.001));
	}
	TestTrue(TEXT("ghosts take their source bone's part"),
		AcCreaturePilotSeams::RenderBoneParts(BoneParts,Split.Ghosts) == TArray<int32>({0,1,1,0}));

	// A seam no vertex or triangle spans (a split seam, #4343) needs nothing.
	FAcRuntimeSkeletalMeshData Free = Mesh;
	Free.Vertices = {AcSeamTestVertex(FVector(0,0,90),0,1.0f), AcSeamTestVertex(FVector(0,0,150),1,1.0f),
		AcSeamTestVertex(FVector(-5,0,130),0,1.0f), AcSeamTestVertex(FVector(5,0,135),1,1.0f)};
	Free.Indices = {0,2,0, 1,3,1};
	if (TestTrue(TEXT("free split"),AcCreaturePilotSeams::Split(Free,{0,1},Split,Error)))
	{
		TestEqual(TEXT("an unblended seam needs no ghost"),Split.Ghosts.Num(),0);
		TestEqual(TEXT("and no vertex copy"),Split.Render.Vertices.Num(),Free.Vertices.Num());
	}
	TestFalse(TEXT("every bone needs a group"),AcCreaturePilotSeams::Split(Mesh,{0},Split,Error));
	TestFalse(TEXT("a failed split is not a split"),Split.bSplit);
	return true;
}

bool FAcCreaturePilotSeamElbowTest::RunTest(const FString& Parameters)
{
	// A humanoid's authored elbow sits off retail's elbow pivot (the banderling's upper arm is shorter than retail's,
	// card 140). Retail bending its arm hard is ordinary motion: no joint opens, however far the authored elbow is
	// from the pivot. A forearm retail throws loose still opens.
	using ERole = AcCreaturePilotTestRig::ERole;
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	const TArray<FTransform> Roles = AcCreaturePilotTestRig::RolePose();
	const FVector Shoulder = Roles[ERole::RightArm].GetTranslation(), Pivot = Roles[ERole::RightForeArm].GetTranslation();
	TArray<FTransform> Authored = Roles;
	Authored[ERole::RightForeArm].SetTranslation(Shoulder + (Pivot - Shoulder) * 0.42);
	const FAcRuntimeSkeletalMeshData Data = AcCreaturePilotTestRig::Mesh(Authored);
	FAcCreaturePilotFit Fit;
	FString Error;
	if (!TestTrue(TEXT("calibration"),Fit.Initialize(Data,AcCreaturePilotTestRig::InLayout(Roles,Human),Error,Human))) { return false; }
	TArray<FTransform> Bent = Roles;
	const FQuat Bend(FVector::ForwardVector,FMath::DegreesToRadians(150.0));
	for (const ERole Role : {ERole::RightForeArm,ERole::RightHand})
	{
		Bent[Role] = FTransform(Bend * Roles[Role].GetRotation(),Pivot + Bend.RotateVector(Roles[Role].GetTranslation() - Pivot));
	}
	TArray<FTransform> Fitted;
	FAcCreaturePilotPartMotion Motion;
	if (!TestTrue(TEXT("bent solve"),Fit.Solve(AcCreaturePilotTestRig::InLayout(Bent,Human),Fitted,Error,true,true,{},&Motion))) { return false; }
	TestTrue(TEXT("a deep elbow bend moves nothing apart"),Motion.IsEmpty());
	TArray<FTransform> Thrown = Roles;
	for (const ERole Role : {ERole::RightForeArm,ERole::RightHand}) { Thrown[Role].AddToTranslation(FVector(60,40,-80)); }
	if (!TestTrue(TEXT("thrown solve"),Fit.Solve(AcCreaturePilotTestRig::InLayout(Thrown,Human),Fitted,Error,true,true,{},&Motion))) { return false; }
	TestFalse(TEXT("a forearm thrown loose opens its joint"),Motion.IsEmpty());
	return true;
}

bool FAcCreaturePilotSeamHeadTest::RunTest(const FString& Parameters)
{
	// The Undead death (#4491): retail's head part rolls away along the floor while the body folds.
	using ERole = AcCreaturePilotTestRig::ERole;
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	const TArray<FTransform> Roles = AcCreaturePilotTestRig::RolePose();
	const FAcRuntimeSkeletalMeshData Data = AcCreaturePilotTestRig::Mesh(Roles);
	FAcCreaturePilotFit Fit;
	FString Error;
	if (!TestTrue(TEXT("calibration"),Fit.Initialize(Data,AcCreaturePilotTestRig::InLayout(Roles,Human),Error,Human))) { return false; }
	TArray<FTransform> Bowed = Roles;
	Bowed[ERole::Chest].SetRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(30.0)));
	Bowed[ERole::Head].SetRotation(Bowed[ERole::Chest].GetRotation());
	Bowed[ERole::Head].SetTranslation(Bowed[ERole::Chest].TransformPosition(Roles[ERole::Head].GetTranslation()-Roles[ERole::Chest].GetTranslation()));
	TArray<FTransform> Attached;
	FAcCreaturePilotPartMotion Motion;
	if (!TestTrue(TEXT("attached solve"),Fit.Solve(AcCreaturePilotTestRig::InLayout(Bowed,Human),Attached,Error,true,true,{},&Motion))) { return false; }
	TestTrue(TEXT("a head on its neck moves nothing apart"),Motion.IsEmpty());

	// Two throws of the same parts: a part carried loose rides its retail part rigidly, so each of its bones keeps one
	// transform against that part however retail turns and moves it.
	const TArray<int32> Parts(Fit.GetBoneParts());
	auto RidesRigidly = [&](const TCHAR* What, TConstArrayView<int32> Thrown, TConstArrayView<FTransform> FirstLocal,
		TConstArrayView<FTransform> First, TConstArrayView<FTransform> SecondLocal, TConstArrayView<FTransform> Second)
	{
		for (int32 Bone = 0; Bone < Parts.Num(); ++Bone)
		{
			if (!Thrown.Contains(Parts[Bone])) { continue; }
			TestTrue(FString::Printf(TEXT("%s: %s rides its retail part"),What,*Data.Bones[Bone].Name.ToString()),
				First[Bone].GetRelativeTransform(FirstLocal[Parts[Bone]]).Equals(Second[Bone].GetRelativeTransform(SecondLocal[Parts[Bone]]),0.001));
		}
	};
	TArray<FTransform> Rolled = Bowed;
	const FVector Away(70,-30,-140);
	Rolled[ERole::Head].AddToTranslation(Away);
	const TArray<FTransform> RolledLocal = AcCreaturePilotTestRig::InLayout(Rolled,Human);
	TArray<FTransform> Fitted;
	if (!TestTrue(TEXT("detached solve"),Fit.Solve(RolledLocal,Fitted,Error,true,true,{},&Motion))) { return false; }
	TestEqual(TEXT("one motion per Local part"),Motion.Motion.Num(),static_cast<int32>(ERole::RoleCount));
	TestTrue(TEXT("the head part moves away"),Motion.Motion[Human.Parts[ERole::Head]].GetTranslation().Equals(Away,0.001));
	for (const FName Bone : {FName(TEXT("Hips")),FName(TEXT("Spine")),FName(TEXT("Spine02")),FName(TEXT("LeftShoulder")),FName(TEXT("RightArm"))})
	{
		const int32 Index = Data.Bones.IndexOfByPredicate([Bone](const FAcRuntimeSkeletalBone& Each) { return Each.Name == Bone; });
		TestTrue(FString::Printf(TEXT("%s does not reach for the detached head"),*Bone.ToString()),Fitted[Index].Equals(Attached[Index],0.001));
	}
	TArray<FTransform> Spun = Rolled;
	Spun[ERole::Head] = Spun[ERole::Head] * FTransform(FQuat(FVector::UpVector,1.1),FVector(-40,25,10));
	const TArray<FTransform> SpunLocal = AcCreaturePilotTestRig::InLayout(Spun,Human);
	TArray<FTransform> SpunFitted;
	if (!TestTrue(TEXT("spun head solve"),Fit.Solve(SpunLocal,SpunFitted,Error,true,true,{},&Motion))) { return false; }
	RidesRigidly(TEXT("a rolled head"),{Human.Parts[ERole::Head]},RolledLocal,Fitted,SpunLocal,SpunFitted);

	// A leg thrown clear and lying flat, twisted about its own length (the Undead death, #4521 follow-up): it lies as
	// retail's leg does instead of the standing leg solve turning it upright. Its shin lies a little off its knee in
	// one throw, as retail's pieces do in a heap: too little to open that joint, and still where retail put it.
	const TArray<int32> Leg = {Human.Parts[ERole::LeftUpLeg],Human.Parts[ERole::LeftLeg],Human.Parts[ERole::LeftFoot],Human.Parts[ERole::LeftToe]};
	auto Throw = [&](const FTransform& Carried, const FVector& ShinOffset, const FTransform& PelvisFall = FTransform::Identity)
	{
		TArray<FTransform> Thrown = Bowed;
		for (const ERole Role : {ERole::LeftUpLeg,ERole::LeftLeg,ERole::LeftFoot,ERole::LeftToe})
		{
			Thrown[Role] = Thrown[Role] * Carried;
		}
		Thrown[ERole::LeftLeg].AddToTranslation(ShinOffset);
		Thrown[ERole::Pelvis] = Thrown[ERole::Pelvis] * PelvisFall;
		return AcCreaturePilotTestRig::InLayout(Thrown,Human);
	};
	const TArray<FTransform> FlatLocal = Throw(FTransform(FQuat(FVector::ForwardVector,HALF_PI),FVector(-60,40,-30)),FVector::ZeroVector);
	const TArray<FTransform> TwistedLocal = Throw(FTransform(FQuat(FVector::ForwardVector,HALF_PI)*FQuat(FVector::UpVector,1.3),FVector(-90,-20,-60)),
		FVector(0,12,8));
	TArray<FTransform> Flat, Twisted;
	if (!TestTrue(TEXT("flat leg solve"),Fit.Solve(FlatLocal,Flat,Error,true,true,{},&Motion))) { return false; }
	TestFalse(TEXT("a thrown leg opens its hip"),Motion.IsEmpty());
	if (!TestTrue(TEXT("twisted leg solve"),Fit.Solve(TwistedLocal,Twisted,Error,true,true,{},&Motion))) { return false; }
	RidesRigidly(TEXT("a thrown leg"),Leg,FlatLocal,Flat,TwistedLocal,Twisted);

	// A leg off the pelvis is a collapsed body: the pelvis lies as retail's does too, not where the standing solve
	// would hold it.
	const TArray<FTransform> FallenLocal = Throw(FTransform(FQuat(FVector::ForwardVector,HALF_PI),FVector(-60,40,-30)),
		FVector::ZeroVector,FTransform(FQuat(FVector::RightVector,HALF_PI),FVector(20,0,-80)));
	TArray<FTransform> Fallen;
	if (!TestTrue(TEXT("fallen pelvis solve"),Fit.Solve(FallenLocal,Fallen,Error,true,true,{},&Motion))) { return false; }
	RidesRigidly(TEXT("a collapsed body"),{Human.Parts[ERole::Pelvis]},FlatLocal,Flat,FallenLocal,Fallen);
	return true;
}

bool FAcCreaturePilotSeamRigidTest::RunTest(const FString& Parameters)
{
	// A rigid creature whose leg blends into its body: an ordinary unfold keeps the halfway joint, a leg retail throws
	// clear (a blade traded to the other forearm, #4343) comes off whole with its part.
	const TArray<FTransform> Bind = {FTransform(FVector(0,0,50)), FTransform(FVector(0,30,50)), FTransform(FVector(0,0,25))};
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones.Add({TEXT("Body"),-1,FTransform(FVector(0,0,100))});
	Data.Bones.Add({TEXT("Head"),0,FTransform(FVector(0,-60,0))});
	Data.Bones.Add({TEXT("Leg"),0,FTransform(FVector(0,0,-50))});
	Data.Bones.Add({TEXT("Foot"),2,FTransform(FVector(0,0,-40))});
	Data.Vertices = {AcSeamTestVertex(FVector(0,0,100),0,1.0f), AcSeamTestVertex(FVector(0,-60,100),1,1.0f),
		AcSeamTestVertex(FVector(0,0,50),2,0.5f,0)};
	const TArray<int32> Parts = {0,1,2,2};
	FAcCreaturePilotFit Fit;
	FString Error;
	if (!TestTrue(TEXT("rigid calibration"),Fit.InitializeRigid(Data,Bind,Parts,Error))) { return false; }
	TArray<FTransform> Unfolded = Bind, Pose;
	FAcCreaturePilotPartMotion Motion;
	Unfolded[2].AddToTranslation(FVector(0,0,-3));
	if (!TestTrue(TEXT("unfold solve"),Fit.Solve(Unfolded,Pose,Error,true,true,{},&Motion))) { return false; }
	TestTrue(TEXT("an ordinary unfold opens nothing"),Motion.IsEmpty());
	TestTrue(TEXT("and keeps the halfway joint"),Pose[2].GetTranslation().Equals(FVector(0,0,23.5),0.001));

	TArray<FTransform> Thrown = Bind;
	Thrown[2].AddToTranslation(FVector(25,0,-20));
	if (!TestTrue(TEXT("thrown solve"),Fit.Solve(Thrown,Pose,Error,true,true,{},&Motion))) { return false; }
	TestFalse(TEXT("a thrown part opens its joint"),Motion.IsEmpty());
	TestTrue(TEXT("the leg joint rides its own part"),Pose[2].GetTranslation().Equals(FVector(25,0,5),0.001));
	TestTrue(TEXT("the foot keeps its authored offset below the leg"),Pose[3].GetTranslation().Equals(FVector(25,0,-15),0.001));
	TestTrue(TEXT("the body stays"),Pose[0].GetTranslation().Equals(FVector(0,0,50),0.001));

	// The opening ramps: none at ordinary separations, all of it once the parts are clearly apart.
	TestEqual(TEXT("closed below the opening band"),FAcCreaturePilotFit::SeamOpening(0.2),0.0);
	TestEqual(TEXT("open past it"),FAcCreaturePilotFit::SeamOpening(0.4),1.0);
	const double Middle = FAcCreaturePilotFit::SeamOpening(0.285);
	TestTrue(TEXT("partly open inside it"),Middle > 0.0 && Middle < 1.0);
	return true;
}

bool FAcCreaturePilotSeamCapsTest::RunTest(const FString& Parameters)
{
	// A square tube open at both ends (authored holes), its lower band on the Lower bone and its upper band on the
	// Upper, blended at the middle ring; a UV seam runs down one side, so its column is duplicated.
	FAcRuntimeSkeletalMeshData Mesh;
	Mesh.Bones.Add({TEXT("Lower"),INDEX_NONE,FTransform::Identity});
	Mesh.Bones.Add({TEXT("Upper"),0,FTransform(FVector(0,0,10))});
	for (int32 Ring = 0; Ring < 3; ++Ring)
	{
		for (int32 Column = 0; Column < 5; ++Column)
		{
			const double Angle = HALF_PI * (Column % 4);
			const FVector Side(FMath::Cos(Angle),FMath::Sin(Angle),0);
			FAcRuntimeSkinnedVertex Vertex = Ring == 0 ? AcSeamTestVertex(Side * 5,0,1.0f)
				: Ring == 1 ? AcSeamTestVertex(Side * 5 + FVector(0,0,10),0,0.5f,1) : AcSeamTestVertex(Side * 5 + FVector(0,0,20),1,1.0f);
			Vertex.TangentZ = FVector3f(Side);
			Vertex.UV = FVector2f(Column / 4.0f,Ring / 2.0f);
			Mesh.Vertices.Add(Vertex);
		}
	}
	for (int32 Ring = 0; Ring < 2; ++Ring)
	{
		for (int32 Column = 0; Column < 4; ++Column)
		{
			const uint32 A = Ring * 5 + Column, B = A + 1, C = A + 6, D = A + 5;
			Mesh.Indices.Append({A,B,C, A,C,D});
		}
	}
	Mesh.Sections = {{0,0,24,0,0},{0,24,24,1,1}};
	FAcCreaturePilotSplit Split;
	FString Error;
	if (!TestTrue(TEXT("split"),AcCreaturePilotSeams::Split(Mesh,{Mesh},{0,1},Split,Error))) { return false; }
	TestEqual(TEXT("each band gains a four-triangle cap"),Split.Render.Indices.Num(),Mesh.Indices.Num() + 24);
	TestEqual(TEXT("a coarser level is capped the same"),Split.Coarser[0].Indices.Num(),Split.Render.Indices.Num());
	// The caps' vertices follow every split one, so each level's cap start sorts its caps from its authored triangles.
	if (TestEqual(TEXT("a cap start per level"),Split.CapStarts.Num(),2))
	{
		int32 Caps = 0, Authored = 0;
		for (int32 First = 0; First < Split.Render.Indices.Num(); First += 3)
		{
			const uint32 Largest = FMath::Max3(Split.Render.Indices[First],Split.Render.Indices[First + 1],Split.Render.Indices[First + 2]);
			const uint32 Smallest = FMath::Min3(Split.Render.Indices[First],Split.Render.Indices[First + 1],Split.Render.Indices[First + 2]);
			if (Largest >= static_cast<uint32>(Split.CapStarts[0])) { ++Caps; TestTrue(TEXT("a cap uses cap vertices only"),Smallest >= static_cast<uint32>(Split.CapStarts[0])); }
			else { ++Authored; }
		}
		TestEqual(TEXT("the authored triangles are those below the cap start"),Authored * 3,Mesh.Indices.Num());
		TestEqual(TEXT("and the caps from it on"),Caps * 3,24);
	}
	TestTrue(TEXT("each section keeps its triangles and gains its own band's cap"),
		Split.Render.Sections[0].FirstIndex == 0 && Split.Render.Sections[0].IndexCount == 36
		&& Split.Render.Sections[1].FirstIndex == 36 && Split.Render.Sections[1].IndexCount == 36);

	const TArray<FTransform> Reference = AcSeamTestReference(Split.Render);
	const TArray<FTransform> Pose = {FTransform::Identity, FTransform(FVector(0,0,10))};
	const TArray<int32> BoneParts = {0,1};
	TArray<FTransform> Rendered;
	AcCreaturePilotSeams::PoseRender(Pose,{},BoneParts,Split.Ghosts,Rendered);
	for (int32 Vertex = Mesh.Vertices.Num(); Vertex < Split.Render.Vertices.Num(); ++Vertex)
	{
		if (FMath::Abs(Split.Render.Vertices[Vertex].TangentZ.Z) < 0.5f) { continue; }
		TestTrue(TEXT("while the joint holds, the caps meet inside the body"),
			FMath::IsNearlyEqual(AcSeamTestSkin(Split.Render,Reference,Rendered,Vertex).Z,10.0,0.001));
	}
	// The upper band carried away: each band is closed but for the tube's own open ends, and wound consistently.
	const FTransform Away(FVector(0,0,30));
	TArray<FTransform> Moved = Pose;
	Moved[1] = Moved[1] * Away;
	AcCreaturePilotSeams::PoseRender(Moved,AcSeamTestMotion(Pose,{FTransform::Identity,Away}),BoneParts,Split.Ghosts,Rendered);
	TMap<FIntVector,int32> WeldOfKey;
	TArray<int32> Weld;
	TArray<double> Height;
	for (int32 Vertex = 0; Vertex < Split.Render.Vertices.Num(); ++Vertex)
	{
		const FVector Skinned = AcSeamTestSkin(Split.Render,Reference,Rendered,Vertex);
		const int32 Next = WeldOfKey.Num();
		Weld.Add(WeldOfKey.FindOrAdd(FIntVector(FMath::RoundToInt(Skinned.X * 100),FMath::RoundToInt(Skinned.Y * 100),
			FMath::RoundToInt(Skinned.Z * 100)),Next));
		Height.Add(Skinned.Z);
		const float Facing = Split.Render.Vertices[Vertex].TangentZ.Z;
		if (Vertex >= Mesh.Vertices.Num() && FMath::Abs(Facing) > 0.5f)
		{
			TestTrue(TEXT("a cap faces out of its own band"),Skinned.Z < 25.0 ? Facing > 0.99f : Facing < -0.99f);
		}
	}
	TMap<FIntPoint,int32> Directed, Undirected;
	for (int32 Corner = 0; Corner < Split.Render.Indices.Num(); ++Corner)
	{
		const int32 Start = Weld[Split.Render.Indices[Corner]], End = Weld[Split.Render.Indices[Corner - Corner % 3 + (Corner + 1) % 3]];
		++Directed.FindOrAdd(FIntPoint(Start,End));
		++Undirected.FindOrAdd(FIntPoint(FMath::Min(Start,End),FMath::Max(Start,End)));
	}
	for (const TPair<FIntPoint,int32>& Edge : Directed)
	{
		TestEqual(TEXT("no edge runs the same way twice"),Edge.Value,1);
	}
	int32 Open = 0;
	for (const TPair<FIntPoint,int32>& Edge : Undirected)
	{
		if (Edge.Value != 1) { continue; }
		++Open;
		const int32 Start = Weld.IndexOfByKey(Edge.Key.X), End = Weld.IndexOfByKey(Edge.Key.Y);
		TestTrue(TEXT("only the tube's own ends stay open"),
			FMath::IsNearlyEqual(Height[Start],Height[End],0.001) && (FMath::IsNearlyZero(Height[Start],0.001) || FMath::IsNearlyEqual(Height[Start],50.0,0.001)));
	}
	TestEqual(TEXT("the two authored ends, four edges each"),Open,8);
	return true;
}
#endif
