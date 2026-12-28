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
	Streamer->LoadPreparedOverlay(Root);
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
	TestFalse(TEXT("a block whose deleted record came back"), Prepared.IsLandblockPrepared(Emptied));
	TestFalse(TEXT("a block with a newly deleted record"), Prepared.IsLandblockPrepared(Untouched));
	TestTrue(TEXT("land is asked block by block, so the slot still serves"), Prepared.IsUsableWithLaterRecords(Root));
	TestTrue(TEXT("a model new to the DATs arrives"), StoreRecord(EDatOverlayFile::Portal, Model + 1, Mesh));
	TestTrue(TEXT("nothing prepared can hold an earlier one"), Prepared.IsUsableWithLaterRecords(Root));
	TestTrue(TEXT("a prepared model changes"), StoreRecord(EDatOverlayFile::Portal, Model, Land));
	TestFalse(TEXT("the slot no longer serves"), Prepared.IsUsableWithLaterRecords(Root));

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
	const FString Exact = InstallPatched(Current, TEXT('a'), Retail, {{Same, Land}, {Changed, LaterLand}});
	TestEqual(TEXT("the server's own set"), Find(Current, Retail), Exact);
	TestEqual(TEXT("covers every patched landblock"), Records ? Records->CountUnpreparedLandblocks() : INDEX_NONE, 0);
	TestTrue(TEXT("a custom world without a set has none"), Find(TEXT("6000-5000-994"), TEXT("6000-5000-994")).IsEmpty());
	return true;
}

#endif
