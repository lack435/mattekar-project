#if WITH_DEV_AUTOMATION_TESTS

#include "AcDungeonFeatures.h"
#include "AcDungeonGeneration.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Misc/AutomationTest.h"

// A patch as the install writes one: Points go round the face, which is turned to face Inward.
static FAcEnvCellPatch MakePatch(uint16 Slot, TArray<FVector> Points, const FVector& Inward)
{
	FVector Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Normal, Inward) < 0.0)
	{
		Algo::Reverse(Points);
		Normal = -Normal;
	}
	FAcEnvCellPatch Patch;
	Patch.Slot = Slot;
	Patch.Normal = Normal;
	Patch.Distance = FVector::DotProduct(Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Normal);
	const FVector Up = FVector::CrossProduct(Normal, Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up)); }
	return Patch;
}

// A vertical wall from Start to End (plan), Bottom to Top high.
static FAcEnvCellPatch Wall(uint16 Slot, const FVector2D& Start, const FVector2D& End, double Bottom, double Top, const FVector2D& Inward)
{
	return MakePatch(Slot, {FVector(Start, Bottom), FVector(End, Bottom), FVector(End, Top), FVector(Start, Top)}, FVector(Inward, 0.0));
}

// A level rectangle at Height between two plan corners, facing up (a floor) or down (a ceiling).
static FAcEnvCellPatch Level(uint16 Slot, const FVector2D& Low, const FVector2D& High, double Height, bool bUp)
{
	return MakePatch(Slot, {FVector(Low.X, Low.Y, Height), FVector(High.X, Low.Y, Height), FVector(High.X, High.Y, Height),
		FVector(Low.X, High.Y, Height)}, bUp ? FVector::UpVector : FVector::DownVector);
}

static FAcEnvCellPortal Portal(uint16 Polygon, const FVector& Min, const FVector& Max)
{
	FAcEnvCellPortal Result;
	Result.PolygonId = Polygon;
	Result.OtherCell = 0x0100;
	Result.bHasBounds = true;
	Result.Min = Min;
	Result.Max = Max;
	return Result;
}

static int32 Ends(const TArray<AcDungeonFeatures::FWallRun>& Runs, AcDungeonFeatures::EEnd Kind)
{
	int32 Count = 0;
	for (const AcDungeonFeatures::FWallRun& Run : Runs) { Count += (Run.StartEnd.Kind == Kind) + (Run.EndEnd.Kind == Kind); }
	return Count;
}

static double TotalLength(const TArray<AcDungeonFeatures::FWallRun>& Runs)
{
	double Length = 0.0;
	for (const AcDungeonFeatures::FWallRun& Run : Runs) { Length += Run.Length(); }
	return Length;
}

