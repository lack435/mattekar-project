#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static constexpr uint32 TestLandblock = 0x01E3;

static FAcEnvCell MakeCell(std::initializer_list<uint16> Neighbours, bool bSeenOutside)
{
	FAcEnvCell Cell;
	Cell.bSeenOutsideKnown = true;
	Cell.bSeenOutside = bSeenOutside;
	for (const uint16 Other : Neighbours)
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.OtherCell = Other;
	}
	return Cell;
}

static void AddCell(TMap<uint32, FAcEnvCell>& Cells, uint16 Index, FAcEnvCell Cell)
{
	Cells.Add((TestLandblock << 16) | Index, MoveTemp(Cell));
}

static FAcEnvCellPatch MakePatch(const FVector& Normal, float Distance, std::initializer_list<FVector2D> Outline)
{
	FAcEnvCellPatch Patch;
	Patch.Normal = Normal.GetSafeNormal();
	Patch.Distance = Distance;
	Patch.Outline = Outline;
	return Patch;
}

// ADR 0058 section 1: an enclosed area is the non-SeenOutside cells joined through such cells. The
// flood stops at a building room and at the outside, so a cellar under a building is its own area.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapEnclosedAreaTest, "Mattekar.DungeonMap.EnclosedArea",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapEnclosedAreaTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TMap<uint32, FAcEnvCell> Cells;
	AddCell(Cells, 0x100, MakeCell({ 0x101, AcDungeonMap::OutsideCell }, false));
	AddCell(Cells, 0x101, MakeCell({ 0x100, 0x102 }, false));
	AddCell(Cells, 0x102, MakeCell({ 0x101, 0x103 }, true)); // a building room
	AddCell(Cells, 0x103, MakeCell({ 0x102 }, false));        // the cellar under it
	AddCell(Cells, 0x104, MakeCell({ AcDungeonMap::OutsideCell }, false));

	TestEqual(TEXT("the area joins through enclosed cells only"),
		AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x100).Num(), 2);
	TestTrue(TEXT("both enclosed rooms are in it"),
		AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x101).Includes(TSet<uint16>{ 0x100, 0x101 }));
	const TSet<uint16> Cellar = AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x103);
	TestTrue(TEXT("a cellar behind a building room is its own area"), Cellar.Num() == 1 && Cellar.Contains(0x103));
	TestEqual(TEXT("a building room has no area"), AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x102).Num(), 0);
	TestEqual(TEXT("cells joined only through the outside are separate"),
		AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x104).Num(), 1);
	TestEqual(TEXT("a missing cell has no area"), AcDungeonMap::FindEnclosedArea(TestLandblock, Cells, 0x200).Num(), 0);
	return true;
}

