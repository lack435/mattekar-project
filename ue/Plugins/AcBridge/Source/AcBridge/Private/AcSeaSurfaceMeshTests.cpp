#include "AcSeaSurfaceMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcWorldStreamer.h"
#include "Containers/Map.h"
#include "Math/IntPoint.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeaSurfaceMeshTest,
	"Mattekar.Water.BreakerMesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeaSurfaceMeshTest::RunTest(const FString&)
{
	// One 24 m cell crossing the breaking band. The two triangles traverse the diagonal in
	// opposite directions. A missed midpoint on either side leaves a one-sided interior edge.
	constexpr int32 Side = UAcWorldStreamer::WaterTroughScanGridSide + 2 * UAcWorldStreamer::WaterOwnershipGutterTexels;
	TArray<uint8> Shore;
	Shore.SetNumZeroed(Side * Side);
	for (int32 Index = 0; Index < Shore.Num(); ++Index)
	{
		Shore[Index] = static_cast<uint8>(FMath::Clamp((Index % Side - 10) * 10, 0, 255));
	}
	TArray<FVector> Positions = {FVector(0, 0, 0), FVector(2400, 0, 0), FVector(0, -2400, 0), FVector(2400, -2400, 0)};
	TArray<FVector> Normals;
	Normals.Init(FVector::UpVector, 4);
	TArray<FVector2D> UVs = {FVector2D(0, 0), FVector2D(0.125, 0), FVector2D(0, 0.125), FVector2D(0.125, 0.125)};
	TArray<int32> Triangles = {0, 1, 2, 2, 1, 3};
	AcSeaSurfaceMesh::Subdivide(Positions, Normals, UVs, Triangles, Shore);
	TestTrue(TEXT("only part of the cell needs lip density"), Positions.Num() > 81 && Positions.Num() < 65 * 65);
	TestEqual(TEXT("one normal per vertex"), Normals.Num(), Positions.Num());
	TestEqual(TEXT("one UV per vertex"), UVs.Num(), Positions.Num());
	TMap<FIntPoint, int32> Incidence;
	double Area = 0.0;
	for (int32 Index = 0; Index < Triangles.Num(); Index += 3)
	{
		const int32* Vertex = &Triangles[Index];
		const FVector& A = Positions[Vertex[0]];
		const double Cross = FVector::CrossProduct(Positions[Vertex[1]] - A, Positions[Vertex[2]] - A).Z;
		if (Cross >= 0)
		{
			AddError(TEXT("reversed or degenerate surface triangle"));
			return false;
		}
		Area -= 0.5 * Cross;
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const int32 From = Vertex[Edge];
			const int32 To = Vertex[(Edge + 1) % 3];
			++Incidence.FindOrAdd(FIntPoint(FMath::Min(From, To), FMath::Max(From, To)));
		}
	}
	TestEqual(TEXT("subdivision covers the original surface"), Area, 2400.0 * 2400.0);
	for (const TPair<FIntPoint, int32>& Pair : Incidence)
	{
		const FVector Middle = (Positions[Pair.Key.X] + Positions[Pair.Key.Y]) * 0.5;
		const bool bBorder = Middle.X == 0 || Middle.X == 2400 || Middle.Y == 0 || Middle.Y == -2400;
		if (Pair.Value != (bBorder ? 1 : 2))
		{
			AddError(TEXT("nonconforming edge in surf mesh"));
			return false;
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBreakerSprayTest,
	"Mattekar.Water.BreakerSpray", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBreakerSprayTest::RunTest(const FString&)
{
	constexpr int32 Side = UAcWorldStreamer::WaterTroughScanGridSide + 2 * UAcWorldStreamer::WaterOwnershipGutterTexels;
	FProcMeshSection Water;
	for (const FVector2D& UV : {FVector2D(0.5, 0.5), FVector2D(0.5, 0.75), FVector2D(1.0, 0.5)})
	{
		FProcMeshVertex& Vertex = Water.ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = FVector(UV.X * 19200.0, -UV.Y * 19200.0, 50.0);
		Vertex.UV0 = UV;
	}
	TArray<uint8> Shore;
	Shore.SetNumZeroed(Side * Side);
	FProcMeshSection Spray;
	AcSeaSurfaceMesh::BuildSpraySection(Water, Shore, Spray);
	TestTrue(TEXT("no spray offshore"), Spray.ProcVertexBuffer.IsEmpty());
	for (int32 Index = 0; Index < Shore.Num(); ++Index)
	{
		Shore[Index] = static_cast<uint8>(FMath::Clamp(170 + (Index / Side - Side / 2) * 11, 0, 255));
	}
	AcSeaSurfaceMesh::BuildSpraySection(Water, Shore, Spray);
	if (!TestEqual(TEXT("one site, excluding the adjoining tile's edge"), Spray.ProcVertexBuffer.Num(), 4))
	{
		return false;
	}
	TestEqual(TEXT("two triangles in the spray quad"), Spray.ProcIndexBuffer.Num(), 6);
	for (const FProcMeshVertex& Corner : Spray.ProcVertexBuffer)
	{
		TestEqual(TEXT("launch from water height"), Corner.Position, Water.ProcVertexBuffer[0].Position);
		TestEqual(TEXT("shoreward AC Y maps to negative UE Y"), Corner.UV2, FVector2D(0.0, -1.0));
	}
	TestFalse(TEXT("spray never collides"), Spray.bEnableCollision);
	return true;
}
#endif
