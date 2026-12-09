#include "AcOriginalViewDatSource.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcOriginalViewEntities.h"
#include "AcOriginalViewEntitiesNative.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewDatSourceTest, "Mattekar.OriginalView.DatSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewDatSourceTest::RunTest(const FString&)
{
	using namespace AcOriginalView;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	const FString Retail = Root / TEXT("Retail");
	const FString Native = Root / TEXT("Native");
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
	if (!TestTrue(TEXT("create fixture directories"), Files.MakeDirectory(*Retail, true) &&
		Files.MakeDirectory(*Native, true)))
	{
		return false;
	}

	constexpr uint32 SetupId = 0x02000001;
	constexpr uint32 RetailMesh = 0x01000001;
	constexpr uint32 NativeMesh = 0x01000002;
	constexpr uint32 OverlayMesh = 0x01000003;
	const auto MakeSetup = [SetupId](uint32 Mesh)
	{
		std::vector<uint8> Bytes;
		AcCoreTest::AppendWords(Bytes, {SetupId, 0, 1, Mesh});
		Bytes.resize(Bytes.size() + 23 * sizeof(uint32));
		return Bytes;
	};
	if (!TestTrue(TEXT("write both versions of the same Setup"),
		AcCoreTest::WriteMovementDat(*(Retail / TEXT("client_portal.dat")), {{SetupId, MakeSetup(RetailMesh)}}) &&
		AcCoreTest::WriteMovementDat(*(Native / TEXT("client_portal.dat")), {{SetupId, MakeSetup(NativeMesh)}})))
	{
		return false;
	}

	const FDatSource RetailSource = FDatSource::Select(false, &Native, Retail);
	const FDatSource NativeSource = FDatSource::Select(true, &Native, Retail);
	TestEqual(TEXT("retail uses its installed directory"), RetailSource.Directory, Retail);
	TestEqual(TEXT("native uses the session directory"), NativeSource.Directory, Native);
	TestTrue(TEXT("an idle native backend has no DAT source"),
		FDatSource::Select(true, nullptr, Retail).Directory.IsEmpty());

	if (!TestFalse(TEXT("run the fixture with no native session overlay active"), AcCore::IsDatOverlayActive()))
	{
		return false;
	}
	ON_SCOPE_EXIT { AcCore::DeactivateDatOverlay(); };
	const std::filesystem::path OverlayRoot(*(Root / TEXT("Overlay")));
	const std::filesystem::path NativeDirectory(*Native);
	if (!TestTrue(TEXT("activate the first server overlay"), AcCore::ActivateDatOverlay(OverlayRoot, "first", NativeDirectory)))
	{
		return false;
	}
	const std::vector<uint8> Patch = MakeSetup(OverlayMesh);
	if (!TestTrue(TEXT("write patched Setup"), AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Portal,
		SetupId, 10, false, Patch.data(), Patch.size())))
	{
		return false;
	}

	const TUniquePtr<AcBridgeFrame> World = MakeUnique<AcBridgeFrame>();
	World->header.object_count = 1;
	World->objects[0].object_id = 1;
	World->objects[0].cell_id = 0xa9b40001;
	World->objects[0].setup_id = SetupId;
	World->objects[0].flags = AC_OBJ_VISIBLE;
	World->objects[0].rotation = {1.0f, 0.0f, 0.0f, 0.0f};
	World->objects[0].scale = 1.0f;
	FAcNativeOriginalViewFrame NativeFrame;
	const TUniquePtr<AcOriginalViewEntityFrame> Draws = MakeUnique<AcOriginalViewEntityFrame>();
	const auto ReadMesh = [&](FNativeEntityParts& Parts)
	{
		AcOriginalViewActorRoomFrame Rooms{};
		Parts.Build(*World, NativeFrame, *Draws, Rooms);
		return Draws->part_count == 1 ? Draws->parts[0].applied_gfx_id : 0u;
	};

	FNativeEntityParts RetailParts(RetailSource);
	TestEqual(TEXT("retail ignores the active native overlay"), ReadMesh(RetailParts), RetailMesh);
	FEntities Entities;
	Entities.RefreshNativeDatSource(NativeSource);
	TestEqual(TEXT("native renders the active overlay's Setup"), ReadMesh(*Entities.NativeParts), OverlayMesh);

	FDatSourceTracker Tracker;
	Tracker.Refresh(NativeSource);
	const uint8 CellPatch[]{1};
	TestTrue(TEXT("store a cell from the same server"), AcCore::StoreDatOverlayRecord(
		AcCore::EDatOverlayFile::Cell, 0xa9b40100u, 10, false, CellPatch, sizeof(CellPatch)));
	TestFalse(TEXT("a streamed cell does not reopen the scene's DATs"), Tracker.Refresh(NativeSource));

	if (!TestTrue(TEXT("activate a different overlay on the same directory"),
		AcCore::ActivateDatOverlay(OverlayRoot, "second", NativeDirectory)))
	{
		return false;
	}
	Entities.RefreshNativeDatSource(NativeSource);
	TestEqual(TEXT("overlay reset discards the previously decoded Setup"), ReadMesh(*Entities.NativeParts), NativeMesh);
	Entities.RefreshNativeDatSource(FDatSource::Select(true, &Retail, Retail));
	TestEqual(TEXT("switching a native directory discards the previously decoded Setup"),
		ReadMesh(*Entities.NativeParts), RetailMesh);
	return true;
}
#endif
