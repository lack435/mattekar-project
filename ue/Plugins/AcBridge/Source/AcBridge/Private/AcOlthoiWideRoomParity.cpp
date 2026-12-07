// ac.OlthoiWideRoomParity: the run-time wide-room generator against an ACOF reference (#4432) that the
// Python oracle wrote (python -m tools.world_art.olthoi_wide_room_cache --assets <loose root> --output <file>).
// Every EnvCell block of the Local export is generated as the stack would, then compared cell by
// cell with the reference: claimed cells, record content, routes, and each piece's four levels.
#if WITH_EDITOR
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonGeneratedCache.h"
#include "AcDungeonGenerationParity.h"
#include "AcOlthoiWideRoomGenerator.h"
#include "AcOlthoiWideRoomGeneratorBridgeHall.h"
#include "AcOlthoiWideRoomRecipe.h"
#include "AcOlthoiWideRoomReference.h"
#include "AcWorldStreamer.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// A reference record against a generated one, with their levels.
static bool SameRecord(const FAcOlthoiWideRoomReference& Reference, int32 ExpectedIndex, const FAcDungeonGeneratedCache& Candidate,
	int32 ActualIndex, FString& OutDetail)
{
	const FJsonObject* Expected = Reference.FindRecord(ExpectedIndex);
	const FJsonObject* Actual = Candidate.FindRecord(ActualIndex);
	if (!Expected || !Actual) { OutDetail = TEXT("record unavailable"); return false; }
	return AcDungeonGenerationParity::SameRecord(*Expected,
		[&Reference](const FJsonObject& Piece, TArray<uint8>& OutRaw) { return Reference.ReadRawLevels(Piece, OutRaw); },
		*Actual, [&Candidate](const FJsonObject& Piece, TArray<uint8>& OutRaw) { return Candidate.ReadRawLevels(Piece, OutRaw); },
		OutDetail);
}

// The pass that claimed a generated cell, as the family= filter names it.
static const TCHAR* PassName(EAcOlthoiWideRoomPass Pass)
{
	switch (Pass)
	{
	case EAcOlthoiWideRoomPass::Bridge: return TEXT("bridge");
	case EAcOlthoiWideRoomPass::Gallery: return TEXT("gallery");
	case EAcOlthoiWideRoomPass::Routes: return TEXT("routes");
	default: return TEXT("wide");
	}
}

// The pass that bound a reference cell. Only the routes write route_hosts and only the general
// galleries gallery_fallback; the bridge hall claims cells of the halls it recognises, which the
// main loop (run first, and generated identically) left alone. Everything else is the main loop.
static FString ReferenceFamily(const FJsonObject* Record, uint32 Cell, const TSet<uint32>& HallCells)
{
	if (!Record) { return TEXT("none"); }
	if (Record->HasField(TEXT("route_hosts"))) { return TEXT("routes"); }
	bool bFallback = false;
	if (Record->TryGetBoolField(TEXT("gallery_fallback"), bFallback) && bFallback) { return TEXT("gallery"); }
	return HallCells.Contains(Cell) ? TEXT("bridge") : TEXT("wide");
}

