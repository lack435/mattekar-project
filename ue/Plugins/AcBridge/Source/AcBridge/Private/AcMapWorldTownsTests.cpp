#include "AcMapWorldTowns.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatOverlay.h"
#include "AcMapCoordinates.h"
#include "AcMapPoi.h"
#include "AcWorldSet.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

// #9812: a map made from the player's own DATs names the towns retail names, where that world has them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWorldTownsTest, "Mattekar.Map.Poi.TownsInWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWorldTownsTest::RunTest(const FString& Parameters)
{
	if (AcCore::IsDatOverlayActive())
	{
		// A native DAT opens through the live server's overlay, whose records would replace the fixture's.
		AddWarning(TEXT("A native session's DAT overlay is active: the town check is skipped"));
		return true;
	}
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	std::map<uint32_t, std::vector<uint8_t>> Records;
	// Buildings in a row northward from a spot, Offset metres east of it.
	const auto Build = [&Records](const FAcMapPoiRecord& Town, double Offset, int32 Count)
	{
		FVector Spot;
		AcMapCoordinates::ToWorldMeters(Town.EastWest, Town.NorthSouth, 0.0, Spot);
		const double East = Spot.X + Offset;
		const uint32 BlockX = static_cast<uint32>(East / 192.0);
		const uint32 BlockY = static_cast<uint32>(Spot.Y / 192.0);
		const uint32 Id = BlockX << 24 | BlockY << 16 | 0xFFFE;
		const auto Word = [](double Value) { return FMath::AsUInt(static_cast<float>(Value)); };
		std::vector<uint8_t>& Info = Records[Id];
		AcCoreTest::AppendWords(Info, {Id, 0, 0, static_cast<uint32>(Count)});
		for (int32 Index = 0; Index < Count; ++Index)
		{
			AcCoreTest::AppendWords(Info, {0x02000001, Word(East - BlockX * 192.0), Word(Spot.Y - BlockY * 192.0 + Index),
				0, Word(1.0), 0, 0, 0, 0, 0});
		}
	};
	TArray<FAcMapPoiRecord> Towns;
	const auto Add = [&Towns](const TCHAR* Name, const TCHAR* Category, double EastWest, double NorthSouth)
	{
		FAcMapPoiRecord& Town = Towns.AddDefaulted_GetRef();
		Town.Name = Name;
		Town.Category = Category;
		Town.EastWest = EastWest;
		Town.NorthSouth = NorthSouth;
		return Town;
	};
	Build(Add(TEXT("Town"), TEXT("city"), 10.0, 10.0), 0.0, 2);
	Build(Add(TEXT("Off its label"), TEXT("outpost"), 20.0, 20.0), 500.0, 2);
	Build(Add(TEXT("Neighbour"), TEXT("city"), 30.0, 30.0), 900.0, 5);
	Build(Add(TEXT("Lone cottage"), TEXT("city"), 40.0, 40.0), 0.0, 1);
	Build(Add(TEXT("Island"), TEXT("landmark"), 50.0, 50.0), 0.0, 1);
	Add(TEXT("Empty land"), TEXT("city"), 60.0, 60.0);
	if (!TestTrue(TEXT("write the world's cell DAT"), IFileManager::Get().MakeDirectory(*Root, true) &&
		AcCoreTest::WriteMovementDat(*(Root / TEXT("client_cell_1.dat")), Records)))
	{
		return false;
	}
	FString Names;
	for (const FAcMapPoiRecord& Town : AcFindTownsInWorld(Root, Towns))
	{
		Names += Town.Name + TEXT(";");
	}
	TestEqual(TEXT("only the places with a settlement at their spot stay"), Names, FString(TEXT("Town;Off its label;Island;")));
	TestTrue(TEXT("a world that cannot be read names none"), AcFindTownsInWorld(Root / TEXT("Missing"), Towns).IsEmpty());

	const TArray<FAcMapPoiRecord> Labels = FAcMapPoiStore::ReadRetailLabels();
	TestTrue(TEXT("retail's labels hold its towns"),
		Labels.ContainsByPredicate([](const FAcMapPoiRecord& Label) { return Label.Id == TEXT("ac:city:holtburg"); }));
	TestFalse(TEXT("and none of the catalog's other places"), Labels.ContainsByPredicate([](const FAcMapPoiRecord& Label)
		{ return Label.Category == TEXT("region") || Label.Category == TEXT("portal_hub"); }));

	FAcMapPoiSource Source;
	Source.bUseRetailCatalog = false;
	Source.bRetailTownsInWorld = true;
	Source.Towns = Labels;
	FAcMapPoiStore Store;
	FString Diagnostic;
	TestTrue(TEXT("the map loads with them"), Store.Load(Diagnostic, Source));
	TestTrue(TEXT("and shows them"), Store.GetEffectiveRecords().ContainsByPredicate(
		[](const FAcMapPoiRecord& Record) { return Record.Id == TEXT("ac:city:holtburg"); }));
	return true;
}

// Two folders with the same iterations can hold other land, so the map must hear of the change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapWorldFolderChangeTest, "Mattekar.Map.WorldFolderChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapWorldFolderChangeTest::RunTest(const FString& Parameters)
{
	const FString Before = AcWorldSet::GetDatDirectory();
	int32 Changes = 0;
	const FDelegateHandle Handle = AcWorldSet::OnSourceChanged().AddLambda([&Changes] { ++Changes; });
	ON_SCOPE_EXIT
	{
		AcWorldSet::OnSourceChanged().Remove(Handle);
		AcWorldSet::RefreshSource(Before);
	};
	// Neither folder exists, so both read as the same unknown source.
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	AcWorldSet::RefreshSource(Root / TEXT("First"));
	const FString Source = AcWorldSet::GetSourceIdentity();
	Changes = 0;
	AcWorldSet::RefreshSource(Root / TEXT("Second"));
	TestEqual(TEXT("both folders read as the same source"), AcWorldSet::GetSourceIdentity(), Source);
	TestEqual(TEXT("another folder is announced"), Changes, 1);
	AcWorldSet::RefreshSource(Root / TEXT("Second"));
	TestEqual(TEXT("the same folder again is not"), Changes, 1);
	return true;
}

#endif
