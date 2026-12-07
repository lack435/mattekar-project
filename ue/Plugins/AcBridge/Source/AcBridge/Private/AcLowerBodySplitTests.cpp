#include "AcLowerBodySplit.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"

/** A flat rig (every part under Root) with each part at its height (cm) in the rest pose. */
static FReferenceSkeleton MakeFlatRig(TConstArrayView<double> PartHeights)
{
	FReferenceSkeleton Rig;
	{
		FReferenceSkeletonModifier Modifier(Rig, nullptr);
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
		for (int32 Part = 0; Part < PartHeights.Num(); ++Part)
		{
			const FName Name(*FString::Printf(TEXT("Part%02d"), Part));
			Modifier.Add(FMeshBoneInfo(Name, Name.ToString(), 0), FTransform(FVector(0.0, 0.0, PartHeights[Part])));
		}
	}
	return Rig;
}

struct FTestPose
{
	TArray<FTransform> Bones;
	FTransform* Find(int32 Bone) { return Bones.IsValidIndex(Bone) ? &Bones[Bone] : nullptr; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLowerBodySplitTest, "Mattekar.Mirror.LowerBodySplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLowerBodySplitTest::RunTest(const FString&)
{
	// A drudge's part tree: the pelvis (0) carries the torso (1: arms 2-4 and 5-7, head 14) and two legs (8-10, 15 and
	// 11-13, 16), its feet on the ground.
	const TArray<int32> Drudge = {-1, 0, 1, 2, 3, 1, 5, 6, 0, 8, 9, 0, 11, 12, 1, 10, 13};
	const TArray<double> DrudgeHeights = {90, 120, 140, 110, 80, 140, 110, 80, 85, 50, 15, 85, 50, 15, 160, 2, 2};
	FAcLowerBodySplit Split;
	FString Reason;
	if (!TestTrue(TEXT("A biped splits"), FAcLowerBodySplit::Build(MakeFlatRig(DrudgeHeights), Drudge, Split, Reason)))
	{
		AddError(Reason);
		return false;
	}
	TestEqual(TEXT("The pelvis is the root part"), Split.PelvisBone, 1);
	for (const int32 Part : {8, 9, 10, 15, 11, 12, 13, 16})
	{
		TestTrue(FString::Printf(TEXT("Part %d is a leg"), Part), Split.Roles[Part + 1] == EAcLowerBodyRole::Lower);
	}
	for (const int32 Part : {1, 2, 4, 7, 14})
	{
		TestTrue(FString::Printf(TEXT("Part %d is upper body"), Part), Split.Roles[Part + 1] == EAcLowerBodyRole::Upper);
	}
	TestTrue(TEXT("Root is untouched"), Split.Roles[0] == EAcLowerBodyRole::None);

	// A four-legged body and a body with no legs reaching the ground keep the whole-body action.
	FAcLowerBodySplit Other;
	TestFalse(TEXT("A quadruped does not split"), FAcLowerBodySplit::Build(MakeFlatRig({60, 30, 2, 30, 2, 30, 2, 30, 2, 70}),
		{-1, 0, 1, 0, 3, 0, 5, 0, 7, 0}, Other, Reason));
	TestFalse(TEXT("A flier does not split"), FAcLowerBodySplit::Build(MakeFlatRig({200, 220, 190, 190, 205}),
		{-1, 0, 0, 0, 0}, Other, Reason));

	// The action has the pelvis 20 cm forward (a lunge) and an arm up; the walk has a leg stepping and the pelvis home.
	FTestPose Action;
	Action.Bones.Init(FTransform::Identity, Split.Roles.Num());
	Action.Bones[1] = FTransform(FVector(20.0, 0.0, 90.0));
	Action.Bones[2] = FTransform(FVector(20.0, 0.0, 120.0)); // the torso, 30 cm above the pelvis
	Action.Bones[9] = FTransform(FVector(20.0, 0.0, 85.0));  // a leg as the action has it
	TArray<FTransform> Walk;
	Walk.Init(FTransform::Identity, Split.Roles.Num());
	Walk[1] = FTransform(FVector(0.0, 0.0, 90.0));
	Walk[9] = FTransform(FVector(10.0, 5.0, 85.0));
	FTestPose Faded = Action;
	Split.Apply(Faded, Walk, 0.0f);
	TestTrue(TEXT("At no weight the action is untouched"), Faded.Bones[9].Equals(Action.Bones[9]));
	Split.Apply(Action, Walk, 1.0f);
	TestTrue(TEXT("The legs take the walk"), Action.Bones[9].GetLocation().Equals(FVector(10.0, 5.0, 85.0), 0.01));
	TestTrue(TEXT("The pelvis goes halfway"), Action.Bones[1].GetLocation().Equals(FVector(10.0, 0.0, 90.0), 0.01));
	TestTrue(TEXT("The torso rides the pelvis"), Action.Bones[2].GetLocation().Equals(FVector(10.0, 0.0, 120.0), 0.01));
	return true;
}

#endif
