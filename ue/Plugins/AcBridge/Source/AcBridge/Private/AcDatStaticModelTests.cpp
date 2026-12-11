#include "AcDatStaticModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcShadowState.h"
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

static TArray<uint8> MakeStaticGfxRecord(uint32 Id, uint32 Surface, float Width = 1.0f)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	WriteFields<uint32>(Writer, {Id, 2});
	WriteFields<uint8>(Writer, {1}); // Packed surface count.
	WriteFields<uint32>(Writer, {Surface, 1, 3}); // Position/normal/UV format, three vertices.
	WriteFields<uint16>(Writer, {0, 1});
	WriteFields<float>(Writer, {0, 0, 0, 0, 0, 1, 0, 0});
	WriteFields<uint16>(Writer, {1, 1});
	WriteFields<float>(Writer, {Width, 0, 0, 0, 0, 1, 1, 0});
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

static TArray<uint8> MakeStaticSetupRecord(uint32 Id, uint32 GfxId, uint32 Placement = 0, uint32 PartCount = 2)
{
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	WriteFields<uint32>(Writer, {Id, 2, PartCount, GfxId}); // Parts with per-axis scales.
	if (PartCount == 2)
	{
		WriteFields<uint32>(Writer, {GfxId});
	}
	WriteFields<float>(Writer, {1, 1, 1});
	if (PartCount == 2)
	{
		WriteFields<float>(Writer, {2, 1, 1});
	}
	WriteFields<uint32>(Writer, {0, 0, 1, Placement}); // No locations, one placement.
	WriteFields<float>(Writer, {2, 4, 7, 1, 0, 0, 0});
	if (PartCount == 2)
	{
		WriteFields<float>(Writer, {6, 8, 10, 1, 0, 0, 0});
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDatStaticItemPartSwapTest, "AcBridge.Native.DatStaticModel.ItemPartSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDatStaticItemPartSwapTest::RunTest(const FString&)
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
		std::filesystem::path(*(Root / TEXT("Overlay"))), "static-item-fixture", std::filesystem::path(*Root))))
	{
		return false;
	}
	const std::filesystem::path Portal(*(Root / TEXT("client_portal.dat")));
	constexpr uint32 SetupId = 0x020017FB;
	constexpr uint32 ClawGfx = 0x01001A7F;
	constexpr uint32 CustomGfx = 0x01001A80;
	constexpr uint32 Resting = 0x65;
	constexpr uint32 Surface = 0x080F7570;
	const TArray<uint8> Setup = MakeStaticSetupRecord(SetupId, ClawGfx, Resting, 1);
	const TArray<uint8> CustomModel = MakeStaticGfxRecord(CustomGfx, Surface, 3.0f);
	if (!TestTrue(TEXT("store the Setup and changed GfxObj in the overlay"),
		AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal, SetupId, 1, false, Setup.GetData(), Setup.Num()) &&
		AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal, CustomGfx, 1, false,
			CustomModel.GetData(), CustomModel.Num())))
	{
		return false;
	}

	// Conquest Spectral Claw CreateObject (stock WCID 70726), with fixture object and container IDs.
	// The custom copy changes just its packed GfxObj ID for part 0.
	uint8 CreateObject[] = {
		0x45, 0xF7, 0x00, 0x00, 0x01, 0x00, 0x00, 0x80, 0x11, 0x00, 0x02, 0x01,
		0x00, 0x56, 0x0C, 0x0C, 0x19, 0x00, 0x18, 0x0E, 0x0C, 0x19, 0x00, 0x7F,
		0x1A, 0x00, 0x00, 0x00, 0x01, 0x18, 0x06, 0x00, 0x14, 0x0C, 0x00, 0x00,
		0x65, 0x00, 0x00, 0x00, 0x14, 0x00, 0x00, 0x20, 0x2B, 0x00, 0x00, 0x34,
		0xFB, 0x17, 0x00, 0x02, 0x33, 0x33, 0x33, 0x3F, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x90, 0x42, 0x21, 0x10, 0x0D, 0x00, 0x53, 0x70,
		0x65, 0x63, 0x74, 0x72, 0x61, 0x6C, 0x20, 0x43, 0x6C, 0x61, 0x77, 0x00,
		0x01, 0x80, 0x46, 0x14, 0xB0, 0x26, 0x01, 0x00, 0x00, 0x00, 0x12, 0x00,
		0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
		0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x50, 0x00, 0x00, 0x10,
		0x00, 0x96, 0x00, 0x02, 0x00, 0xFC, 0x65, 0x00,
	};
	constexpr int32 PackedPartIdOffset = 23;
	for (const uint32 ExpectedGfx : {ClawGfx, CustomGfx})
	{
		CreateObject[PackedPartIdOffset] = static_cast<uint8>(ExpectedGfx);
		AcCore::FShadowState World;
		AcCore::FInboundMessage Message;
		if (!TestTrue(TEXT("decode and apply CreateObject"),
			World.Consume(CreateObject, sizeof(CreateObject), Message) == AcCore::EInboundDecode::Decoded))
		{
			return false;
		}
		const auto Item = World.GetObjects().find(0x80000001);
		if (!TestTrue(TEXT("CreateObject published the item"), Item != World.GetObjects().end()))
		{
			return false;
		}
		const AcCore::FCreateObject& Object = Item->second.Description;
		TestEqual(TEXT("the fixture retains its Setup"), Object.Physics.SetupId, SetupId);
		TestEqual(TEXT("the fixture retains its resting placement"), Object.Physics.AnimationFrameId, Resting);
		const std::vector<AcCore::FAnimationPartChange>& Parts = Object.Appearance.AnimationPartChanges;
		if (!TestEqual(TEXT("the fixture has one part assignment"), Parts.size(), size_t{1}))
		{
			return false;
		}
		TestEqual(TEXT("the decoded assignment targets part zero"), Parts[0].PartIndex, uint8{0});
		TestEqual(TEXT("the decoded part GfxObj"), Parts[0].PartId, ExpectedGfx);
		const uint32 Part = Parts[0].PartId;
		bool bSwapped = false;
		FAcRuntimeStaticMeshData Mesh;
		const bool bBuilt = AcDatStaticModel::ReadSwappedGeometry(Portal, Object.Physics.SetupId,
			Object.Physics.AnimationFrameId, MakeArrayView(&Part, 1), bSwapped, Mesh);
		if (ExpectedGfx == ClawGfx)
		{
			TestFalse(TEXT("a stock claw retains its normal presentation path"), bSwapped);
			TestFalse(TEXT("a no-op part assignment needs no DAT mesh"), bBuilt);
		}
		else if (TestTrue(TEXT("a changed part blocks the stock replacement"), bSwapped) &&
			TestTrue(TEXT("build the server's changed geometry"), bBuilt) &&
			TestEqual(TEXT("the changed model has one triangle"), Mesh.Vertices.Num(), 3))
		{
			TestEqual(TEXT("the server part's width and resting pose reach the mesh"),
				Mesh.Vertices[1].Position, FVector3f(500, -400, 700));
			bSwapped = false;
			TestFalse(TEXT("a missing Setup cannot build the swapped mesh"),
				AcDatStaticModel::ReadSwappedGeometry(Portal, SetupId + 1, Resting,
					MakeArrayView(&Part, 1), bSwapped, Mesh));
			TestTrue(TEXT("a published swap still blocks the authored replacement when the Setup is missing"), bSwapped);
		}
	}
	return true;
}

#endif
