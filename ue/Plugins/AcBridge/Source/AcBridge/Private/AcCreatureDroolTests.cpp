#include "AcCreatureDrool.h"
#include "AcCreaturePilotFx.h"
#include "AcCreaturePilotPayload.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureDroolTest,
	"AcBridge.CreaturePilot.Drool", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureDroolTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> Lip = {FVector(0.0,0.0,100.0),FVector(3.0,0.0,100.0),FVector(-3.0,0.0,100.0)};
	FAcCreatureDroolSim Sim;
	Sim.Reset(Lip,1.0,7);
	TestFalse(TEXT("each strand draws its own length, so no two hang alike"),
		Sim.Strands[0].MaxLength == Sim.Strands[1].MaxLength && Sim.Strands[1].MaxLength == Sim.Strands[2].MaxLength);
	// Hang still until a drop lets go.
	for (int32 Frame = 0; Frame < 600 && Sim.NumDrops() == 0; ++Frame) { Sim.Step(Lip,FVector::ZeroVector,1.0,1.0 / 60.0); }
	TestTrue(TEXT("a strand stretches until a drop lets go"),Sim.NumDrops() > 0);
	for (const FAcCreatureDroolSim::FStrand& Strand : Sim.Strands)
	{
		TestTrue(TEXT("a strand stays pinned to its point on the lip"),Strand.Points[0].Equals(Lip[&Strand - Sim.Strands.GetData()],0.001));
		TestTrue(TEXT("and hangs below it"),Strand.Points[FAcCreatureDroolSim::Segments].Z <= Strand.Points[0].Z + 0.001);
	}

	// The head lifts 40 cm: the hanging strands follow it, the falling drop does not (it fell with
	// the head before, in the stateless particle system).
	const double DropBefore = Sim.Drops[0].Position.Z;
	TArray<FVector> Raised = Lip;
	for (FVector& Point : Raised) { Point.Z += 40.0; }
	Sim.Step(Raised,FVector::ZeroVector,1.0,1.0 / 60.0);
	TestTrue(TEXT("a released drop keeps falling in world space when the head lifts"),Sim.Drops[0].Position.Z < DropBefore);
	TestTrue(TEXT("the strand's root rides the lip up"),Sim.Strands[0].Points[0].Equals(Raised[0],0.001));

	// A teleport (or an origin rebase) restarts the strands there rather than stretching them across.
	TArray<FVector> Far = Lip;
	for (FVector& Point : Far) { Point.X += 5000.0; }
	Sim.Step(Far,FVector::ZeroVector,1.0,1.0 / 60.0);
	TestTrue(TEXT("a teleport restarts each strand at its new anchor"),Sim.Strands[1].Points[FAcCreatureDroolSim::Segments].Equals(Far[1],0.001));
	TestEqual(TEXT("and drops it left behind in the old coordinates go"),Sim.NumDrops(),0);
	// The same holds on a zero-length frame.
	for (int32 Frame = 0; Frame < 600 && Sim.NumDrops() == 0; ++Frame) { Sim.Step(Far,FVector::ZeroVector,1.0,1.0 / 60.0); }
	Sim.Step(Lip,FVector::ZeroVector,1.0,0.0);
	TestTrue(TEXT("a jump on a zero-length frame still restarts and clears"),
		Sim.NumDrops() == 0 && Sim.Strands[0].Points[0].Equals(Lip[0],0.001));

	TArray<FAcCreatureDroolSim::FBlob> Blobs;
	Sim.GetBlobs(1.0,Blobs);
	TestTrue(TEXT("every drop draws"),Blobs.Num() >= Sim.NumDrops());

	// fx.json: bones must be the mesh's, unknown fields and out-of-range sway are refused.
	const TArray<FName> Bones = {TEXT("Bone_003"),TEXT("Bone_004")};
	FAcCreaturePilotFx Fx;
	FString Error;
	TestTrue(TEXT("a valid fx.json reads"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"fur_sway_cm\":2.5,\"drool\":[{\"bone\":\"Bone_003\",\"position\":[0,-55.6,44]}]}"),
		Bones,Fx,Error) && Fx.FurSwayCm == 2.5f && Fx.Drool.Num() == 1 && Fx.Drool[0].Position.Equals(FVector(0.0,-55.6,44.0)));
	TestFalse(TEXT("a drool point on a bone the mesh lacks is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"drool\":[{\"bone\":\"Part01\",\"position\":[0,0,0]}]}"),Bones,Fx,Error));
	TestFalse(TEXT("an unknown field is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"glow\":1}"),Bones,Fx,Error));
	TestFalse(TEXT("a sway past 10 cm is refused"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"fur_sway_cm\":11}"),Bones,Fx,Error));
	// fx-2 adds the markings' glow; fx-1 may not carry it.
	TestTrue(TEXT("fx-2 reads a marking glow"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"marking_glow\":1.5}"),Bones,Fx,Error) && Fx.MarkingGlow == 1.5f);
	TestTrue(TEXT("fx-1 still reads, unlit"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\"}"),Bones,Fx,Error) && Fx.MarkingGlow == 0.0f);
	TestFalse(TEXT("fx-1 carries no marking glow"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-1\",\"marking_glow\":1}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("9"),TEXT("-1"),TEXT("true"),TEXT("\"1\"")})
	{
		TestFalse(FString::Printf(TEXT("a marking glow of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"marking_glow\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-3 adds the body's translucency (and keeps fx-2's glow); the earlier formats may not carry it.
	TestTrue(TEXT("fx-3 reads a translucency"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-3\",\"translucency\":0.4,\"marking_glow\":1}"),Bones,Fx,Error) &&
		Fx.Translucency == 0.4f && Fx.MarkingGlow == 1.0f);
	TestTrue(TEXT("fx-2 still reads, opaque"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\"}"),Bones,Fx,Error) && Fx.Translucency == 0.0f);
	TestFalse(TEXT("fx-2 carries no translucency"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-2\",\"translucency\":0.4}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("1"),TEXT("-0.1"),TEXT("true")})
	{
		TestFalse(FString::Printf(TEXT("a translucency of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-3\",\"translucency\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-5 adds the glow's breath; fx-4 may not carry it.
	TestTrue(TEXT("fx-5 reads a glow pulse"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"glow_pulse\":{\"period_s\":5,\"depth\":0.45}}"),Bones,Fx,Error) &&
		Fx.GlowPulsePeriod == 5.0f && Fx.GlowPulseDepth == 0.45f);
	TestFalse(TEXT("fx-4 carries no glow pulse"),AcReadCreaturePilotFx(
		TEXT("{\"format\":\"mattekar-authored-creature-fx-4\",\"glow_pulse\":{\"period_s\":5,\"depth\":0.45}}"),Bones,Fx,Error));
	for (const TCHAR* Invalid : {TEXT("{\"period_s\":0.5,\"depth\":0.45}"),TEXT("{\"period_s\":5,\"depth\":1.5}"),
		TEXT("{\"period_s\":5}"),TEXT("5")})
	{
		TestFalse(FString::Printf(TEXT("a glow pulse of %s is refused"),Invalid),AcReadCreaturePilotFx(
			FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-5\",\"glow_pulse\":%s}"),Invalid),Bones,Fx,Error));
	}
	// fx-4 adds flares on the mesh's bones, their colour sRGB; the earlier formats may not carry them.
	auto FlareJson = [](const TCHAR* Format, const TCHAR* Flare)
	{
		return FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-fx-%s\",\"translucency\":0.4,\"flares\":[%s]}"),
			Format,Flare);
	};
	const TCHAR* const Crystal =
		TEXT("{\"bone\":\"Bone_004\",\"position\":[1,22,163.5],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":2}");
	TestTrue(TEXT("fx-4 reads a flare"),AcReadCreaturePilotFx(FlareJson(TEXT("4"),Crystal),Bones,Fx,Error) &&
		Fx.Flares.Num() == 1 && Fx.Flares[0].Bone == FName(TEXT("Bone_004")) && Fx.Flares[0].Position.Equals(FVector(1.0,22.0,163.5)) &&
		Fx.Flares[0].Colour.Equals(FLinearColor(1.0f,0.0f,0.0f)) && Fx.Flares[0].SizeCm == 30.0f && Fx.Flares[0].Strength == 2.0f &&
		Fx.Translucency == 0.4f);
	TestFalse(TEXT("fx-3 carries no flares"),AcReadCreaturePilotFx(FlareJson(TEXT("3"),Crystal),Bones,Fx,Error));
	for (const TCHAR* Invalid : {
		TEXT("{\"bone\":\"Bone_009\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"red\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF00GG\",\"size_cm\":30,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":1,\"strength\":2}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30,\"strength\":9}"),
		TEXT("{\"bone\":\"Bone_004\",\"position\":[0,0,0],\"colour\":\"#FF0000\",\"size_cm\":30}")})
	{
		TestFalse(FString::Printf(TEXT("the flare %s is refused"),Invalid),AcReadCreaturePilotFx(FlareJson(TEXT("4"),Invalid),Bones,Fx,Error));
	}

	// mesh.json: a 21st value per vertex row is the fur sway weight, carried in the vertex colour.
	auto MeshJson = [](const TCHAR* Extra, const TCHAR* LastExtra)
	{
		const FString Row = TEXT("[0,0,0, 0,0,1, 1,0,0, 1, 0,0, 0,0,0,0, 1,0,0,0");
		return FString::Printf(TEXT("{\"format\":\"mattekar-authored-creature-pilot-1\",\"bones\":[[\"Root\",-1,0,0,0,0,0,0,1]],")
			TEXT("\"vertices\":[%s%s],%s%s],%s%s]],\"indices\":[0,1,2]}"),*Row,Extra,*Row,Extra,*Row,LastExtra);
	};
	FAcRuntimeSkeletalMeshData Mesh;
	TestTrue(TEXT("rows without the sway weight read, with no vertex colours"),
		AcReadCreaturePilotPayload(MeshJson(TEXT(""),TEXT("")),Mesh,Error) && !Mesh.bVertexColors);
	TestTrue(TEXT("a sway weight on every row rides the vertex colour's red channel"),
		AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT(",1")),Mesh,Error) && Mesh.bVertexColors &&
		Mesh.Vertices[0].Color.R == 128 && Mesh.Vertices[2].Color.R == 255);
	TestFalse(TEXT("rows of mixed width are refused"),AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT("")),Mesh,Error));
	TestFalse(TEXT("a sway weight outside 0-1 is refused"),AcReadCreaturePilotPayload(MeshJson(TEXT(",0.5"),TEXT(",1.5")),Mesh,Error));
	return true;
}
#endif
