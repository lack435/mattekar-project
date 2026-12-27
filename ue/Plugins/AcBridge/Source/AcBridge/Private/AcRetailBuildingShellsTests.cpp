#include "AcRetailBuildingShells.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcDatOverlay.h"
#include "../../AcClientCoreTests/DatTestFile.h"
#include "AcDatRoomSurface.h"
#include "AcWorldSet.h"
#include "AcWorldStreamer.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <filesystem>
#include <vector>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailBuildingShellsTest,
	"Mattekar.Rendering.RetailBuildingShells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailBuildingShellsTest::RunTest(const FString&)
{
	constexpr uint32 ModelId = 0x01000C17;
	const TArray<uint8> Retail = {0x17, 0x0C, 0x00, 0x01, 1, 2, 3, 4, 5, 6};
	TArray<uint8> Modified = Retail;
	Modified.Last() = 7;
	const TMap<uint32, FString> Expected = {{ModelId, AcRetailBuildingShells::RecordDigest(Retail)}};
	const auto Reads = [](const TArray<uint8>& Record)
	{
		return [&Record](TArray<uint8>& OutRecord) { OutRecord = Record; return true; };
	};
	const auto Unreadable = [](TArray<uint8>&) { return false; };

	TestTrue(TEXT("The retail world dresses the shell it was fitted to"),
		AcRetailBuildingShells::ShouldDress(true, ModelId, Reads(Retail), Expected));
	TestTrue(TEXT("The retail world does not read the record"),
		AcRetailBuildingShells::ShouldDress(true, ModelId, Unreadable, Expected));
	TestTrue(TEXT("A custom world with the retail shell is dressed"),
		AcRetailBuildingShells::ShouldDress(false, ModelId, Reads(Retail), Expected));
	TestFalse(TEXT("A custom world that changed the shell keeps its own"),
		AcRetailBuildingShells::ShouldDress(false, ModelId, Reads(Modified), Expected));
	TestFalse(TEXT("A custom world whose shell cannot be read keeps it"),
		AcRetailBuildingShells::ShouldDress(false, ModelId, Unreadable, Expected));
	TestFalse(TEXT("A custom world's model with no recorded retail shell keeps it"),
		AcRetailBuildingShells::ShouldDress(false, 0x01000C18, Reads(Retail), Expected));

	// A room is checked by the Environment record its shape is built from (#7845).
	constexpr uint32 TavernRoom = 0x034E0012;
	TestEqual(TEXT("A room shape maps to its Environment record"),
		AcRetailBuildingShells::RoomEnvironment(TavernRoom), 0x0D00034Eu);
	const TMap<uint32, FString> Rooms = {{AcRetailBuildingShells::RoomEnvironment(TavernRoom), AcRetailBuildingShells::RecordDigest(Retail)}};
	TestTrue(TEXT("A custom world's room with the retail Environment is dressed"),
		AcRetailBuildingShells::ShouldDress(false, AcRetailBuildingShells::RoomEnvironment(TavernRoom), Reads(Retail), Rooms));
	TestFalse(TEXT("A custom world's room whose Environment changed keeps its own"),
		AcRetailBuildingShells::ShouldDress(false, AcRetailBuildingShells::RoomEnvironment(TavernRoom), Reads(Modified), Rooms));

	TArray<uint8> Renumbered = Retail;
	Renumbered[0] = 0x18;
	TestEqual(TEXT("The digest leaves out the record's id"),
		AcRetailBuildingShells::RecordDigest(Renumbered), AcRetailBuildingShells::RecordDigest(Retail));
	TestTrue(TEXT("A record holding only its id has no digest"),
		AcRetailBuildingShells::RecordDigest(TArray<uint8>{1, 2, 3, 4}).IsEmpty());

	// Through a world's portal DAT, as the streamer asks it (#9984).
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	const FString SameServer = Root / TEXT("Same");
	const FString ChangedServer = Root / TEXT("Changed");
	IFileManager& Files = IFileManager::Get();
	ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
	const std::vector<uint8> RetailRecord(Retail.GetData(), Retail.GetData() + Retail.Num());
	const std::vector<uint8> ModifiedRecord(Modified.GetData(), Modified.GetData() + Modified.Num());
	if (!TestFalse(TEXT("run with no server DAT overlay active"), AcCore::IsDatOverlayActive()) ||
		!TestTrue(TEXT("create the fixture directories"),
			Files.MakeDirectory(*SameServer, true) && Files.MakeDirectory(*ChangedServer, true)) ||
		!TestTrue(TEXT("write the fixture portal DATs"),
			AcCoreTest::WriteMovementDat(*(SameServer / TEXT("client_portal.dat")), {{ModelId, RetailRecord}}) &&
			AcCoreTest::WriteMovementDat(*(ChangedServer / TEXT("client_portal.dat")), {{ModelId, ModifiedRecord}})))
	{
		return false;
	}
	AcRetailBuildingShells::FRecordChecks Checks;
	TestFalse(TEXT("With no DAT folder known the shell is not dressed"), Checks.CanDress(FString(), ModelId, Expected));
	TestTrue(TEXT("That answer is not kept once the folder is known"), Checks.CanDress(SameServer, ModelId, Expected));
	TestFalse(TEXT("Another server that changed the shell gets its own answer"), Checks.CanDress(ChangedServer, ModelId, Expected));
	TestTrue(TEXT("And so does the first server again"), Checks.CanDress(SameServer, ModelId, Expected));
	ON_SCOPE_EXIT { AcCore::DeactivateDatOverlay(); };
	if (TestTrue(TEXT("activate a server overlay over the fixture"), AcCore::ActivateDatOverlay(
		std::filesystem::path(*(Root / TEXT("Overlay"))), "shells-fixture", std::filesystem::path(*SameServer))))
	{
		TestTrue(TEXT("The unpatched shell is still dressed"), Checks.CanDress(SameServer, ModelId, Expected));
		TestTrue(TEXT("the server patches the shell"), AcCore::StoreDatOverlayRecord(
			AcCore::EDatOverlayFile::Portal, ModelId, 1, false, ModifiedRecord.data(), ModifiedRecord.size()));
		TestFalse(TEXT("The patched shell keeps the server's own"), Checks.CanDress(SameServer, ModelId, Expected));
		AcCore::DeactivateDatOverlay();
	}

	// The streamer itself, on a custom world with nobody in world: the character list and the creator.
	constexpr uint32 Smith = 0x01000C1E;
	std::vector<uint8> Installed;
	if (AcDatRoom::ReadPortalRecord(std::filesystem::path(*(AcWorldSet::GetDatDirectory() / TEXT("client_portal.dat"))), Smith, Installed) &&
		AcRetailBuildingShells::RecordDigest(MakeArrayView(Installed.data(), static_cast<int32>(Installed.size()))) ==
			AcRetailBuildingShells::RetailDigests()[Smith])
	{
		const AcWorldSet::FScopedRetailWorldForTest CustomWorld(false);
		TestTrue(TEXT("A custom world's retail smith is dressed before anyone enters the world"),
			NewObject<UAcWorldStreamer>()->CanDressSharedBuilding(Smith));
	}
	else
	{
		AddInfo(TEXT("no installed DATs with the retail smith: the streamer's own check was not run"));
	}
	return true;
}

#endif