static void RunOlthoiWideRoomParity(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	FString Path;
	FString Family = TEXT("all");
	FString Order = TEXT("file");
	FString CacheMode = TEXT("session");
	int32 Seed = 1;
	for (const FString& Argument : Arguments)
	{
		if (!FParse::Value(*Argument, TEXT("path="), Path) && !FParse::Value(*Argument, TEXT("family="), Family)
			&& !FParse::Value(*Argument, TEXT("order="), Order) && !FParse::Value(*Argument, TEXT("cache="), CacheMode)
			&& !FParse::Value(*Argument, TEXT("seed="), Seed))
		{
			Output.Log(TEXT("Usage: ac.OlthoiWideRoomParity path=<ACOF file> [family=all|wide|bridge|gallery|routes] ")
				TEXT("[order=file|reverse|shuffle] [seed=<n>] [cache=session|perblock]"));
			return;
		}
	}
	if (Path.IsEmpty())
	{
		Output.Log(TEXT("Wide-room parity needs path=<ACOF file>: the reference the Python oracle wrote (tools.world_art.olthoi_wide_room_cache)."));
		return;
	}
	if (!AcDungeonGenerationParity::IsBlockOrder(Order) || (CacheMode != TEXT("session") && CacheMode != TEXT("perblock")))
	{
		Output.Log(TEXT("Wide-room parity: order is file, reverse or shuffle; cache is session or perblock."));
		return;
	}
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	FAcOlthoiWideRoomReference Reference;
	if (!Streamer || !Reference.Load(Path))
	{
		Output.Logf(TEXT("Wide-room parity needs PIE with the Local export and a valid ACOF at %s."), *Path);
		return;
	}
	FAcOlthoiWideRoomRecipe Recipe;
	const bool bRecipe = Recipe.Load(FAcOlthoiWideRoomRecipe::DefaultPath());
	FAcDungeonGeneratedCache Candidate;
	AcOlthoiWideRoomGenerator::FGenerationCache Session;
	TArray<double> Generating;
	TArray<FString> Rows{TEXT("block,cell,family,status,detail")};
	int32 Blocks = 0, Generated = 0, Expected = 0, Matched = 0, Mismatched = 0, Missing = 0, Extra = 0;
	double Seconds = 0.0, Slowest = 0.0;
	TArray<uint32> Words;
	bool bRead = Streamer->VisitAllEnvCellBlocks([&Words](uint32 Word, const TMap<uint32, FAcEnvCell>&) { Words.Add(Word); });
	AcDungeonGenerationParity::OrderBlocks(Words, Order, Seed);
	for (const uint32 Word : Words)
	{
		++Blocks;
		AcOlthoiWideRoomGenerator::FBlockSnapshot Block;
		Block.Word = Word;
		if (!Streamer->SnapshotEnvCellBlock(Word, Block.Cells))
		{
			bRead = false;
			continue;
		}
		Block.Index();
		AcOlthoiWideRoomGenerator::FGenerationCache Fresh;
		const double Start = FPlatformTime::Seconds();
		AcDungeonGeneration::FGeneratedBlock Result = AcOlthoiWideRoomGenerator::GenerateBlock(Block, bRecipe ? &Recipe : nullptr,
			CacheMode == TEXT("perblock") ? &Fresh : &Session);
		const double Spent = FPlatformTime::Seconds() - Start;
		Seconds += Spent;
		Slowest = FMath::Max(Slowest, Spent);
		if (!Result.Cells.IsEmpty())
		{
			Generating.Add(Spent);
			UE_LOG(LogAcWorldStream, Log, TEXT("AC_OLTHOI_PARITY_BLOCK %04X cells=%d records=%d seconds=%.3f"), Word, Result.Cells.Num(),
				Result.Records.Num(), Spent);
		}
		TMap<uint32, EAcOlthoiWideRoomPass> Claimed;
		for (const AcDungeonGeneration::FGeneratedBlock::FCell& Cell : Result.Cells) { Claimed.Add(Cell.FullCellId, static_cast<EAcOlthoiWideRoomPass>(Cell.Pass)); }
		Candidate.AddBlock(Word, MoveTemp(Result));
		TSet<uint32> HallCells;
		for (const AcOlthoiWideRoomGenerator::FBridgeHall& Hall : AcOlthoiWideRoomGenerator::FindBridgeHalls(Block))
		{
			const bool bMainLoop = Hall.Room.ContainsByPredicate([&Claimed](uint32 Cell)
			{
				const EAcOlthoiWideRoomPass* Bound = Claimed.Find(Cell);
				return Bound && *Bound == EAcOlthoiWideRoomPass::Wide;
			});
			if (!bMainLoop) { HallCells.Append(Hall.Room); }
		}
		TSet<uint32> Known;
		for (const TPair<uint32, int32>& Binding : Reference.CellsForBlock(Word))
		{
			Known.Add(Binding.Key);
			const FString CellFamily = ReferenceFamily(Reference.FindRecord(Binding.Value), Binding.Key, HallCells);
			if (Family != TEXT("all") && CellFamily != Family) { continue; }
			++Expected;
			const FAcEnvCell* Cell = Block.Find(Binding.Key);
			FString Status = TEXT("missing");
			FString Detail;
			if (Claimed.Contains(Binding.Key) && Cell)
			{
				Status = SameRecord(Reference, Binding.Value, Candidate, Candidate.Find(Binding.Key), Detail) ? TEXT("match") : TEXT("mismatch");
				// Route bindings by content, in binding order: the records differ only in where they are stored.
				const TArray<int32> Routes = Reference.RouteRecords(Binding.Key);
				const TArray<int32> Others = Candidate.ExtraRecords(Binding.Key);
				if (Status == TEXT("match") && Routes.Num() != Others.Num()) { Status = TEXT("mismatch"); Detail = TEXT("route count"); }
				for (int32 Index = 0; Status == TEXT("match") && Index < Routes.Num(); ++Index)
				{
					if (!SameRecord(Reference, Routes[Index], Candidate, Others[Index], Detail)) { Status = TEXT("mismatch"); }
				}
			}
			Matched += Status == TEXT("match");
			Mismatched += Status == TEXT("mismatch");
			Missing += Status == TEXT("missing");
			Rows.Add(FString::Printf(TEXT("%04X,%08X,%s,%s,%s"), Word, Binding.Key, *CellFamily, *Status, *Detail.Replace(TEXT(","), TEXT(";"))));
		}
		for (const TPair<uint32, EAcOlthoiWideRoomPass>& Bound : Claimed)
		{
			const uint32 Cell = Bound.Key;
			const FString CellFamily = PassName(Bound.Value);
			if (Family != TEXT("all") && CellFamily != Family) { continue; }
			++Generated;
			if (!Known.Contains(Cell))
			{
				++Extra;
				Rows.Add(FString::Printf(TEXT("%04X,%08X,%s,extra,"), Word, Cell, *CellFamily));
			}
		}
	}
	const FString Csv = FPaths::ProjectSavedDir() / TEXT("OlthoiWideRoomParity") /
		(FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT(".csv"));
	if (!bRead || !FFileHelper::SaveStringArrayToFile(Rows, *Csv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Log(TEXT("Wide-room parity incomplete: the EnvCells are not bin-backed or the CSV could not be written."));
		return;
	}
	// Blocks that generated rooms: the median and the first (an uncached room) are the typical costs.
	Generating.Sort();
	const double Median = Generating.IsEmpty() ? 0.0 : Generating[Generating.Num() / 2];
	Output.Logf(TEXT("AC_OLTHOI_PARITY family=%s order=%s%s cache=%s blocks=%d recipe=%d generated=%d reference=%d matched=%d mismatched=%d ")
		TEXT("missing=%d extra=%d seconds=%.3f slowest=%.3f generating_blocks=%d median=%.4f csv=%s"), *Family, *Order,
		Order == TEXT("shuffle") ? *FString::Printf(TEXT(" seed=%d"), Seed) : TEXT(""), *CacheMode, Blocks, bRecipe ? Recipe.Num() : 0,
		Generated, Expected, Matched, Mismatched, Missing, Extra, Seconds, Slowest, Generating.Num(), Median, *Csv);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GOlthoiWideRoomParity(
	TEXT("ac.OlthoiWideRoomParity"),
	TEXT("Generate every Olthoi block at run time and compare with an ACOF: path=<file> [family=all|wide|bridge|gallery|routes] ")
	TEXT("[order=file|reverse|shuffle] [seed=<n>] [cache=session|perblock]."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunOlthoiWideRoomParity));
#endif
