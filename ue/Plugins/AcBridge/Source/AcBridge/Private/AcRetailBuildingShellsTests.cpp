#include "AcRetailBuildingShells.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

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
	return true;
}

#endif
