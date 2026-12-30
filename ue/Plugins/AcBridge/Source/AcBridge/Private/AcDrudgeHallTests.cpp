#include "AcDrudgeHall.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonDressing.h"
#include "AcDungeonRegionMesh.h"
#include "AcHoltburgDetailMesh.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeHallTest, "AcBridge.DrudgeHall.GenerationAndReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** A ten-metre hall wall at AC y = +3 m facing the room (-y), split by a two-metre doorway into two
 *  six-metre-high piers, over a floor in slot 0. Plane along is AC x and plane up is AC z. */
static FAcEnvCell DrudgeHallTestCell(uint32 WallSurface, uint32 OtherSurface)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x01230004;
	Cell.Surfaces = {OtherSurface, WallSurface};
	FAcEnvCellPatch Floor;
	Floor.Slot = 0;
	Floor.Outline = {FVector2D(0, -3), FVector2D(10, -3), FVector2D(10, 3), FVector2D(0, 3)};
	FAcEnvCellPatch Left;
	Left.Slot = 1;
	Left.Normal = FVector(0, -1, 0);
	Left.Distance = -3.0f;
	Left.Outline = {FVector2D(0, 0), FVector2D(4, 0), FVector2D(4, 6), FVector2D(0, 6)};
	FAcEnvCellPatch Right = Left;
	Right.Outline = {FVector2D(6, 0), FVector2D(10, 0), FVector2D(10, 6), FVector2D(6, 6)};
	Cell.Patches = {Floor, Left, Right};
	return Cell;
}

/** A ten-metre hall floor cell centred on its origin, standing at AcPos (metres) turned by quarter
 *  turns; or the upper hall's cell, whose one patch is its ceiling four metres up. */
static FAcEnvCell DrudgeHallFloorCell(const FVector& AcPos, int32 Quarter, bool bCeiling = false)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x01230005;
	Cell.Surfaces = bCeiling ? TArray<uint32>{0x0800011F, 0x0800018E} : TArray<uint32>{0x08000114, 0x08000115};
	Cell.AcPos = AcPos;
	Cell.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0 * Quarter));
	FAcEnvCellPatch Floor;
	Floor.Slot = 0;
	Floor.Outline = {FVector2D(-5, -5), FVector2D(5, -5), FVector2D(5, 5), FVector2D(-5, 5)};
	if (bCeiling)
	{
		Floor.Normal = -FVector::UpVector;
		Floor.Distance = -4.0f;
	}
	Cell.Patches = {Floor};
	return Cell;
}

/** The floor's profile where it meets the world line x = 5 m: (world y, height) of every vertex on it.
 *  UE (x, y, z) is the cell's AC (x, -y, z), and the world is the cell turned and moved. */
static TArray<FVector2D> DrudgeHallFloorEdge(const FAcEnvCell& Cell, const FProcMeshSection& Section)
{
	const FQuat Turn = Cell.AcRot;
	TArray<FVector2D> Edge;
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector World = Turn.RotateVector(FVector(Vertex.Position.X, -Vertex.Position.Y, Vertex.Position.Z)) + Cell.AcPos * 100.0;
		if (FMath::Abs(World.X - 500.0) < .01)
		{
			Edge.Emplace(World.Y, World.Z);
		}
	}
	return Edge;
}

/** A ten-metre lower hall wall with a doorway through its middle, Width by Height metres, cut as the
 *  shapes cut theirs: a pier to either side and the wall over it, each a trapezium. */
