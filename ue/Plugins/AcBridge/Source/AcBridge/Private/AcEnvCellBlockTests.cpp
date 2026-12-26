// A landblock's rooms, read on a worker ahead of the dressing that asks for them (#9328).

#include "AcEnvCellBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDungeonGenerationService.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

static constexpr uint32 BlockTestWord = 0x0102;
static constexpr int32 BlockTestRooms = 3;

// Rooms as landblock_envcells.bin stores them, listed out of cell order.
static TArray<uint8> MakeBlockTestBytes()
{
	TArray<uint8> Bytes;
	const auto Write = [&Bytes](auto Value) { Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value)); };
	for (int32 Room = 0; Room < BlockTestRooms; ++Room)
	{
		Write(static_cast<uint16>(0x105 - Room));
		Write(static_cast<uint32>(0x00010000 + Room));
		for (const float Value : {1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f}) { Write(Value); }
		Write(static_cast<uint16>(1)); // statics
		Write(static_cast<uint16>(1)); // visible rooms
		Write(static_cast<uint8>(Room == 0 ? 1 : 0));
		Write(static_cast<uint32>(Room)); // placement id
		Write(static_cast<uint32>(0x02000001));
		for (const float Value : {4.0f, 5.0f, 6.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f}) { Write(Value); }
		Write(static_cast<uint16>(0x105));
		Write(static_cast<uint16>(1)); // surfaces
		Write(static_cast<uint32>(0x08000001 + Room));
	}
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonBlockSourceTest, "AcBridge.Dungeons.Generation.PreparedBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonBlockSourceTest::RunTest(const FString&)
{
	const TArray<uint8> Bytes = MakeBlockTestBytes();
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("PreparedBlock"), TEXT(".bin"));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path, false, true, true); };
	if (!TestTrue(TEXT("the export is written"), FFileHelper::SaveArrayToFile(Bytes, *Path))) { return false; }
	TStrongObjectPtr<UAcWorldStreamer> Streamer(NewObject<UAcWorldStreamer>());
	FAcPlacementBin& Bin = Streamer->State().EnvCellsBin;
	Bin.Path = Path;
	Bin.PlacementRecordBytes = 40;
	Bin.bHasPlacementIds = true;
	FAcPlacementBin::FSpan& Span = Bin.Table.Add(BlockTestWord);
	Span.Count = BlockTestRooms;
	Span.Bytes = Bytes.Num();

	const auto CheckBlock = [this](const TCHAR* What, const FAcDungeonBlockSource::FBlock& Block)
	{
		if (!TestTrue(What, Block && Block->Word == BlockTestWord && Block->Cells.Num() == BlockTestRooms)) { return; }
		for (int32 Room = 0; Room < BlockTestRooms; ++Room)
		{
			const uint32 Id = (BlockTestWord << 16) | (0x105 - Room);
			const FAcEnvCell& Cell = Block->Cells[Room].Value;
			TestTrue(TEXT("rooms keep the export's order and content"), Block->Cells[Room].Key == Id && Block->Find(Id) == &Cell &&
				Cell.ShapeKey == 0x00010000u + Room && Cell.bSeenOutside == (Room == 0) && Cell.Statics.Num() == 1 &&
				Cell.Statics[0].PlacementId == static_cast<uint32>(Room) && Cell.Visible.Num() == 1 &&
				Cell.Surfaces == TArray<uint32>{0x08000001u + Room});
		}
	};
	FAcDungeonBlockSource Source;
	const auto Release = [&Source](bool bFamiliesStarted) { Source.Release([bFamiliesStarted](uint32) { return bFamiliesStarted; }); };
	CheckBlock(TEXT("an unprepared landblock is read when asked for"), Source.Take(*Streamer, BlockTestWord));
	Release(true);

	// Taken at once, whether or not the worker has finished: never null, never late.
	Source.Prepare(*Streamer, BlockTestWord);
	CheckBlock(TEXT("a landblock taken while a worker may still read it is whole"), Source.Take(*Streamer, BlockTestWord));
	Release(true);
	TestTrue(TEXT("once every family has started, nothing stays prepared"), Source.Prepared.IsEmpty() && Source.Taken.IsEmpty());

	// Prepared, then the file goes: only the worker's read can answer, for the families that ask later too.
	Source.Prepare(*Streamer, BlockTestWord);
	Source.Prepared.FindChecked(BlockTestWord).Wait();
	IFileManager::Get().Delete(*Path, false, true, true);
	Release(true);
	CheckBlock(TEXT("a prepared landblock is not read again"), Source.Take(*Streamer, BlockTestWord));
	Release(false);
	CheckBlock(TEXT("nor for a family that asks in a later frame"), Source.Take(*Streamer, BlockTestWord));
	Release(true);

	// A worker that could not read it leaves the landblock to the next ask.
	Source.Prepare(*Streamer, BlockTestWord);
	Source.Prepared.FindChecked(BlockTestWord).Wait();
	TestTrue(TEXT("the export returns"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	CheckBlock(TEXT("a failed read is tried again when asked for"), Source.Take(*Streamer, BlockTestWord));
	IFileManager::Get().Delete(*Path, false, true, true);
	Release(false);
	CheckBlock(TEXT("and kept for a family that asks in a later frame"), Source.Take(*Streamer, BlockTestWord));
	TestTrue(TEXT("the export returns again"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	Release(true);

	// Left behind while a worker may still hold it, with the export let go under it.
	Source.Prepare(*Streamer, BlockTestWord);
	Source.Forget(BlockTestWord);
	TestTrue(TEXT("a landblock left behind is dropped"), Source.Prepared.IsEmpty());
	Source.Prepare(*Streamer, BlockTestWord);
	Bin = {};
	Streamer->State().EnvCellPortals = MakeShared<FAcEnvCellPortals, ESPMode::ThreadSafe>();
	Source.Reset();
	TestTrue(TEXT("a reset drops it too"), Source.Prepared.IsEmpty());
	TestNull(TEXT("without an export there is nothing to read"), Source.Take(*Streamer, BlockTestWord).Get());
	Source.Prepare(*Streamer, BlockTestWord);
	TestTrue(TEXT("nor to prepare"), Source.Prepared.IsEmpty());
	return true;
}

#endif
