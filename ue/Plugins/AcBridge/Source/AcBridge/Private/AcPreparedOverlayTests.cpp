#include "AcPreparedOverlay.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeArtifactBinary.h"
#include "AcCore/AcDatOverlay.h"
#include "AcWorldSet.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"
#include "../../AcClientCoreTests/DatTestFile.h"

using AcCore::EDatOverlayFile;

static bool StoreRecord(EDatOverlayFile File, uint32 Id, TConstArrayView<uint8> Bytes)
{
	return AcCore::StoreDatOverlayRecord(File, Id, 1, false, Bytes.GetData(), Bytes.Num());
}

// The list Setup writes beside a slot: (id, content) per DAT, without content for a deleted record.
static TArray<uint8> MakePreparedRecords(TConstArrayView<TMap<uint32, TArray<uint8>>> Files)
{
	TArray<uint8> Out;
	FMemoryWriter Writer(Out);
	uint32 Magic = 0x504F4B4D;
	uint32 Version = 1;
	Writer << Magic << Version;
	for (const TMap<uint32, TArray<uint8>>& File : Files)
	{
		uint32 Count = File.Num();
		Writer << Count;
		for (const TPair<uint32, TArray<uint8>>& Record : File)
		{
			uint32 Id = Record.Key;
			FAcBiomeDigest Digest{};
			if (!Record.Value.IsEmpty())
			{
				Digest = AcBiomeDressingArtifactPrivate::HashBytes(Record.Value.GetData(), Record.Value.Num());
			}
			Writer << Id;
			Writer.Serialize(Digest.Bytes.GetData(), 32);
		}
	}
	return Out;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreparedOverlayTest, "AcBridge.Native.PreparedOverlay.Records",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreparedOverlayTest::RunTest(const FString& Parameters)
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
		std::filesystem::path(*(Root / TEXT("Overlay"))), "prepared-fixture", std::filesystem::path(*Root))))
	{
		return false;
	}
	constexpr uint32 Town = 0xB268;
	constexpr uint32 Emptied = 0xB367;
	constexpr uint32 Untouched = 0xA9B4;
	constexpr uint32 TownLand = 0xB268FFFF;
	constexpr uint32 TownRoom = 0xB2680100;
	constexpr uint32 EmptiedInfo = 0xB367FFFE;
	constexpr uint32 Model = 0x01000001;
	const TArray<uint8> Land{1, 2, 3};
	const uint32 RoomWords[] = {TownRoom, 0, TownRoom, 0, 0x0297, 0x40400000, 0, 0, 0x3F800000, 0, 0, 0};
	const TArray<uint8> Room(reinterpret_cast<const uint8*>(RoomWords), sizeof(RoomWords));
	const TArray<uint8> Mesh{7, 8};
	const auto StorePrepared = [&]
	{
		return StoreRecord(EDatOverlayFile::Cell, TownLand, Land) && StoreRecord(EDatOverlayFile::Cell, TownRoom, Room) &&
			AcCore::PurgeDatOverlayRecord(EDatOverlayFile::Cell, EmptiedInfo, 1) &&
			StoreRecord(EDatOverlayFile::Portal, Model, Mesh);
	};
	TMap<uint32, TArray<uint8>> Files[3];
	Files[0].Add(Model, Mesh);
	Files[1].Add(TownRoom, Room);
	Files[1].Add(TownLand, Land);
	Files[1].Add(EmptiedInfo, {});
	if (!TestTrue(TEXT("write the fixture"), StorePrepared() &&
		FFileHelper::SaveArrayToFile(MakePreparedRecords(Files), *(Root / TEXT("overlay-records-v1.bin")))))
	{
		return false;
	}

	FAcPreparedOverlay Prepared;
	TestTrue(TEXT("a block the server never touched stands"), Prepared.IsLandblockPrepared(Untouched));
	TestFalse(TEXT("without a list a patched block draws from the DATs"), Prepared.IsLandblockPrepared(Town));
	TestFalse(TEXT("a slot without a list"), Prepared.Load(Root / TEXT("Missing")));
	TestTrue(TEXT("read the slot's list"), Prepared.Load(Root));
	TestTrue(TEXT("a patched block the slot was prepared from"), Prepared.IsLandblockPrepared(Town));
	TestTrue(TEXT("a record deleted before the slot was prepared"), Prepared.IsLandblockPrepared(Emptied));
	TestTrue(TEXT("its rooms too"), Prepared.IsCellRecordPrepared(TownRoom));
	TestTrue(TEXT("the slot serves the session"), Prepared.IsUsableWithLaterRecords(Root));

	// A prepared room keeps the slot's; a changed one is read from the overlay.
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	Streamer->LoadPreparedOverlay(Root, Root);
	Streamer->State().EnvCellsByCell.Add(TownRoom); // the slot's placement, at the origin
	Streamer->ApplyWorldDatEnvCell(TownRoom);
	TestFalse(TEXT("a prepared room is not overridden"), Streamer->State().OverriddenEnvCells.Contains(TownRoom));

	TestTrue(TEXT("the server sends the same land again"), StoreRecord(EDatOverlayFile::Cell, TownLand, Land));
	TestTrue(TEXT("the same content stands"), Prepared.IsLandblockPrepared(Town));
	TArray<uint8> MovedRoom = Room;
	MovedRoom[22] = 0x80; // 3 m east to 4 m
	TestTrue(TEXT("a room changes"), StoreRecord(EDatOverlayFile::Cell, TownRoom, MovedRoom));
	TestFalse(TEXT("its block, whose floors the slot cut for it, draws from the DATs"), Prepared.IsLandblockPrepared(Town));
	Streamer->ApplyWorldDatEnvCell(TownRoom);
	TestTrue(TEXT("the changed room is overridden"), Streamer->State().OverriddenEnvCells.Contains(TownRoom));
	TestTrue(TEXT("the server restores it"), StorePrepared());
	TestTrue(TEXT("the block stands again"), Prepared.IsLandblockPrepared(Town));
	Streamer->ApplyWorldDatEnvCell(TownRoom);
	TestEqual(TEXT("a room overridden meanwhile follows the overlay"),
		Streamer->State().EnvCellsByCell.FindChecked(TownRoom).AcPos, FVector(3.0, 0.0, 0.0));

	const TArray<uint8> LaterLand{1, 2, 4};
	TestTrue(TEXT("later land changes"), StoreRecord(EDatOverlayFile::Cell, TownLand, LaterLand) &&
		StoreRecord(EDatOverlayFile::Cell, EmptiedInfo, LaterLand) &&
		AcCore::PurgeDatOverlayRecord(EDatOverlayFile::Cell, (Untouched << 16) | 0xFFFE, 2));
	TestFalse(TEXT("a changed block"), Prepared.IsLandblockPrepared(Town));
	TestFalse(TEXT("its ground too"), Prepared.IsLandPrepared(Town));
	TestTrue(TEXT("a block with only its objects changed keeps its ground"), Prepared.IsLandPrepared(Emptied));
	TestFalse(TEXT("a block whose deleted record came back"), Prepared.IsLandblockPrepared(Emptied));
	TestFalse(TEXT("a block with a newly deleted record"), Prepared.IsLandblockPrepared(Untouched));
	TestTrue(TEXT("land is asked block by block, so the slot still serves"), Prepared.IsUsableWithLaterRecords(Root));
	TestTrue(TEXT("a model new to the DATs arrives"), StoreRecord(EDatOverlayFile::Portal, Model + 1, Mesh));
	TestTrue(TEXT("nothing prepared can hold an earlier one"), Prepared.FindChangedPortalRecords(Root).IsEmpty());
	TestTrue(TEXT("a prepared model changes"), StoreRecord(EDatOverlayFile::Portal, Model, Land));
	TestTrue(TEXT("the slot still serves"), Prepared.IsUsableWithLaterRecords(Root));
	const TSet<uint32> Changed = Prepared.FindChangedPortalRecords(Root);
	TestTrue(TEXT("without that model"), Changed.Num() == 1 && Changed.Contains(Model));
	constexpr uint32 Environment = 0x0D000001;
	const std::vector<uint8_t> InstalledBytes(Mesh.GetData(), Mesh.GetData() + Mesh.Num());
	const std::map<uint32_t, std::vector<uint8_t>> Installed{{Model, InstalledBytes}, {Environment, InstalledBytes}};
	TestTrue(TEXT("write the installed DAT"), AcCoreTest::WriteMovementDat(
		std::filesystem::path(*(Root / TEXT("client_portal.dat"))), Installed));
	const FAcPreparedOverlay Retail;
	const TSet<uint32> ChangedSinceRetail = Retail.FindChangedPortalRecords(Root);
	TestTrue(TEXT("content prepared without an overlay notices a model the server changed"),
		ChangedSinceRetail.Num() == 1 && ChangedSinceRetail.Contains(Model));
	Streamer->LoadPreparedOverlay(Root, Root);
	TestTrue(TEXT("which its places draw from the DATs"), Streamer->IsChangedModel(Model));
	TestFalse(TEXT("and no other"), Streamer->IsChangedModel(Model + 1));
	TestTrue(TEXT("the server restores the model in mid-session"), StoreRecord(EDatOverlayFile::Portal, Model, Mesh));
	Streamer->RefreshDatRoomPortalOverlay();
	TestFalse(TEXT("so its prepared mesh stands again"), Streamer->IsChangedModel(Model));
	TestTrue(TEXT("and changes it again"), StoreRecord(EDatOverlayFile::Portal, Model, Land));
	Streamer->RefreshDatRoomPortalOverlay();
	TestTrue(TEXT("which is noticed without a new session"), Streamer->IsChangedModel(Model));
	TestTrue(TEXT("the server sends an Environment as installed, and one of its own"),
		StoreRecord(EDatOverlayFile::Portal, Environment, Mesh) && StoreRecord(EDatOverlayFile::Portal, Environment + 1, Mesh));
	Streamer->RefreshDatRoomPortalOverlay();
	TestTrue(TEXT("only its own has no exported shape"), Streamer->FindChangedEnvironments().Num() == 1 &&
		Streamer->FindChangedEnvironments().Contains(Environment + 1));
	Streamer->LoadPreparedOverlay(Root, Root);
	TestTrue(TEXT("nor in the next session"), Streamer->FindChangedEnvironments().Contains(Environment + 1));
	TestTrue(TEXT("until it changes the installed one too"), StoreRecord(EDatOverlayFile::Portal, Environment, Land));
	Streamer->RefreshDatRoomPortalOverlay();
	TestEqual(TEXT("then neither has"), Streamer->FindChangedEnvironments().Num(), 2);
	TestTrue(TEXT("the Region changes"), StoreRecord(EDatOverlayFile::Portal, 0x13000000, Land));
	TestFalse(TEXT("all prepared ground was built with it, so the slot no longer serves"), Prepared.IsUsableWithLaterRecords(Root));

	// The server published a world without the room: the overlay has no word of it, and neither has the installed DAT.
	AcCore::DeactivateDatOverlay();
	TestTrue(TEXT("a later world without the room"), AcCore::ActivateDatOverlay(std::filesystem::path(*(Root / TEXT("Later"))),
		"prepared-fixture", std::filesystem::path(*Root)) && StoreRecord(EDatOverlayFile::Cell, TownLand, Land) &&
		AcCore::PurgeDatOverlayRecord(EDatOverlayFile::Cell, EmptiedInfo, 1) && StoreRecord(EDatOverlayFile::Portal, Model, Mesh));
	TestTrue(TEXT("the slot serves the rest"), Prepared.IsUsableWithLaterRecords(Root));
	TestTrue(TEXT("such as the other block"), Prepared.IsLandblockPrepared(Emptied));
	TestFalse(TEXT("the room's block draws from the DATs"), Prepared.IsLandblockPrepared(Town));
	UAcWorldStreamer* Later = NewObject<UAcWorldStreamer>();
	Later->LoadPreparedOverlay(Root, Root);
	Later->State().EnvCellsByCell.Add(TownRoom); // the slot's placement
	Later->State().WorldDatOverlayGeneration = AcCore::GetDatOverlayGeneration(EDatOverlayFile::Cell);
	const TMap<uint32, TOptional<FAcEnvCell>> ChangedRooms = Later->FindChangedRooms(Town);
	TestTrue(TEXT("its generated dressing learns that the room is gone"),
		ChangedRooms.Num() == 1 && ChangedRooms.Contains(TownRoom) && !ChangedRooms.FindChecked(TownRoom).IsSet());
	Later->ApplyWorldDatEnvCell(TownRoom);
	TestFalse(TEXT("and it is not placed"), Later->State().EnvCellsByCell.Contains(TownRoom));

	// A house in a block the export has no rooms for: its rooms show through its door before anyone steps in.
	constexpr uint32 House = 0xB26A0100;
	TArray<uint8> HouseRoom = Room;
	FMemory::Memcpy(HouseRoom.GetData(), &House, sizeof(House));
	FMemory::Memcpy(HouseRoom.GetData() + 8, &House, sizeof(House));
	AcCore::EnableWorldDatRequests(true);
	Later->RefreshWorldDatOverlay();
	TestFalse(TEXT("a block without rooms"), Later->BlockHasBuildingCells(House >> 16));
	TestTrue(TEXT("the server adds a cellar"), StoreRecord(EDatOverlayFile::Cell, House, HouseRoom));
	Later->RefreshWorldDatOverlay();
	TestFalse(TEXT("which nobody sees from outside"), Later->BlockHasBuildingCells(House >> 16));
	HouseRoom[4] = 1; // seen from outside
	TestTrue(TEXT("and a house"), StoreRecord(EDatOverlayFile::Cell, House, HouseRoom));
	Later->RefreshWorldDatOverlay();
	TestTrue(TEXT("whose rooms are streamed from outside"), Later->BlockHasBuildingCells(House >> 16));
	AcCore::EnableWorldDatRequests(false);
	TestTrue(TEXT("two more records leave"), AcCore::ActivateDatOverlay(std::filesystem::path(*(Root / TEXT("Last"))),
		"prepared-fixture", std::filesystem::path(*Root)) && StoreRecord(EDatOverlayFile::Portal, Model, Mesh));
	TestFalse(TEXT("with most of its records gone it does not serve"), Prepared.IsUsableWithLaterRecords(Root));

	AcCore::DeactivateDatOverlay();
	TestFalse(TEXT("nor does it once the server's records are gone"), Prepared.IsUsableWithLaterRecords(Root));
	TestFalse(TEXT("nor its land"), Prepared.IsLandblockPrepared(Town));

	TArray<uint8> Damaged;
	FFileHelper::LoadFileToArray(Damaged, *(Root / TEXT("overlay-records-v1.bin")));
	Damaged.Pop();
	FFileHelper::SaveArrayToFile(Damaged, *(Root / TEXT("overlay-records-v1.bin")));
	AddExpectedMessage(TEXT("is damaged"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("a damaged list is refused"), Prepared.Load(Root));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreparedOpeningsTest, "AcBridge.Native.PreparedOverlay.Openings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreparedOpeningsTest::RunTest(const FString& Parameters)
{
	// Two of the 64 ground cells hold what a building's floor left of them: one sliver each.
	TArray<float> Cut = {0, 0, 24, 0, 0, 1, 48, 48, 72, 48, 48, 49};
	FAcDatOutdoorBlock Block;
	Block.LostOpenings.Add(FBox2D(FVector2D(50.0, 50.0), FVector2D(60.0, 70.0)));
	NewObject<UAcWorldStreamer>()->FillLostOpenings(Block, 0xB268, Cut);
	const auto AreaIn = [&Cut](float West, float South)
	{
		double Area = 0.0;
		for (int32 Index = 0; Index + 5 < Cut.Num(); Index += 6)
		{
			const float* At = &Cut[Index];
			if ((At[0] + At[2] + At[4]) / 3 > West && (At[0] + At[2] + At[4]) / 3 < West + 24 &&
				(At[1] + At[3] + At[5]) / 3 > South && (At[1] + At[3] + At[5]) / 3 < South + 24)
			{
				Area += 0.5 * ((At[2] - At[0]) * (At[5] - At[1]) - (At[4] - At[0]) * (At[3] - At[1]));
			}
		}
		return Area;
	};
	TestEqual(TEXT("the ground is whole where the building left"), AreaIn(48, 48), 576.0);
	TestEqual(TEXT("and still open under one that stands"), AreaIn(0, 0), 12.0);

	// The server's new list: the house and a crate still stand, a second crate is new.
	constexpr uint32 Object = 0x40000000u;
	const FQuat Turned(0.0, 0.0, 0.9239, 0.3827);
	const FAcScenePlacement Prepared[] = {{7, 0x01000BC3, FVector(31.5, 159.5, 66.0), Turned}, {Object | 3, 0x020000A5, FVector(1.0, 2.0, 3.0)}};
	Block.Placements = {{Object | 1, 0x020000A5, FVector(9.0, 2.0, 3.0)}, {Object | 2, 0x020000A5, FVector(1.0, 2.0, 3.0)},
		{3, 0x01000BC3, FVector(31.5, 159.5, 66.0), -Turned.GetNormalized()}};
	TestTrue(TEXT("the same house under another id"), FAcDatOutdoorBlock::IsSameObject(Block.Placements[2], Prepared[0]));
	TestFalse(TEXT("a crate that moved"), FAcDatOutdoorBlock::IsSameObject(Block.Placements[0], Prepared[1]));
	Block.KeepStandingPlacements(Prepared);
	TestEqual(TEXT("the standing objects take their prepared ids"), Block.StandingPlacements.Num(), 2);
	TestEqual(TEXT("the crate"), Block.Placements[1].PlacementId, Object | 3);
	TestEqual(TEXT("the house, whichever sign its rotation has"), Block.Placements[2].PlacementId, 7u);
	TestFalse(TEXT("a new object is none of the prepared ones"), Block.StandingPlacements.Contains(Block.Placements[0].PlacementId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreparedOverlayWorldSetTest, "AcBridge.Native.PreparedOverlay.WorldSet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreparedOverlayWorldSetTest::RunTest(const FString& Parameters)
{
	const FString Rendition = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	if (!TestFalse(TEXT("the fixture owns the active overlay"), AcCore::IsDatOverlayActive()))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		AcCore::DeactivateDatOverlay();
		IFileManager::Get().DeleteDirectory(*Rendition, false, true);
	};
	const auto Install = [&Rendition](const TCHAR* Source, TCHAR Digit, const FString& Overlay = {})
	{
		const FString Id = FString::ChrN(64, Digit);
		const FString Set = Rendition / TEXT("WorldSets") / Id;
		for (const TCHAR* Tier : {TEXT("BiomeCoverage"), TEXT("BiomeFamilyDressing"), TEXT("BiomeGroundFields"), TEXT("BiomeTownWear")})
		{
			IFileManager::Get().MakeDirectory(*(Set / Tier), true);
		}
		const FString Manifest = FString::Printf(TEXT("{\"schema\":\"mattekar.world-set.v1\",\"set_id\":\"%s\",")
			TEXT("\"source_identity\":\"%s\",\"runtime_min\":1,\"runtime_max\":1000%s}"), *Id, Source, *Overlay);
		const FTCHARToUTF8 Bytes(*Manifest);
		const FAcBiomeDigest Digest = AcBiomeDressingArtifactPrivate::HashBytes(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
		FFileHelper::SaveStringToFile(Manifest, *(Set / TEXT("world-set.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"set_id\":\"%s\",\"manifest_sha256\":\"%s\"}"), *Id,
			*BytesToHex(Digest.Bytes.GetData(), 32).ToLower()), *(Rendition / TEXT("WorldSets") / FString::Printf(TEXT("active-%s.json"), Source)));
		return Set;
	};
	const TCHAR* Retail = TEXT("2072-982-994");
	const TCHAR* Current = TEXT("2101-1204-994");
	const auto InstallPatched = [&Install](const TCHAR* Source, TCHAR Digit, const TCHAR* Base, const TMap<uint32, TArray<uint8>>& Land)
	{
		const TMap<uint32, TArray<uint8>> Files[] = {{}, Land, {}};
		return Install(Source, Digit, FString::Printf(TEXT(",\"overlay\":{\"base_source_identity\":\"%s\",\"land_records\":\"%s\"}"),
			Base, *FBase64::Encode(MakePreparedRecords(Files))));
	};
	constexpr uint32 Same = 0xB268FFFF;
	constexpr uint32 Changed = 0xB269FFFF;
	const TArray<uint8> Land{1, 2, 3};
	const TArray<uint8> LaterLand{1, 2, 4};
	if (!TestTrue(TEXT("activate the isolated overlay"), AcCore::ActivateDatOverlay(
		std::filesystem::path(*(Rendition / TEXT("Overlay"))), "world-set-fixture", std::filesystem::path(*Rendition))) ||
		!TestTrue(TEXT("the server's land"), StoreRecord(EDatOverlayFile::Cell, Same, Land) &&
			StoreRecord(EDatOverlayFile::Cell, Changed, LaterLand)))
	{
		return false;
	}

	TOptional<FAcPreparedOverlay> Records;
	const auto Find = [&](const TCHAR* Source, const TCHAR* Base)
	{
		return AcWorldSet::FindTierRoot(Rendition, Source, Base, Records);
	};
	const FString RetailSet = Install(Retail, TEXT('c'));
	TestEqual(TEXT("a patched retail world without a set of its own takes retail's"), Find(Current, Retail), RetailSet);
	TestTrue(TEXT("for the land the server left alone"), Records && Records->IsLandblockPrepared(0xA9B4));
	TestFalse(TEXT("not for the land it patched"), Records && Records->IsLandblockPrepared(Same >> 16));

	InstallPatched(TEXT("2101-1200-994"), TEXT('d'), TEXT("5000-5000-994"), {{Same, Land}, {Changed, LaterLand}});
	TestEqual(TEXT("a set over other DATs never stands in"), Find(Current, Retail), RetailSet);
	const FString Older = InstallPatched(TEXT("2101-1203-994"), TEXT('e'), Retail, {{Same, Land}, {Changed, Land}});
	TestEqual(TEXT("the server's older set covers more"), Find(Current, Retail), Older);
	TestTrue(TEXT("where the land is the one it was baked from"), Records && Records->IsLandblockPrepared(Same >> 16));
	TestFalse(TEXT("not where it changed since"), Records && Records->IsLandblockPrepared(Changed >> 16));

	const FString Whole = Install(Current, TEXT('f'));
	TestEqual(TEXT("a set baked from the server's whole DATs"), Find(Current, Retail), Whole);
	TestFalse(TEXT("stands for all of its land"), Records.IsSet());
	InstallPatched(Current, TEXT('b'), TEXT("5000-5000-994"), {{Same, Land}, {Changed, LaterLand}});
	TestEqual(TEXT("the same iterations over other DATs are another world"), Find(Current, Retail), Older);
	Install(Current, TEXT('b'), TEXT(",\"overlay\":[]"));
	TestEqual(TEXT("a damaged list is refused"), Find(Current, Retail), Older);

	constexpr uint32 Objects = 0xB268FFFE;
	FAcPreparedOverlay Slot;
	const TMap<uint32, TArray<uint8>> SlotFiles[] = {{}, {{Same, Land}, {Objects, Land}}, {}};
	TestTrue(TEXT("content prepared from a later object list"), Slot.Read(MakePreparedRecords(SlotFiles)));
	TestFalse(TEXT("has other objects than the set"), Records && Records->HasSameObjects(Slot, Same >> 16));
	TestTrue(TEXT("but the same where neither saw a patch"), Records && Records->HasSameObjects(Slot, 0xA9B4));
	TestTrue(TEXT("a new object list"), StoreRecord(EDatOverlayFile::Cell, Objects, Land));
	TestTrue(TEXT("leaves the ground under the plants as it was"), Records && Records->IsLandPrepared(Same >> 16));
	TestFalse(TEXT("but not the objects among them"), Records && Records->IsLandblockPrepared(Same >> 16));

	const FString Exact = InstallPatched(Current, TEXT('a'), Retail, {{Same, Land}, {Objects, Land}, {Changed, LaterLand}});
	TestEqual(TEXT("the server's own set"), Find(Current, Retail), Exact);
	TestEqual(TEXT("covers every patched landblock"), Records ? Records->CountUnpreparedLandblocks() : INDEX_NONE, 0);
	TestTrue(TEXT("the server changes land and keeps its numbers"), StoreRecord(EDatOverlayFile::Cell, Changed, Land));
	TestEqual(TEXT("the same set is found"), Find(Current, Retail), Exact);
	TestFalse(TEXT("but not for that land"), Records && Records->IsLandPrepared(Changed >> 16));
	TestTrue(TEXT("still for the rest"), Records && Records->IsLandblockPrepared(Same >> 16));
	TestTrue(TEXT("a custom world without a set has none"), Find(TEXT("6000-5000-994"), TEXT("6000-5000-994")).IsEmpty());
	return true;
}

#endif
