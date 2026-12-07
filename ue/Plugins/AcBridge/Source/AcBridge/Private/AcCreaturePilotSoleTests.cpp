#include "AcCreaturePilotFit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotSoleTest,
	"AcBridge.CreaturePilot.SoleProjection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreaturePilotSoleTest::RunTest(const FString& Parameters)
{
	FAcCreaturePilotFit Fit;
	for (int32 Bone = 0; Bone < 4; ++Bone)
	{
		Fit.Rest.Add(FTransform(FRotator(12*Bone,17*Bone,-9*Bone),
			FVector(5*Bone,-3*Bone,7*Bone),FVector(1+0.1*Bone,0.8+0.1*Bone,1.2)));
	}
	const int32 FootBones[3] = {0, 1, 2};
	const float Weights[][4] = {{1,0,0,0},{0.6f,0.4f,0,0},{0.4f,0.3f,0.25f,0.05f},
		{0.5f,0.25f,0.1f,0.15f},{0,0,0,1}};
	FAcRuntimeSkeletalMeshData Mesh;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		FAcRuntimeSkinnedVertex Vertex;
		Vertex.Position = FVector3f(3*Index-4,9-Index,Index < 3 ? 2*Index-6 : -10000);
		Vertex.BoneIndex = 0;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			if (Influence) { Vertex.AdditionalBoneIndices[Influence-1] = Influence; }
			Vertex.BoneWeights[Influence] = Weights[Index][Influence];
		}
		Mesh.Vertices.Add(Vertex);
	}
	FAcCreaturePilotSurface Surface;
	FAcCreaturePilotSurface::MeasureSole(Mesh,Fit.Rest,FootBones,Surface.Soles[0]);
	TestEqual(TEXT("only the three foot-dominant samples contribute"),Surface.Soles[0].Num(),3);
	TestEqual(TEXT("zero influences are eliminated"),Surface.Soles[0][0].Count,1);
	TestEqual(TEXT("small non-foot influence is retained"),Surface.Soles[0][2].Count,4);
	Fit.Surface = MakeShared<const FAcCreaturePilotSurface>(Surface);
	// Compare the projection with the prior full-vector skinning formula. Exercise
	// rotations, translations and nonuniform/reflected scale, not just identity.
	for (int32 Frame = 0; Frame < 12; ++Frame)
	{
		TArray<FTransform> Pose;
		for (int32 Bone = 0; Bone < 4; ++Bone)
		{
			Pose.Add(FTransform(FRotator(Frame*13+Bone*9,Frame*-7,Frame*11-Bone*20),
				FVector(Frame-Bone,Frame*2,Frame*3-Bone*7),FVector(Frame % 2 ? -1.1 : 0.9,1.3,0.7)));
		}
		double Expected = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const auto& Vertex = Mesh.Vertices[Index];
			FVector Position = FVector::ZeroVector;
			for (int32 Influence = 0; Influence < 4; ++Influence)
			{
				const int32 Bone = Vertex.InfluenceBone(Influence);
				Position += Pose[Bone].TransformPosition(Fit.Rest[Bone].InverseTransformPosition(FVector(Vertex.Position))) * Vertex.BoneWeights[Influence];
			}
			Expected = FMath::Min(Expected,Position.Z);
		}
		TestTrue(TEXT("cached height equals full-vector skinning"),FMath::IsNearlyEqual(Fit.SoleHeight(0,Pose),Expected,1e-8));
	}
	Mesh.Vertices.SetNum(1);
	FAcCreaturePilotSurface::MeasureSole(Mesh,Fit.Rest,FootBones,Surface.Soles[0]);
	TestEqual(TEXT("a measure again replaces rather than appends samples"),Surface.Soles[0].Num(),1);
	return true;
}
#endif
