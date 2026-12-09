#include "AcDatRoomGeometry.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcDatMesh.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeStaticMesh.h"
#include "AcWorldStreamer.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatRoomGeometryTest, "AcBridge.Native.DatRoom.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatRoomGeometryTest::RunTest(const FString& Parameters)
{
	AcCore::FDatCellStruct Shape;
	Shape.Vertices = {{0, {0, 0, 2}}, {1, {1, 0, 2}}, {2, {1, 1, 2}}};
	Shape.Polygons.emplace(5, AcCore::FDatPolygon{{0, 1, 2}, 2, 0, 1, 0});
	Shape.Polygons.emplace(6, AcCore::FDatPolygon{{0, 1, 2}, 0, 0, 0, 4});
	Shape.Drawing = std::make_unique<AcCore::FDatCellDrawing>();
	for (uint16 Index : {0, 1, 2})
	{
		Shape.Drawing->Vertices.emplace(Index, AcCore::FDatVertexDrawing{{},
			{{0.0f, 0.0f}, {0.25f, 0.5f}}});
	}
	Shape.Drawing->Polygons.emplace(5, AcCore::FDatPolygonUvs{{1, 0, 0}, {0, 1, 0}});
	Shape.Drawing->Polygons.emplace(6, AcCore::FDatPolygonUvs{});
	FAcEnvCell Cell;
	Cell.Surfaces = {0x08001111, 0x08002222};
	Cell.Portals.AddDefaulted_GetRef().PolygonId = 6;
	FAcRuntimeStaticMeshData Mesh;
	AcDatRoom::FillGeometry(Shape, Cell, &Mesh);
	if (!TestEqual(TEXT("two textured sides, no portal triangles"), Mesh.Indices.Num(), 6) ||
		!TestEqual(TEXT("independent material sections"), Mesh.Sections.Num(), 2) ||
		!TestEqual(TEXT("both faces mapped"), Cell.Patches.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("front material"), Mesh.Sections[0].SurfaceId, 0x08001111u);
	TestEqual(TEXT("back material"), Mesh.Sections[1].SurfaceId, 0x08002222u);
	TestEqual(TEXT("front winding"), Mesh.Indices[1], 1u);
	TestEqual(TEXT("back winding reversed"), Mesh.Indices[4], 5u);
	TestEqual(TEXT("front UV select"), Mesh.Vertices[0].Uv, FVector2f(0.25f, 0.5f));
	TestEqual(TEXT("back independent UV"), Mesh.Vertices[3].Uv, FVector2f::ZeroVector);
	TestEqual(TEXT("converted centimetres"), Mesh.Vertices[2].Position, FVector3f(100, -100, 200));
	TestEqual(TEXT("floor map normal"), Cell.Patches[0].Normal, FVector::UpVector);
	TestEqual(TEXT("ceiling map normal"), Cell.Patches[1].Normal, FVector::DownVector);
	TestEqual(TEXT("floor elevation"), Cell.Patches[0].Distance, 2.0f);
	TestTrue(TEXT("undrawn aperture keeps a plane and bounds"), Cell.Portals[0].bHasPlane && Cell.Portals[0].bHasBounds);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatRoomBindingTest, "AcBridge.Native.DatRoom.MaterialBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatRoomBindingTest::RunTest(const FString& Parameters)
{
	const uint32 Words[] = {4, 0x05001234, 0x04004567, 0, 0, 0x3F800000};
	const TConstArrayView<uint8> Bytes(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	FAcRuntimeMaterialBindingData Binding;
	TestTrue(TEXT("masked DAT surface decodes"), FAcRuntimeMaterialBinding::DecodeDatSurface(0x08001111, Bytes, Binding));
	TestEqual(TEXT("image texture dependency"), Binding.TextureSourceId, 0x05001234u);
	TestEqual(TEXT("palette dependency"), Binding.PaletteId, 0x04004567u);
	TestTrue(TEXT("clipmap selects masked blend"), Binding.BlendMode == EAcRuntimeMaterialBlendMode::Masked);
	TestFalse(TEXT("truncated surface rejected"),
		FAcRuntimeMaterialBinding::DecodeDatSurface(0x08001111, Bytes.LeftChop(1), Binding));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatRoomPortalRefreshTest, "AcBridge.Native.DatRoom.OverlayRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatRoomPortalRefreshTest::RunTest(const FString& Parameters)
{
	if (!TestFalse(TEXT("the fixture owns the active overlay"), AcCore::IsDatOverlayActive()))
	{
		return false;
	}
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT
	{
		AcCore::DeactivateDatOverlay();
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	if (!TestTrue(TEXT("activate the isolated overlay"), AcCore::ActivateDatOverlay(
		std::filesystem::path(*(Root / TEXT("Overlay"))), "room-fixture", std::filesystem::path(*Root))))
	{
		return false;
	}
	constexpr uint32 EnvironmentId = 0x0D000297;
	constexpr uint32 CellId = 0x86020100;
	constexpr uint32 OutdoorWord = 0xA9B4;
	constexpr uint32 ModelId = 0x010F7570;
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->RefreshDatRoomPortalOverlay();
	const uint64 InitialRevision = Streamer->GetDatRoomGeometryRevision();
	Streamer->DatRoomEnvironments.Add(EnvironmentId); // Cached miss before the dependency arrives.
	Streamer->DatRooms.Add(CellId, MakeShared<FAcDatMesh>());
	Streamer->EnvCellActors.FindOrAdd(CellId);
	Streamer->DatOutdoorBlocks.Add(OutdoorWord).Placements.AddDefaulted_GetRef().ModelId = ModelId;
	Streamer->DatOutdoorMeshes.Add(ModelId); // Cached miss before a model dependency arrives.
	Streamer->SceneActors.FindOrAdd(OutdoorWord);
	Streamer->PendingDungeonMapStart = CellId;
	Streamer->RefreshDatRoomPortalOverlay();
	TestTrue(TEXT("steady Portal data keeps the room resident"), Streamer->EnvCellActors.Contains(CellId));
	TestTrue(TEXT("steady Portal data keeps the outdoor placements resident"), Streamer->SceneActors.Contains(OutdoorWord));
	TestEqual(TEXT("steady Portal data keeps the map revision"), Streamer->GetDatRoomGeometryRevision(), InitialRevision);

	const uint32 Environment[] = {EnvironmentId, 0};
	if (!TestTrue(TEXT("the missing Portal record arrives"), AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal,
		EnvironmentId, 1, false, reinterpret_cast<const uint8*>(Environment), sizeof(Environment))))
	{
		return false;
	}
	Streamer->RefreshDatRoomPortalOverlay();
	TestFalse(TEXT("the environment can be decoded again"), Streamer->DatRoomEnvironments.Contains(EnvironmentId));
	TestFalse(TEXT("the room can be built again"), Streamer->DatRooms.Contains(CellId));
	TestFalse(TEXT("the realized room is retired"), Streamer->EnvCellActors.Contains(CellId));
	TestFalse(TEXT("outdoor meshes can be resolved again"), Streamer->DatOutdoorMeshes.Contains(ModelId));
	TestFalse(TEXT("outdoor placements with an affected model are retired"), Streamer->SceneActors.Contains(OutdoorWord));
	TestEqual(TEXT("the map retries its pending snapshot"), Streamer->PendingDungeonMapStart, 0u);
	TestEqual(TEXT("built map geometry expires"), Streamer->GetDatRoomGeometryRevision(), InitialRevision + 1);

	const uint64 PortalRevision = Streamer->GetDatRoomGeometryRevision();
	Streamer->EnvCellsByCell.Add(CellId); // The installed placement is at the origin.
	const uint32 Placement[] = {CellId, 0, CellId, 0, 0x0297, 0x40400000, 0, 0, 0x3F800000, 0, 0, 0};
	if (!TestTrue(TEXT("a replacement Cell record arrives"), AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Cell,
		CellId, 1, false, reinterpret_cast<const uint8*>(Placement), sizeof(Placement))))
	{
		return false;
	}
	Streamer->ApplyWorldDatEnvCell(CellId);
	TestEqual(TEXT("the room moves to its updated origin"), Streamer->EnvCellsByCell.FindChecked(CellId).AcPos,
		FVector(3.0, 0.0, 0.0));
	TestEqual(TEXT("Cell replacement expires the old map"), Streamer->GetDatRoomGeometryRevision(), PortalRevision + 1);
	return true;
}

#endif
