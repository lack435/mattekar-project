#if WITH_DEV_AUTOMATION_TESTS

#include "AcWorldStreamerTerrainMeshRep.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeaCarveTest, "Mattekar.Water.SeaCarve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeaCarveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int32 VertexDim = 9;
	constexpr float CellCm = 2400.0f;
	constexpr float TroughCm = -120.0f;
	TArray<uint8> Types;
	Types.Init(0x14, VertexDim * VertexDim);
	TArray<float> HeightsCm;
	HeightsCm.Init(0.0f, VertexDim * VertexDim);
	// How far a point sits inside the carved space; zero or less is still solid.
	auto OpenCm = [&Types, &HeightsCm](float East, float North, float Z)
	{
		TArray<AcTerrainMeshRep::FTerrainCarveCell> Cells;
		AcTerrainMeshRep::AppendSeaCarves(Types, HeightsCm, VertexDim, CellCm, Cells);
		TArray<MattekarMeshRepresentation::FCarveBox> Boxes;
		AcTerrainMeshRep::ResolveCarveBoxes(nullptr, Cells, Boxes);
		float Open = TNumericLimits<float>::Lowest();
		for (const MattekarMeshRepresentation::FCarveBox& Box : Boxes)
		{
			Open = FMath::Max(Open, -MattekarMeshRepresentation::CarveBoxSignedDistance(Box, FVector3f(East, -North, Z)));
		}
		return Open;
	};
	TestTrue(TEXT("A trough in open sea is open"), OpenCm(10000.0f, 9000.0f, TroughCm) > 100.0f);
	TestTrue(TEXT("The block's edge has no wall"), OpenCm(0.0f, 19200.0f, TroughCm) > 100.0f);
	TestTrue(TEXT("The bed under the sea stays solid"), OpenCm(10000.0f, 9000.0f, -300.0f) < 0.0f);

	// Land on the vertices from (5, 5) up: the cells from (4, 4) up are shore.
	for (int32 X = 5; X < VertexDim; ++X)
	{
		for (int32 Y = 5; Y < VertexDim; ++Y)
		{
			Types[X * VertexDim + Y] = 0x0A;
		}
	}
	TestTrue(TEXT("The shore's own cell stays solid"), OpenCm(4.5f * CellCm, 4.5f * CellCm, TroughCm) < 0.0f);
	TestTrue(TEXT("Sea beside the shore is open"), OpenCm(6.5f * CellCm, 3.5f * CellCm, TroughCm) > 100.0f);
	TestTrue(TEXT("There is no wall between two stretches of sea"),
		OpenCm(4.0f * CellCm, 2.0f * CellCm, TroughCm) > 100.0f && OpenCm(2.0f * CellCm, 4.0f * CellCm, TroughCm) > 100.0f);

	// A sea vertex on a step is not level water.
	HeightsCm[1 * VertexDim + 1] = 300.0f;
	TestTrue(TEXT("A stepped cell stays solid"), OpenCm(0.5f * CellCm, 0.5f * CellCm, TroughCm) < 0.0f);

	Types.Init(0x10, VertexDim * VertexDim);
	HeightsCm.Init(0.0f, VertexDim * VertexDim);
	TestTrue(TEXT("A river is not carved"), OpenCm(10000.0f, 9000.0f, TroughCm) < 0.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