// The faces land in landblock metres through the cell's position and rotation: a floor as its
// outline, a wall as the segment it stands on, a ramp flagged sloped, a ceiling dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapFacesTest, "Mattekar.DungeonMap.Faces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapFacesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcEnvCell Cell = MakeCell({}, false);
	Cell.AcPos = FVector(10.0, 20.0, -6.0);
	Cell.AcRot = FQuat(FVector::UpVector, UE_HALF_PI); // local +X faces block +Y
	Cell.Patches.Add(MakePatch(FVector::UpVector, 0.0f,
		{ FVector2D(0.0, 0.0), FVector2D(2.0, 0.0), FVector2D(2.0, 2.0), FVector2D(0.0, 2.0) }));
	Cell.Patches.Add(MakePatch(FVector::ForwardVector, 1.0f,
		{ FVector2D(-1.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 2.0), FVector2D(-1.0, 2.0) }));
	Cell.Patches.Add(MakePatch(FVector(0.0, -0.6, 0.8), 0.0f,
		{ FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0) }));
	Cell.Patches.Add(MakePatch(-FVector::UpVector, -3.0f,
		{ FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(1.0, 1.0) }));
	TMap<uint32, FAcEnvCell> Cells;
	AddCell(Cells, 0x100, MoveTemp(Cell));

	const FAcDungeonMapArea Area = AcDungeonMap::Build(TestLandblock, Cells, 0x100);
	if (!TestEqual(TEXT("the floor and the ramp are floors; the ceiling is not"), Area.Floors.Num(), 2) ||
		!TestEqual(TEXT("one wall"), Area.Walls.Num(), 1))
	{
		return false;
	}
	const FAcDungeonMapFloor& Floor = Area.Floors[0];
	TestFalse(TEXT("a level floor is not a ramp"), Floor.bSloped);
	TestTrue(TEXT("a ramp is sloped"), Area.Floors[1].bSloped);
	TestEqual(TEXT("the floor stands at the cell's height"), Floor.MinZ, -6.0f, 1e-4f);
	const FBox2f FloorBox(Floor.Points);
	TestTrue(TEXT("the floor is turned and moved into the landblock"),
		FloorBox.Min.Equals(FVector2f(8.0f, 20.0f), 1e-4f) && FloorBox.Max.Equals(FVector2f(10.0f, 22.0f), 1e-4f));
	const FAcDungeonMapWall& Wall = Area.Walls[0];
	TestEqual(TEXT("the wall stands one metre along its turned normal"), Wall.A.Y, 21.0f, 1e-4f);
	TestEqual(TEXT("both ends on that line"), Wall.B.Y, 21.0f, 1e-4f);
	TestEqual(TEXT("the wall is two metres long"), FVector2f::Distance(Wall.A, Wall.B), 2.0f, 1e-4f);
	TestTrue(TEXT("the wall keeps its height range"),
		FMath::IsNearlyEqual(Wall.MinZ, -6.0f, 1e-4f) && FMath::IsNearlyEqual(Wall.MaxZ, -4.0f, 1e-4f));
	TestTrue(TEXT("the area's bounds cover its floors"), Area.Bounds.IsInside(FVector2f(9.0f, 21.0f)));
	return true;
}

// The radar shows the player's level: floors within the slice, the walls standing on it, and the
// part of a ramp that meets it; the levels above and below drop out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapSliceTest, "Mattekar.DungeonMap.Slice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapSliceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Floor = [](float MinZ, float MaxZ)
	{
		FAcDungeonMapFloor Result;
		Result.MinZ = MinZ;
		Result.MaxZ = MaxZ;
		return Result;
	};
	auto Wall = [](float MinZ, float MaxZ)
	{
		FAcDungeonMapWall Result;
		Result.MinZ = MinZ;
		Result.MaxZ = MaxZ;
		return Result;
	};
	TestTrue(TEXT("the player's floor"), AcDungeonMap::IsFloorInSlice(Floor(0.0f, 0.0f), 0.0f));
	TestFalse(TEXT("the level below"), AcDungeonMap::IsFloorInSlice(Floor(-6.0f, -6.0f), 0.0f));
	TestFalse(TEXT("the level above"), AcDungeonMap::IsFloorInSlice(Floor(6.0f, 6.0f), 0.0f));
	TestTrue(TEXT("a ramp down from this level"), AcDungeonMap::IsFloorInSlice(Floor(-6.0f, 0.0f), 0.0f));
	TestTrue(TEXT("the ramp's lower level, standing on it"), AcDungeonMap::IsFloorInSlice(Floor(-6.0f, -6.0f), -5.0f));
	TestTrue(TEXT("a wall of this level"), AcDungeonMap::IsWallInSlice(Wall(0.0f, 3.0f), 0.0f));
	TestFalse(TEXT("a wall of the level below"), AcDungeonMap::IsWallInSlice(Wall(-6.0f, -3.0f), 0.0f));
	TestFalse(TEXT("a wall of the level above"), AcDungeonMap::IsWallInSlice(Wall(6.0f, 9.0f), 0.0f));
	return true;
}

