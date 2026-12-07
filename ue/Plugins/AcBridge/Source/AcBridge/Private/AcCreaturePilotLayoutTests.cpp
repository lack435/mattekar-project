#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotTestRig.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotLayoutTest,
	"AcBridge.CreaturePilot.HumanoidLayout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using FPilotLayoutRole = FAcCreaturePilotLayout::ERole;
using AcCreaturePilotTestRig::InLayout;

bool FAcCreaturePilotLayoutTest::RunTest(const FString& Parameters)
{
	const TArray<FTransform> Roles = AcCreaturePilotTestRig::RolePose();
	const FAcCreaturePilotLayout& Drudge = FAcCreaturePilotLayout::Drudge();
	const FAcCreaturePilotLayout& Human = FAcCreaturePilotLayout::Human();
	TestTrue(TEXT("Drudge order detected"),FAcCreaturePilotLayout::Detect(InLayout(Roles,Drudge)) == &Drudge);
	TestTrue(TEXT("human order detected"),FAcCreaturePilotLayout::Detect(InLayout(Roles,Human)) == &Human);
	TArray<FTransform> Swapped = InLayout(Roles,Human);
	Swapped.Swap(Human.Parts[FPilotLayoutRole::Head],Human.Parts[FPilotLayoutRole::LeftFoot]);
	TestNull(TEXT("a body with no head on top is refused"),FAcCreaturePilotLayout::Detect(Swapped));
	TArray<FTransform> Mirrored = InLayout(Roles,Drudge);
	for (FTransform& Part : Mirrored) { Part.SetTranslation(Part.GetTranslation()*FVector(-1,1,1)); }
	TestNull(TEXT("left and right swapped is refused"),FAcCreaturePilotLayout::Detect(Mirrored));
	TestNull(TEXT("a non-17-part rig is refused"),FAcCreaturePilotLayout::Detect(TArray<FTransform>(Roles.GetData(),16)));

	// The same body bound through either order fits identically: the fitter reads every part
	// through the layout, never by a Drudge index.
	const FAcRuntimeSkeletalMeshData Data = AcCreaturePilotTestRig::Mesh(Roles);
	FString Error;
	FAcCreaturePilotFit DrudgeFit, HumanFit;
	if (!TestTrue(TEXT("Drudge-order calibration"),DrudgeFit.Initialize(Data,InLayout(Roles,Drudge),Error,Drudge)) ||
		!TestTrue(TEXT("human-order calibration"),HumanFit.Initialize(Data,InLayout(Roles,Human),Error,Human)))
	{ return false; }
	TArray<FTransform> Moved = Roles;
	Moved[FPilotLayoutRole::Head].AddToTranslation(FVector(0,-12,-6));
	Moved[FPilotLayoutRole::RightHand].AddToTranslation(FVector(4,-15,10));
	Moved[FPilotLayoutRole::LeftFoot].AddToTranslation(FVector(0,-10,4));
	Moved[FPilotLayoutRole::Pelvis].SetRotation(FQuat(FVector::UpVector,FMath::DegreesToRadians(20.0)));
	TArray<FTransform> FromDrudge, FromHuman;
	if (!TestTrue(TEXT("Drudge-order solve"),DrudgeFit.Solve(InLayout(Moved,Drudge),FromDrudge,Error)) ||
		!TestTrue(TEXT("human-order solve"),HumanFit.Solve(InLayout(Moved,Human),FromHuman,Error)))
	{ return false; }
	for (int32 Bone = 0; Bone < FromDrudge.Num(); ++Bone)
	{ TestTrue(FString::Printf(TEXT("same fit for bone %d"),Bone),FromDrudge[Bone].Equals(FromHuman[Bone],0.0001)); }
	int32 Side = 0, Bone = 0;
	FQuat PartFromBone;
	TestTrue(TEXT("human right hand is part 15"),HumanFit.HandBasis(15,Side,Bone,PartFromBone) && Side == 1);
	TestFalse(TEXT("human part 7 is a foot, not a hand"),HumanFit.HandBasis(7,Side,Bone,PartFromBone));
	return true;
}
#endif
