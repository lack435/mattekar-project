#include "AcCreaturePilotGrip.h"
#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotComponent.h"
#include "AcObjectMirror.h"
#include "AcBridgeReader.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"

namespace AcCreaturePilotAttachmentTestPrivate
{
	// The same 28-bone synthetic independent rig the fit test uses, with the Local bind taken
	// from its rest pose (so the calibration is identity) and then rotated per part below.
	void BuildSyntheticRig(FAcRuntimeSkeletalMeshData& Data, TArray<FTransform>& Rest, TArray<FTransform>& Bind)
	{
		const TCHAR* Names[] = {TEXT("Hips"),TEXT("Spine"),TEXT("Spine01"),TEXT("Spine02"),TEXT("neck"),TEXT("Head"),TEXT("head_end"),TEXT("headfront"),
			TEXT("LeftShoulder"),TEXT("LeftArm"),TEXT("LeftForeArm"),TEXT("LeftHand"),TEXT("LeftHand_End"),
			TEXT("RightShoulder"),TEXT("RightArm"),TEXT("RightForeArm"),TEXT("RightHand"),TEXT("RightHand_End"),
			TEXT("LeftUpLeg"),TEXT("LeftLeg"),TEXT("LeftFoot"),TEXT("LeftToeBase"),TEXT("LeftToe_end"),
			TEXT("RightUpLeg"),TEXT("RightLeg"),TEXT("RightFoot"),TEXT("RightToeBase"),TEXT("RightToe_end")};
		const int32 Parents[] = {-1,0,1,2,3,4,5,5,3,8,9,10,11,3,13,14,15,16,0,18,19,20,21,0,23,24,25,26};
		for (int32 Index = 0; Index < 28; ++Index)
		{
			FVector Position(0,0,5);
			if (Index == 0) { Position = FVector(0,0,90); }
			if (Index == 8 || Index == 13) { Position = FVector(Index == 8 ? 10 : -10,0,3); }
			if (Index == 9 || Index == 14) { Position = FVector(Index == 9 ? 5 : -5,0,0); }
			if (Index == 10 || Index == 15) { Position = FVector(Index == 10 ? 20 : -20,4,-5); }
			if (Index == 11 || Index == 16) { Position = FVector(Index == 11 ? 18 : -18,-4,-6); }
			if (Index == 18 || Index == 23) { Position = FVector(Index == 18 ? 10 : -10,0,-5); }
			if (Index == 19 || Index == 24) { Position = FVector(0,8,-40); }
			if (Index == 20 || Index == 25) { Position = FVector(0,-8,-40); }
			if (Index == 21 || Index == 26 || Index == 22 || Index == 27) { Position = FVector(0,10,0); }
			Data.Bones.Add({Names[Index],Parents[Index],FTransform(Position)});
			Rest.Add(Parents[Index] >= 0 ? Data.Bones.Last().Pose * Rest[Parents[Index]] : Data.Bones.Last().Pose);
		}
		const int32 PartToAuthored[] = {0,3,9,10,11,14,15,16,18,19,20,23,24,25,5,21,26};
		for (const int32 Bone : PartToAuthored) { Bind.Add(Rest[Bone]); }
		for (const int32 Foot : {20,25})
		{
			FAcRuntimeSkinnedVertex Vertex;
			Vertex.Position = FVector3f(Rest[Foot].GetTranslation()-FVector(0,0,5));
			Vertex.BoneIndex = Foot; Data.Vertices.Add(Vertex);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotGripsTest,
	"AcBridge.CreaturePilot.AuthoredGrips", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotGripsTest::RunTest(const FString& Parameters)
{
	FAcCreaturePilotGrips Grips;
	FString Error;
	TestTrue(TEXT("format-only grips accepted as identity"),
		AcReadCreaturePilotGrips(TEXT(R"({"format":"mattekar-authored-creature-grips-1"})"),Grips,Error));
	TestTrue(TEXT("identity hands"),Grips.bAuthored && Grips.Hand[0].Equals(FTransform::Identity) && Grips.Hand[1].Equals(FTransform::Identity));
	TestTrue(TEXT("naming no hand"),!Grips.bHandAuthored[0] && !Grips.bHandAuthored[1]);
	const FString Right = TEXT(R"({"format":"mattekar-authored-creature-grips-1","right_hand":{"position":[1,-2,3],"rotation":[0,0,0.7071068,0.7071068]}})");
	TestTrue(TEXT("right-hand correction accepted"),AcReadCreaturePilotGrips(Right,Grips,Error));
	TestTrue(TEXT("right offset retained"),Grips.Hand[1].GetTranslation().Equals(FVector(1,-2,3)));
	TestTrue(TEXT("right rotation normalized and retained"),FMath::IsNearlyEqual(Grips.Hand[1].GetRotation().Rotator().Yaw,90.0,0.01));
	TestTrue(TEXT("left hand stays identity"),Grips.Hand[0].Equals(FTransform::Identity));
	TestTrue(TEXT("only the right hand is named"),!Grips.bHandAuthored[0] && Grips.bHandAuthored[1]);
	TestFalse(TEXT("other format refused"),AcReadCreaturePilotGrips(Right.Replace(TEXT("grips-1"),TEXT("grips-2")),Grips,Error));
	TestFalse(TEXT("Local placement field refused"),AcReadCreaturePilotGrips(
		Right.Replace(TEXT("\"right_hand\""),TEXT("\"placement_frame\":[0],\"right_hand\"")),Grips,Error));
	TestFalse(TEXT("extra hand field refused"),AcReadCreaturePilotGrips(
		Right.Replace(TEXT("\"rotation\""),TEXT("\"part\":7,\"rotation\"")),Grips,Error));
	TestFalse(TEXT("unnormalized rotation refused"),AcReadCreaturePilotGrips(Right.Replace(TEXT("0.7071068,0.7071068"),TEXT("0.5,0.5")),Grips,Error));
	TestFalse(TEXT("relocation-sized offset refused"),AcReadCreaturePilotGrips(Right.Replace(TEXT("[1,-2,3]"),TEXT("[1,-2,300]")),Grips,Error));
	TestFalse(TEXT("failed intake leaves no grips"),Grips.bAuthored);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotAttachmentTest,
	"AcBridge.CreaturePilot.AttachmentSeat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotAttachmentTest::RunTest(const FString& Parameters)
{
	using namespace AcCreaturePilotAttachmentTestPrivate;
	// Pure seating math: child = grip * frame * part, part = hand rotated back by PartFromBone.
	FAcObjectAttachmentV1 Attachment;
	Attachment.ObjectId = 2; Attachment.ParentId = 1; Attachment.ParentPart = 7;
	Attachment.PartRelative = FTransform(FQuat::Identity,FVector(0,0,10));
	const FTransform HandAtOrigin(FQuat::Identity,FVector(100,0,0));
	FTransform Seated = AcSeatCreatureAttachment(HandAtOrigin,FQuat::Identity,Attachment,FTransform::Identity,FVector(0.95));
	TestTrue(TEXT("identity hand places child at frame offset"),Seated.GetTranslation().Equals(FVector(100,0,10),0.0001));
	TestTrue(TEXT("client object scale preserved"),Seated.GetScale3D().Equals(FVector(0.95),0.0001));
	const FQuat Yaw90(FVector::UpVector,FMath::DegreesToRadians(90.0));
	Seated = AcSeatCreatureAttachment(FTransform(Yaw90,FVector(100,0,0)),FQuat::Identity,
		FAcObjectAttachmentV1{2,1,7,0,FTransform(FQuat::Identity,FVector(10,0,0))},FTransform::Identity,FVector::OneVector);
	TestTrue(TEXT("hand rotation carries the frame offset"),Seated.GetTranslation().Equals(FVector(100,10,0),0.0001));
	TestTrue(TEXT("hand rotation carries the child orientation"),Seated.GetRotation().Equals(Yaw90,0.0001));
	// PartFromBone undoes the calibration: a hand calibrated 90 deg away from the Local part
	// seats the child where the Local part frame would have.
	Seated = AcSeatCreatureAttachment(FTransform(Yaw90,FVector(100,0,0)),Yaw90.Inverse(),
		FAcObjectAttachmentV1{2,1,7,0,FTransform(FQuat::Identity,FVector(10,0,0))},FTransform::Identity,FVector::OneVector);
	TestTrue(TEXT("part basis undoes the hand calibration"),Seated.GetTranslation().Equals(FVector(110,0,0),0.0001));
	// The authored grip is a correction in the object's own axes, applied first.
	Seated = AcSeatCreatureAttachment(FTransform(Yaw90,FVector(100,0,0)),FQuat::Identity,
		FAcObjectAttachmentV1{2,1,7,0,FTransform(FQuat::Identity,FVector(10,0,0))},FTransform(FQuat::Identity,FVector(0,0,-3)),FVector::OneVector);
	TestTrue(TEXT("grip offset rides the object axes"),Seated.GetTranslation().Equals(FVector(100,10,-3),0.0001));

	// The fit's hand basis: only Local hand parts map to a hand, and PartFromBone inverts the
	// solver's calibration exactly, so a Local part rotation is recovered from the fitted hand.
	FAcRuntimeSkeletalMeshData Data;
	TArray<FTransform> Rest, Bind;
	BuildSyntheticRig(Data,Rest,Bind);
	const FQuat BindTwist(FVector::ForwardVector,FMath::DegreesToRadians(40.0));
	Bind[7].SetRotation(BindTwist); // Local right hand part frame differs from the authored hand
	FAcCreaturePilotFit Fit;
	FString Error;
	if (!TestTrue(TEXT("synthetic calibration"),Fit.Initialize(Data,Bind,Error))) { return false; }
	int32 Side = -1, Bone = INDEX_NONE;
	FQuat PartFromBone;
	TestTrue(TEXT("right hand part resolves"),Fit.HandBasis(7,Side,Bone,PartFromBone));
	TestTrue(TEXT("right hand identity"),Side == 1 && Bone == 16);
	TestTrue(TEXT("left hand part resolves"),Fit.HandBasis(4,Side,Bone,PartFromBone));
	TestTrue(TEXT("left hand identity"),Side == 0 && Bone == 11);
	TestFalse(TEXT("torso part is not a hand"),Fit.HandBasis(1,Side,Bone,PartFromBone));
	TestFalse(TEXT("out-of-range part is not a hand"),Fit.HandBasis(0xFFFF,Side,Bone,PartFromBone));
	TArray<FTransform> LocalPose = Bind, Solved;
	const FQuat Motion(FVector::RightVector,FMath::DegreesToRadians(25.0));
	LocalPose[7].SetRotation((Motion*Bind[7].GetRotation()).GetNormalized());
	if (!TestTrue(TEXT("solve without hand fitting"),Fit.Solve(LocalPose,Solved,Error,false,false))) { return false; }
	Fit.HandBasis(7,Side,Bone,PartFromBone);
	const FQuat RecoveredPart = (Solved[Bone].GetRotation()*PartFromBone).GetNormalized();
	TestTrue(TEXT("part basis recovers the live Local part rotation"),RecoveredPart.Equals(LocalPose[7].GetRotation(),0.0001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotHandMeasureTest,
	"AcBridge.CreaturePilot.HandMeasure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotHandMeasureTest::RunTest(const FString& Parameters)
{
	using namespace AcCreaturePilotAttachmentTestPrivate;
	// #4386: the review measures fitted hands against the Local hands and finds the fist from the
	// vertices the hand bones carry, so grips are measured rather than judged from screenshots.
	FAcRuntimeSkeletalMeshData Data;
	TArray<FTransform> Rest, Bind;
	BuildSyntheticRig(Data,Rest,Bind);
	constexpr int32 LeftForeArm = 10, LeftHand = 11, LeftHandEnd = 12, RightHand = 16;
	auto AddVertex = [&Data](const FVector& Position, int32 Bone)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(Position);
		Vertex.BoneIndex = static_cast<uint16>(Bone);
		Data.Vertices.Add(Vertex);
	};
	AddVertex(Rest[LeftHand].GetTranslation() + FVector(2,0,0), LeftHand);
	AddVertex(Rest[LeftHandEnd].GetTranslation() + FVector(1,1,0), LeftHandEnd);
	AddVertex(Rest[LeftForeArm].GetTranslation(), LeftForeArm); // the forearm is not the fist
	AddVertex(Rest[RightHand].GetTranslation() + FVector(0,0,-2), RightHand);
	FAcCreaturePilotHandMeasure Hands[2];
	double Spread = 0;
	FAcCreaturePilotFit Fit;
	TestFalse(TEXT("an uninitialized fit measures nothing"),Fit.MeasureHands(Bind,Rest,Hands,Spread));
	FString Error;
	if (!TestTrue(TEXT("synthetic calibration"),Fit.Initialize(Data,Bind,Error))) { return false; }

	// The authored rest on the Local bind: every hand on its Local hand, the fist at its vertices.
	if (!TestTrue(TEXT("rest measures"),Fit.MeasureHands(Bind,Rest,Hands,Spread))) { return false; }
	TestTrue(TEXT("left hand on its Local hand"),Hands[0].Offset.IsNearlyZero(0.0001) && FMath::IsNearlyZero(Hands[0].RotationDegrees,0.001));
	TestTrue(TEXT("right hand on its Local hand"),Hands[1].Offset.IsNearlyZero(0.0001));
	TestTrue(TEXT("no spread error at rest"),FMath::IsNearlyZero(Spread,0.0001));
	const FVector LeftFist = (Rest[LeftHand].GetTranslation() + FVector(2,0,0) + Rest[LeftHandEnd].GetTranslation() + FVector(1,1,0)) / 2;
	TestTrue(TEXT("left fist is the centroid of what the hand bones carry"),Hands[0].bHaveFist && Hands[0].FistCentre.Equals(LeftFist,0.0001));
	TestTrue(TEXT("right fist from its one vertex"),Hands[1].bHaveFist &&
		Hands[1].FistCentre.Equals(Rest[RightHand].GetTranslation() + FVector(0,0,-2),0.0001));

	// A fitted left hand 3 cm off: the offset, the fist and the spread all follow it.
	TArray<FTransform> Fitted = Rest;
	for (const int32 Bone : {LeftHand,LeftHandEnd}) { Fitted[Bone].AddToTranslation(FVector(0,3,0)); }
	// A fitted right hand turned 30 deg about its own position.
	const FQuat Turn(FVector::ForwardVector,FMath::DegreesToRadians(30.0));
	Fitted[RightHand].SetRotation((Turn*Rest[RightHand].GetRotation()).GetNormalized());
	if (!TestTrue(TEXT("moved hands measure"),Fit.MeasureHands(Bind,Fitted,Hands,Spread))) { return false; }
	TestTrue(TEXT("left offset measured"),Hands[0].Offset.Equals(FVector(0,3,0),0.0001));
	TestTrue(TEXT("left fist moves with the hand"),Hands[0].FistCentre.Equals(LeftFist + FVector(0,3,0),0.0001));
	TestTrue(TEXT("right rotation measured"),FMath::IsNearlyEqual(Hands[1].RotationDegrees,30.0,0.01));
	TestTrue(TEXT("right fist turns about the wrist"),Hands[1].FistCentre.Equals(
		Rest[RightHand].GetTranslation() + Turn.RotateVector(FVector(0,0,-2)),0.0001));
	const double Expected = FVector::Distance(Fitted[LeftHand].GetTranslation(),Fitted[RightHand].GetTranslation()) -
		FVector::Distance(Rest[LeftHand].GetTranslation(),Rest[RightHand].GetTranslation());
	TestTrue(TEXT("spread error is fitted minus Local"),FMath::IsNearlyEqual(Spread,Expected,0.0001) && !FMath::IsNearlyZero(Spread));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotAttachmentLifecycleTest,
	"AcBridge.CreaturePilot.AttachmentLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotAttachmentLifecycleTest::RunTest(const FString& Parameters)
{
	// The mirror owns the override; the pilot only sets and clears it.
	UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>(GetTransientPackage(),NAME_None,RF_Transient);
	Mirror->SetPresentationTransformOverride(0x80001B95,FTransform(FVector(1,2,3)));
	TestTrue(TEXT("override recorded"),Mirror->HasPresentationTransformOverride(0x80001B95));
	Mirror->ClearPresentationTransformOverride(0x80001B95);
	TestFalse(TEXT("override released"),Mirror->HasPresentationTransformOverride(0x80001B95));
	Mirror->SetPresentationTransformOverride(0x80001B95,FTransform::Identity);
	Mirror->OnBridgeLost();
	TestFalse(TEXT("bridge loss drops every override"),Mirror->HasPresentationTransformOverride(0x80001B95));

	// A pilot with a mirror releases everything it seated when it stops presenting, and a
	// frame without the child's record releases only that child.
	UAcCreaturePilotComponent* Pilot = NewObject<UAcCreaturePilotComponent>(GetTransientPackage(),NAME_None,RF_Transient);
	Pilot->Mirror = Mirror;
	Pilot->SeatedChildren = {0x80001B95u,0x80001B96u};
	Mirror->SetPresentationTransformOverride(0x80001B95,FTransform::Identity);
	Mirror->SetPresentationTransformOverride(0x80001B96,FTransform::Identity);
	FAcCoherentPresentationFrameV1 Frame;
	Pilot->TargetObjectId = 0x80001B94;
	Pilot->SeatAttachments(Frame); // no attachment records: both children go back to the client
	TestFalse(TEXT("unattached child released"),Mirror->HasPresentationTransformOverride(0x80001B95));
	TestFalse(TEXT("second unattached child released"),Mirror->HasPresentationTransformOverride(0x80001B96));
	TestTrue(TEXT("nothing seated remains"),Pilot->SeatedChildren.IsEmpty());
	Pilot->SeatedChildren = {0x80001B95u};
	Mirror->SetPresentationTransformOverride(0x80001B95,FTransform::Identity);
	Pilot->Fail(TEXT("synthetic"));
	TestFalse(TEXT("pilot failure restores client presentation"),Mirror->HasPresentationTransformOverride(0x80001B95));

	// Reader pairing: the attachment frame is copied only when it belongs to the same publish.
	TUniquePtr<AcBridgeFrame> Source = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcBridgeFrame> Out = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(Source.Get(),sizeof(AcBridgeFrame));
	FMemory::Memzero(Out.Get(),sizeof(AcBridgeFrame));
	Source->header.seq = 40;
	Source->header.frame_index = 777;
	AcAttachmentFrame SourceAttachments{}, OutAttachments{};
	SourceAttachments.frame_index = 777;
	SourceAttachments.count = 1;
	SourceAttachments.records[0].object_id = 0x80001B95;
	SourceAttachments.records[0].parent_id = 0x80001B94;
	SourceAttachments.records[0].parent_part = 7;
	TestTrue(TEXT("paired attachment frame copies"),FAcBridgeReader::CopyPublishedFrame(*Source,*Out,nullptr,nullptr,nullptr,nullptr,&SourceAttachments,&OutAttachments));
	TestEqual(TEXT("record copied"),OutAttachments.records[0].parent_id,0x80001B94u);
	SourceAttachments.frame_index = 776;
	TestFalse(TEXT("unpaired attachment frame is refused"),FAcBridgeReader::CopyPublishedFrame(*Source,*Out,nullptr,nullptr,nullptr,nullptr,&SourceAttachments,&OutAttachments));
	SourceAttachments.frame_index = 777;
	SourceAttachments.count = AC_ATTACHMENT_MAX_RECORDS + 1;
	TestFalse(TEXT("over-capacity count is refused"),FAcBridgeReader::CopyPublishedFrame(*Source,*Out,nullptr,nullptr,nullptr,nullptr,&SourceAttachments,&OutAttachments));
	TestFalse(TEXT("half-specified attachment copy is refused"),FAcBridgeReader::CopyPublishedFrame(*Source,*Out,nullptr,nullptr,nullptr,nullptr,&SourceAttachments,nullptr));
	return true;
}
#endif