// Heading-up: what is ahead draws above the centre and what is to the right draws right, turning as
// the radar's cardinal letters do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapRadarProjectionTest, "Mattekar.DungeonMap.RadarProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapRadarProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector2f Player(100.0f, 100.0f);
	const FVector2f North = Player + FVector2f(0.0f, 5.0f);
	const FVector2f East = Player + FVector2f(5.0f, 0.0f);
	TestTrue(TEXT("facing north, north is up"), AcDungeonMap::ToRadar(North, Player, 0.0f).Equals(FVector2f(0.0f, -5.0f), 1e-4f));
	TestTrue(TEXT("facing north, east is right"), AcDungeonMap::ToRadar(East, Player, 0.0f).Equals(FVector2f(5.0f, 0.0f), 1e-4f));
	TestTrue(TEXT("facing east, north is left"), AcDungeonMap::ToRadar(North, Player, 90.0f).Equals(FVector2f(-5.0f, 0.0f), 1e-4f));
	TestTrue(TEXT("facing east, east is up"), AcDungeonMap::ToRadar(East, Player, 90.0f).Equals(FVector2f(0.0f, -5.0f), 1e-4f));
	TestTrue(TEXT("facing south, north is down"), AcDungeonMap::ToRadar(North, Player, 180.0f).Equals(FVector2f(0.0f, 5.0f), 1e-4f));
	return true;
}

// Nothing draws past the radar's rim: a face crossing it is cut at the circle, one outside it is gone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapClipTest, "Mattekar.DungeonMap.Clip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapClipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector2f Center(50.0f, 50.0f);
	constexpr float Radius = 10.0f;
	const TArray<FVector2f> Large = { Center + FVector2f(-100.0f, -100.0f), Center + FVector2f(100.0f, -100.0f),
		Center + FVector2f(100.0f, 100.0f), Center + FVector2f(-100.0f, 100.0f) };
	const TArray<FVector2f> Clipped = AcDungeonMap::ClipConvexToCircle(Large, Center, Radius);
	bool bInside = Clipped.Num() >= 3;
	float Area = 0.0f;
	for (int32 Index = 0; Index < Clipped.Num(); ++Index)
	{
		bInside &= FVector2f::Distance(Clipped[Index], Center) <= Radius + 1e-3f;
		Area += FVector2f::CrossProduct(Clipped[Index], Clipped[(Index + 1) % Clipped.Num()]) * 0.5f;
	}
	TestTrue(TEXT("a face larger than the radar is cut to its circle"), bInside);
	TestTrue(TEXT("and fills it"), FMath::Abs(Area) > 0.95f * UE_PI * Radius * Radius);
	const TArray<FVector2f> Small = { Center, Center + FVector2f(2.0f, 0.0f), Center + FVector2f(2.0f, 2.0f) };
	TestEqual(TEXT("a face inside is kept whole"), AcDungeonMap::ClipConvexToCircle(Small, Center, Radius).Num(), 3);
	const TArray<FVector2f> Away = { Center + FVector2f(30.0f, 30.0f), Center + FVector2f(32.0f, 30.0f),
		Center + FVector2f(32.0f, 32.0f) };
	TestEqual(TEXT("a face outside is dropped"), AcDungeonMap::ClipConvexToCircle(Away, Center, Radius).Num(), 0);

	FVector2f A = Center + FVector2f(-20.0f, 0.0f);
	FVector2f B = Center + FVector2f(20.0f, 0.0f);
	TestTrue(TEXT("a wall across the radar is kept"), AcDungeonMap::ClipSegmentToCircle(A, B, Center, Radius));
	TestEqual(TEXT("cut at the rim"), FVector2f::Distance(A, B), 2.0f * Radius, 1e-3f);
	FVector2f C = Center + FVector2f(-20.0f, 15.0f);
	FVector2f D = Center + FVector2f(20.0f, 15.0f);
	TestFalse(TEXT("a wall outside it is dropped"), AcDungeonMap::ClipSegmentToCircle(C, D, Center, Radius));
	return true;
}

