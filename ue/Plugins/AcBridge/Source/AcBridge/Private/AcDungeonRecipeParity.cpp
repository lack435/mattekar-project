// ac.DungeonRecipeParity: generate every block of the Local export from one dungeon recipe twice -- file order with a
// session cache, then the requested order or a fresh cache per block -- and compare each dressed cell's output (#4449
// phase 3). A live session visits blocks in any order, so the output must not depend on it. Also reports the cost.
#if WITH_EDITOR
#include "AcBridgeSubsystem.h"
#include "AcDungeonDressing.h"
#include "AcDungeonGenerationParity.h"
#include "AcDungeonRecipeFamily.h"
#include "AcFurnishedChamber.h"
#include "AcWorldStreamer.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"

// One cell's dressing as a hash over its record's pieces: names, materials, and every level's geometry.
static FSHAHash CellDigest(const FJsonObject& Record, const AcDungeonGeneration::FGeneratedBlock& Block)
{
	AcDungeonGeneration::FKeyWriter Writer;
	for (const TSharedPtr<FJsonValue>& Value : Record.GetArrayField(TEXT("pieces")))
	{
		const FJsonObject& Piece = *Value->AsObject();
		const FString Name = Piece.GetStringField(TEXT("name")) + TEXT("|") + Piece.GetStringField(TEXT("material"));
		const FTCHARToUTF8 Text(*Name);
		Writer.Bytes(Text.Get(), Text.Length());
		const TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>* Levels = Block.Sections.Find(&Piece);
		Writer.Word(Levels ? (*Levels)->Num() : 0);
		for (const FProcMeshSection& Level : Levels ? **Levels : TArray<FProcMeshSection>())
		{
			Writer.Word(Level.ProcVertexBuffer.Num());
			for (const FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
			{
				Writer.Vector(Vertex.Position);
				Writer.Vector(Vertex.Normal);
				Writer.Number(Vertex.UV0.X);
				Writer.Number(Vertex.UV0.Y);
				Writer.Word(Vertex.Color.DWColor());
			}
			Writer.Bytes(Level.ProcIndexBuffer.GetData(), Level.ProcIndexBuffer.Num() * sizeof(uint32));
		}
	}
	return Writer.Finish();
}

static void RunDungeonRecipeParity(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	FString Name = TEXT("DA_AcademyCorridors");
	FString Order = TEXT("reverse");
	FString CacheMode = TEXT("session");
	int32 Seed = 1;
	int32 Limit = 64;
	for (const FString& Argument : Arguments)
	{
		if (!FParse::Value(*Argument, TEXT("recipe="), Name) && !FParse::Value(*Argument, TEXT("order="), Order) &&
			!FParse::Value(*Argument, TEXT("cache="), CacheMode) && !FParse::Value(*Argument, TEXT("seed="), Seed) &&
			!FParse::Value(*Argument, TEXT("blocks="), Limit))
		{
			Output.Log(TEXT("Usage: ac.DungeonRecipeParity [recipe=DA_AcademyCorridors] [order=file|reverse|shuffle] [seed=<n>] [cache=session|perblock] [blocks=<n>]"));
			return;
		}
	}
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	const UAcDungeonRecipe* Recipe = nullptr;
	for (const FSoftObjectPath& Path : UAcDungeonDressing::FindRecipes())
	{
		if (Path.GetAssetName() == Name || Path.GetAssetName() == TEXT("DA_") + Name) { Recipe = Cast<UAcDungeonRecipe>(Path.TryLoad()); }
	}
	if (!Streamer || !Recipe || !AcDungeonGenerationParity::IsBlockOrder(Order) || (CacheMode != TEXT("session") && CacheMode != TEXT("perblock")))
	{
		Output.Logf(TEXT("Recipe parity needs PIE with the Local export, the saved recipe %s, order file|reverse|shuffle and cache session|perblock."), *Name);
		return;
	}
	for (const FSoftObjectPath& Path : Recipe->ArtPaths()) { Path.TryLoad(); }
	FString Error;
	const TSharedPtr<const FAcDungeonRecipeInputs, ESPMode::ThreadSafe> Inputs = Recipe->Snapshot(Recipe->FindArt(), Error);
	if (!Inputs)
	{
		Output.Logf(TEXT("Recipe parity: %s"), *Error);
		return;
	}
	// The blocks the recipe dresses, then the first Limit of them (8C04, the Academy, always among them): a session
	// caches only what it visits, but every dressed block of the world at once does not fit in memory.
	TArray<uint32> Seeded;
	const bool bRead = Streamer->VisitAllEnvCellBlocks([&Seeded, &Inputs](uint32 Word, const TMap<uint32, FAcEnvCell>& Cells)
	{
		AcDungeonGeneration::FBlockSnapshot Probe;
		for (const TPair<uint32, FAcEnvCell>& Cell : Cells) { Probe.Cells.Emplace(Cell.Key, Cell.Value); }
		if (AcDungeonRecipeGenerator::HasSeed(Probe, *Inputs)) { Seeded.Add(Word); }
	});
	TArray<uint32> Words;
	if (Seeded.Contains(0x8C04)) { Words.Add(0x8C04); }
	for (const uint32 Word : Seeded)
	{
		if (Words.Num() >= Limit) { break; }
		Words.AddUnique(Word);
	}
	// One full pass: each dressed cell's digest, and each generating block's seconds.
	const auto Pass = [&](const TArray<uint32>& Visit, bool bFreshPerBlock, TMap<uint32, FSHAHash>& OutCells, TArray<double>& OutSeconds,
		TArray<int32>& OutTriangles, TArray<int32>& OutVertices)
	{
		AcDungeonRecipeGenerator::FSession Session;
		// A record a later block binds again carries no geometry (it was built from the first block's): remember its digest.
		TMap<const FJsonObject*, FSHAHash> Digests;
		const TSharedRef<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe> Features = MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
		for (const uint32 Word : Visit)
		{
			AcDungeonGeneration::FBlockSnapshot Block;
			Block.Word = Word;
			Block.FeatureCache = Features;
			if (!Streamer->SnapshotEnvCellBlock(Word, Block.Cells) || !AcDungeonRecipeGenerator::HasSeed(Block, *Inputs)) { continue; }
			Block.Index();
			AcDungeonRecipeGenerator::FSession Fresh;
			// A fresh cache's records die with the block, and a later one can reuse an address: forget their digests.
			if (bFreshPerBlock) { Digests.Reset(); }
			const double Start = FPlatformTime::Seconds();
			const AcDungeonGeneration::FGeneratedBlock Result = AcDungeonRecipeGenerator::GenerateBlock(Block, *Inputs, bFreshPerBlock ? &Fresh : &Session);
			OutSeconds.Add(FPlatformTime::Seconds() - Start);
			int32 Triangles = 0;
			int32 Vertices = 0;
			for (const TPair<const FJsonObject*, TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>>& Piece : Result.Sections)
			{
				if (!Piece.Value->IsEmpty())
				{
					Triangles += (*Piece.Value)[0].ProcIndexBuffer.Num() / 3;
					Vertices += (*Piece.Value)[0].ProcVertexBuffer.Num();
				}
			}
			OutTriangles.Add(Triangles);
			OutVertices.Add(Vertices);
			for (const AcDungeonGeneration::FGeneratedBlock::FCell& Cell : Result.Cells)
			{
				const FJsonObject* Record = Result.Records[Cell.Record].Get();
				const FSHAHash* Known = Digests.Find(Record);
				OutCells.Add(Cell.FullCellId, Known ? *Known : Digests.Add(Record, CellDigest(*Record, Result)));
			}
		}
	};
	TMap<uint32, FSHAHash> Reference;
	TArray<double> Seconds;
	TArray<int32> Triangles;
	TArray<int32> Vertices;
	Pass(Words, false, Reference, Seconds, Triangles, Vertices);
	TArray<uint32> Reordered = Words;
	AcDungeonGenerationParity::OrderBlocks(Reordered, Order, Seed);
	TMap<uint32, FSHAHash> Candidate;
	TArray<double> Unused;
	TArray<int32> UnusedTriangles;
	TArray<int32> UnusedVertices;
	Pass(Reordered, CacheMode == TEXT("perblock"), Candidate, Unused, UnusedTriangles, UnusedVertices);
	int32 Matched = 0, Mismatched = 0, Missing = 0;
	for (const TPair<uint32, FSHAHash>& Cell : Reference)
	{
		const FSHAHash* Other = Candidate.Find(Cell.Key);
		Matched += Other && *Other == Cell.Value;
		Mismatched += Other && *Other != Cell.Value;
		Missing += !Other;
	}
	const int32 Extra = Candidate.Num() - Matched - Mismatched;
	double Total = 0.0;
	for (const double Block : Seconds) { Total += Block; }
	Seconds.Sort();
	Triangles.Sort();
	Vertices.Sort();
	Output.Logf(TEXT("AC_DUNGEON_RECIPE_PARITY recipe=%s order=%s%s cache=%s dressed_blocks=%d blocks=%d read=%d generating_blocks=%d cells=%d matched=%d ")
		TEXT("mismatched=%d missing=%d extra=%d seconds=%.3f median=%.4f slowest=%.3f triangles_median=%d triangles_max=%d vertices_max=%d"), *Name, *Order,
		Order == TEXT("shuffle") ? *FString::Printf(TEXT(" seed=%d"), Seed) : TEXT(""), *CacheMode, Seeded.Num(), Words.Num(), bRead ? 1 : 0, Seconds.Num(),
		Reference.Num(), Matched, Mismatched, Missing, Extra, Total, Seconds.IsEmpty() ? 0.0 : Seconds[Seconds.Num() / 2],
		Seconds.IsEmpty() ? 0.0 : Seconds.Last(), Triangles.IsEmpty() ? 0 : Triangles[Triangles.Num() / 2], Triangles.IsEmpty() ? 0 : Triangles.Last(),
		Vertices.IsEmpty() ? 0 : Vertices.Last());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonRecipeParity(
	TEXT("ac.DungeonRecipeParity"),
	TEXT("Generate every block from a dungeon recipe in file order and again in another order (or a fresh cache per block); compare each cell (#4449)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunDungeonRecipeParity));
#endif