// A 10 x 10 x 6 m room (floor slot 0, walls 1, ceiling 2) with a 2 x 3 m door in its +X wall.
static FAcEnvCell DoorRoom()
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x00960001;
	Cell.Patches.Add(Level(0, FVector2D(-5, -5), FVector2D(5, 5), 0.0, true));
	Cell.Patches.Add(Level(2, FVector2D(-5, -5), FVector2D(5, 5), 6.0, false));
	Cell.Patches.Add(Wall(1, FVector2D(-5, -5), FVector2D(5, -5), 0.0, 6.0, FVector2D(0, 1)));
	Cell.Patches.Add(Wall(1, FVector2D(-5, 5), FVector2D(5, 5), 0.0, 6.0, FVector2D(0, -1)));
	Cell.Patches.Add(Wall(1, FVector2D(-5, -5), FVector2D(-5, 5), 0.0, 6.0, FVector2D(1, 0)));
	Cell.Patches.Add(Wall(1, FVector2D(5, -5), FVector2D(5, -1), 0.0, 6.0, FVector2D(-1, 0)));
	Cell.Patches.Add(Wall(1, FVector2D(5, 1), FVector2D(5, 5), 0.0, 6.0, FVector2D(-1, 0)));
	Cell.Patches.Add(Wall(1, FVector2D(5, -1), FVector2D(5, 1), 3.0, 6.0, FVector2D(-1, 0)));
	Cell.Portals.Add(Portal(7, FVector(5, -1, 0), FVector(5, 1, 3)));
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFeaturesRoomTest, "AcBridge.Dungeons.Generation.Features.Room",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFeaturesRoomTest::RunTest(const FString&)
{
	using namespace AcDungeonFeatures;
	const FShapeFeatures Features = Extract(DoorRoom());
	TestTrue(TEXT("the patches are read"), Features.bHasGeometry);
	TestTrue(TEXT("three slots"), Features.Slots == TArray<uint16>({0, 1, 2}));
	if (TestEqual(TEXT("one floor region"), Features.Floors.Num(), 1))
	{
		TestTrue(TEXT("a level floor"), Features.Floors[0].IsLevel());
		TestEqual(TEXT("its area"), Features.Floors[0].Area, 100.0, .001);
	}
	TestEqual(TEXT("the main floor"), Features.MainFloor, 0.0, .001);
	// Three whole walls and the door wall's two sides.
	TestEqual(TEXT("five wall bases"), Features.Bases.Num(), 5);
	TestEqual(TEXT("the bases stop at the door"), TotalLength(Features.Bases), 38.0, .001);
	TestEqual(TEXT("both ends of four inside corners"), Ends(Features.Bases, EEnd::InsideCorner), 8);
	TestEqual(TEXT("two jambs"), Ends(Features.Bases, EEnd::Jamb), 2);
	TestEqual(TEXT("no free or outside ends"), Ends(Features.Bases, EEnd::Free) + Ends(Features.Bases, EEnd::OutsideCorner), 0);
	TestEqual(TEXT("four corners listed"), Features.Corners.Num(), 4);
	TestTrue(TEXT("all of them inside"), !Features.Corners.ContainsByPredicate([](const FCorner& Corner) { return !Corner.bInside; }));
	const FWallRun* South = Features.Bases.FindByPredicate([](const FWallRun& Run) { return Run.Inward.Equals(FVector2D(0, 1), .001); });
	if (TestNotNull(TEXT("the south wall's base"), South))
	{
		// Counter-clockwise round the room: the room is on the left.
		TestTrue(TEXT("runs east"), South->A.Equals(FVector(-5, -5, 0), .001) && South->B.Equals(FVector(5, -5, 0), .001));
		TestEqual(TEXT("upright"), South->Lean, 0.0, .001);
	}
	// The door wall's three patches share one top under the ceiling.
	TestEqual(TEXT("four wall tops"), Features.Tops.Num(), 4);
	TestEqual(TEXT("the tops run round the room"), TotalLength(Features.Tops), 40.0, .001);
	TestTrue(TEXT("every top meets the ceiling"), !Features.Tops.ContainsByPredicate([](const FWallRun& Top) { return !Top.bUnderCeiling; }));
	if (TestEqual(TEXT("one opening"), Features.Openings.Num(), 1))
	{
		const FOpening& Door = Features.Openings[0];
		TestTrue(TEXT("in a wall"), Door.Kind == EOpening::Side && Door.bResolved);
		TestEqual(TEXT("2 m wide"), Door.Width(), 2.0, .001);
		TestEqual(TEXT("3 m high"), Door.Head() - Door.Sill(), 3.0, .001);
		TestTrue(TEXT("facing the room"), Door.Inward.Equals(FVector2D(-1, 0), .001));
		TestTrue(TEXT("jambs ordered like runs"), Door.JambA.Equals(FVector(5, -1, 0), .001) && Door.JambB.Equals(FVector(5, 1, 0), .001));
	}
	TestTrue(TEXT("a flat ceiling"), Features.Ceiling == ECeiling::Flat);
	TestEqual(TEXT("at 6 m"), Features.CeilingHigh, 6.0, .001);

	FAcEnvCell Bare;
	TestFalse(TEXT("no patches, no geometry"), Extract(Bare).bHasGeometry);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFeaturesShapesTest, "AcBridge.Dungeons.Generation.Features.Shapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFeaturesShapesTest::RunTest(const FString&)
{
	using namespace AcDungeonFeatures;
	// An L: the south half 10 x 5 m under a 4 m ceiling, the north-west quarter under 3.5 m.
	FAcEnvCell L;
	L.Patches.Add(Level(0, FVector2D(-5, -5), FVector2D(5, 0), 0.0, true));
	L.Patches.Add(Level(0, FVector2D(-5, 0), FVector2D(0, 5), 0.0, true));
	L.Patches.Add(Level(2, FVector2D(-5, -5), FVector2D(5, 0), 4.0, false));
	L.Patches.Add(Level(2, FVector2D(-5, 0), FVector2D(0, 5), 3.5, false));
	L.Patches.Add(Wall(1, FVector2D(-5, -5), FVector2D(5, -5), 0.0, 4.0, FVector2D(0, 1)));
	L.Patches.Add(Wall(1, FVector2D(5, -5), FVector2D(5, 0), 0.0, 4.0, FVector2D(-1, 0)));
	L.Patches.Add(Wall(1, FVector2D(5, 0), FVector2D(0, 0), 0.0, 4.0, FVector2D(0, -1)));
	L.Patches.Add(Wall(1, FVector2D(0, 0), FVector2D(0, 5), 0.0, 3.5, FVector2D(-1, 0)));
	L.Patches.Add(Wall(1, FVector2D(0, 5), FVector2D(-5, 5), 0.0, 3.5, FVector2D(0, -1)));
	L.Patches.Add(Wall(1, FVector2D(-5, 0), FVector2D(-5, -5), 0.0, 4.0, FVector2D(1, 0)));
	L.Patches.Add(Wall(1, FVector2D(-5, 5), FVector2D(-5, 0), 0.0, 3.5, FVector2D(1, 0)));
	const FShapeFeatures Features = Extract(L);
	if (TestEqual(TEXT("the two floor pieces are one region"), Features.Floors.Num(), 1))
	{
		TestEqual(TEXT("of both pieces"), Features.Floors[0].Pieces.Num(), 2);
		TestEqual(TEXT("75 m2"), Features.Floors[0].Area, 75.0, .001);
	}
	// The west wall's two patches share one base.
	TestEqual(TEXT("six wall bases"), Features.Bases.Num(), 6);
	TestEqual(TEXT("five inside corners"), Features.Corners.FilterByPredicate([](const FCorner& Corner) { return Corner.bInside; }).Num(), 5);
	const FCorner* Reflex = Features.Corners.FindByPredicate([](const FCorner& Corner) { return !Corner.bInside; });
	TestTrue(TEXT("one outside corner, at the L's elbow"), Reflex && Reflex->Position.Equals(FVector::ZeroVector, .001));
	TestTrue(TEXT("a stepped ceiling"), Features.Ceiling == ECeiling::Stepped);
	TestTrue(TEXT("from 3.5 to 4 m"), FMath::IsNearlyEqual(Features.CeilingLow, 3.5, .001) && FMath::IsNearlyEqual(Features.CeilingHigh, 4.0, .001));

	// A 45 deg wall from (0, 5) to (5, 0) with a door between (3, 2) and (2, 3). Its box's first diagonal
	// runs the other way; only the wall's plane settles the footprint.
	FAcEnvCell Slanted;
	const FVector2D Inward = FVector2D(-1, -1).GetSafeNormal();
	Slanted.Patches.Add(Wall(1, FVector2D(5, 0), FVector2D(3, 2), 0.0, 4.0, Inward));
	Slanted.Patches.Add(Wall(1, FVector2D(2, 3), FVector2D(0, 5), 0.0, 4.0, Inward));
	Slanted.Patches.Add(Wall(1, FVector2D(3, 2), FVector2D(2, 3), 2.5, 4.0, Inward));
	Slanted.Portals.Add(Portal(3, FVector(2, 2, 0), FVector(3, 3, 2.5)));
	const FShapeFeatures Walkway = Extract(Slanted);
	if (TestEqual(TEXT("one diagonal opening"), Walkway.Openings.Num(), 1))
	{
		const FOpening& Door = Walkway.Openings[0];
		TestTrue(TEXT("settled by the wall"), Door.bResolved);
		TestTrue(TEXT("facing the room"), Door.Inward.Equals(Inward, .001));
		TestEqual(TEXT("its footprint is the wall's diagonal"), Door.Width(), FMath::Sqrt(2.0), .001);
		TestTrue(TEXT("on the wall's line"), FMath::IsNearlyEqual(Door.JambA.X + Door.JambA.Y, 5.0, .001) &&
			FMath::IsNearlyEqual(Door.JambB.X + Door.JambB.Y, 5.0, .001));
	}

	// A 45 deg corridor's open end between (3, 2) and (2, 3): no wall lies in its plane, but the side walls end at its corners.
	FAcEnvCell Corridor;
	Corridor.Patches.Add(MakePatch(0, {FVector(0, -1, 0), FVector(3, 2, 0), FVector(2, 3, 0), FVector(-1, 0, 0)}, FVector::UpVector));
	Corridor.Patches.Add(Wall(1, FVector2D(-1, 0), FVector2D(2, 3), 0.0, 3.0, FVector2D(1, -1).GetSafeNormal()));
	Corridor.Patches.Add(Wall(1, FVector2D(0, -1), FVector2D(3, 2), 0.0, 3.0, FVector2D(-1, 1).GetSafeNormal()));
	Corridor.Portals.Add(Portal(4, FVector(2, 2, 0), FVector(3, 3, 3)));
	const FShapeFeatures Run = Extract(Corridor);
	if (TestEqual(TEXT("the corridor's end"), Run.Openings.Num(), 1))
	{
		const FOpening& End = Run.Openings[0];
		TestTrue(TEXT("settled by the walls ending at it"), End.bResolved);
		TestTrue(TEXT("facing back along the corridor"), End.Inward.Equals(Inward, .001));
		TestEqual(TEXT("as wide as the corridor"), End.Width(), FMath::Sqrt(2.0), .001);
	}
	TestEqual(TEXT("both side walls stop at its jambs"), Ends(Run.Bases, EEnd::Jamb), 2);

	// A partition drawn both ways at the edge of a floor: its foot is on the floor's side only. A one-sided
	// wall's foot counts at a floor level even with no floor in front (the next cell of the tile can carry it).
	FAcEnvCell Partition;
	Partition.Patches.Add(Level(0, FVector2D(-3, -2), FVector2D(0, 2), 0.0, true));
	Partition.Patches.Add(Wall(1, FVector2D(0, -2), FVector2D(0, 2), 0.0, 3.0, FVector2D(-1, 0)));
	Partition.Patches.Add(Wall(1, FVector2D(0, -2), FVector2D(0, 2), 0.0, 3.0, FVector2D(1, 0)));
	Partition.Patches.Add(Wall(1, FVector2D(5, -2), FVector2D(5, 2), 0.0, 3.0, FVector2D(-1, 0)));
	const FShapeFeatures Split = Extract(Partition);
	TestEqual(TEXT("one base on the partition and one on the far wall"), Split.Bases.Num(), 2);
	TestTrue(TEXT("the partition's base faces its floor"), Split.Bases.ContainsByPredicate([](const FWallRun& Base)
	{
		return FMath::IsNearlyZero(Base.A.X, .001) && Base.Inward.Equals(FVector2D(-1, 0), .001);
	}));

	// A partition from the middle of a room's south wall: both its faces meet that wall at a T, and end free in the room.
	FAcEnvCell Tee;
	Tee.Patches.Add(Level(0, FVector2D(-5, -5), FVector2D(5, 5), 0.0, true));
	Tee.Patches.Add(Wall(1, FVector2D(-5, -5), FVector2D(5, -5), 0.0, 3.0, FVector2D(0, 1)));
	Tee.Patches.Add(Wall(1, FVector2D(-5, 5), FVector2D(5, 5), 0.0, 3.0, FVector2D(0, -1)));
	Tee.Patches.Add(Wall(1, FVector2D(-5, -5), FVector2D(-5, 5), 0.0, 3.0, FVector2D(1, 0)));
	Tee.Patches.Add(Wall(1, FVector2D(5, -5), FVector2D(5, 5), 0.0, 3.0, FVector2D(-1, 0)));
	Tee.Patches.Add(Wall(1, FVector2D(0, -5), FVector2D(0, 0), 0.0, 3.0, FVector2D(-1, 0)));
	Tee.Patches.Add(Wall(1, FVector2D(0, -5), FVector2D(0, 0), 0.0, 3.0, FVector2D(1, 0)));
	const FShapeFeatures Branch = Extract(Tee);
	TestEqual(TEXT("four walls and the partition's two faces"), Branch.Bases.Num(), 6);
	TestEqual(TEXT("the room's corners and both sides of the T are inside corners"), Ends(Branch.Bases, EEnd::InsideCorner), 10);
	TestEqual(TEXT("the partition ends free in the room"), Ends(Branch.Bases, EEnd::Free), 2);
	TestEqual(TEXT("six corners listed"), Branch.Corners.Num(), 6);
	const TArray<FCorner> AtTee = Branch.Corners.FilterByPredicate([](const FCorner& Corner) { return Corner.Position.Equals(FVector(0, -5, 0), .001); });
	if (TestEqual(TEXT("two of them at the T"), AtTee.Num(), 2))
	{
		for (const FCorner& Corner : AtTee)
		{
			// The partition's face ends there; the south wall passes through.
			TestTrue(TEXT("an inside T"), Corner.bInside && Corner.bTee);
			TestTrue(TEXT("the partition ends, the wall passes"), Branch.Bases.IsValidIndex(Corner.Ending) && Branch.Bases.IsValidIndex(Corner.Meeting) &&
				FMath::IsNearlyZero(Branch.Bases[Corner.Ending].A.X, .001) && Branch.Bases[Corner.Meeting].Inward.Equals(FVector2D(0, 1), .001));
		}
	}
	TestFalse(TEXT("the room's own corners are not T's"), Branch.Corners.ContainsByPredicate([](const FCorner& Corner)
	{
		return Corner.bTee && !Corner.Position.Equals(FVector(0, -5, 0), .001);
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFeaturesPortalPlaneTest, "AcBridge.Dungeons.Generation.Features.PortalPlane",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFeaturesPortalPlaneTest::RunTest(const FString&)
{
	using namespace AcDungeonFeatures;
	// A corridor running west from x = 0 whose open end leans 1 m out over its 5 m height (#4483). Its box is
	// 1 x 6 m in plan: neither thin nor a diagonal, so the box alone cannot say which way the opening runs.
	FAcEnvCell Corridor;
	Corridor.Patches.Add(Level(0, FVector2D(-10, -3), FVector2D(0, 3), 0.0, true));
	Corridor.Patches.Add(Wall(1, FVector2D(-10, -3), FVector2D(0, -3), 0.0, 5.0, FVector2D(0, 1)));
	Corridor.Patches.Add(Wall(1, FVector2D(-10, 3), FVector2D(0, 3), 0.0, 5.0, FVector2D(0, -1)));
	FAcEnvCellPortal End = Portal(5, FVector(0, -3, 0), FVector(1, 3, 5));
	Corridor.Portals.Add(End);
	const FShapeFeatures BoxOnly = Extract(Corridor);
	TestTrue(TEXT("without its plane the leaning end is unresolved"), BoxOnly.Openings.Num() == 1 && !BoxOnly.Openings[0].bResolved);

	End.bHasPlane = true;
	End.PlaneNormal = FVector(5, 0, -1).GetSafeNormal();
	End.PlaneDistance = 0.0;
	Corridor.Portals[0] = End;
	const FShapeFeatures Features = Extract(Corridor);
	if (TestEqual(TEXT("one opening"), Features.Openings.Num(), 1))
	{
		const FOpening& Opening = Features.Openings[0];
		TestTrue(TEXT("its plane resolves it"), Opening.Kind == EOpening::Side && Opening.bResolved);
		TestTrue(TEXT("facing back along the corridor"), Opening.Inward.Equals(FVector2D(-1, 0), .001));
		TestTrue(TEXT("its footprint is the plane's foot, across the corridor"), Opening.JambA.Equals(FVector(0, -3, 0), .001) &&
			Opening.JambB.Equals(FVector(0, 3, 0), .001));
	}
	TestEqual(TEXT("both side walls stop at its jambs"), Ends(Features.Bases, EEnd::Jamb), 2);

	// The plane takes the place of the box's thin axis: the door room's door resolves the same with its plane.
	FAcEnvCell Room = DoorRoom();
	Room.Portals[0].bHasPlane = true;
	Room.Portals[0].PlaneNormal = FVector(-1, 0, 0);
	Room.Portals[0].PlaneDistance = -5.0;
	const FShapeFeatures Door = Extract(Room);
	TestTrue(TEXT("a thin box's plane gives the same door"), Door.Openings.Num() == 1 && Door.Openings[0].bResolved &&
		Door.Openings[0].JambA.Equals(FVector(5, -1, 0), .001) && Door.Openings[0].JambB.Equals(FVector(5, 1, 0), .001) &&
		Door.Openings[0].Inward.Equals(FVector2D(-1, 0), .001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFeaturesPortalsOnlyTest, "AcBridge.Dungeons.Generation.Features.PortalsOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFeaturesPortalsOnlyTest::RunTest(const FString&)
{
	using namespace AcDungeonFeatures;
	// No supported face (every slot dropped at install), but the portal boxes are still known.
	FAcEnvCell Cell;
	Cell.Portals.Add(Portal(2, FVector(5, -1, 0), FVector(5, 1, 3)));
	Cell.Portals.Add(Portal(3, FVector(-2, -2, 6), FVector(2, 2, 6)));
	const FShapeFeatures Features = Extract(Cell);
	TestFalse(TEXT("no geometry"), Features.bHasGeometry);
	if (TestEqual(TEXT("both openings kept"), Features.Openings.Num(), 2))
	{
		TestTrue(TEXT("the wall opening, facing unknown"), Features.Openings[0].Kind == EOpening::Side && !Features.Openings[0].bResolved);
		TestTrue(TEXT("the opening up"), Features.Openings[1].Kind == EOpening::Up && Features.Openings[1].bResolved);
	}
	TestTrue(TEXT("open above"), Features.Ceiling == ECeiling::Open);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFeaturesCacheTest, "AcBridge.Dungeons.Generation.Features.Cache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFeaturesCacheTest::RunTest(const FString&)
{
	AcDungeonGeneration::FBlockSnapshot Block;
	const FAcEnvCell Room = DoorRoom();
	FAcEnvCell Copy = Room;
	Copy.AcPos = FVector(20, 0, 0);
	Copy.Portals[0].OtherCell = 0x0200;
	FAcEnvCell Sealed = Room;
	Sealed.Portals.Reset();
	TestNotNull(TEXT("without a cache the features are extracted afresh"), Block.Features(Room).Get());
	Block.FeatureCache = MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
	const TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe> First = Block.Features(Room);
	TestTrue(TEXT("another placement of the shape shares the extraction"), First.IsValid() && Block.Features(Copy) == First);
	const TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe> Closed = Block.Features(Sealed);
	TestTrue(TEXT("a cell that opens fewer polygons is its own input"), Closed.IsValid() && Closed != First);
	TestTrue(TEXT("and has no opening"), Closed.IsValid() && Closed->Openings.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonRegionsFromPatchesTest, "AcBridge.Dungeons.Generation.RegionsFromPatches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonRegionsFromPatchesTest::RunTest(const FString&)
{
	// A room tile: a floor drawn as two faces, a full-square ceiling, walls on another slot.
	const TArray<FAcEnvCellPatch> Room = {
		Level(2, FVector2D(-5, -5), FVector2D(0, 5), 0, true), Level(2, FVector2D(0, -5), FVector2D(5, 5), 0, true),
		Level(3, FVector2D(-5, -5), FVector2D(5, 5), 4, false),
		Wall(1, FVector2D(-5, -5), FVector2D(5, -5), 0, 4, FVector2D(0, 1))};
	const TArray<FAcEnvCellRegion> Regions = AcEnvCellPatch::Regions(Room);
	if (TestEqual(TEXT("the floor and the ceiling are regions, the walls are not"), Regions.Num(), 2))
	{
		TestTrue(TEXT("the floor joins its faces into one outline at the cell's floor"), Regions[0].Kind == 1 &&
			Regions[0].Slot == 2 && Regions[0].Height == 0 && Regions[0].Outline.Num() == 4);
		TestTrue(TEXT("the ceiling keeps its height"), Regions[1].Kind == 2 && Regions[1].Slot == 3 &&
			FMath::IsNearlyEqual(Regions[1].Height, 4.f, 1e-4f) && Regions[1].Outline.Num() == 4);
		bool bClockwise = false;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const FVector2D& A = Regions[0].Outline[Index];
			bClockwise |= FVector2D::CrossProduct(Regions[0].Outline[(Index + 1) % 4] - A, Regions[0].Outline[(Index + 2) % 4] - A) <= 0;
		}
		TestFalse(TEXT("outlines go counter-clockwise"), bClockwise);
	}
	// An L of two faces leaves a notch in its hull: not a complete convex region.
	TestTrue(TEXT("an incomplete floor is no region"), AcEnvCellPatch::Regions({
		Level(2, FVector2D(-5, -5), FVector2D(0, 5), 0, true), Level(2, FVector2D(0, -5), FVector2D(5, 0), 0, true)}).IsEmpty());
	TestTrue(TEXT("a raised floor is no region"), AcEnvCellPatch::Regions({Level(2, FVector2D(-5, -5), FVector2D(5, 5), 1, true)}).IsEmpty());
	TestTrue(TEXT("a slot that also draws a slope is no region"), AcEnvCellPatch::Regions({
		Level(2, FVector2D(-5, -5), FVector2D(0, 5), 0, true),
		MakePatch(2, {FVector(0, -5, 0), FVector(5, -5, 1), FVector(5, 5, 1), FVector(0, 5, 0)}, FVector::UpVector)}).IsEmpty());
	TestTrue(TEXT("a ceiling short of the full square is no region"),
		AcEnvCellPatch::Regions({Level(3, FVector2D(-5, -5), FVector2D(4, 5), 4, false)}).IsEmpty());
	return true;
}

#endif