// ADR 0058 section 6: a door's bar spans the opening it stands in, else a door's width along its own width; a frame's
// width angle is its local x axis as a compass angle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapDoorSpanTest, "Mattekar.DungeonMap.DoorSpan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapDoorSpanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestEqual(TEXT("an unturned frame's width runs east"), AcDungeonMap::WidthAngleDegrees(FQuat::Identity), 90.0f, 0.01f);
	TestEqual(TEXT("turned a quarter left, north"), AcDungeonMap::WidthAngleDegrees(FQuat(FVector::ZAxisVector, UE_HALF_PI)),
		0.0f, 0.01f);
	FAcDungeonMapArea Area;
	FAcDungeonMapOpening& Opening = Area.Openings.AddDefaulted_GetRef();
	Opening.A = FVector2f(0.0f, 0.0f);
	Opening.B = FVector2f(3.0f, 0.0f);
	Opening.MinZ = 0.0f;
	Opening.MaxZ = 3.0f;
	const FAcDungeonMapSegment InGap = AcDungeonMap::FindDoorSpan(Area, FVector(1.4, 0.2, 0.0), 90.0f);
	TestTrue(TEXT("a door in the gap spans it"), InGap.A.Equals(Opening.A) && InGap.B.Equals(Opening.B));
	const FAcDungeonMapSegment Across = AcDungeonMap::FindDoorSpan(Area, FVector(1.4, 0.2, 0.0), 0.0f);
	TestEqual(TEXT("a door turned across the gap is not in it"), FVector2f::Distance(Across.A, Across.B),
		AcDungeonMap::DefaultDoorMetres, 1e-3f);
	const FAcDungeonMapSegment Alone = AcDungeonMap::FindDoorSpan(Area, FVector(10.0, 10.0, 0.0), 0.0f);
	TestTrue(TEXT("a door in no gap spans its own width along its width"),
		Alone.A.Equals(FVector2f(10.0f, 9.0f), 1e-3f) && Alone.B.Equals(FVector2f(10.0f, 11.0f), 1e-3f));

	// A room (0x100), its doorway's mouth (0x101, glimpsed), the hall past it where the gate stands (0x102), and beyond.
	Area.Neighbours.Add(0x100, { 0x101 });
	Area.Neighbours.Add(0x101, { 0x100, 0x102 });
	Area.Neighbours.Add(0x102, { 0x101, 0x103 });
	Area.Neighbours.Add(0x103, { 0x102 });
	const TSet<uint16> Visited = { 0x100 };
	const TSet<uint16> Glimpsed = { 0x101 };
	TestTrue(TEXT("a door past a glimpsed mouth is drawn"), AcDungeonMap::IsDoorInKnownRoom(Area, 0x102, &Visited, &Glimpsed, false));
	TestFalse(TEXT("one further is not"), AcDungeonMap::IsDoorInKnownRoom(Area, 0x103, &Visited, &Glimpsed, false));
	TestTrue(TEXT("every door with the whole map revealed"), AcDungeonMap::IsDoorInKnownRoom(Area, 0x103, &Visited, &Glimpsed, true));
	return true;
}

