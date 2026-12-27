#include "AcOriginalViewDatSource.h"
#include "AcOriginalViewIndoor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPhysicsDat.h"
#include "Math/InverseRotationMatrix.h"
#include "Math/PerspectiveMatrix.h"
#include "Misc/AutomationTest.h"
#include "Util/AcFrameMath.h"

namespace
{
	// Builds a view-projection matrix matching AcOriginalView::FScene (camera at origin in UE space).
	FMatrix44f MakeOriginalViewProjection(const FRotator& CameraRotation)
	{
		const FMatrix CameraToView = FInverseRotationMatrix(CameraRotation) * FMatrix(
			FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		const FMatrix Projection = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), 16.0f, 9.0f, 10.0f);
		return FMatrix44f(CameraToView * Projection);
	}

	// Builds a vertical rectangular portal in AC meters on the Y = PlaneY plane, spanning [XMin, XMax] x [ZMin, ZMax].
	// With AC right-handed axes (+X east, +Y north, +Z up), winding (XMin,ZMin)->(XMax,ZMin)->(XMax,ZMax)->(XMin,ZMax)
	// gives normal -Y (south); setting Flags bit 1 (0x0002) accepts viewers on the +Normal side (Y < PlaneY, looking north).
	void AddVerticalPortal(AcCore::FDatCellStruct& Shape, uint16 PolygonId, uint16 FirstVertex,
		float PlaneY, float XMin, float XMax, float ZMin, float ZMax)
	{
		Shape.Vertices[FirstVertex + 0] = {XMin, PlaneY, ZMin};
		Shape.Vertices[FirstVertex + 1] = {XMax, PlaneY, ZMin};
		Shape.Vertices[FirstVertex + 2] = {XMax, PlaneY, ZMax};
		Shape.Vertices[FirstVertex + 3] = {XMin, PlaneY, ZMax};
		AcCore::FDatPolygon Polygon;
		Polygon.VertexIds = {
			static_cast<int16_t>(FirstVertex + 0),
			static_cast<int16_t>(FirstVertex + 1),
			static_cast<int16_t>(FirstVertex + 2),
			static_cast<int16_t>(FirstVertex + 3),
		};
		Shape.Polygons[PolygonId] = MoveTemp(Polygon);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewIndoorThroughOutdoorsTest,
	"Mattekar.OriginalView.IndoorThroughOutdoors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Regression for #9891: standing inside Building A looking through an outdoor opening must also
// seed Building B's interior rooms clipped to Building A's outdoor window (matching retail
// PView::DrawPortal / DAT_008ee3d0), without leaking secondary outdoor windows or drawing
// Building C outside the window or a back-facing Building D.
bool FAcOriginalViewIndoorThroughOutdoorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr uint32 Block = 0x31D6u;
	constexpr uint32 CellA = (Block << 16) | 0x0100u;
	constexpr uint32 CellBEntry = (Block << 16) | 0x0110u;
	constexpr uint32 CellBInner = (Block << 16) | 0x0111u;
	constexpr uint32 CellC = (Block << 16) | 0x0120u;
	constexpr uint32 CellD = (Block << 16) | 0x0130u;
	constexpr uint32 EnvId = 0x0D000001u;

	// Shape 0: Building A (viewer stands at local (0, 0, 2); outdoor doorway on north wall Y = +5, X in [-2, +2], Z in [0, 4]).
	AcCore::FDatEnvironment Env;
	Env.Id = EnvId;
	AddVerticalPortal(Env.Cells[0], 0, 0, 5.0f, -2.0f, 2.0f, 0.0f, 4.0f);

	// Shape 1: Building B entry cell (origin at (50, 75, 0); south entrance at Y = -5, inner doorway north at Y = +5).
	AddVerticalPortal(Env.Cells[1], 0, 0, -5.0f, -3.0f, 3.0f, 0.0f, 4.0f);
	AddVerticalPortal(Env.Cells[1], 1, 4, 5.0f, -2.0f, 2.0f, 0.0f, 4.0f);

	// Shape 2: Building B inner cell (origin at (50, 85, 0); south reciprocal portal at Y = -5, back outdoor window at Y = +5).
	AddVerticalPortal(Env.Cells[2], 0, 0, -5.0f, -2.0f, 2.0f, 0.0f, 4.0f);
	AddVerticalPortal(Env.Cells[2], 1, 4, 5.0f, -2.0f, 2.0f, 0.0f, 4.0f);

	// Shape 3: Simple room with no outgoing portals (used for Building C and Building D).
	AddVerticalPortal(Env.Cells[3], 0, 0, -5.0f, -2.0f, 2.0f, 0.0f, 4.0f);

	auto MakeCell = [EnvId](uint32 Id, uint16 Structure, float X, float Y, float Z)
	{
		AcCore::FDatEnvCell Cell;
		Cell.Id = Id;
		Cell.EnvironmentId = EnvId;
		Cell.CellStructure = Structure;
		Cell.Position.Origin = {X, Y, Z};
		Cell.Position.W = 1.0f;
		return Cell;
	};

	// Building A at (50, 50, 0): outdoor portal (Flags = 4 | 2 = 6, facing south toward viewer at Y = 50).
	AcCore::FDatEnvCell RoomA = MakeCell(CellA, 0, 50.0f, 50.0f, 0.0f);
	RoomA.Portals.push_back({6u, 0u, 0xFFFFu, -1});

	// Building B entry at (50, 75, 0): portal 0 is outdoor entrance (Flags = 4), portal 1 leads north into CellBInner (Flags = 2 | 1 = 3).
	AcCore::FDatEnvCell RoomBEntry = MakeCell(CellBEntry, 1, 50.0f, 75.0f, 0.0f);
	RoomBEntry.Portals.push_back({4u, 0u, 0xFFFFu, -1});
	RoomBEntry.Portals.push_back({3u, 1u, 0x0111u, 0});
	RoomBEntry.VisibleCells = {0x0111u};

	// Building B inner at (50, 85, 0): portal 0 back to CellBEntry, portal 1 out to landscape (must NOT add a second landscape window).
	AcCore::FDatEnvCell RoomBInner = MakeCell(CellBInner, 2, 50.0f, 85.0f, 0.0f);
	RoomBInner.Portals.push_back({1u, 0u, 0x0110u, 1});
	RoomBInner.Portals.push_back({6u, 1u, 0xFFFFu, -1});
	RoomBInner.VisibleCells = {0x0110u};

	// Building C at (70, 75, 0): 20 m east of the line of sight -- inside a wide camera frustum, but outside Building A's doorway.
	AcCore::FDatEnvCell RoomC = MakeCell(CellC, 3, 70.0f, 75.0f, 0.0f);

	// Building D at (50, 68, 0): directly ahead in the doorway, but entrance faces away from viewer (Flags = 0 instead of 2).
	AcCore::FDatEnvCell RoomD = MakeCell(CellD, 3, 50.0f, 68.0f, 0.0f);

	TArray<AcCore::FDatEnvCell> Cells;
	Cells.Add(MoveTemp(RoomA));
	Cells.Add(MoveTemp(RoomBEntry));
	Cells.Add(MoveTemp(RoomBInner));
	Cells.Add(MoveTemp(RoomC));
	Cells.Add(MoveTemp(RoomD));

	TArray<AcCore::FDatEnvironment> Shapes;
	Shapes.Add(MoveTemp(Env));

	auto MakeEntrance = [Block](uint32 Cell, int32 Reciprocal, const FVector& OriginMeters, uint16 Flags,
		TArray<uint16> Candidates, float HalfWidth)
	{
		AcOriginalView::FTestBuildingEntrance Entrance;
		Entrance.Block = Block;
		Entrance.Cell = Cell;
		Entrance.Reciprocal = Reciprocal;
		Entrance.OriginMeters = OriginMeters;
		Entrance.Flags = Flags;
		Entrance.Candidates = MoveTemp(Candidates);
		Entrance.VerticesMeters = {
			FVector(-HalfWidth, -5.0, 0.0),
			FVector(HalfWidth, -5.0, 0.0),
			FVector(HalfWidth, -5.0, 4.0),
			FVector(-HalfWidth, -5.0, 4.0),
		};
		return Entrance;
	};

	TArray<AcOriginalView::FTestBuildingEntrance> Entrances;
	// Building B's entrance is wider (10 m) than Building A's doorway (4 m) so clipping to A's window is observable.
	Entrances.Add(MakeEntrance(CellBEntry, 0, FVector(50.0, 75.0, 0.0), 2u, {0x0111u}, 5.0f));
	// Building C sits east of Building A's doorway (outside the outdoor window, though inside the camera frustum).
	Entrances.Add(MakeEntrance(CellC, 0, FVector(70.0, 75.0, 0.0), 2u, {}, 3.0f));
	// Building D faces north (away from the viewer at Y = 50: Flags = 0 rejects positive plane distance).
	Entrances.Add(MakeEntrance(CellD, 0, FVector(50.0, 68.0, 0.0), 0u, {}, 3.0f));

	AcOriginalView::FIndoor Indoor(AcOriginalView::FDatSource{});
	Indoor.SetTestFixture(MoveTemp(Cells), MoveTemp(Shapes), Entrances);

	// Absolute UE coordinates for AC (Block 0x31D6, local (50, 50, 2)): X = +AcX * 100, Y = -AcY * 100, Z = +AcZ * 100.
	const double BlockX = static_cast<double>(Block >> 8) * AcUtil::AcLandblockMeters;
	const double BlockY = static_cast<double>(Block & 0xFFu) * AcUtil::AcLandblockMeters;
	const FVector AbsoluteCamera((BlockX + 50.0) * AcUtil::AcToUe, -(BlockY + 50.0) * AcUtil::AcToUe, 2.0 * AcUtil::AcToUe);

	// Look north (+AC Y = UE -Y, yaw -90 deg) through Building A's doorway toward Building B.
	AcOriginalView::FRoomViews NorthViews;
	if (!TestTrue(TEXT("BuildViews succeeds looking through doorway"),
		Indoor.BuildViews(CellA, CellA, AbsoluteCamera, MakeOriginalViewProjection(FRotator(0.0, -90.0, 0.0)), NorthViews)))
	{
		return false;
	}
	TestEqual(TEXT("Viewer cell stays Building A"), NorthViews.ViewerCell, CellA);
	TestEqual(TEXT("Building B's back portal does not add a second landscape window"), NorthViews.Landscape.Num(), 1);

	const auto FindRoom = [](const AcOriginalView::FRoomViews& Views, uint32 CellId) -> const AcOriginalView::FVisibleRoom*
	{
		return Views.Rooms.FindByPredicate([CellId](const AcOriginalView::FVisibleRoom& Room)
		{
			return Room.CellId == CellId;
		});
	};

	const AcOriginalView::FVisibleRoom* SeenA = FindRoom(NorthViews, CellA);
	const AcOriginalView::FVisibleRoom* SeenBEntry = FindRoom(NorthViews, CellBEntry);
	const AcOriginalView::FVisibleRoom* SeenBInner = FindRoom(NorthViews, CellBInner);
	TestNotNull(TEXT("Building A viewer room is present"), SeenA);
	TestNotNull(TEXT("Building B entrance room is drawn through outdoors"), SeenBEntry);
	TestNotNull(TEXT("Building B inner room is walked through Building B's entrance"), SeenBInner);
	TestNull(TEXT("Building C outside Building A's doorway window stays undrawn"), FindRoom(NorthViews, CellC));
	TestNull(TEXT("Back-facing Building D stays undrawn"), FindRoom(NorthViews, CellD));
	if (SeenA && SeenBEntry && SeenBInner && !NorthViews.Landscape.IsEmpty())
	{
		TestFalse(TEXT("Building A is walked directly, not from landscape"), SeenA->bFromLandscape);
		TestTrue(TEXT("Building B entrance is marked from landscape"), SeenBEntry->bFromLandscape);
		TestTrue(TEXT("Building B inner room is marked from landscape"), SeenBInner->bFromLandscape);
		TestTrue(TEXT("Building B entrance window is clipped inside Building A's outdoor window"),
			!SeenBEntry->Windows.IsEmpty() &&
			AcOriginalView::IsPortalWindowContained(SeenBEntry->Windows[0], NorthViews.Landscape[0]));
	}

	// Look south (+UE Y, yaw +90 deg) at Building A's solid back wall: no outdoor window -> no secondary buildings seeded.
	AcOriginalView::FRoomViews SouthViews;
	if (!TestTrue(TEXT("BuildViews succeeds facing solid wall"),
		Indoor.BuildViews(CellA, CellA, AbsoluteCamera, MakeOriginalViewProjection(FRotator(0.0, 90.0, 0.0)), SouthViews)))
	{
		return false;
	}
	TestEqual(TEXT("No landscape windows facing solid wall"), SouthViews.Landscape.Num(), 0);
	TestEqual(TEXT("Only Building A is visible facing solid wall"), SouthViews.Rooms.Num(), 1);
	TestNull(TEXT("Building B is not seeded when no outdoor window is visible"), FindRoom(SouthViews, CellBEntry));

	return true;
}

#endif
