#include "AcDatStaticModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatOverlay.h"
#include "AcRuntimeStaticMesh.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"

#include <initializer_list>

template<typename FieldType>
static void WriteFields(FArchive& Writer, std::initializer_list<FieldType> Values)
{
	for (FieldType Value : Values)
	{
		Writer << Value;
	}
}

static TArray<uint8> MakeStaticGfxRecord(uint32 Id, uint32 Surface)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	WriteFields<uint32>(Writer, {Id, 2});
	WriteFields<uint8>(Writer, {1}); // Packed surface count.
	WriteFields<uint32>(Writer, {Surface, 1, 3}); // Position/normal/UV format, three vertices.
	WriteFields<uint16>(Writer, {0, 1});
	WriteFields<float>(Writer, {0, 0, 0, 0, 0, 1, 0, 0});
	WriteFields<uint16>(Writer, {1, 1});
	WriteFields<float>(Writer, {1, 0, 0, 0, 0, 1, 1, 0});
	WriteFields<uint16>(Writer, {2, 1});
	WriteFields<float>(Writer, {0, 1, 0, 0, 0, 1, 0, 1});
	WriteFields<float>(Writer, {0, 0, 0}); // Sort centre.
	WriteFields<uint8>(Writer, {1}); // Packed drawing polygon count.
	WriteFields<uint16>(Writer, {7});
	WriteFields<uint8>(Writer, {3, 0}); // Three corners, textured face.
	WriteFields<uint32>(Writer, {0}); // Front face only.
	WriteFields<uint16>(Writer, {0, 0, 0, 1, 2}); // Surface slots and vertices.
	WriteFields<uint8>(Writer, {0, 0, 0}); // Each vertex uses its first UV.
	WriteFields<uint32>(Writer, {0x4C454146, 0}); // Drawing BSP leaf.
	return Bytes;
}

static TArray<uint8> MakeStaticSetupRecord(uint32 Id, uint32 GfxId)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	WriteFields<uint32>(Writer, {Id, 2, 2, GfxId, GfxId}); // Two parts with per-axis scales.
	WriteFields<float>(Writer, {1, 1, 1, 2, 1, 1});
	WriteFields<uint32>(Writer, {0, 0, 1, 0}); // No locations, one default placement.
	WriteFields<float>(Writer, {2, 4, 7, 1, 0, 0, 0, 6, 8, 10, 1, 0, 0, 0});
	WriteFields<uint32>(Writer, {0, 0, 0}); // No hooks, cylinders, or spheres.
	WriteFields<float>(Writer, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}); // Bounds.
	WriteFields<uint32>(Writer, {0, 0, 0, 0, 0, 0}); // No lights or default asset IDs.
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatStaticModelGeometryTest, "AcBridge.Native.DatStaticModel.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatStaticModelGeometryTest::RunTest(const FString&)
{
	if (!TestFalse(TEXT("the test has exclusive use of the overlay"), AcCore::IsDatOverlayActive()))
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
	if (!TestTrue(TEXT("activate the test world"), AcCore::ActivateDatOverlay(
		std::filesystem::path(*(Root / TEXT("Overlay"))), "static-fixture", std::filesystem::path(*Root))))
	{
		return false;
	}
	const std::filesystem::path Portal(*(Root / TEXT("client_portal.dat")));
	constexpr uint32 SetupId = 0x020F7570;
	constexpr uint32 GfxId = 0x010F7570;
	constexpr uint32 Surface = 0x080F7570;
	const TArray<uint8> Gfx = MakeStaticGfxRecord(GfxId, Surface);
	const TArray<uint8> Setup = MakeStaticSetupRecord(SetupId, GfxId);
	if (!TestTrue(TEXT("store both model records in the Portal overlay"),
		AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal, GfxId, 1, false, Gfx.GetData(), Gfx.Num()) &&
		AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal, SetupId, 1, false, Setup.GetData(), Setup.Num())))
	{
		return false;
	}
	FAcRuntimeStaticMeshData Mesh;
	TestTrue(TEXT("a GfxObj can be used directly"), AcDatStaticModel::ReadGeometry(Portal, GfxId, Mesh));
	TestEqual(TEXT("the direct model has one triangle"), Mesh.Indices.Num(), 3);
	if (!TestTrue(TEXT("resolve the two-part Setup"), AcDatStaticModel::ReadGeometry(Portal, SetupId, Mesh)) ||
		!TestEqual(TEXT("two triangles"), Mesh.Indices.Num(), 6) ||
		!TestEqual(TEXT("two parts"), Mesh.Vertices.Num(), 6) ||
		!TestEqual(TEXT("the parts share a material slot"), Mesh.Sections.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("native surface ID"), Mesh.Sections[0].SurfaceId, Surface);
	TestEqual(TEXT("default placement and AC-to-UE axes"), Mesh.Vertices[0].Position, FVector3f(200, -400, 700));
	TestEqual(TEXT("second part has a translated, scaled vertex"), Mesh.Vertices[4].Position, FVector3f(800, -800, 1000));
	TestEqual(TEXT("the texture coordinate survives part assembly"), Mesh.Vertices[5].Uv, FVector2f(0, 1));
	TestEqual(TEXT("the vertex normal remains upright"), Mesh.Vertices[5].Normal, FVector3f(0, 0, 1));
	return true;
}

#endif