// The ink drawing's strokes: a ramp's hatching runs across its run and stays inside it; a glimpsed wall is dashed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapInkStrokesTest, "Mattekar.DungeonMap.InkStrokes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapInkStrokesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A ramp 10 long (along X) and 4 wide.
	const TArray<FVector2f> Ramp = { FVector2f(0.0f, 0.0f), FVector2f(10.0f, 0.0f), FVector2f(10.0f, 4.0f), FVector2f(0.0f, 4.0f) };
	TArray<FAcDungeonMapSegment> Strokes;
	AcDungeonMap::HatchConvex(Ramp, 2.0f, Strokes);
	if (!TestEqual(TEXT("a stroke every 2 along the run"), Strokes.Num(), 5))
	{
		return false;
	}
	bool bAcross = true;
	for (const FAcDungeonMapSegment& Stroke : Strokes)
	{
		bAcross &= FMath::IsNearlyEqual(Stroke.A.X, Stroke.B.X, 1e-3f) && FMath::IsNearlyEqual(FVector2f::Distance(Stroke.A, Stroke.B), 4.0f, 1e-3f);
	}
	TestTrue(TEXT("each across the ramp, wall to wall"), bAcross);
	TestEqual(TEXT("centred along it"), Strokes[0].A.X, 1.0f, 1e-3f);
	Strokes.Reset();
	const TArray<FVector2f> Huge = { FVector2f(0.0f, 0.0f), FVector2f(10000.0f, 0.0f), FVector2f(10000.0f, 4.0f) };
	AcDungeonMap::HatchConvex(Huge, 1.0f, Strokes);
	TestEqual(TEXT("a far-zoomed ramp draws a bounded number"), Strokes.Num(), AcDungeonMap::MaximumHatchStrokes);

	TArray<FAcDungeonMapSegment> Dashes;
	AcDungeonMap::DashSegment(FVector2f(0.0f, 0.0f), FVector2f(10.0f, 0.0f), 3.0f, 2.0f, Dashes);
	if (!TestEqual(TEXT("dash, gap, dash"), Dashes.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the dashes are where they belong"), Dashes[0].B.Equals(FVector2f(3.0f, 0.0f)) &&
		Dashes[1].A.Equals(FVector2f(5.0f, 0.0f)) && Dashes[1].B.Equals(FVector2f(8.0f, 0.0f)));
	Dashes.Reset();
	AcDungeonMap::DashSegment(FVector2f(0.0f, 0.0f), FVector2f(1.0e6f, 0.0f), 3.0f, 2.0f, Dashes);
	TestEqual(TEXT("a far-zoomed wall draws a bounded number of dashes"), Dashes.Num(), AcDungeonMap::MaximumDashes);
	return true;
}

// One build at a time: crossing into another cell while an area builds waits for that build rather
// than snapshotting and building the landblock again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapOneBuildAtATimeTest, "Mattekar.DungeonMap.OneBuildAtATime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapOneBuildAtATimeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcDungeonMapService* Service = NewObject<UAcDungeonMapService>();
	FAcDungeonMapObservation Observation;
	Observation.bInEnclosedCell = true;
	Observation.Landblock = TestLandblock;
	Observation.Cell = 0x100;
	Service->Observe(Observation);
	uint32 Landblock = 0;
	uint16 Cell = 0;
	TestTrue(TEXT("entering an unbuilt area asks for a build"), Service->TakeBuildRequest(Landblock, Cell));
	TestTrue(TEXT("for the player's cell"), Landblock == TestLandblock && Cell == 0x100);
	TestFalse(TEXT("the request is taken once"), Service->TakeBuildRequest(Landblock, Cell));
	Service->Build(TestLandblock, 0x100, {});
	Observation.Cell = 0x101;
	Service->Observe(Observation);
	TestFalse(TEXT("a new cell waits while a build runs"), Service->TakeBuildRequest(Landblock, Cell));
	Service->Shutdown();
	return true;
}

static FAcDungeonMapFloor LevelTestFloor(float Z, float Size, bool bSloped = false, float MaxZ = TNumericLimits<float>::Lowest())
{
	FAcDungeonMapFloor Floor;
	Floor.Points = { FVector2f(0.0f, 0.0f), FVector2f(Size, 0.0f), FVector2f(Size, Size), FVector2f(0.0f, Size) };
	Floor.MinZ = Z;
	Floor.MaxZ = MaxZ > Z ? MaxZ : Z;
	Floor.bSloped = bSloped;
	return Floor;
}

