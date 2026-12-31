#include "AcGarmentSeams.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCreaturePilotSeams.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

/** Where Mesh's vertex lands skinned by ComponentPose against ComponentRest (both by mesh bone). */
static FVector AcSkinGarmentVertex(const FAcRuntimeSkinnedVertex& Vertex, TConstArrayView<FTransform> ComponentRest,
	TConstArrayView<FTransform> ComponentPose)
{
	FVector Skinned = FVector::ZeroVector;
	for (int32 Slot = 0; Slot < 4; ++Slot)
	{
		if (Vertex.BoneWeights[Slot] > 0.0f)
		{
			const int32 Bone = Vertex.InfluenceBone(Slot);
			Skinned += Vertex.BoneWeights[Slot] *
				ComponentPose[Bone].TransformPosition(ComponentRest[Bone].InverseTransformPosition(FVector(Vertex.Position)));
		}
	}
	return Skinned;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGarmentSeamsTest, "AcBridge.WornGarments.Seams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcGarmentSeamsTest::RunTest(const FString& Parameters)
{
	// A flat outfit rig (#4520): a chest part at the origin and a head part 10 cm above it, and a garment strip that blends
	// from one to the other across their joint.
	FAcRuntimeSkeletalMeshData Outfit;
	Outfit.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
	Outfit.Bones.Add({TEXT("Part00"), 0, FTransform::Identity});
	Outfit.Bones.Add({TEXT("Part01"), 0, FTransform(FVector(0, 0, 10))});
	const float HeadWeights[] = {0.0f, 0.3f, 0.7f, 1.0f};
	const float Heights[] = {0.0f, 4.0f, 6.0f, 10.0f};
	for (int32 Row = 0; Row < 4; ++Row)
	{
		for (int32 Column = 0; Column < 2; ++Column)
		{
			FAcRuntimeSkinnedVertex& Vertex = Outfit.Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector3f(float(Column), 0.0f, Heights[Row]);
			Vertex.BoneIndex = HeadWeights[Row] > 0.5f ? 2 : 1;
			Vertex.AdditionalBoneIndices[0] = HeadWeights[Row] > 0.5f ? 1 : 2;
			Vertex.BoneWeights[0] = FMath::Max(HeadWeights[Row], 1.0f - HeadWeights[Row]);
			Vertex.BoneWeights[1] = 1.0f - Vertex.BoneWeights[0];
		}
	}
	for (uint32 Row = 0; Row < 3; ++Row)
	{
		const uint32 Base = Row * 2;
		Outfit.Indices.Append({Base, Base + 1, Base + 2, Base + 1, Base + 3, Base + 2});
	}
	Outfit.Sections.Add({0, 0, uint32(Outfit.Indices.Num()), 0, 0});

	FAcCreaturePilotSplit Split;
	FString Error;
	const TArray<int32> GroupOfBone = {0, 1, 2};
	if (!TestTrue(TEXT("the outfit splits"), AcCreaturePilotSeams::Split(Outfit, {}, GroupOfBone, Split, Error, false)) ||
		!TestTrue(TEXT("the blended rows need ghosts"), Split.bSplit && !Split.Ghosts.IsEmpty()))
	{
		return false;
	}
	TestEqual(TEXT("an open cut adds no cap"), Split.Render.Indices.Num(), Outfit.Indices.Num());
	const TSharedPtr<const FAcGarmentSeams> Seams = FAcGarmentSeams::Build(Outfit, Split);
	if (!TestTrue(TEXT("the garment has one joint"), Seams.IsValid() && Seams->Joints.Num() == 1))
	{
		return false;
	}
	TestTrue(TEXT("the joint sits where the garment blends"), Seams->Joints[0].Anchor.Equals(FVector(0.5, 0, 5), 0.001));
	// A joint's cap carries what lies well off the joint: only the joint itself tells a hard turn from a part thrown loose.
	FAcGarmentHinge Cap;
	Cap.PelvisBone = 1;
	Cap.ThighBone = 2;
	Cap.JointShare = 0.5;
	Cap.Anchor = FVector(0, 9, 5);
	const TSharedPtr<const FAcGarmentSeams> Capped = FAcGarmentSeams::Build(Outfit, Split, MakeArrayView(&Cap, 1));
	TestTrue(TEXT("a cap's joint opens at its own pivot"), Capped.IsValid() && Capped->Joints.Num() == 1 &&
		Capped->Joints[0].Anchor.Equals(Cap.Anchor, 0.001));

	// Part counts read off the presented mesh skip its ghosts: retained parts and attachments index the rig's parts.
	USkeleton* Skeleton = nullptr;
	TStrongObjectPtr<USkeletalMesh> Mesh(FAcRuntimeSkeletalMesh::Build(Split.Render, Skeleton, Error));
	if (TestTrue(TEXT("the split outfit builds"), Mesh.IsValid()))
	{
		UAcGarmentSeamData* SeamData = NewObject<UAcGarmentSeamData>(Mesh.Get());
		SeamData->SetSeams(Seams);
		Mesh->AddAssetUserData(SeamData);
		TestEqual(TEXT("the rig's bones exclude the seam ghosts"), AcRigBoneCount(*Mesh), Outfit.Bones.Num());
	}

	TArray<FTransform> AuthoredRest = Seams->Reference;
	TArray<FTransform> RenderRest = AuthoredRest;
	for (int32 Bone = AuthoredRest.Num(); Bone < Split.Render.Bones.Num(); ++Bone)
	{
		RenderRest.Add(Split.Render.Bones[Bone].Pose);
	}
	auto PoseRender = [&](TConstArrayView<FTransform> Parts)
	{
		TArray<FTransform> Ghosts;
		Seams->Pose([&Parts](int32 Bone) { return Parts[Bone]; }, Ghosts);
		TArray<FTransform> Render(Parts);
		Render.Append(Ghosts);
		return Render;
	};

	// The head nods 10 deg about the joint: it holds, and every vertex lands where the uncut garment put it.
	const FVector Joint = Seams->Joints[0].Anchor;
	const FTransform Nod = FTransform(-Joint) * FTransform(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(10.0))) * FTransform(Joint);
	const TArray<FTransform> Nodding = {FTransform::Identity, FTransform::Identity, AuthoredRest[2] * Nod};
	const TArray<FTransform> NoddingRender = PoseRender(Nodding);
	double WorstHeld = 0.0;
	for (const FAcRuntimeSkinnedVertex& Vertex : Split.Render.Vertices)
	{
		const FAcRuntimeSkinnedVertex* Uncut = Outfit.Vertices.FindByPredicate(
			[&Vertex](const FAcRuntimeSkinnedVertex& Each) { return Each.Position.Equals(Vertex.Position, 0.0001f); });
		if (!TestNotNull(TEXT("each split vertex is an outfit vertex"), Uncut)) { return false; }
		WorstHeld = FMath::Max(WorstHeld, FVector::Distance(AcSkinGarmentVertex(Vertex, RenderRest, NoddingRender),
			AcSkinGarmentVertex(*Uncut, AuthoredRest, Nodding)));
	}
	TestTrue(TEXT("a held joint skins as the uncut garment"), WorstHeld < 0.001);

	// Retail throws the head a metre clear: each piece rides its own part, and no triangle stretches across the gap.
	const TArray<FTransform> Thrown = {FTransform::Identity, FTransform::Identity, AuthoredRest[2] * FTransform(FVector(0, 0, 100))};
	auto WorstStretch = [&]
	{
		const TArray<FTransform> Render = PoseRender(Thrown);
		double Worst = 0.0;
		for (int32 Index = 0; Index < Split.Render.Indices.Num(); ++Index)
		{
			const FAcRuntimeSkinnedVertex& From = Split.Render.Vertices[Split.Render.Indices[Index]];
			const FAcRuntimeSkinnedVertex& To = Split.Render.Vertices[Split.Render.Indices[Index - Index % 3 + (Index + 1) % 3]];
			const double Posed = FVector::Distance(AcSkinGarmentVertex(From, RenderRest, Render), AcSkinGarmentVertex(To, RenderRest, Render));
			Worst = FMath::Max(Worst, FMath::Abs(Posed - FVector3f::Distance(From.Position, To.Position)));
		}
		return Worst;
	};
	TestTrue(TEXT("an open joint stretches no garment triangle"), WorstStretch() < 0.001);

	// ac.CreaturePilot.Seams 0 keeps the joint closed: the garment stretches across the gap as it used to.
	IConsoleVariable* SeamsSwitch = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.CreaturePilot.Seams"));
	if (TestNotNull(TEXT("the seams switch exists"), SeamsSwitch))
	{
		const int32 Was = SeamsSwitch->GetInt();
		SeamsSwitch->Set(0, ECVF_SetByCode);
		TestTrue(TEXT("with the switch off the garment stretches"), WorstStretch() > 10.0);
		SeamsSwitch->Set(Was, ECVF_SetByCode);
	}
	return true;
}