static FAcEnvCell DrudgeHallDoorwayCell(double Width, double Height, bool bUpper = false)
{
	FAcEnvCell Cell = bUpper ? DrudgeHallTestCell(0x0800018E, 0x0800011F) : DrudgeHallTestCell(0x08000115, 0x08000114);
	const double Half = Width / 2.0;
	Cell.Patches[1].Outline = {FVector2D(0, 0), FVector2D(5 - Half, 0), FVector2D(5 - Half, Height), FVector2D(0, 6)};
	Cell.Patches[2].Outline = {FVector2D(5 + Half, 0), FVector2D(10, 0), FVector2D(10, 6), FVector2D(5 + Half, Height)};
	FAcEnvCellPatch Over = Cell.Patches[1];
	Over.Outline = {FVector2D(5 - Half, Height), FVector2D(5 + Half, Height), FVector2D(10, 6), FVector2D(0, 6)};
	Cell.Patches.Add(Over);
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeThresholdTest, "AcBridge.DrudgeHall.FloorThreshold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeHallClearanceTest, "AcBridge.DrudgeHall.PlatformClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeTorchRowTest, "AcBridge.DrudgeHall.TorchRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeTorchRowTest::RunTest(const FString&)
{
	FAcEnvCell Owner = DrudgeHallFloorCell(FVector(10, 0, 0), 0);
	FAcEnvCellPatch& Wall = Owner.Patches.AddDefaulted_GetRef();
	Wall.Slot = 1;
	Wall.Normal = -FVector::YAxisVector;
	Wall.Distance = -5.0f;
	Wall.Outline = {FVector2D(-5, 0), FVector2D(5, 0), FVector2D(5, 6), FVector2D(-5, 6)};
	FAcEnvCellPortal& Join = Owner.Portals.AddDefaulted_GetRef();
	Join.OtherCell = 1;
	Join.bHasBounds = true;
	Join.Min = FVector(-5, -5, 0);
	Join.Max = FVector(-5, 5, 6);
	FAcEnvCell West = DrudgeHallFloorCell(FVector::ZeroVector, 1);
	FAcScenePlacement& Torch = West.Statics.AddDefaulted_GetRef();
	Torch.ModelId = 0x020001EB;
	Torch.AcPos = FVector(4, 4.83, 1.5);
	auto Find = [&](uint16 Index) -> const FAcEnvCell* { return Index == 1 ? &West : nullptr; };
	FTransform Mount{FTransform::Identity};
	auto MountsAt = [&](double Centimetres)
	{
		return AcDrudgeHall::TorchMount(Owner, Find, {}, Mount) && FMath::IsNearlyEqual(Mount.GetLocation().Z, Centimetres, .01);
	};
	TestTrue(TEXT("an open join continues the retail height"), MountsAt(150.0));
	FAcScenePlacement Side = Torch;
	Side.AcPos = FVector(5, 3.5, 3.6);
	West.Statics.Add(Side);
	TestTrue(TEXT("a torch along this wall outranks a closer side row"), MountsAt(150.0));
	West.Statics.RemoveAt(0);
	TestTrue(TEXT("an adjoining wall supplies the row around a turn"), MountsAt(360.0));
	FAcEnvCellPatch Deck = West.Patches[0];
	Deck.Distance = 2.0f;
	West.Patches.Add(Deck);
	TestTrue(TEXT("a raised walking surface has its own row"), MountsAt(250.0));
	West.Patches.Pop();
	Join.Max.Y = -2;
	TestTrue(TEXT("a doorway bounds the room's row"), MountsAt(250.0));
	Side.AcPos = FVector(8, 4.83, 1.5);
	Owner.Statics.Add(Side);
	TestFalse(TEXT("an occupied spot receives no extra torch"), AcDrudgeHall::TorchMount(Owner, Find, {}, Mount));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeOpenBayTest, "AcBridge.DrudgeHall.OpenDiagonalBay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeOpenBayTest::RunTest(const FString&)
{
	FAcEnvCell Floor = DrudgeHallFloorCell(FVector::ZeroVector, 0);
	FAcEnvCell Ceiling = DrudgeHallFloorCell(FVector(0, 0, 6), 1, true);
	Floor.Surfaces.SetNum(1);
	Ceiling.Surfaces.SetNum(1);
	const TArray<FVector2D> Corners = Floor.Patches[0].Outline;
	Floor.Patches.Reset();
	for (int32 Corner = 0; Corner < Corners.Num(); ++Corner)
	{
		FAcEnvCellPatch& Triangle = Floor.Patches.AddDefaulted_GetRef();
		Triangle.Slot = 0;
		Triangle.Outline = {Corners[Corner], Corners[(Corner + 1) % Corners.Num()], FVector2D::ZeroVector};
	}
	FAcEnvCell East = DrudgeHallFloorCell(FVector(10, 0, 6), 0, true);
	FAcEnvCellPatch& Wall = East.Patches.AddDefaulted_GetRef();
	Wall.Slot = 1;
	Wall.Normal = FVector(-1, 1, 0).GetSafeNormal();
	FAcEnvCell West = East;
	West.AcPos.X = -10;
	West.AcRot = FQuat(FVector::UpVector, UE_PI);
	const FAcEnvCell* Cells[] = {&Floor, &Ceiling, &East, &West};
	auto Find = [&](uint16 Index) { return Index < UE_ARRAY_COUNT(Cells) ? Cells[Index] : nullptr; };
	Floor.Portals.AddDefaulted_GetRef().OtherCell = 1;
	for (const uint16 Index : {0, 2, 3})
	{
		Ceiling.Portals.AddDefaulted_GetRef().OtherCell = Index;
	}
	TestTrue(TEXT("the paired open bays receive the hall flags and boards"),
		AcDrudgeHall::FloorSlots(Floor) == 1 && AcDrudgeHall::CeilingSlots(Ceiling) == 1 &&
		AcDrudgeHall::MatchesSurroundings(Floor, Find) && AcDrudgeHall::MatchesSurroundings(Ceiling, Find));
	FVector Hang{FVector::ZeroVector};
	TestTrue(TEXT("the diagonal centre carries a long chain 5.5 metres over the flags"),
		AcDrudgeHall::ChandelierMount(Ceiling, Find, {}, Hang) && Hang.Equals(FVector(0, 0, -50), .1));
	Ceiling.Portals.Pop();
	TestFalse(TEXT("one diagonal side alone does not establish a centreline"), AcDrudgeHall::ChandelierMount(Ceiling, Find, {}, Hang));
	Ceiling.Patches[0].Distance = 0.f;
	TestTrue(TEXT("a six-metre cap and its open floor both receive the hall finish"),
		AcDrudgeHall::MatchesSurroundings(Floor, Find) && AcDrudgeHall::MatchesSurroundings(Ceiling, Find));
	TestFalse(TEXT("a low open bay has no long chandelier"), AcDrudgeHall::ChandelierMount(Ceiling, Find, {}, Hang));
	Floor.Patches.Pop();
	TestFalse(TEXT("a cutout under the full ceiling breaks the open pair"), AcDrudgeHall::MatchesSurroundings(Ceiling, Find));
	TestEqual(TEXT("partial floor coverage is not a full open bay"), AcDrudgeHall::FloorSlots(Floor), 0u);
	return true;
}

bool FAcDrudgeHallClearanceTest::RunTest(const FString&)
{
	TArray<FAcEnvCell> Hall;
	for (const FVector& Position : {FVector(10, 10, 6), FVector(0, 10, 6), FVector(10, 0, 6), FVector(0, 0, 6)})
	{
		Hall.Add(DrudgeHallFloorCell(Position, Hall.Num(), true));
	}
	const uint16 Neighbours[4][2] = {{2, 3}, {1, 4}, {1, 4}, {2, 3}};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		for (const uint16 Other : Neighbours[Index])
		{
			Hall[Index].Portals.AddDefaulted_GetRef().OtherCell = Other;
		}
		Hall[Index].Portals.AddDefaulted_GetRef().OtherCell = 5 + Index;
		Hall.Add(DrudgeHallFloorCell(Hall[Index].AcPos - FVector(0, 0, 6), (Index + 1) % 4));
	}
	auto Find = [&Hall](uint16 Index) { return Hall.IsValidIndex(Index - 1) ? &Hall[Index - 1] : nullptr; };
	FVector Clear{FVector::ZeroVector};
	TestTrue(TEXT("the low floor leaves the regular long-chain mount clear"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Clear));
	TestTrue(TEXT("an open ceiling junction stays centred"), Clear.Equals(FVector(-500, 500, -50), .1));
	TestTrue(TEXT("the shared roof above the hall floor wears the hall kit"), AcDrudgeHall::MatchesSurroundings(Hall[1], Find));
	const TArray<uint32> HallFinishes = Hall[5].Surfaces;
	Hall[5].Surfaces = {0x08000389, 0x0800038B, 0x08000034};
	TestFalse(TEXT("the same roof above the marble room keeps its own finish"), AcDrudgeHall::MatchesSurroundings(Hall[1], Find));
	FVector MarbleMount{FVector::ZeroVector};
	TestFalse(TEXT("a junction touching the marble bay takes no hall chandelier"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, MarbleMount));
	Hall[5].Surfaces = {0x0800038C, 0x08000034};
	TestFalse(TEXT("the high bays of the marble room keep their roof too"), AcDrudgeHall::MatchesSurroundings(Hall[1], Find));
	Hall[5].Surfaces = HallFinishes;

	// The corner of this deck is close enough to touch the ring, although nothing is under its axis.
	FAcEnvCellPatch& Deck = Hall[4].Patches[0];
	Deck.Distance = 4.0f;
	for (FVector2D& Point : Deck.Outline)
	{
		Point.X *= .8;
		Point.Y *= .8;
	}
	FVector Moved{FVector::ZeroVector};
	TestTrue(TEXT("a platform near the rim moves the mount"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Moved));
	TestTrue(TEXT("the shifted ring clears the platform and keeps its drop"), Moved.Equals(FVector(-800, 500, Clear.Z), .1));
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Hall[4 + Index].Patches[0].Distance = 4.0f;
	}
	TestFalse(TEXT("a high floor across all four bays receives no low-hanging fixture"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Moved));
	return true;
}