// A slope one walks up to another floor is a ramp (hatched as a stair run); a cave tunnel's sloping side, whose top
// meets no floor, is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapRampsTest, "Mattekar.DungeonMap.Ramps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapRampsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonMapArea Area;
	FAcDungeonMapFloor Low = LevelTestFloor(0.0f, 4.0f);
	FAcDungeonMapFloor High = LevelTestFloor(3.0f, 4.0f);
	for (FVector2f& Point : High.Points)
	{
		Point.X += 10.0f; // x 10..14, 3 m up
	}
	FAcDungeonMapFloor Ramp;
	Ramp.Points = { FVector2f(4.0f, 0.0f), FVector2f(10.0f, 0.0f), FVector2f(10.0f, 4.0f), FVector2f(4.0f, 4.0f) };
	Ramp.MinZ = 0.0f;
	Ramp.MaxZ = 3.0f;
	Ramp.bSloped = true;
	Ramp.Top = FVector2f(10.0f, 2.0f);
	FAcDungeonMapFloor Side;
	Side.Points = { FVector2f(-3.0f, 0.0f), FVector2f(0.0f, 0.0f), FVector2f(0.0f, 4.0f), FVector2f(-3.0f, 4.0f) };
	Side.MinZ = 0.0f;
	Side.MaxZ = 3.0f;
	Side.bSloped = true;
	Side.Top = FVector2f(-3.0f, 2.0f);
	Area.Floors = { Low, High, Ramp, Side };
	AcDungeonMap::MarkRamps(Area);
	TestTrue(TEXT("a slope up to another floor is a ramp"), Area.Floors[2].bRamp);
	TestFalse(TEXT("a tunnel's sloping side is not"), Area.Floors[3].bRamp);
	TestFalse(TEXT("nor is level floor"), Area.Floors[0].bRamp);

	// A long stair run: two slopes in a row (0 to 3 m, then 3 to 6 m) up to a floor at 6 m.
	FAcDungeonMapArea Run;
	FAcDungeonMapFloor Upper = LevelTestFloor(6.0f, 4.0f);
	for (FVector2f& Point : Upper.Points)
	{
		Point.X += 16.0f;
	}
	FAcDungeonMapFloor Second = Ramp;
	for (FVector2f& Point : Second.Points)
	{
		Point.X += 6.0f; // x 10..16
	}
	Second.MinZ = 3.0f;
	Second.MaxZ = 6.0f;
	Second.Top = FVector2f(16.0f, 2.0f);
	Run.Floors = { Low, Ramp, Second, Upper };
	AcDungeonMap::MarkRamps(Run);
	TestTrue(TEXT("the run's upper slope is a ramp"), Run.Floors[2].bRamp);
	TestTrue(TEXT("and so is the lower one, whose top meets it"), Run.Floors[1].bRamp);
	return true;
}

// ADR 0058 section 6's pits: an opening in a floor is a drop where the cell above has no floor of its own beside floor
// one can stand on; the air over a tall room, with no floor beside it, is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapDropsTest, "Mattekar.DungeonMap.Drops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapDropsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonMapArea Area;
	Area.Cells = { 0x100, 0x101, 0x102, 0x103, 0x104 };
	for (const TPair<uint16, float>& Cell : { TPair<uint16, float>(0x100, 0.0f), TPair<uint16, float>(0x102, -6.0f),
		TPair<uint16, float>(0x104, -6.0f) })
	{
		FAcDungeonMapFloor Floor = LevelTestFloor(Cell.Value, 10.0f);
		Floor.Cell = Cell.Key;
		Area.Floors.Add(Floor);
	}
	// A floor (0x100) beside a floorless shaft cell (0x101) over a room (0x102); and air (0x103) over a room (0x104).
	Area.Neighbours.Add(0x100, { 0x101 });
	Area.Neighbours.Add(0x101, { 0x100, 0x102 });
	Area.Neighbours.Add(0x102, { 0x101 });
	Area.Neighbours.Add(0x103, { 0x104 });
	Area.Neighbours.Add(0x104, { 0x103 });
	for (const TPair<uint16, uint16>& Pair : { TPair<uint16, uint16>(0x101, 0x102), TPair<uint16, uint16>(0x103, 0x104) })
	{
		FAcDungeonMapShaft& Shaft = Area.Shafts.AddDefaulted_GetRef();
		Shaft.Points = { FVector2f(0.0f, 0.0f), FVector2f(3.0f, 0.0f), FVector2f(3.0f, 3.0f), FVector2f(0.0f, 3.0f) };
		Shaft.Z = 0.0f;
		Shaft.UpperCell = Pair.Key;
		Shaft.Cell = Pair.Key;
		Shaft.OtherCell = Pair.Value;
	}
	AcDungeonMap::AssignLevels(Area);
	AcDungeonMap::MarkDrops(Area);
	TestTrue(TEXT("a hole beside floor one stands on is a drop"), Area.Shafts[0].bDrop);
	TestEqual(TEXT("in the upper floor's level"), Area.Shafts[0].Level, AcDungeonMap::FindLevel(Area, 0.0f));
	TestFalse(TEXT("the air over a tall room is not"), Area.Shafts[1].bDrop);
	return true;
}

