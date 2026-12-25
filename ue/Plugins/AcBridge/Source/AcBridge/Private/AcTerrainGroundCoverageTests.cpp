#include "AcRaisedFloors.h"
#include "AcTerrainGroundCoverage.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainGroundCoverageTest,
	"AcBridge.Terrain.GroundCoverCutout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainGroundCoverageTest::RunTest(const FString&)
{
	// Ground on either side of a 200 cm entrance, crossing land-cell bins.
	TArray<FVector2D> Triangles;
	const auto AddRectangle = [&Triangles](double Left, double Right)
	{
		Triangles.Append({FVector2D(Left, 2200), FVector2D(Right, 2200), FVector2D(Right, 2600),
			FVector2D(Left, 2200), FVector2D(Right, 2600), FVector2D(Left, 2600)});
	};
	AddRectangle(2000, 2300);
	AddRectangle(2500, 2800);
	const FAcTerrainGroundCoverage Ground(Triangles);
	TestTrue(TEXT("ground left of entrance"), Ground.Contains(2250, 2400));
	TestTrue(TEXT("ground right of entrance"), Ground.Contains(2550, 2500));
	TestTrue(TEXT("triangle seam remains ground"), Ground.Contains(2150, 2400));
	TestFalse(TEXT("grass root in entrance is excluded"), Ground.Contains(2400, 2400));
	TestFalse(TEXT("outside block is excluded"), Ground.Contains(-1, 2400));
	Algo::Reverse(Triangles);
	TestTrue(TEXT("either winding is supported"), FAcTerrainGroundCoverage(Triangles).Contains(2550, 2500));

	// Footprint coverage (#2895): a floor's angled edge can cross a stone between every point a
	// sampler would test. Ground is a 10 m square with a thin wedge notched up from its south edge,
	// fanned from the wedge tip.
	const FVector2D Tip(510, 300);
	const FVector2D Outline[] = {FVector2D(520, 0), FVector2D(1000, 0), FVector2D(1000, 1000), FVector2D(0, 1000),
		FVector2D(0, 0), FVector2D(500, 0)};
	TArray<FVector2D> Notched;
	for (int32 Index = 0; Index + 1 < static_cast<int32>(UE_ARRAY_COUNT(Outline)); ++Index)
	{
		Notched.Append({Tip, Outline[Index], Outline[Index + 1]});
	}
	const FAcTerrainGroundCoverage Notch(Notched);
	const FAcTerrainGroundCoverage::FPolygon Across = {
		FVector2D(470, 260), FVector2D(530, 260), FVector2D(530, 290), FVector2D(470, 290)};
	bool bSamplesOnGround = true;
	for (const double X : {470.0, 500.0, 530.0})
	{
		for (const double Y : {260.0, 275.0, 290.0})
		{
			bSamplesOnGround = bSamplesOnGround && Notch.Contains(X, Y);
		}
	}
	TestTrue(TEXT("every corner, edge and centre sample of the footprint is ground"), bSamplesOnGround);
	TestFalse(TEXT("the wedge through the footprint still fails it"), Notch.Covers(Across));
	FAcTerrainGroundCoverage::FPolygon Reversed = Across;
	Algo::Reverse(Reversed);
	TestFalse(TEXT("footprint winding does not matter"), Notch.Covers(Reversed));
	TestTrue(TEXT("a footprint clear of the wedge is covered"), Notch.Covers(
		{FVector2D(100, 100), FVector2D(160, 100), FVector2D(160, 130), FVector2D(100, 130)}));

	// Triangles crossing the 24 m bin edge are binned twice; a footprint half on them must not count
	// them twice and pass.
	const FAcTerrainGroundCoverage Strip({FVector2D(2000, 500), FVector2D(2410, 500), FVector2D(2410, 700),
		FVector2D(2000, 500), FVector2D(2410, 700), FVector2D(2000, 700)});
	TestFalse(TEXT("a footprint half on ground across a bin edge fails"), Strip.Covers(
		{FVector2D(2380, 600), FVector2D(2440, 600), FVector2D(2440, 640), FVector2D(2380, 640)}));
	TestTrue(TEXT("a footprint on ground across a bin edge passes"), Strip.Covers(
		{FVector2D(2380, 600), FVector2D(2405, 600), FVector2D(2405, 640), FVector2D(2380, 640)}));

	// Plant footprints (#3082): the whole block is ground but for a 10 m building floor that
	// straddles a land-cell edge. A tuft rooted on ground beside the wall must not reach the floor.
	TArray<FVector2D> Yard;
	const auto AddQuad = [&Yard](double Left, double Bottom, double Right, double Top)
	{
		Yard.Append({FVector2D(Left, Bottom), FVector2D(Right, Bottom), FVector2D(Right, Top),
			FVector2D(Left, Bottom), FVector2D(Right, Top), FVector2D(Left, Top)});
	};
	AddQuad(0, 0, 19200, 9000);
	AddQuad(0, 10000, 19200, 19200);
	AddQuad(0, 9000, 9000, 10000);
	AddQuad(10000, 9000, 19200, 10000);
	const FAcTerrainGroundCoverage Floor(Yard);
	TestTrue(TEXT("a tuft rooted 40 cm from the floor that reaches 30 cm stays"), Floor.CoversDiscOnBlock(8960, 9500, 30));
	TestFalse(TEXT("a tuft rooted 40 cm from the floor that reaches 50 cm leans indoors"),
		Floor.CoversDiscOnBlock(8960, 9500, 50));
	TestFalse(TEXT("the same reach off the floor's north wall fails"), Floor.CoversDiscOnBlock(9500, 10040, 50));
	TestFalse(TEXT("a root on the floor fails at any reach"), Floor.CoversDiscOnBlock(9500, 9500, 0));
	// The floor's south-west corner lies 42 cm away, 22.5 degrees off the axis: the direction an
	// inscribed octagon tests short.
	const FVector2D Corner(9000, 9000);
	const FVector2D Root = Corner - 42.0 * FVector2D(FMath::Cos(UE_DOUBLE_PI / 8.0), FMath::Sin(UE_DOUBLE_PI / 8.0));
	TestFalse(TEXT("a reach past an off-axis floor corner fails"), Floor.CoversDiscOnBlock(Root.X, Root.Y, 44));
	TestTrue(TEXT("a reach well short of the corner stays"), Floor.CoversDiscOnBlock(Root.X, Root.Y, 38));
	TestTrue(TEXT("open ground away from the floor keeps a wide tuft"), Floor.CoversDiscOnBlock(3000, 3000, 140));
	TestTrue(TEXT("the block does not judge the overhang past its edge"), Floor.CoversDiscOnBlock(10, 3000, 60));
	TestTrue(TEXT("a disc wholly off the block is not the block's to judge"), Floor.CoversDiscOnBlock(-100, 9500, 60));

	// Across a block edge (#3111): the centre block is uncut and a neighbour's floor stands 40 cm
	// past the shared edge, east of the centre or north of it.
	constexpr double BlockCm = FAcTerrainGroundCoverage::BlockCm;
	const auto GroundAround = [](double X0, double X1, double Y0, double Y1)
	{
		TArray<FVector2D> Triangles;
		const auto AddRectangle = [&Triangles](double Left, double Right, double Bottom, double Top)
		{
			Triangles.Append({FVector2D(Left, Bottom), FVector2D(Right, Bottom), FVector2D(Right, Top),
				FVector2D(Left, Bottom), FVector2D(Right, Top), FVector2D(Left, Top)});
		};
		AddRectangle(0, X0, 0, BlockCm);
		AddRectangle(X1, BlockCm, 0, BlockCm);
		AddRectangle(X0, X1, 0, Y0);
		AddRectangle(X0, X1, Y1, BlockCm);
		return MakeShared<const FAcTerrainGroundCoverage>(Triangles);
	};
	FAcTerrainGroundNeighborhood Edge;
	TestFalse(TEXT("an all-uncut neighbourhood has no cut"), Edge.HasCut());
	TestTrue(TEXT("an uncut neighbourhood keeps every tuft"), Edge.CoversDisc(BlockCm - 20, 9500, 70));
	Edge.Blocks[2][1] = GroundAround(40, 1040, 9000, 10000);
	Edge.Blocks[1][2] = GroundAround(9000, 10000, 40, 1040);
	TestTrue(TEXT("an uncut centre with a cut neighbour has a cut"), Edge.HasCut());
	TestTrue(TEXT("an edge tuft that stops short of the east neighbour's floor stays"),
		Edge.CoversDisc(BlockCm - 20, 9500, 50));
	TestFalse(TEXT("an edge tuft that reaches the east neighbour's floor fails"),
		Edge.CoversDisc(BlockCm - 20, 9500, 70));
	TestTrue(TEXT("the same tuft beside open ground across the edge stays"),
		Edge.CoversDisc(BlockCm - 20, 3000, 70));
	TestTrue(TEXT("an edge tuft that stops short of the north neighbour's floor stays"),
		Edge.CoversDisc(9500, BlockCm - 20, 50));
	TestFalse(TEXT("an edge tuft that reaches the north neighbour's floor fails"),
		Edge.CoversDisc(9500, BlockCm - 20, 70));
	TestFalse(TEXT("a root on a neighbour's floor fails"), Edge.CoversDisc(BlockCm + 500, 9500, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRaisedFloorsTest,
	"AcBridge.Terrain.RaisedFloors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRaisedFloorsTest::RunTest(const FString&)
{
	// A 10 x 4 m room at (20, 20) m, turned a quarter so that it runs north: x 16..20, y 20..30.
	constexpr uint32 Block = 0x31D6;
	const auto Room = [](double FloorM)
	{
		FAcEnvCell Cell;
		Cell.AcPos = FVector(20, 20, FloorM);
		Cell.AcRot = FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI);
		FAcEnvCellPatch& Floor = Cell.Patches.AddDefaulted_GetRef();
		Floor.Outline = {FVector2D(0, 0), FVector2D(10, 0), FVector2D(10, 4), FVector2D(0, 4)};
		FAcEnvCellPatch& Ceiling = Cell.Patches.AddDefaulted_GetRef();
		Ceiling.Normal = FVector::DownVector;
		Ceiling.Distance = -0.05f;
		Ceiling.Outline = Floor.Outline;
		return Cell;
	};
	const auto Floors = [](const FAcEnvCell& Cell, double RisePerMetre = 0)
	{
		AcRaisedFloors::FHeights Heights;
		for (int32 X = 0; X < 9; ++X)
		{
			for (int32 Y = 0; Y < 9; ++Y)
			{
				Heights[X * 9 + Y] = static_cast<float>(Y * 2400.0 * RisePerMetre);
			}
		}
		TArray<FAcTerrainGroundCoverage::FPolygon> Result;
		AcRaisedFloors::Append(Block, Heights, Cell, Result);
		return Result;
	};
	const auto AreaM2 = [](const TArray<FAcTerrainGroundCoverage::FPolygon>& Polygons)
	{
		double Area = 0;
		for (const FAcTerrainGroundCoverage::FPolygon& Polygon : Polygons)
		{
			Area += FMath::Abs(FAcTerrainGroundCoverage::SignedArea(Polygon)) / 10000.0;
		}
		return Area;
	};
	const TArray<FAcTerrainGroundCoverage::FPolygon> Low = Floors(Room(0.1));
	TestNearlyEqual(TEXT("a floor 10 cm up counts whole, its ceiling not at all"), AreaM2(Low), 40.0, 0.01);
	TestTrue(TEXT("a floor above the grass does not count"), Floors(Room(1)).IsEmpty());
	TestTrue(TEXT("a floor below the ground does not count"), Floors(Room(-1)).IsEmpty());
	// Ground rising 0.1 m per metre north under a floor at 2.7 m: the grass reaches it from y = 19 m and
	// the ground passes above it at y = 27 m.
	TestNearlyEqual(TEXT("a floor over a slope counts where it is low"), AreaM2(Floors(Room(2.7), 0.1)), 28.0, 0.05);
	FAcEnvCell Passage = Room(0.1);
	FAcEnvCellPortal& Opening = Passage.Portals.AddDefaulted_GetRef();
	Opening.OtherCell = 0xFFFF;
	Opening.bHasBounds = true;
	Opening.Max = FVector(10, 4, 0);
	TestTrue(TEXT("an opening onto the landscape is no floor"), Floors(Passage).IsEmpty());

	const FAcTerrainGroundCoverage Ground(FAcTerrainGroundCoverage::WholeBlock(), Low);
	TestFalse(TEXT("a root under the floor fails"), Ground.Contains(1800, 2500));
	TestTrue(TEXT("a root beside it stays"), Ground.Contains(1500, 2500));
	TestFalse(TEXT("a tuft that reaches under the floor fails"), Ground.CoversDiscOnBlock(1560, 2500, 50));
	TestTrue(TEXT("one that stops short stays"), Ground.CoversDiscOnBlock(1560, 2500, 30));
	TestTrue(TEXT("a land cell without the floor is whole"), Ground.CoversDiscOnBlock(9000, 9000, 140));
	return true;
}
#endif
