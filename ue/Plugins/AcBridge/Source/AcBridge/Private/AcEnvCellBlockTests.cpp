// A landblock's rooms, read on a worker ahead of the dressing that asks for them (#9328).

#include "AcEnvCellBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcDatOverlay.h"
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

	// A server's update moved a room, took one away and added one, under the numbers it had: dressing follows it (#10013).
	{
		const FString Overlay = Path + TEXT(".overlay");
		ON_SCOPE_EXIT
		{
			AcCore::DeactivateDatOverlay();
			Streamer->State().WorldDatOverlayGeneration = 0;
			IFileManager::Get().DeleteDirectory(*Overlay, false, true);
		};
		constexpr uint32 Moved = (BlockTestWord << 16) | 0x105;
		constexpr uint32 Gone = (BlockTestWord << 16) | 0x104;
		constexpr uint32 Added = (BlockTestWord << 16) | 0x106;
		const auto Store = [](uint32 Id)
		{
			const uint32 Room[] = {Id, 0, Id, 0, 0x0297, 0x40400000, 0, 0, 0x3F800000, 0, 0, 0};
			return AcCore::StoreDatOverlayRecord(AcCore::EDatOverlayFile::Cell, Id, 1, false,
				reinterpret_cast<const uint8*>(Room), sizeof(Room));
		};
		if (!TestTrue(TEXT("the server's rooms"), AcCore::ActivateDatOverlay(std::filesystem::path(*Overlay), "rooms-fixture",
			std::filesystem::path(*Overlay)) && Store(Moved) && Store(Added) &&
			AcCore::PurgeDatOverlayRecord(AcCore::EDatOverlayFile::Cell, Gone, 1)))
		{
			return false;
		}
		Streamer->State().WorldDatOverlayGeneration = AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Cell);
		for (const bool bPrepared : {false, true})
		{
			if (bPrepared) { Source.Prepare(*Streamer, BlockTestWord); }
			const FAcDungeonBlockSource::FBlock Block = Source.Take(*Streamer, BlockTestWord);
			if (TestTrue(TEXT("the landblock as the server has it now"), Block && Block->Cells.Num() == BlockTestRooms))
			{
				const FAcEnvCell* Room = Block->Find(Moved);
				TestTrue(TEXT("the moved room"), Room && Room->AcPos == FVector(3.0, 0.0, 0.0) && Room->Surfaces.IsEmpty());
				TestNull(TEXT("the one that is gone"), Block->Find(Gone));
				TestNotNull(TEXT("the added one"), Block->Find(Added));
				Room = Block->Find((BlockTestWord << 16) | 0x103);
				TestTrue(TEXT("the one it left alone"), Room && Room->Surfaces == TArray<uint32>{0x08000003u});
			}
			Release(true);
		}
		// Only an Environment changed: its rooms draw their new shape from the DATs, which the exported one would not fit.
		for (const uint32 Environment : {0x0D000001u, 0x0D000297u})
		{
			Streamer->State().ChangedPortalRecords = {Environment, 0x01000001u};
			const bool bExported = Environment == 0x0D000001u;
			if (const FAcDungeonBlockSource::FBlock Block = Source.Take(*Streamer, BlockTestWord); TestTrue(TEXT("the landblock reads"), Block.IsValid()))
			{
				TestEqual(TEXT("the exported room is dressed unless its shape changed"), Block->Find((BlockTestWord << 16) | 0x103) != nullptr, !bExported);
				TestEqual(TEXT("so is the server's own"), Block->Find(Moved) != nullptr, bExported);
			}
			Release(true);
		}
		Streamer->State().ChangedPortalRecords.Reset();
	}
	CheckBlock(TEXT("without the server's rooms the export's are back"), Source.Take(*Streamer, BlockTestWord));
	Release(true);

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