// ADR 0058 section 2: large level floors make the levels, numbered from the top; a dais, stair steps
// and a ramp join the nearest level and never make one; a wall belongs to the level it stands on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapLevelsTest, "Mattekar.DungeonMap.Levels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapLevelsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonMapArea Area;
	Area.Floors = {
		LevelTestFloor(0.0f, 10.0f),            // 0: a hall
		LevelTestFloor(0.4f, 2.0f),             // 1: a dais in it
		LevelTestFloor(-6.0f, 10.0f),           // 2: the hall below
		LevelTestFloor(-5.0f, 1.7f),            // 3: a stair step near the bottom
		LevelTestFloor(-1.0f, 1.7f),            // 4: a stair step near the top
		LevelTestFloor(-6.0f, 3.0f, true, 0.0f), // 5: a ramp between them
		LevelTestFloor(6.0f, 5.0f),             // 6: a gallery above
		LevelTestFloor(3.0f, 8.0f),             // 7: a broad mezzanine half a step up
	};
	FAcDungeonMapWall Wall;
	Wall.MinZ = 0.0f;
	Wall.MaxZ = 3.0f;
	FAcDungeonMapWall Upper = Wall;
	Upper.MinZ = 4.5f; // the top band of a tall wall on the hall
	Upper.MaxZ = 5.9f;
	FAcDungeonMapWall Lower = Wall;
	Lower.MinZ = -6.0f;
	Lower.MaxZ = -3.0f;
	Area.Walls = { Wall, Upper, Lower };
	AcDungeonMap::AssignLevels(Area);

	if (!TestEqual(TEXT("three levels: the gallery, the hall and the hall below"), Area.LevelHeights.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("numbered from the top"), FMath::IsNearlyEqual(Area.LevelHeights[0], 6.0f) &&
		FMath::IsNearlyEqual(Area.LevelHeights[1], 0.0f) && FMath::IsNearlyEqual(Area.LevelHeights[2], -6.0f));
	TestEqual(TEXT("the hall is level 2"), Area.Floors[0].Level, 1);
	TestEqual(TEXT("its dais joins it"), Area.Floors[1].Level, 1);
	TestEqual(TEXT("a low stair step joins the level below"), Area.Floors[3].Level, 2);
	TestEqual(TEXT("a high stair step joins the hall"), Area.Floors[4].Level, 1);
	TestEqual(TEXT("the gallery is level 1"), Area.Floors[6].Level, 0);
	TestEqual(TEXT("a broad mezzanine half a step up joins the main floor's level"), Area.Floors[7].Level, 1);
	TestEqual(TEXT("a wall belongs to the level it stands on"), Area.Walls[0].Level, 1);
	TestEqual(TEXT("so does the top band of a tall wall"), Area.Walls[1].Level, 1);
	TestEqual(TEXT("and a wall of the level below"), Area.Walls[2].Level, 2);
	TestEqual(TEXT("a height finds its nearest level"), AcDungeonMap::FindLevel(Area, -4.0f), 2);
	return true;
}

#endif
