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

#endif
