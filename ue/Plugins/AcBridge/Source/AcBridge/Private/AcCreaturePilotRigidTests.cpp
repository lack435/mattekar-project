#include "AcCreaturePilotBoneMap.h"
#include "AcCreaturePilotFit.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotRigidTest,
	"AcBridge.CreaturePilot.RigidBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreaturePilotRigidTest::RunTest(const FString& Parameters)
{
	// A three-part Local rig (body, head, leg) and an authored rig built facing the other way at
	// twice the size: the alignment must recover yaw 180, scale 0.5 and the offset exactly.
	const TArray<FTransform> Bind = {FTransform(FVector(0,0,50)), FTransform(FVector(0,30,50)), FTransform(FVector(0,0,25))};
	FAcRuntimeSkeletalMeshData Data;
	Data.Bones.Add({TEXT("Body"),-1,FTransform(FVector(0,0,100))});
	Data.Bones.Add({TEXT("Head"),0,FTransform(FVector(0,-60,0))});
	Data.Bones.Add({TEXT("Leg"),0,FTransform(FVector(0,0,-50))});
	Data.Bones.Add({TEXT("Foot"),2,FTransform(FVector(0,0,-40))});
	const FString Json = TEXT(R"({"format":"mattekar-authored-creature-bones-1","local_parts":3,"bones":{"Body":0,"Head":1,"Leg":2,"Foot":2}})");
	FAcCreaturePilotBoneMap Map;
	FString Error;
	if (!TestTrue(TEXT("bone map reads"),AcReadCreaturePilotBoneMap(Json,Data.Bones,Map,Error))) { return false; }
	TestTrue(TEXT("parts per bone"),Map.PartOfBone == TArray<int32>({0,1,2,2}));
	for (const FString& Invalid : {Json.Replace(TEXT("\"Foot\":2"),TEXT("\"Foot\":3")),
		Json.Replace(TEXT(",\"Foot\":2"),TEXT("")), Json.Replace(TEXT("\"local_parts\":3"),TEXT("\"local_parts\":0")),
		Json.Replace(TEXT("bones-1"),TEXT("bones-0"))})
	{
		TestFalse(TEXT("invalid bone map rejected"),AcReadCreaturePilotBoneMap(Invalid,Data.Bones,Map,Error));
	}
	TestFalse(TEXT("bones-1 keeps the detach on"),Map.bKeepPartsAttached);
	// bones-2 says whether the parts stay attached (the Tusker's punch only stretches its elbows apart).
	const FString Attached = Json.Replace(TEXT("bones-1\","),TEXT("bones-2\",\"keep_parts_attached\":true,"));
	if (TestTrue(TEXT("bones-2 reads"),AcReadCreaturePilotBoneMap(Attached,Data.Bones,Map,Error)))
	{
		TestTrue(TEXT("bones-2 keeps the parts attached"),Map.bKeepPartsAttached);
	}
	for (const FString& Invalid : {Attached.Replace(TEXT("\"keep_parts_attached\":true,"),TEXT("")),
		Attached.Replace(TEXT("true"),TEXT("1")), Attached.Replace(TEXT("bones-2"),TEXT("bones-1"))})
	{
		TestFalse(TEXT("invalid bones-2 map rejected"),AcReadCreaturePilotBoneMap(Invalid,Data.Bones,Map,Error));
	}
	TestTrue(TEXT("bones-2 shares no twist"),Map.TwistShareOfBone.IsEmpty());
	// bones-3 names the bones that share their child's twist (the Tusker's forearms share the hand's turn).
	const FString Shared = Attached.Replace(TEXT("bones-2\","),TEXT("bones-3\",\"twist_shares\":{\"Leg\":0.5},"));
	if (TestTrue(TEXT("bones-3 reads"),AcReadCreaturePilotBoneMap(Shared,Data.Bones,Map,Error)))
	{
		TestTrue(TEXT("bones-3 shares by bone"),Map.TwistShareOfBone == TArray<double>({0.0,0.0,0.5,0.0}));
	}
	for (const FString& Invalid : {Shared.Replace(TEXT("\"twist_shares\":{\"Leg\":0.5},"),TEXT("")),
		Shared.Replace(TEXT("0.5"),TEXT("0")), Shared.Replace(TEXT("0.5"),TEXT("1.5")), Shared.Replace(TEXT("0.5"),TEXT("\"0.5\"")),
		Shared.Replace(TEXT("\"Leg\":0.5"),TEXT("\"Tail\":0.5")), Shared.Replace(TEXT("bones-3"),TEXT("bones-2"))})
	{
		TestFalse(TEXT("invalid bones-3 map rejected"),AcReadCreaturePilotBoneMap(Invalid,Data.Bones,Map,Error));
	}
	if (!TestTrue(TEXT("bones-1 rereads"),AcReadCreaturePilotBoneMap(Json,Data.Bones,Map,Error))) { return false; }

	FAcCreaturePilotFit Fit;
	if (!TestTrue(TEXT("rigid calibration"),Fit.InitializeRigid(Data,Bind,Map.PartOfBone,Error))) { return false; }
	TArray<FTransform> Pose;
	if (!TestTrue(TEXT("rest solve"),Fit.Solve(Bind,Pose,Error))) { return false; }
	TestTrue(TEXT("root on the body pivot"),Pose[0].GetTranslation().Equals(FVector(0,0,50),0.001));
	TestTrue(TEXT("head joint on the head pivot (yaw 180, half size)"),Pose[1].GetTranslation().Equals(FVector(0,30,50),0.001));
	TestTrue(TEXT("foot keeps its authored offset at half size"),Pose[3].GetTranslation().Equals(FVector(0,0,5),0.001));
	TestTrue(TEXT("bones draw at the fitted scale"),Pose[3].GetScale3D().Equals(FVector(0.5),0.0001));

	TArray<FTransform> Moved = Bind;
	Moved[0].AddToTranslation(FVector(5,0,0));
	Moved[2].SetRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(90.0)));
	// The leg part also drops 4 cm on its own, as retail limbs unfold away from the body (a drop near a third of
	// the rig's size would be a part thrown loose: AcCreaturePilotSeamsTests).
	Moved[2].AddToTranslation(FVector(5,0,-4));
	if (!TestTrue(TEXT("moved solve"),Fit.Solve(Moved,Pose,Error))) { return false; }
	TestTrue(TEXT("root follows its part"),Pose[0].GetTranslation().Equals(FVector(5,0,50),0.001));
	TestTrue(TEXT("leg joint goes halfway to its own part"),Pose[2].GetTranslation().Equals(FVector(5,0,23),0.001));
	TestEqual(TEXT("foot swings about the leg joint"),FVector::Distance(Pose[3].GetTranslation(),Pose[2].GetTranslation()),20.0,0.001);
	TestEqual(TEXT("foot swung level with the joint"),Pose[3].GetTranslation().Z,23.0,0.001);
	TestTrue(TEXT("foot takes its part's rotation"),Pose[3].GetRotation().Equals(Moved[2].GetRotation()*FQuat(FVector::UpVector,PI),0.0001));

	// A part turning about its own pivot carries an off-pivot authored joint away from where the
	// parent holds it; the joint splits that separation instead of stretching one side.
	const TArray<FTransform> OffsetBind = {FTransform(FVector(0,0,50)), FTransform(FVector(0,30,50)), FTransform(FVector(4,0,20))};
	FAcCreaturePilotFit OffsetFit;
	if (!TestTrue(TEXT("offset calibration"),OffsetFit.InitializeRigid(Data,OffsetBind,Map.PartOfBone,Error))) { return false; }
	TArray<FTransform> OffsetRest, Turned = OffsetBind;
	Turned[2].SetRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(60.0)));
	if (!TestTrue(TEXT("offset rest solve"),OffsetFit.Solve(OffsetBind,OffsetRest,Error)) ||
		!TestTrue(TEXT("turned solve"),OffsetFit.Solve(Turned,Pose,Error))) { return false; }
	TestTrue(TEXT("authored leg joint is off its pivot"),!OffsetRest[2].GetTranslation().Equals(OffsetBind[2].GetTranslation(),0.5));
	const FVector Ridden = Turned[2].TransformPosition(OffsetBind[2].InverseTransformPosition(OffsetRest[2].GetTranslation()));
	TestTrue(TEXT("turning in place moves the joint halfway"),
		Pose[2].GetTranslation().Equals(0.5 * (OffsetRest[2].GetTranslation() + Ridden),0.001));

	// A split seam (#4343): no vertex blends the head with the body, so when retail moves the head
	// part away on its own (the Olthoi fidget moves a scythe blade to the other forearm) the head
	// bone rides it exactly instead of stopping halfway. The leg shares a vertex with the body and
	// keeps the halfway split.
	FAcRuntimeSkeletalMeshData Skinned = Data;
	FAcRuntimeSkinnedVertex OnBody, OnHead, BodyAndLeg;
	OnHead.BoneIndex = 1;
	BodyAndLeg.BoneIndex = 2;
	BodyAndLeg.AdditionalBoneIndices[0] = 0;
	BodyAndLeg.BoneWeights[0] = 0.5f;
	BodyAndLeg.BoneWeights[1] = 0.5f;
	Skinned.Vertices = {OnBody, OnHead, BodyAndLeg};
	FAcCreaturePilotFit SeamFit;
	if (!TestTrue(TEXT("seam calibration"),SeamFit.InitializeRigid(Skinned,Bind,Map.PartOfBone,Error))) { return false; }
	TArray<FTransform> Traded = Moved;
	Traded[1].AddToTranslation(FVector(0,0,10));
	if (!TestTrue(TEXT("seam rest solve"),SeamFit.Solve(Bind,Pose,Error))) { return false; }
	TestTrue(TEXT("a split seam still rests on its pivot"),Pose[1].GetTranslation().Equals(FVector(0,30,50),0.001));
	if (!TestTrue(TEXT("traded solve"),SeamFit.Solve(Traded,Pose,Error))) { return false; }
	TestTrue(TEXT("a split seam rides its own part"),Pose[1].GetTranslation().Equals(FVector(0,30,60),0.001));
	TestTrue(TEXT("a blended joint still goes halfway"),Pose[2].GetTranslation().Equals(FVector(5,0,23),0.001));

	// A twist share (bones-3): a level forearm and its hand, on two parts. When retail turns the hand about the
	// forearm, the forearm takes the named share of that turn about its own axis; the hand keeps its full rotation
	// and both joints stay put. A swing of the hand is not twist and stays at the wrist.
	FAcRuntimeSkeletalMeshData Arm;
	Arm.Bones.Add({TEXT("ForeArm"),-1,FTransform(FVector(0,0,100))});
	Arm.Bones.Add({TEXT("Hand"),0,FTransform(FVector(40,0,0))});
	Arm.Bones.Add({TEXT("Fingers"),1,FTransform(FVector(10,0,0))});
	const TArray<FTransform> ArmBind = {FTransform(FVector(0,0,50)), FTransform(FVector(20,0,50))};
	FAcCreaturePilotFit ArmFit;
	if (!TestTrue(TEXT("arm calibration"),ArmFit.InitializeRigid(Arm,ArmBind,TArray<int32>({0,1,1}),Error)) ||
		!TestTrue(TEXT("forearm shares half the hand's twist"),ArmFit.ShareTwist(TArray<double>({0.5,0.0,0.0}),Error))) { return false; }
	TArray<FTransform> Twisted = ArmBind;
	Twisted[1].SetRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(90.0)));
	if (!TestTrue(TEXT("twisted solve"),ArmFit.Solve(Twisted,Pose,Error))) { return false; }
	TestTrue(TEXT("the forearm turns half the twist"),Pose[0].GetRotation().Equals(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(45.0)),0.0001));
	TestTrue(TEXT("the hand keeps its part's rotation"),Pose[1].GetRotation().Equals(Twisted[1].GetRotation(),0.0001));
	TestTrue(TEXT("the wrist stays on its pivot"),Pose[1].GetTranslation().Equals(FVector(20,0,50),0.001));
	TArray<FTransform> Swung = ArmBind;
	Swung[1].SetRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(60.0)));
	if (!TestTrue(TEXT("swung solve"),ArmFit.Solve(Swung,Pose,Error))) { return false; }
	TestTrue(TEXT("a swing leaves the forearm alone"),Pose[0].GetRotation().Equals(FQuat::Identity,0.0001));
	TestFalse(TEXT("a bone with no child on another part shares no twist"),ArmFit.ShareTwist(TArray<double>({0.0,0.5,0.0}),Error));
	TestFalse(TEXT("a bone with two children on other parts shares no twist"),Fit.ShareTwist(TArray<double>({0.5,0.0,0.0,0.0}),Error));

	int32 Side = 0, Bone = 0;
	FQuat PartFromBone;
	TestFalse(TEXT("a rigid creature without hand bones has no hands"),Fit.HandBasis(2,Side,Bone,PartFromBone));
	FAcCreaturePilotHandMeasure Hands[2];
	double SpreadError = 0;
	TestTrue(TEXT("its rest solves"),Fit.Solve(Bind,Pose,Error));
	TestFalse(TEXT("nor hands to measure"),Fit.MeasureHands(Bind,Pose,Hands,SpreadError));

	// A rigid creature that holds things (an armed Lugian) names its hands as a humanoid does: the hand bone
	// stands in for its Local part when an item is seated, and its fist is measured where the mesh draws it.
	// Authored at twice the size, so the fist is measured through the skinning reference, not the placed rest.
	FAcRuntimeSkeletalMeshData Armed;
	Armed.Bones.Add({TEXT("Body"),-1,FTransform(FVector(0,0,100))});
	Armed.Bones.Add({TEXT("LeftHand"),0,FTransform(FVector(30,0,0))});
	Armed.Bones.Add({TEXT("RightHand"),0,FTransform(FVector(-30,0,0))});
	FAcRuntimeSkinnedVertex LeftFist, RightFist;
	LeftFist.BoneIndex = 1;
	LeftFist.Position = FVector3f(40,0,100);
	RightFist.BoneIndex = 2;
	RightFist.Position = FVector3f(-40,0,100);
	Armed.Vertices = {LeftFist, RightFist};
	const TArray<FTransform> ArmedBind = {FTransform(FVector(0,0,50)), FTransform(FVector(15,0,50)), FTransform(FVector(-15,0,50))};
	FAcCreaturePilotFit ArmedFit;
	if (!TestTrue(TEXT("armed calibration"),ArmedFit.InitializeRigid(Armed,ArmedBind,TArray<int32>({0,1,2}),Error))) { return false; }
	if (TestTrue(TEXT("the right hand part is a hand"),ArmedFit.HandBasis(2,Side,Bone,PartFromBone)))
	{
		TestEqual(TEXT("on the right side"),Side,1);
		TestEqual(TEXT("as the RightHand bone"),Bone,2);
		TestTrue(TEXT("whose rotation is its part's"),PartFromBone.Equals(FQuat::Identity,0.0001));
	}
	TestFalse(TEXT("the body part is not a hand"),ArmedFit.HandBasis(0,Side,Bone,PartFromBone));
	TArray<FTransform> HandTurned = ArmedBind;
	HandTurned[2].SetRotation(FQuat(FVector::UpVector,FMath::DegreesToRadians(90.0)));
	if (!TestTrue(TEXT("armed solve"),ArmedFit.Solve(HandTurned,Pose,Error))) { return false; }
	if (TestTrue(TEXT("a rigid creature's hands measure"),ArmedFit.MeasureHands(HandTurned,Pose,Hands,SpreadError)))
	{
		TestTrue(TEXT("both fists found"),Hands[0].bHaveFist && Hands[1].bHaveFist);
		TestTrue(TEXT("the left fist at half size"),Hands[0].FistCentre.Equals(FVector(20,0,50),0.001));
		TestTrue(TEXT("the right fist turned with its hand"),Hands[1].FistCentre.Equals(FVector(-15,-5,50),0.001));
		TestEqual(TEXT("the hands keep retail's spread"),SpreadError,0.0,0.001);
	}
	TestFalse(TEXT("a part outside the Local rig is refused"),Fit.InitializeRigid(Data,TArray<FTransform>(Bind.GetData(),2),Map.PartOfBone,Error));
	TestFalse(TEXT("one mapped part cannot be aligned"),Fit.InitializeRigid(Data,Bind,TArray<int32>({0,0,0,0}),Error));
	FAcRuntimeSkeletalMeshData Column = Data;
	Column.Bones[1].Pose = FTransform(FVector(0,0,20));
	const TArray<FTransform> ColumnBind = {FTransform(FVector(0,0,50)), FTransform(FVector(0,0,60)), FTransform(FVector(0,0,25))};
	TestFalse(TEXT("anchors on one vertical line give no facing"),Fit.InitializeRigid(Column,ColumnBind,Map.PartOfBone,Error));
	return true;
}
#endif