bool FAcDrudgeThresholdTest::RunTest(const FString&)
{
	FAcEnvCell Mouth;
	Mouth.AcPos = FVector(10, 0, 0);
	Mouth.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0));
	FAcEnvCellPortal ThresholdOpening{};
	ThresholdOpening.bHasBounds = true;
	ThresholdOpening.Min = FVector(-1.6667, 5, 0);
	ThresholdOpening.Max = FVector(1.6667, 5, 3);
	const FAcEnvCell HallAtMouth = DrudgeHallFloorCell(FVector::ZeroVector, 2);
	TestEqual(TEXT("a turned north mouth meets the west-facing hall edge"),
		AcDrudgeHall::ThresholdFacing(Mouth, 0, ThresholdOpening, HallAtMouth), 1);
	TestEqual(TEXT("a different floor finish has no hall threshold"),
		AcDrudgeHall::ThresholdFacing(Mouth, 0, ThresholdOpening, DrudgeHallFloorCell(FVector::ZeroVector, 2, true)), INDEX_NONE);
	Mouth.AcPos.Z = 6;
	TestEqual(TEXT("an opening above the floor has no hall threshold"),
		AcDrudgeHall::ThresholdFacing(Mouth, 0, ThresholdOpening, HallAtMouth), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeOpenRoomFloorTest, "AcBridge.DrudgeHall.OpenRoomFloor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeOpenRoomFloorTest::RunTest(const FString&)
{
	FAcEnvCell Floor = DrudgeHallFloorCell(FVector::ZeroVector, 0);
	Floor.ShapeKey = 0x00650000;
	Floor.Surfaces = {0x08000114, 0x08000034};
	TArray<FAcEnvCell> Neighbours;
	for (const FVector& Position : {FVector(10, 0, 0), FVector(-10, 0, 0), FVector(0, 10, 0), FVector(0, -10, 0), FVector(0, 0, 6)})
	{
		const int32 Index = Neighbours.Add(Floor);
		Neighbours[Index].AcPos = Position;
		Floor.Portals.AddDefaulted_GetRef().OtherCell = Index;
	}
	Neighbours.Last().ShapeKey = 0x006B0000;
	Neighbours.Last().Surfaces = {0x08000034};
	const auto Find = [&Neighbours](uint16 Index) { return &Neighbours[Index]; };
	TestTrue(TEXT("four adjoining flagstone bays dress the central floor"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	Neighbours[0].Surfaces[0] = 0x08000373;
	TestFalse(TEXT("an adjacent slate bay leaves this mixed context alone"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Neighbours[Index].ShapeKey = 0x00D80000;
		Neighbours[Index].Surfaces = {0x08000114, 0x08000115, 0x08000034};
	}
	TestTrue(TEXT("a paired centre bay continues the surrounding hall paving"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	Neighbours[0].Surfaces[1] = 0x0800038B;
	TestFalse(TEXT("the paired layout needs the hall wall finish too"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	Neighbours[3].ShapeKey = Neighbours[1].ShapeKey;
	Neighbours[3].Surfaces = Neighbours[1].Surfaces;
	TestFalse(TEXT("a foreign wall finish breaks the four-sided hall match"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	Neighbours[0].Surfaces = Neighbours[1].Surfaces;
	TestTrue(TEXT("four walled hall bays pave the shared floor between them"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	Neighbours[3].ShapeKey = Floor.ShapeKey;
	Neighbours[3].Surfaces = Floor.Surfaces;
	Neighbours.Last().ShapeKey = 0x00E40000;
	Neighbours.Last().Surfaces = {0x08000116, 0x08000034};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Neighbours[Index].ShapeKey = Index == 0 ? 0x00D50005 : 0x00E60005;
		Neighbours[Index].Surfaces = {0x08000114, 0x08000115};
	}
	TestTrue(TEXT("the open floor between three paved arches continues their flagstones"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	const int32 FloorIndex = Neighbours.Add(Floor);
	FAcEnvCell& ArcadeWall = Neighbours[4];
	ArcadeWall.Portals.AddDefaulted_GetRef().OtherCell = FloorIndex;
	FAcEnvCell UpperWall = DrudgeHallTestCell(0x08000116, 0x08000034);
	UpperWall.ShapeKey = 0x00130000;
	UpperWall.AcPos.Z = 12;
	UpperWall.Portals.AddDefaulted_GetRef().OtherCell = 4;
	TestTrue(TEXT("the arcade's first wall storey continues the hall masonry"), AcDrudgeHall::MatchesSurroundings(ArcadeWall, Find));
	TestTrue(TEXT("the doorway storey traces back to the same arcade"), AcDrudgeHall::MatchesSurroundings(UpperWall, Find));
	Neighbours[1].Surfaces[0] = 0x08000373;
	TestFalse(TEXT("an arch with another floor breaks the arcade match"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	TestFalse(TEXT("the upper wall also needs the arcade below"), AcDrudgeHall::MatchesSurroundings(UpperWall, Find));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeBridgeFloorTest, "AcBridge.DrudgeHall.OpenRoomFloorUnderBridge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeBridgeFloorTest::RunTest(const FString&)
{
	FAcEnvCell Floor = DrudgeHallFloorCell(FVector::ZeroVector, 0);
	Floor.ShapeKey = 0x00650000;
	Floor.Surfaces = {0x08000114, 0x08000034};
	FAcEnvCell Sibling = Floor;
	Sibling.AcPos.Y = 10;
	FAcEnvCell Door;
	Door.AcPos = FVector(0, -10, 0);
	Door.ShapeKey = 0x00CB0000;
	Door.Surfaces = {0x08000115, 0x08000114, 0x08000034, 0x080000DD};
	FAcEnvCell Left;
	Left.AcPos = FVector(-10, 0, 0);
	Left.ShapeKey = 0x00D80000;
	Left.Surfaces = {0x08000114, 0x08000115, 0x08000034};
	FAcEnvCell Right = Left;
	Right.AcPos.X = 10;
	FAcEnvCell Span;
	Span.AcPos = FVector(0, 0, 6);
	Span.ShapeKey = 0x02A70001;
	Span.Surfaces = {0x08000267, 0x08000266, 0x080000DD, 0x0800016C, 0x08000264};
	const FAcEnvCell* Neighbours[] = {&Sibling, &Door, &Left, &Right, &Span};
	for (const uint16 Index : {0, 1, 2, 3, 4, 4, 4, 4, 4})
	{
		Floor.Portals.AddDefaulted_GetRef().OtherCell = Index;
	}
	const auto Find = [&Neighbours](uint16 Index) { return Neighbours[Index]; };
	TestTrue(TEXT("hall paving crosses the lower bays under the bridge"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	TestEqual(TEXT("the bridge span supplies no hall floor slots"), AcDrudgeHall::FloorSlots(Span), 0u);
	Door.Surfaces[1] = 0x08000373;
	TestFalse(TEXT("the bridge alone cannot select paving in another room"), AcDrudgeHall::MatchesSurroundings(Floor, Find));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeFlatCeilingTest, "AcBridge.DrudgeHall.FlatTriangularCeiling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeFlatCeilingTest::RunTest(const FString&)
{
	FAcEnvCell Cap;
	Cap.ShapeKey = 0x016D0000;
	Cap.Surfaces = {0x0800011F};
	FAcEnvCellPatch Flat;
	Flat.Normal = -FVector::UpVector;
	Flat.Outline = {FVector2D(-5, 5), FVector2D(5, -5), FVector2D(5, 5)};
	Cap.Patches = {Flat};
	Flat.Distance = -.8f;
	Cap.Patches.Add(Flat);
	TestEqual(TEXT("a hidden recess shares the visible flat ceiling slot"), AcDrudgeHall::CeilingSlots(Cap), 1u);
	Cap.Patches.RemoveAt(0);
	TestEqual(TEXT("the recess alone supplies no visible ceiling"), AcDrudgeHall::CeilingSlots(Cap), 0u);
	FAcEnvCell Wall;
	Wall.ShapeKey = 0x01700000;
	Wall.Surfaces = {0x08000116, 0x080000DD};
	Wall.AcPos = FVector(0, 0, 6);
	Cap.AcPos = FVector(0, 0, 12);
	FAcEnvCell Floor;
	Floor.ShapeKey = 0x016E0000;
	Floor.Surfaces = {0x08000114, 0x08000115, 0x080000DD};
	const FAcEnvCell* Cells[]{&Floor, &Wall, &Cap};
	auto Find = [&](uint16 Index) { return Index < UE_ARRAY_COUNT(Cells) ? Cells[Index] : nullptr; };
	Cap.Portals.AddDefaulted_GetRef().OtherCell = 1;
	Wall.Portals.AddDefaulted_GetRef().OtherCell = 0;
	Wall.Portals.AddDefaulted_GetRef().OtherCell = 2;
	TestTrue(TEXT("the tall corner fits through its middle storey"),
		AcDrudgeHall::MatchesSurroundings(Cap, Find) && AcDrudgeHall::MatchesSurroundings(Wall, Find));
	Floor.Surfaces[0] = 0x08000389;
	TestFalse(TEXT("another floor palette claims neither piece"),
		AcDrudgeHall::MatchesSurroundings(Cap, Find) || AcDrudgeHall::MatchesSurroundings(Wall, Find));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeVaultCapTest, "AcBridge.DrudgeHall.SharedVaultCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeVaultCapTest::RunTest(const FString&)
{
	// The shared oak cap over two installed vaults (#4697): their tables differ only in the vault's own floor and trim.
	// The cap draws slot 0 here; the rest of each table is the vault's palette.
	FAcEnvCell Vestibule = DrudgeHallFloorCell(FVector::ZeroVector, 0, true);
	const TArray<uint32> OtherVault{0x0800016C, 0x08000184, 0x08000264, 0x08000034, 0x08000133, 0x08000263, 0x08000265, 0x08000183};
	const TArray<uint32> CitadelVault{0x0800016C, 0x08000184, 0x08000167, 0x08000034, 0x08000133, 0x0800010B, 0x08000182, 0x08000183};
	for (const uint32 Shape : {0x0592000Au, 0x0592000Bu, 0x0593000Fu, 0x05930012u})
	{
		Vestibule.ShapeKey = Shape;
		Vestibule.Surfaces = OtherVault;
		TestEqual(TEXT("the shared oak cap over another palette's vault keeps its retail ceiling"),
			AcDrudgeHall::CitadelPanels(Vestibule).Slots, 0u);
		Vestibule.Surfaces = CitadelVault;
		TestEqual(TEXT("the same cap over a flagstone vault takes the citadel's timber"), AcDrudgeHall::CitadelPanels(Vestibule).Timber, 1u);
	}
	Vestibule.ShapeKey = 0x05920009;
	Vestibule.Surfaces = OtherVault;
	TestEqual(TEXT("an oak ceiling of another shape is not judged by its vault"), AcDrudgeHall::CitadelPanels(Vestibule).Timber, 1u);
	return true;
}

bool FAcDrudgeHallTest::RunTest(const FString&)
{
	const FAcEnvCell Lower = DrudgeHallTestCell(0x08000115, 0x08000114);
	TestEqual(TEXT("the lower hall wall and its floor are styled"), AcDrudgeHall::StyledSlots(Lower), 3u);
	TestEqual(TEXT("the floor slot is reported as floor"), AcDrudgeHall::FloorSlots(Lower), 1u);
	TestEqual(TEXT("a lower hall wall is not upper"), AcDrudgeHall::UpperSlots(Lower), 0u);
	const FAcEnvCell NoFloor = DrudgeHallTestCell(0x08000115, 0x08000999);
	TestEqual(TEXT("the wall finish without the hall floor stays native"), AcDrudgeHall::StyledSlots(NoFloor), 0u);
	FAcEnvCell Sloped = Lower;
	FAcEnvCellPatch Slope = Lower.Patches[1];
	Slope.Normal = FVector(.8, 0, .6);
	Sloped.Patches.Add(Slope);
	TestEqual(TEXT("one sloped patch leaves its whole slot native and the floor styled"), AcDrudgeHall::StyledSlots(Sloped), 1u);
	FAcEnvCell Ramp = Lower;
	FAcEnvCellPatch Incline = Lower.Patches[0];
	Incline.Normal = FVector(0, .6, .8);
	Ramp.Patches.Add(Incline);
	TestEqual(TEXT("one sloped floor patch leaves the floor native"), AcDrudgeHall::StyledSlots(Ramp), 2u);
	FAcEnvCell Askew = Lower;
	Askew.AcRot = FQuat(FVector::UpVector, FMath::DegreesToRadians(30.0));
	TestEqual(TEXT("a cell that is not turned by quarter turns keeps its floor native"), AcDrudgeHall::StyledSlots(Askew), 2u);
	FAcEnvCell Upper = DrudgeHallTestCell(0x0800018E, 0x0800011F);
	Upper.Patches[0].Normal = -FVector::UpVector;
	Upper.Patches[0].Distance = -6.0f;
	TestEqual(TEXT("the upper hall wall and its ceiling are styled"), AcDrudgeHall::StyledSlots(Upper), 3u);
	TestEqual(TEXT("the ceiling slot is reported as ceiling"), AcDrudgeHall::CeilingSlots(Upper), 1u);
	TestEqual(TEXT("a ceiling is not floor"), AcDrudgeHall::FloorSlots(Upper), 0u);
	TestEqual(TEXT("the upper hall wall is reported upper"), AcDrudgeHall::UpperSlots(Upper), 2u);
	TestEqual(TEXT("the upper wall finish without its ceiling stays native"),
		AcDrudgeHall::StyledSlots(DrudgeHallTestCell(0x0800018E, 0x08000114)), 0u);

	UStaticMesh* Donor = Cast<UStaticMesh>(AcDrudgeHall::DonorPath().TryLoad());
	if (!TestNotNull(TEXT("saved hall wall donor"), Donor))
	{
		return false;
	}
	AcDrudgeHall::FDonorLods DonorLods;
	if (!TestTrue(TEXT("four CPU-readable donor LODs with one finish"), Donor->GetNumLODs() == 4 &&
		Donor->GetStaticMaterials().Num() == 1 && AcDrudgeHall::ReadDonor(*Donor, DonorLods)))
	{
		return false;
	}
	// The floor: one panel over every level floor of the finish, above the native floor it leaves drawn.
	UStaticMesh* FloorDonor = Cast<UStaticMesh>(AcDrudgeHall::FloorDonorPath().TryLoad());
	AcDrudgeHall::FDonorLods FloorLods;
	if (!TestTrue(TEXT("four CPU-readable floor donor LODs with the wall's finish"), FloorDonor && FloorDonor->GetNumLODs() == 4 &&
		FloorDonor->GetMaterial(0) == Donor->GetMaterial(0) && AcDrudgeHall::ReadDonor(*FloorDonor, FloorLods)))
	{
		return false;
	}
	const AcDrudgeHall::FDonorLods NoFloorDonor;
	FProcMeshSection Unbuilt;
	TestFalse(TEXT("a styled floor does not build without its donor"), AcDrudgeHall::Build(Lower, 3u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, Unbuilt));
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		FProcMeshSection Floor;
		if (!TestTrue(TEXT("the hall floor builds"), AcDrudgeHall::Build(Lower, 1u, 0u, DonorLods, FloorLods, NoFloorDonor, NoFloorDonor, Lod, Floor)))
		{
			return false;
		}
		FBox Reach(ForceInit);
		for (const FProcMeshVertex& Vertex : Floor.ProcVertexBuffer)
		{
			Reach += Vertex.Position;
		}
		// The test floor is AC x 0..10 m, y -3..3 m at z 0: UE y is -AC y.
		TestTrue(TEXT("the floor panel covers the floor and stops at its outline"), Reach.Min.X > -.01 && Reach.Min.X < 1.0 &&
			Reach.Max.X < 1000.01 && Reach.Max.X > 999.0 && Reach.Min.Y > -300.01 && Reach.Min.Y < -299.0 &&
			Reach.Max.Y < 300.01 && Reach.Max.Y > 299.0);
		TestTrue(TEXT("the floor panel stands above the native floor and under a hand's breadth"), Reach.Min.Z > 0.0 && Reach.Max.Z < 5.5);
	}
	// A hall's cells are quarter-turned copies of one another: the paving must run straight on from one to
	// the next. Two cells meet on the world line x = 5 m; their floors must share that edge.
	const FAcEnvCell West = DrudgeHallFloorCell(FVector(0, 0, 0), 0);
	TestEqual(TEXT("cells that stand alike share a floor"), AcDrudgeHall::FloorPlacement(West),
		AcDrudgeHall::FloorPlacement(DrudgeHallFloorCell(FVector(20, -30, 0), 0)));
	FProcMeshSection WestFloor;
	if (!TestTrue(TEXT("a floor cell builds"), AcDrudgeHall::Build(West, 1u, 0u, DonorLods, FloorLods, NoFloorDonor, NoFloorDonor, 0, WestFloor)))
	{
		return false;
	}
	const TArray<FVector2D> WestEdge = DrudgeHallFloorEdge(West, WestFloor);
	TestTrue(TEXT("the floor reaches the cell line"), WestEdge.Num() > 100);
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		const FAcEnvCell East = DrudgeHallFloorCell(FVector(10, 0, 0), Quarter);
		TestTrue(TEXT("a turned cell does not share an unturned cell's floor"),
			(AcDrudgeHall::FloorPlacement(East) == AcDrudgeHall::FloorPlacement(West)) == (Quarter == 0));
		FProcMeshSection EastFloor;
		if (!TestTrue(TEXT("a turned floor cell builds"), AcDrudgeHall::Build(East, 1u, 0u, DonorLods, FloorLods, NoFloorDonor, NoFloorDonor, 0, EastFloor)))
		{
			return false;
		}
		const TArray<FVector2D> EastEdge = DrudgeHallFloorEdge(East, EastFloor);
		int32 Unmatched = 0;
		for (const FVector2D& Point : WestEdge)
		{
			Unmatched += EastEdge.ContainsByPredicate([&Point](const FVector2D& Other)
			{
				return FMath::Abs(Other.X - Point.X) < .05 && FMath::Abs(Other.Y - Point.Y) < .02;
			}) ? 0 : 1;
		}
		TestEqual(*FString::Printf(TEXT("the paving runs on into a cell turned %d quarter turns"), Quarter), Unmatched, 0);
	}
	// A doorway of the halls' common size takes the surround; the test wall's open slot, another size and an
	// unmasked wall do not.
	TestEqual(TEXT("a slot open to the ceiling is no doorway"), AcDrudgeHall::DoorwayCount(Lower, 2u), 0);
	const FAcEnvCell Doored = DrudgeHallDoorwayCell(3.3333, 3.0);
	TestEqual(TEXT("the common doorway is found"), AcDrudgeHall::DoorwayCount(Doored, 2u), 1);
	TestEqual(TEXT("a doorway in an unmasked wall is not"), AcDrudgeHall::DoorwayCount(Doored, 1u), 0);
	TestEqual(TEXT("a wider doorway keeps the cut panel"), AcDrudgeHall::DoorwayCount(DrudgeHallDoorwayCell(6.0, 5.0), 2u), 0);
	TestEqual(TEXT("the upper hall's doorway, its window from below, is found too"),
		AcDrudgeHall::DoorwayCount(DrudgeHallDoorwayCell(3.3333, 3.0, true), 2u), 1);
	UStaticMesh* DoorwayDonor = Cast<UStaticMesh>(AcDrudgeHall::DoorwayDonorPath().TryLoad());
	AcDrudgeHall::FDonorLods DoorwayLods;
	if (!TestTrue(TEXT("four CPU-readable doorway donor LODs with the wall's finish"), DoorwayDonor && DoorwayDonor->GetNumLODs() == 4 &&
		DoorwayDonor->GetMaterial(0) == Donor->GetMaterial(0) && AcDrudgeHall::ReadDonor(*DoorwayDonor, DoorwayLods)))
	{
		return false;
	}
	FProcMeshSection Plain;
	FProcMeshSection Framed;
	if (!TestTrue(TEXT("the doored wall builds without and with its surround"),
		AcDrudgeHall::Build(Doored, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, Plain) &&
		AcDrudgeHall::Build(Doored, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, DoorwayLods, 0, Framed)))
	{
		return false;
	}
	// The test wall is at AC y = 3 m facing -y: UE y + 300 is how far a vertex stands out of it.
	FBox Surround(ForceInit);
	for (int32 Index = Plain.ProcVertexBuffer.Num(); Index < Framed.ProcVertexBuffer.Num(); ++Index)
	{
		Surround += Framed.ProcVertexBuffer[Index].Position;
	}
	TestTrue(TEXT("the surround is added to the wall, round the opening and proud of it"),
		Framed.ProcVertexBuffer.Num() > Plain.ProcVertexBuffer.Num() && Surround.Min.X > 200.0 && Surround.Max.X < 800.0 &&
		Surround.Min.X < 290.0 && Surround.Max.X > 710.0 && Surround.Max.Z > 300.0 && Surround.Max.Z < 340.0 &&
		Surround.Min.Z > -3.0 && Surround.Max.Y + 300.0 > 15.0 && Surround.Max.Y + 300.0 < 30.0);
	// The upper hall's doorway is raised in the wall: only there does the surround keep its sill.
	const FAcEnvCell Windowed = DrudgeHallDoorwayCell(3.3333, 3.0, true);
	FProcMeshSection Bare;
	FProcMeshSection Silled;
	if (TestTrue(TEXT("the windowed wall builds without and with its surround"),
		AcDrudgeHall::Build(Windowed, 2u, 2u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, Bare) &&
		AcDrudgeHall::Build(Windowed, 2u, 2u, DonorLods, NoFloorDonor, NoFloorDonor, DoorwayLods, 0, Silled)))
	{
		FBox Raised(ForceInit);
		for (int32 Index = Bare.ProcVertexBuffer.Num(); Index < Silled.ProcVertexBuffer.Num(); ++Index)
		{
			Raised += Silled.ProcVertexBuffer[Index].Position;
		}
		TestTrue(TEXT("a raised doorway's surround has a sill under it"), Raised.Min.Z < -20.0 && Raised.Min.Z > -40.0);
	}
	// A hall hangs a chandelier where four of its cells meet: the cell north-east of the meeting owns it,
	// however the cells are turned. A wall between two of them, or a side open on something that is no
	// hall cell, is no meeting.
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		// Indices 1 to 4: north-east, north-west, south-east, south-west, each joined to its two neighbours.
		TArray<FAcEnvCell> Hall;
		for (const FVector& Position : {FVector(40, -40, 6), FVector(30, -40, 6), FVector(40, -50, 6), FVector(30, -50, 6)})
		{
			Hall.Add(DrudgeHallFloorCell(Position, (Quarter + Hall.Num()) % 4, true));
		}
		const uint16 Joined[4][2] = {{2, 3}, {1, 4}, {1, 4}, {2, 3}};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			for (const uint16 Other : Joined[Index])
			{
				Hall[Index].Portals.AddDefaulted_GetRef().OtherCell = Other;
			}
		}
		auto Find = [&Hall](uint16 Index) { return Hall.IsValidIndex(Index - 1) ? &Hall[Index - 1] : nullptr; };
		FVector Hang{FVector::ZeroVector};
		if (TestTrue(TEXT("the north-east cell of four owns a chandelier"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Hang)))
		{
			const FVector World = Hall[0].AcRot.RotateVector(FVector(Hang.X, -Hang.Y, Hang.Z) / 100.0) + Hall[0].AcPos;
			TestTrue(*FString::Printf(TEXT("it hangs where the four meet, turned %d quarter turns"), Quarter),
				World.Equals(FVector(35.0, -45.0, 5.5), .01));
		}
		TestFalse(TEXT("the other three own none"), AcDrudgeHall::ChandelierMount(Hall[1], Find, {}, Hang) ||
			AcDrudgeHall::ChandelierMount(Hall[2], Find, {}, Hang) || AcDrudgeHall::ChandelierMount(Hall[3], Find, {}, Hang));
		// A wall on the south-west cell's east side, looking west: in that cell's frame, the direction turned back.
		FAcEnvCellPatch Wall;
		Wall.Slot = 1;
		Wall.Normal = Hall[3].AcRot.UnrotateVector(FVector(-1, 0, 0));
		Wall.Distance = -5.0f;
		Wall.Outline = {FVector2D(-5, 0), FVector2D(5, 0), FVector2D(5, 4), FVector2D(-5, 4)};
		Hall[3].Patches.Add(Wall);
		TestFalse(TEXT("a wall between two of the four is no meeting"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Hang));
		Hall[3].Patches.Pop();
		Hall[2].Surfaces = {0x08000999, 0x0800018E};
		TestFalse(TEXT("a side open on another ceiling is no meeting"), AcDrudgeHall::ChandelierMount(Hall[0], Find, {}, Hang));
	}
	// The ceiling: one panel of boards under every level ceiling of the upper finish, laid as the floor
	// is but seen from below, so it too must run straight on from cell to turned cell.
	UStaticMesh* CeilingDonor = Cast<UStaticMesh>(AcDrudgeHall::CeilingDonorPath().TryLoad());
	AcDrudgeHall::FDonorLods CeilingLods;
	if (!TestTrue(TEXT("four CPU-readable ceiling donor LODs with the wall's finish"), CeilingDonor && CeilingDonor->GetNumLODs() == 4 &&
		CeilingDonor->GetMaterial(0) == Donor->GetMaterial(0) && AcDrudgeHall::ReadDonor(*CeilingDonor, CeilingLods)))
	{
		return false;
	}
	TestFalse(TEXT("a styled ceiling does not build without its donor"),
		AcDrudgeHall::Build(Upper, 1u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, Unbuilt));
	FAcEnvCell Spur = DrudgeHallTestCell(0x0800016B, 0x08000167);
	Spur.Surfaces.Add(0x08000034);
	TestEqual(TEXT("an unused portal finish leaves the citadel spur eligible"), AcDrudgeHall::CitadelPanels(Spur).Slots, 3u);
	FAcEnvCell Reveal = Spur;
	Reveal.Patches.Last().Normal = FVector(0, -.6, -.8);
	TestEqual(TEXT("a sloping stone window reveal carries no ceiling timber"), AcDrudgeHall::CitadelPanels(Reveal).Timber, 0u);
	Reveal.Surfaces[1] = 0x0800016C;
	TestEqual(TEXT("an oak soffit on the same profile keeps its timber"), AcDrudgeHall::CitadelPanels(Reveal).Timber, 2u);
	FProcMeshSection SpurPanels;
	if (TestTrue(TEXT("the citadel tiles its flags and two piers"), AcDrudgeHall::Build(Spur, 3u, 0u,
		DonorLods, FloorLods, CeilingLods, NoFloorDonor, 2, SpurPanels)))
	{
		TestFalse(TEXT("no masonry spans the two-metre opening"), SpurPanels.ProcVertexBuffer.ContainsByPredicate(
			[](const FProcMeshVertex& Vertex) { return Vertex.Position.Z > 30.0 && Vertex.Position.X > 401.0 && Vertex.Position.X < 599.0; }));
	}
	Spur.Surfaces[0] = 0x08000373;
	TestEqual(TEXT("a drawn floor of another set keeps the spur native"), AcDrudgeHall::CitadelPanels(Spur).Slots, 0u);
	const FAcEnvCell WestAbove = DrudgeHallFloorCell(FVector(0, 0, 6), 0, true);
	FProcMeshSection WestCeiling;
	if (!TestTrue(TEXT("a ceiling cell builds"), AcDrudgeHall::Build(WestAbove, 1u, 0u, DonorLods, NoFloorDonor, CeilingLods, NoFloorDonor, 0, WestCeiling)))
	{
		return false;
	}
	FBox Hang(ForceInit);
	double Downward = 0.0;
	for (int32 Index = 0; Index + 2 < WestCeiling.ProcIndexBuffer.Num(); Index += 3)
	{
		const FVector A = WestCeiling.ProcVertexBuffer[WestCeiling.ProcIndexBuffer[Index]].Position;
		const FVector B = WestCeiling.ProcVertexBuffer[WestCeiling.ProcIndexBuffer[Index + 1]].Position;
		const FVector C = WestCeiling.ProcVertexBuffer[WestCeiling.ProcIndexBuffer[Index + 2]].Position;
		Hang += A;
		Hang += B;
		Hang += C;
		// The floor's own triangles wind to an upward cross product in this frame.
		Downward += FVector::CrossProduct(B - A, C - A).Z;
	}
	TestTrue(TEXT("the ceiling panel covers the cell's ceiling"), Hang.Min.X < -499.0 && Hang.Max.X > 499.0 && Hang.Min.Y < -499.0 && Hang.Max.Y > 499.0);
	TestTrue(TEXT("the ceiling panel hangs under the native ceiling, its beams within three quarters of a metre"), Hang.Max.Z < 400.0 && Hang.Min.Z > 325.0);
	double Upward = 0.0;
	for (int32 Index = 0; Index + 2 < WestFloor.ProcIndexBuffer.Num(); Index += 3)
	{
		const FVector A = WestFloor.ProcVertexBuffer[WestFloor.ProcIndexBuffer[Index]].Position;
		Upward += FVector::CrossProduct(WestFloor.ProcVertexBuffer[WestFloor.ProcIndexBuffer[Index + 1]].Position - A,
			WestFloor.ProcVertexBuffer[WestFloor.ProcIndexBuffer[Index + 2]].Position - A).Z;
	}
	TestTrue(TEXT("the ceiling's boards face the other way from the floor's flags"), Upward * Downward < 0.0);
	const TArray<FVector2D> WestBoards = DrudgeHallFloorEdge(WestAbove, WestCeiling);
	TestTrue(TEXT("the ceiling reaches the cell line"), WestBoards.Num() > 100);
	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		const FAcEnvCell EastAbove = DrudgeHallFloorCell(FVector(10, 0, 6), Quarter, true);
		FProcMeshSection EastCeiling;
		if (!TestTrue(TEXT("a turned ceiling cell builds"), AcDrudgeHall::Build(EastAbove, 1u, 0u, DonorLods, NoFloorDonor, CeilingLods, NoFloorDonor, 0, EastCeiling)))
		{
			return false;
		}
		const TArray<FVector2D> EastBoards = DrudgeHallFloorEdge(EastAbove, EastCeiling);
		int32 Unmatched = 0;
		for (const FVector2D& Point : WestBoards)
		{
			Unmatched += EastBoards.ContainsByPredicate([&Point](const FVector2D& Other)
			{
				return FMath::Abs(Other.X - Point.X) < .05 && FMath::Abs(Other.Y - Point.Y) < .02;
			}) ? 0 : 1;
		}
		TestEqual(*FString::Printf(TEXT("the boards run on into a cell turned %d quarter turns"), Quarter), Unmatched, 0);
	}
	TArray<FMeshDescription> Descriptions;
	Descriptions.SetNum(4);
	TArray<const FMeshDescription*> Lods;
	int32 PreviousTriangles = MAX_int32;
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		FProcMeshSection Section;
		if (!TestTrue(TEXT("the lower hall builds"), AcDrudgeHall::Build(Lower, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, Lod, Section)))
		{
			return false;
		}
		const int32 Triangles = Section.ProcIndexBuffer.Num() / 3;
		TestTrue(TEXT("donor LODs reduce"), Triangles <= PreviousTriangles);
		PreviousTriangles = Triangles;
		double HighestUp = TNumericLimits<double>::Lowest();
		for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
		{
			if (Vertex.Position.ContainsNaN() || Vertex.Normal.ContainsNaN() || !FMath::IsNearlyEqual(Vertex.Normal.SizeSquared(), 1.0, .01))
			{
				AddError(TEXT("non-finite geometry or invalid normal"));
				return false;
			}
			// UE (x, y, z) is AC (x, -y, z): along = x, up = z, out of the wall plane at AC y = 3 m = y + 300.
			const double Along = Vertex.Position.X;
			const double Up = Vertex.Position.Z;
			const double Out = Vertex.Position.Y + 300.0;
			HighestUp = FMath::Max(HighestUp, Up);
			if (Along < -.01 || Along > 1000.01 || Up < -.01 || Up > 600.01 || Out <= 0.0 || Out > 8.51)
			{
				AddError(FString::Printf(TEXT("LOD%d vertex (%.2f, %.2f, %.2f) leaves the wall outline, lies behind the wall or stands too far off it"),
					Lod, Along, Up, Out));
				return false;
			}
			if (Along > 400.01 && Along < 599.99)
			{
				AddError(TEXT("the panel covered the doorway"));
				return false;
			}
		}
		TestTrue(TEXT("the lower panel covers the six-metre wall"), HighestUp > 599.0);
		if (!TestTrue(TEXT("complete generated mesh description"),
			AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Section, 1), Descriptions[Lod])))
		{
			return false;
		}
		Lods.Add(&Descriptions[Lod]);
	}
	FProcMeshSection UpperSection;
	if (!TestTrue(TEXT("the upper hall builds"), AcDrudgeHall::Build(Upper, 2u, 2u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, UpperSection)))
	{
		return false;
	}
	double UpperHighest = TNumericLimits<double>::Lowest();
	for (const FProcMeshVertex& Vertex : UpperSection.ProcVertexBuffer)
	{
		UpperHighest = FMath::Max(UpperHighest, Vertex.Position.Z);
	}
	TestTrue(TEXT("the upper panel continues the courses: only the donor's top four metres remain"),
		UpperHighest > 390.0 && UpperHighest < 400.01);

	UAcDungeonDressing* Dressing = NewObject<UAcDungeonDressing>();
	Dressing->bDrudgeHallRead = true;
	Dressing->DrudgeHallDonor = Donor;
	Dressing->DrudgeHallLods = MakeShared<const AcDrudgeHall::FDonorLods, ESPMode::ThreadSafe>(MoveTemp(DonorLods));
	// With no floor donor read, the dressing leaves the floor native and keys the walls alone.
	const FIntVector4 Key(static_cast<int32>(Lower.ShapeKey), 2, 0, 0);
	Dressing->PendingDrudgeHall.Add(Key);
	Dressing->FinishDrudgeHall(Key, AcHoltburgDetailMesh::BuildRenderData(Lods, 1), 0);
	UStaticMesh* Generated = Dressing->DrudgeHallMeshes.FindRef(Key);
	if (!TestNotNull(TEXT("shared worker mesh created"), Generated))
	{
		return false;
	}
	TestEqual(TEXT("generated mesh keeps four distance levels"), Generated->GetNumLODs(), 4);
	TestTrue(TEXT("generated mesh wears the donor's finish"), Generated->GetMaterial(0) == Donor->GetMaterial(0));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (int32 Copy = 0; Copy < 2; ++Copy)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Shell = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Shell);
		Shell->SetStaticMesh(Native);
		Shell->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Shell->RegisterComponent();
		Actor->SetActorTransform(FTransform(FRotator(0, Copy * 137, 0), FVector(Copy * 20000, 0, 0)));
		Dressing->DressDrudgeHall(*Shell, NoFloor);
		TestNull(TEXT("an unstyled cell creates no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		Dressing->DressDrudgeHall(*Shell, Lower);
		Dressing->DressDrudgeHall(*Shell, Lower);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("presentation owner"), Owner))
		{
			continue;
		}
		Owner->Present(true);
		TArray<UStaticMeshComponent*> Additions;
		Actor->GetComponents(Additions);
		Additions.RemoveAll([](const UStaticMeshComponent* Mesh) { return !Mesh->ComponentHasTag(TEXT("MattekarDrudgeHall")); });
		if (!TestEqual(TEXT("one tagged addition per cell despite repeated binding"), Additions.Num(), 1))
		{
			continue;
		}
		UStaticMeshComponent* Addition = Additions[0];
		TestTrue(TEXT("placements of one shape share the cached mesh"), Addition->GetStaticMesh() == Generated);
		TestEqual(TEXT("drawing adds no gameplay collision"), Addition->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		TestEqual(TEXT("native collision is retained"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Remastered draws the panel over the native wall, which stays drawn"),
			Addition->IsVisible() && Shell->IsVisible());
		Owner->Present(false);
		TestTrue(TEXT("Classic hides the panel and keeps the native wall"), !Addition->IsVisible() && Shell->IsVisible());
	}
	World->DestroyWorld(false);
	Dressing->Reset();
	TestTrue(TEXT("teardown clears cache and pending work"),
		Dressing->DrudgeHallMeshes.IsEmpty() && Dressing->PendingDrudgeHall.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeHallBlockedLintelTest, "AcBridge.DrudgeHall.BlockedLintel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeHallBlockedLintelTest::RunTest(const FString&)
{
	UStaticMesh* Donor = Cast<UStaticMesh>(AcDrudgeHall::DonorPath().TryLoad());
	UStaticMesh* DoorwayDonor = Cast<UStaticMesh>(AcDrudgeHall::DoorwayDonorPath().TryLoad());
	AcDrudgeHall::FDonorLods DonorLods;
	AcDrudgeHall::FDonorLods DoorwayLods;
	const AcDrudgeHall::FDonorLods NoFloorDonor;
	if (!TestTrue(TEXT("hall and doorway donors load"), Donor && DoorwayDonor &&
		AcDrudgeHall::ReadDonor(*Donor, DonorLods) && AcDrudgeHall::ReadDonor(*DoorwayDonor, DoorwayLods)))
	{
		return false;
	}
	const FAcEnvCell Doored = DrudgeHallDoorwayCell(3.3333, 3.0);
	TestEqual(TEXT("clean doorway cell has no blocked lintels"), AcDrudgeHall::BlockedDoorwayMask(Doored, 2u), 0u);
	// #10303: a retail wall hanging (0x0100061D, DAT z = +0.5..+3.0 m) centred on the doorway wall at
	// y = 2.99 m, z = 1.92 m crosses the doorway lintel: keep the same strapped oak lintel at the same
	// height, set back flush with the hall stone so the hanging hangs free in front while the beam still
	// covers the adjacent passage's ceiling plank ends and corner timbers.
	FAcEnvCell HungDoor = Doored;
	FAcScenePlacement& Pennon = HungDoor.Statics.AddDefaulted_GetRef();
	Pennon.ModelId = 0x0100061Du;
	Pennon.AcPos = FVector(5.08, 2.99, 1.92);
	Pennon.Scale = 1.f;
	TestEqual(TEXT("hanging over doorway flags its lintel blocked (#10303)"),
		AcDrudgeHall::BlockedDoorwayMask(HungDoor, 2u), 1u);
	FProcMeshSection Plain;
	FProcMeshSection NormalFramed;
	FProcMeshSection BlockedFramed;
	if (TestTrue(TEXT("normal and hanging-blocked doorways both build with full surround"),
		AcDrudgeHall::Build(Doored, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, NoFloorDonor, 0, Plain) &&
		AcDrudgeHall::Build(Doored, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, DoorwayLods, 0, NormalFramed) &&
		AcDrudgeHall::Build(HungDoor, 2u, 0u, DonorLods, NoFloorDonor, NoFloorDonor, DoorwayLods, 0, BlockedFramed)))
	{
		// In DrudgeHallDoorwayCell, the doorway wall sits at UE Y = -300 cm facing +Y into the room (Proud = Y + 300).
		double NormalCenterProud = -1000.0;
		double BlockedCenterProud = -1000.0;
		double BlockedLintelBack = 1000.0;
		double BlockedLintelMaxZ = 0.0;
		for (int32 Index = Plain.ProcVertexBuffer.Num(); Index < NormalFramed.ProcVertexBuffer.Num(); ++Index)
		{
			const FVector& P = NormalFramed.ProcVertexBuffer[Index].Position;
			if (P.Z >= 274.0 && FMath::Abs(P.X - 500.0) < 100.0)
			{
				NormalCenterProud = FMath::Max(NormalCenterProud, P.Y + 300.0);
			}
		}
		for (int32 Index = Plain.ProcVertexBuffer.Num(); Index < BlockedFramed.ProcVertexBuffer.Num(); ++Index)
		{
			const FVector& P = BlockedFramed.ProcVertexBuffer[Index].Position;
			if (P.Z >= 274.0)
			{
				BlockedLintelMaxZ = FMath::Max(BlockedLintelMaxZ, P.Z);
				BlockedLintelBack = FMath::Min(BlockedLintelBack, P.Y + 300.0);
				if (FMath::Abs(P.X - 500.0) < 100.0)
				{
					BlockedCenterProud = FMath::Max(BlockedCenterProud, P.Y + 300.0);
				}
			}
		}
		TestTrue(*FString::Printf(TEXT("blocked doorway keeps oak beam at full height (MaxZ=%.1f) set back flush with stone (CenterProud=%.1f vs Normal=%.1f, Back=%.1f)"),
				BlockedLintelMaxZ, BlockedCenterProud, NormalCenterProud, BlockedLintelBack),
			BlockedLintelMaxZ > 325.0 &&
			NormalCenterProud > 18.0 &&
			BlockedCenterProud > 6.5 && BlockedCenterProud <= 8.5 &&
			BlockedLintelBack < -12.0);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDrudgeHallTorchSpacingTest, "AcBridge.DrudgeHall.TorchSpacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDrudgeHallTorchSpacingTest::RunTest(const FString&)
{
	// Every other cell of a hall lights a torch on a whole wall: not the test wall with its open slot, nor a
	// doored one, nor the cell beside on the grid.
	FAcEnvCell Walled = DrudgeHallTestCell(0x08000115, 0x08000114);
	Walled.Patches.SetNum(2);
	Walled.Patches[1].Outline = {FVector2D(0, 0), FVector2D(10, 0), FVector2D(10, 6), FVector2D(0, 6)};
	Walled.AcPos = FVector(10, 0, 0);
	FTransform Torch{FTransform::Identity};
	auto Alone = [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); };
	if (TestTrue(TEXT("an odd cell lights a torch on its whole wall"), AcDrudgeHall::TorchMount(Walled, Alone, {}, Torch)))
	{
		// The wall is at AC y = 3 m looking -y: mesh (x, -y, z), the torch's +Y out of the wall.
		TestTrue(TEXT("the torch is on the wall's middle, two and a half metres up, just off it"),
			Torch.GetLocation().Equals(FVector(500.0, -295.5, 250.0), .1));
		TestTrue(TEXT("the torch looks into the room"), Torch.GetRotation().RotateVector(FVector(0, 1, 0)).Equals(FVector(0, 1, 0), .001));
	}
	FAcEnvCell Beside = Walled;
	Beside.AcPos = FVector(20, 0, 0);
	Beside.Portals.AddDefaulted_GetRef().OtherCell = 1;
	auto WithWalled = [&Walled](uint16 Index) { return Index == 1 ? &Walled : static_cast<const FAcEnvCell*>(nullptr); };
	TestFalse(TEXT("the cell beside it lights none"), AcDrudgeHall::TorchMount(Beside, WithWalled, {}, Torch));
	TestTrue(TEXT("an even cell with no neighbour on its level to light a wall lights its own"),
		AcDrudgeHall::TorchMount(Beside, Alone, {}, Torch));
	FAcEnvCell Slotted = DrudgeHallTestCell(0x08000115, 0x08000114);
	Slotted.AcPos = FVector(10, 0, 0);
	TestFalse(TEXT("a wall open at its middle takes no torch"), AcDrudgeHall::TorchMount(Slotted, Alone, {}, Torch));
	// The odd cell that cannot take its torch hands it to the cell beside it.
	Slotted.Portals.AddDefaulted_GetRef().OtherCell = 2;
	Beside.Portals.AddDefaulted_GetRef().OtherCell = 1;
	auto Pair = [&Slotted, &Beside](uint16 Index) { return Index == 1 ? &Slotted : Index == 2 ? &Beside : nullptr; };
	TestTrue(TEXT("the cell beside a doored one lights its torch for it"), AcDrudgeHall::TorchMount(Beside, Pair, {}, Torch));
	// A floor doorway no torch lights takes one beside it; a retail torch by it lights it already.
	AcDrudgeHall::FTorchRule Flanked;
	Flanked.DoorwayFlank = 2.25;
	FAcEnvCell Doored = DrudgeHallDoorwayCell(3.3333, 3.0);
	Doored.AcPos = FVector(10, 0, 0);
	TArray<FTransform> DoorTorches;
	AcDrudgeHall::DoorwayTorchMounts(Doored, Alone, Flanked, DoorTorches);
	TestEqual(TEXT("an unlit floor doorway takes one torch beside it"), DoorTorches.Num(), 1);
	FAcScenePlacement& Retail = Doored.Statics.AddDefaulted_GetRef();
	Retail.ModelId = 0x020001EB;
	Retail.AcPos = FVector(13, 2.9, 2.5);
	DoorTorches.Reset();
	AcDrudgeHall::DoorwayTorchMounts(Doored, Alone, Flanked, DoorTorches);
	TestEqual(TEXT("a doorway a retail torch stands by takes none"), DoorTorches.Num(), 0);
	return true;
}
#endif