// A plate 5 cm in front of a pelvis at the origin, hinged 10 cm above the hip joint of a thigh that hangs straight down.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGarmentHingeTest, "AcBridge.WornGarments.Hinge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcGarmentHingeTest::RunTest(const FString& Parameters)
{
	FAcGarmentHinge Hinge;
	Hinge.Shaft = FVector(0, 0, -40);
	Hinge.Anchor = FVector(0, 5, 10);
	Hinge.SlackDegrees = 20.0;
	Hinge.Gain = 1.0;
	const FTransform Rest(FVector(8, 0, 0));
	auto Lift = [&](const FQuat& Swing, const FTransform& Body)
	{
		const FTransform Thigh = FTransform(Swing) * Rest * Body;
		return Hinge.Pose(FTransform::Identity, Rest, Body, Thigh);
	};
	const FVector Hem(0, 5, -10);
	auto Forward = [](double Degrees) { return FQuat(FVector::XAxisVector, FMath::DegreesToRadians(Degrees)); };
	const FVector Still = Lift(FQuat::Identity, FTransform::Identity).TransformPosition(Hem);
	TestTrue(TEXT("a plate hangs still over a standing leg"), Still.Equals(Hem, 0.2));
	TestTrue(TEXT("a leg turned out does not move it"),
		Lift(FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(25.0)), FTransform::Identity).TransformPosition(Hem).Equals(Still, 0.001));
	TestTrue(TEXT("a leg swung back does not move it"), Lift(Forward(-30.0), FTransform::Identity).TransformPosition(Hem).Equals(Hem, 0.2));
	const FTransform Raised = Lift(Forward(60.0), FTransform::Identity);
	TestTrue(TEXT("a raised leg lifts its hem forward and up"), Raised.TransformPosition(Hem).Y > 15.0 && Raised.TransformPosition(Hem).Z > -8.0);
	TestTrue(TEXT("its hinge line stays at the belt"), Raised.TransformPosition(Hinge.Anchor).Equals(Hinge.Anchor, 0.001));
	const FTransform Body(FQuat(FVector::ZAxisVector, 1.0), FVector(30, -4, 90));
	TestTrue(TEXT("it rides the body wherever that goes"),
		Lift(Forward(60.0), Body).TransformPosition(Hem).Equals(Body.TransformPosition(Raised.TransformPosition(Hem)), 0.001));
	const FQuat Aside(FVector::YAxisVector, FMath::DegreesToRadians(-35.0));   // the thigh, at +X, spreads toward +X
	TestTrue(TEXT("a leg spread sideways does not move a plate without a spread"), Lift(Aside, FTransform::Identity).TransformPosition(Hem).Equals(Still, 0.2));
	Hinge.SpreadOutCm = 10.0;
	Hinge.SpreadGain = 1.0;
	const FVector Leaned = Lift(Aside, FTransform::Identity).TransformPosition(FVector(10, 5, -10));
	TestTrue(TEXT("with one its hem goes out with the leg"), Leaned.X > 19.0 && FMath::IsNearlyEqual(Leaned.Y, 5.0, 0.2));

	// Mail that hangs from the plate, over a leg raised for a second and then dropped at once.
	FAcGarmentSeams Skirt;
	Skirt.Reference = {FTransform::Identity, Rest};
	Hinge.PelvisBone = 0;
	Hinge.ThighBone = 1;
	Hinge.SpreadGain = 0.0;
	FAcGarmentHinge Mail = Hinge;
	Mail.Hangs = 0;
	Mail.Anchor = FVector(0, 5, -5);
	Mail.SwingHertz = 2.5;
	Mail.SwingDamping = 0.5;
	Mail.SwingLimitDegrees = 14.0;
	Skirt.Hinges = {Hinge, Mail};
	TArray<FAcGarmentHingeMotion> Motions;
	TArray<FTransform> Posed;
	const FVector MailHem(0, 5, -15);
	double Leg = 0.0;
	bool bMoving = false;
	auto Step = [&]()
	{
		const FTransform Thigh = FTransform(Forward(Leg)) * Rest;
		bMoving = Skirt.PoseHinges([&](int32 Bone) { return Bone == 1 ? Thigh : FTransform::Identity; }, 1.0 / 60.0, Motions, Posed);
		return Posed[1].TransformPosition(MailHem);
	};
	const FVector Hangs = Step();
	TestFalse(TEXT("a skirt at rest asks for no more poses"), bMoving);
	TestTrue(TEXT("mail starts in its plate's line"), Hangs.Equals(Posed[0].TransformPosition(MailHem), 0.001));
	Leg = 60.0;
	double Furthest = 0.0, Inward = 0.0, Jump = 0.0;
	FVector Was = Hangs;
	for (int32 Frame = 0; Frame < 60; ++Frame)
	{
		Was = Step();
		Furthest = FMath::Max(Furthest, FVector::Distance(Was, Posed[0].TransformPosition(MailHem)));
	}
	TestTrue(TEXT("mail thrown up swings on past its plate"), Furthest > 0.3);
	TestTrue(TEXT("and settles in its line"), Was.Equals(Posed[0].TransformPosition(MailHem), 0.05));
	Leg = 0.0;
	for (int32 Frame = 0; Frame < 90; ++Frame)
	{
		const FVector Now = Step();
		Jump = FMath::Max(Jump, FVector::Distance(Now, Was));
		Inward = FMath::Max(Inward, Posed[0].TransformPosition(MailHem).Z - 0.001 - Now.Z);
		Was = Now;
		TestTrue(TEXT("a falling skirt asks to be posed again"), bMoving || Frame > 5);
	}
	TestFalse(TEXT("a settled one does not"), bMoving);
	TestTrue(TEXT("a leg dropped at once lets the mail down over several frames"), Jump < 6.0);
	TestTrue(TEXT("never through its plate's line"), Inward <= 0.0);
	TestTrue(TEXT("back to where it hung"), Was.Equals(Hangs, 0.1));

	// Mail behind the split of two plates, one leg raised: it stays with the plate that is down.
	FAcGarmentHinge Other = Hinge;
	Other.ThighBone = 2;
	FAcGarmentHinge Middle = Hinge;
	Middle.BetweenA = 0;
	Middle.BetweenB = 1;
	Skirt.Reference = {FTransform::Identity, Rest, FTransform(FVector(-8, 0, 0))};
	Skirt.Hinges = {Hinge, Other, Middle};
	Motions.Reset();
	const FTransform Up = FTransform(Forward(60.0)) * Rest;
	Skirt.PoseHinges([&](int32 Bone) { return Bone == 1 ? Up : Skirt.Reference[Bone]; }, 1.0 / 60.0, Motions, Posed);
	TestTrue(TEXT("a raised plate leaves it behind"), Posed[0].TransformPosition(MailHem).Y > 15.0);
	// A knee's cap: half the bend, about the pivot, wherever the body goes.
	FAcGarmentHinge Cap;
	Cap.JointShare = 0.5;
	Cap.Anchor = FVector(0, 0, 50);
	const FTransform UpperRest(FVector(0, 0, 90)), LowerRest(FVector(0, 0, 50));
	const FTransform Bend = FTransform(-Cap.Anchor) * FTransform(Forward(100.0)) * FTransform(Cap.Anchor);
	const FVector Front(0, 10, 50);
	const FVector Halfway = Cap.Anchor + Forward(50.0).RotateVector(FVector(0, 10, 0));
	const FTransform Bent = Cap.PoseJoint(UpperRest, LowerRest, UpperRest * Body, LowerRest * Bend * Body);
	TestTrue(TEXT("a joint's cap turns half as far as the lower part"),
		(UpperRest.Inverse() * Bent).TransformPosition(Front).Equals(Body.TransformPosition(Halfway), 0.001));
	TestTrue(TEXT("and stays on its pivot"),
		(UpperRest.Inverse() * Bent).TransformPosition(Cap.Anchor).Equals(Body.TransformPosition(Cap.Anchor), 0.001));
	// A pauldron, between an arm (the upper part) and the chest: it swings up with the arm and takes only a share of its twist.
	FAcGarmentHinge Pauldron;
	Pauldron.JointShare = 0.001;
	Pauldron.JointTwistShare = 0.5;
	Pauldron.Shaft = FVector(0, 0, -40);
	const FQuat Raise(FVector::XAxisVector, FMath::DegreesToRadians(90.0));
	const FQuat Roll(FVector::ZAxisVector, FMath::DegreesToRadians(100.0));
	const FQuat Worn = Pauldron.PoseJoint(FTransform::Identity, FTransform::Identity, FTransform(Raise * Roll), FTransform::Identity).GetRotation();
	TestTrue(TEXT("a pauldron swings with its arm and turns over half as far"),
		Worn.AngularDistance(Raise * FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(50.0))) < 0.01);
	const FTransform Moved = Pauldron.PoseJoint(FTransform::Identity, FTransform::Identity, FTransform(Raise * Roll, FVector(0, 9, 3)),
		FTransform::Identity);
	TestTrue(TEXT("and goes where its arm's end of the joint goes"), Moved.GetTranslation().Equals(FVector(0, 9, 3), 0.001));
	Pauldron.JointLagShare = 1.0 / 3.0;
	TestTrue(TEXT("less its lag"), Pauldron.PoseJoint(FTransform::Identity, FTransform::Identity, FTransform(Raise * Roll, FVector(0, 9, 3)),
		FTransform::Identity).GetTranslation().Equals(FVector(0, 6, 2), 0.001));
	TestTrue(TEXT("mail between plates stays with the lower"), Posed[2].TransformPosition(MailHem).Equals(Posed[1].TransformPosition(MailHem), 0.001));
	return true;
}

#endif
