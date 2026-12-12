#include "AcWorldStreamerWaterFlow.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	FAcLandblockTerrain MakeUniformBlock(uint8 TerrainType, uint8 HeightIndex = 14)
	{
		FAcLandblockTerrain Block;
		Block.Terrain.Init(static_cast<uint16>(TerrainType << 2), 81);
		Block.Height.Init(HeightIndex, 81);
		return Block;
	}

	void SetVertex(FAcLandblockTerrain& Block, int32 Vx, int32 Vy, uint8 TerrainType, uint8 HeightIndex = 14)
	{
		Block.Terrain[Vx * 9 + Vy] = static_cast<uint16>(TerrainType << 2);
		Block.Height[Vx * 9 + Vy] = HeightIndex;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterRiverFlowTest,
	"Mattekar.Water.RiverFlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterRiverFlowTest::RunTest(const FString&)
{
	TArray<float> HeightTable;
	HeightTable.SetNumUninitialized(256);
	for (int32 I = 0; I < 256; ++I)
	{
		HeightTable[I] = static_cast<float>(I) * 2.0f;
	}

	// 1. Flat L-shaped river turning from East (+AC_X) to South (-AC_Y -> +UE_Y) into sea.
	// Verifies Poisson solve on 100% flat water, bend turning, bank drag, and AC->UE Y negation.
	{
		TMap<uint32, FAcLandblockTerrain> World;
		FAcLandblockTerrain Block = MakeUniformBlock(1, 14);
		// Horizontal leg along Vy=6 from Vx=1..6 (width 2: Vy=5..6)
		for (int32 Vx = 1; Vx <= 6; ++Vx)
		{
			SetVertex(Block, Vx, 6, 0x10, 14);
			SetVertex(Block, Vx, 5, 0x10, 14);
		}
		// Vertical leg turning South along Vx=5..6 from Vy=5 down to Vy=1
		for (int32 Vy = 1; Vy <= 5; ++Vy)
		{
			SetVertex(Block, 5, Vy, 0x10, 14);
			SetVertex(Block, 6, Vy, 0x10, 14);
		}
		// Sea mouth at Vy=0
		SetVertex(Block, 5, 0, 0x12, 14);
		SetVertex(Block, 6, 0, 0x12, 14);
		World.Add(0x5050u, MoveTemp(Block));

		TMap<uint32, FVector3f> Flow;
		AcWorldStreamerWaterFlow::BuildRiverFlowField(World, HeightTable, 9, Flow);

		const int32 BaseGx = 0x50 * 8;
		const int32 BaseGy = 0x50 * 8;
		const FVector3f* EastLeg = Flow.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(BaseGx + 2, BaseGy + 6));
		const FVector3f* SouthLeg = Flow.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(BaseGx + 5, BaseGy + 2));
		TestNotNull(TEXT("east leg vertex has flow"), EastLeg);
		TestNotNull(TEXT("south leg vertex has flow"), SouthLeg);
		if (EastLeg && SouthLeg)
		{
			TestTrue(TEXT("east leg flows +X (east) in UE space"), EastLeg->X > 0.7f);
			TestTrue(TEXT("south leg flows +Y (south, negated AC_Y) in UE space"), SouthLeg->Y > 0.7f);
			TestTrue(TEXT("flat river speed stays in mid-range"), EastLeg->Z > 0.35f && EastLeg->Z < 0.85f);
		}
	}

	// 2. Sloped rapids accelerate beyond flat mid-channel speed and follow elevation drop.
	{
		TMap<uint32, FAcLandblockTerrain> World;
		FAcLandblockTerrain Block = MakeUniformBlock(1, 20);
		for (int32 Vx = 1; Vx <= 7; ++Vx)
		{
			const uint8 H = static_cast<uint8>(24 - Vx * 2); // 4 m drop per cell heading East
			SetVertex(Block, Vx, 4, 0x10, H);
		}
		World.Add(0x4040u, MoveTemp(Block));

		TMap<uint32, FVector3f> Flow;
		AcWorldStreamerWaterFlow::BuildRiverFlowField(World, HeightTable, 9, Flow);
		const int32 BaseGx = 0x40 * 8;
		const int32 BaseGy = 0x40 * 8;
		const FVector3f* Rapid = Flow.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(BaseGx + 3, BaseGy + 4));
		TestNotNull(TEXT("rapid vertex has flow"), Rapid);
		if (Rapid)
		{
			TestTrue(TEXT("sloped rapid flows downhill (+X)"), Rapid->X > 0.9f);
			TestTrue(TEXT("sloped rapid accelerates above flat bank speed"), Rapid->Z > 0.70f);
		}
	}

	// 3. Bank drag: wide mid-channel flows faster than a bank-touching edge vertex.
	{
		TMap<uint32, FAcLandblockTerrain> World;
		FAcLandblockTerrain Block = MakeUniformBlock(1, 10);
		for (int32 Vx = 1; Vx <= 7; ++Vx)
		{
			for (int32 Vy = 2; Vy <= 6; ++Vy)
			{
				SetVertex(Block, Vx, Vy, 0x10, 10);
			}
		}
		for (int32 Vy = 2; Vy <= 6; ++Vy)
		{
			SetVertex(Block, 8, Vy, 0x12, 10);
		}
		World.Add(0x3030u, MoveTemp(Block));

		TMap<uint32, FVector3f> Flow;
		AcWorldStreamerWaterFlow::BuildRiverFlowField(World, HeightTable, 9, Flow);
		const int32 BaseGx = 0x30 * 8;
		const int32 BaseGy = 0x30 * 8;
		const FVector3f* Bank = Flow.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(BaseGx + 4, BaseGy + 2));
		const FVector3f* Center = Flow.Find(AcWorldStreamerWaterFlow::PackGlobalVertexKey(BaseGx + 4, BaseGy + 4));
		TestNotNull(TEXT("bank vertex has flow"), Bank);
		TestNotNull(TEXT("mid-channel vertex has flow"), Center);
		if (Bank && Center)
		{
			TestTrue(TEXT("mid-channel flows faster than bank edge"), Center->Z > Bank->Z + 0.15f);
		}
	}

	// 4. Cross-landblock SampleFlowPlanes parity along shared border.
	{
		TMap<uint32, FAcLandblockTerrain> World;
		FAcLandblockTerrain Left = MakeUniformBlock(1, 10);
		FAcLandblockTerrain Right = MakeUniformBlock(1, 10);
		for (int32 Vx = 0; Vx < 9; ++Vx)
		{
			SetVertex(Left, Vx, 4, 0x10, 10);
			SetVertex(Right, Vx, 4, 0x10, 10);
		}
		SetVertex(Right, 8, 4, 0x12, 10);
		World.Add(0x2020u, MoveTemp(Left));
		World.Add(0x2120u, MoveTemp(Right));

		TMap<uint32, FVector3f> Flow;
		AcWorldStreamerWaterFlow::BuildRiverFlowField(World, HeightTable, 9, Flow);

		auto MakeBinding = [](uint32 Word, int32 LbX, int32 LbY)
		{
			FAcWaterTerrainOwnershipBindingV1 B;
			B.BoundLandblock = Word;
			B.GridSide = 16;
			B.MinimumXcm = LbX * 19200;
			B.MaximumXcm = (LbX + 1) * 19200;
			B.MinimumYcm = LbY * 19200;
			B.MaximumYcm = (LbY + 1) * 19200;
			return B;
		};
		const int32 Gutter = 2;
		const int32 PaddedSide = 16 + 2 * Gutter;
		TArray<uint8> Lx, Ly, LSpd, Rx, Ry, RSpd;
		AcWorldStreamerWaterFlow::SampleFlowPlanes(MakeBinding(0x2020u, 0x20, 0x20), PaddedSide, 9, 2400.0f, Gutter, Flow, Lx, Ly, LSpd);
		AcWorldStreamerWaterFlow::SampleFlowPlanes(MakeBinding(0x2120u, 0x21, 0x20), PaddedSide, 9, 2400.0f, Gutter, Flow, Rx, Ry, RSpd);
		// Shared border: Left's col (Gutter + 16) corresponds to Right's col (Gutter + 0).
		const int32 MidRow = Gutter + 8;
		TestEqual(TEXT("cross-landblock border DirX matches bit-for-bit"),
			Lx[MidRow * PaddedSide + Gutter + 16], Rx[MidRow * PaddedSide + Gutter]);
		TestEqual(TEXT("cross-landblock border DirY matches bit-for-bit"),
			Ly[MidRow * PaddedSide + Gutter + 16], Ry[MidRow * PaddedSide + Gutter]);
		TestEqual(TEXT("cross-landblock border Speed matches bit-for-bit"),
			LSpd[MidRow * PaddedSide + Gutter + 16], RSpd[MidRow * PaddedSide + Gutter]);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterImpassableDropOffTest,
	"Mattekar.Water.ImpassableDropOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterImpassableDropOffTest::RunTest(const FString&)
{
	// 1. Predicate parity with AcTransitionGeometry::TerrainWater (all 81 vertices in 0x10..0x14).
	FAcLandblockTerrain AllDeepSea = MakeUniformBlock(0x14);
	TestTrue(TEXT("all-0x14 deep sea block is impassable"),
		AcWorldStreamerWaterFlow::IsWholeLandblockImpassableWater(&AllDeepSea, 9));

	FAcLandblockTerrain CoastalBlock = MakeUniformBlock(0x12);
	SetVertex(CoastalBlock, 0, 0, 0x01); // 1 sand/land corner makes the whole block passable
	TestFalse(TEXT("coastal block with 1 land corner is passable"),
		AcWorldStreamerWaterFlow::IsWholeLandblockImpassableWater(&CoastalBlock, 9));

	FAcLandblockTerrain FauxWaterBlock = MakeUniformBlock(0x16);
	TestFalse(TEXT("0x16 FauxWaterRunning is not in 0x10..0x14 whole-block wet"),
		AcWorldStreamerWaterFlow::IsWholeLandblockImpassableWater(&FauxWaterBlock, 9));

	// 2. Signed distance ramp + bit-exact cross-landblock parity across passable/impassable border.
	TMap<uint32, FAcLandblockTerrain> World;
	World.Add(0x5050u, CoastalBlock); // passable coastal block on the west
	World.Add(0x5150u, AllDeepSea);   // impassable all-water block on the east

	auto MakeBinding = [](uint32 Word, int32 LbX, int32 LbY)
	{
		FAcWaterTerrainOwnershipBindingV1 B;
		B.BoundLandblock = Word;
		B.GridSide = 64;
		B.MinimumXcm = LbX * 19200;
		B.MaximumXcm = (LbX + 1) * 19200;
		B.MinimumYcm = LbY * 19200;
		B.MaximumYcm = (LbY + 1) * 19200;
		return B;
	};

	const int32 Gutter = 4;
	const int32 PaddedSide = 64 + 2 * Gutter;
	TArray<uint8> PassablePlane, ImpassablePlane;
	AcWorldStreamerWaterFlow::SampleImpassableWaterDropOffPlane(
		MakeBinding(0x5050u, 0x50, 0x50), PaddedSide, 9, 2400.0f, Gutter, World, PassablePlane);
	AcWorldStreamerWaterFlow::SampleImpassableWaterDropOffPlane(
		MakeBinding(0x5150u, 0x51, 0x50), PaddedSide, 9, 2400.0f, Gutter, World, ImpassablePlane);

	const int32 MidRow = Gutter + 32;
	TestEqual(TEXT("interior of passable block reads 0"),
		PassablePlane[MidRow * PaddedSide + Gutter + 16], static_cast<uint8>(0));
	TestEqual(TEXT("interior of impassable block reads 255"),
		ImpassablePlane[MidRow * PaddedSide + Gutter + 32], static_cast<uint8>(255));

	// Last texel inside passable (col Gutter + 63) and first texel inside impassable (col Gutter + 64)
	// straddle the wall symmetrically around 128.
	const uint8 JustPassable = PassablePlane[MidRow * PaddedSide + Gutter + 63];
	const uint8 JustImpassable = PassablePlane[MidRow * PaddedSide + Gutter + 64];
	TestTrue(TEXT("last passable texel sits below 128"), JustPassable > 90 && JustPassable < 128);
	TestTrue(TEXT("first impassable texel sits above 128"), JustImpassable > 128 && JustImpassable < 165);
	TestTrue(TEXT("straddling texels average to 128 (wall)"),
		FMath::Abs((static_cast<int32>(JustPassable) + static_cast<int32>(JustImpassable)) - 255) <= 1);

	// Shared gutter texels agree bit-for-bit between the two adjacent landblocks.
	TestEqual(TEXT("border-west texel matches bit-for-bit across landblocks"),
		PassablePlane[MidRow * PaddedSide + Gutter + 63],
		ImpassablePlane[MidRow * PaddedSide + Gutter - 1]);
	TestEqual(TEXT("border-east texel matches bit-for-bit across landblocks"),
		PassablePlane[MidRow * PaddedSide + Gutter + 64],
		ImpassablePlane[MidRow * PaddedSide + Gutter]);

	return true;
}

#endif
