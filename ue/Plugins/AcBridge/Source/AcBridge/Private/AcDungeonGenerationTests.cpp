#if WITH_DEV_AUTOMATION_TESTS

#include "AcDungeonGeneratedCache.h"
#include "AcDungeonGeneration.h"
#include "AcDungeonGenerationFamily.h"
#include "AcDungeonGenerationService.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/CriticalSection.h"
#include "KismetProceduralMeshLibrary.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "ProceduralMeshComponent.h"

// One triangle at every level, in DecodeLevels' layout.
static TArray<uint8> TriangleLevels()
{
	TArray<uint8> Raw;
	const auto Append = [&Raw](const void* Data, int32 Size) { Raw.Append(static_cast<const uint8*>(Data), Size); };
	for (int32 Level = 0; Level < 4; ++Level)
	{
		const uint32 Counts[] = {3, 3};
		Append(Counts, sizeof(Counts));
		const float Vertices[] = {0,0,0, 0,0, .2f,.3f,.4f,1, 100,0,0, 1,0, .2f,.3f,.4f,1, 0,100,0, 0,1, .2f,.3f,.4f,1};
		Append(Vertices, sizeof(Vertices));
		const uint32 Indices[] = {0,2,1};
		Append(Indices, sizeof(Indices));
	}
	return Raw;
}

static TSharedRef<FJsonObject> RecordWithPiece(const TSharedRef<FJsonObject>& Piece)
{
	const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetArrayField(TEXT("pieces"), {MakeShared<FJsonValueObject>(Piece)});
	return Record;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonGeneratedCacheTest, "AcBridge.Dungeons.Generation.GeneratedCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonGeneratedCacheTest::RunTest(const FString&)
{
	using AcDungeonGeneration::FGeneratedBlock;
	const TSharedRef<FJsonObject> Floor = MakeShared<FJsonObject>();
	Floor->SetStringField(TEXT("name"), TEXT("floor"));
	const TSharedRef<FJsonObject> Record = RecordWithPiece(Floor);
	FGeneratedBlock Block;
	Block.Levels.Add(&Floor.Get(), MakeShared<const TArray<uint8>, ESPMode::ThreadSafe>(TriangleLevels()));
	Block.Records.Add(Record);
	Block.Cells.Add({0x01000100, 0, {}});
	Block.Cells.Add({0x02000100, 0, {}});
	FAcDungeonGeneratedCache Cache;
	TestFalse(TEXT("nothing generated yet"), Cache.HasBlock(0x0100));
	Cache.AddBlock(0x0100, MoveTemp(Block));
	TestTrue(TEXT("the block is generated"), Cache.HasBlock(0x0100));
	TestEqual(TEXT("a generated cell binds its record"), Cache.Find(0x01000100), 0);
	TestEqual(TEXT("another block's cell is not bound"), Cache.Find(0x02000100), static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("the block lists its record"), Cache.RecordsForBlock(0x0100) == TArray<int32>({0}));

	// A repeated room's copy in another block shares the record object, and so its index and meshes.
	FGeneratedBlock Copy;
	Copy.Records.Add(Record);
	Copy.Cells.Add({0x02000100, 0, {}});
	Cache.AddBlock(0x0200, MoveTemp(Copy));
	TestEqual(TEXT("a shared record keeps its index"), Cache.Find(0x02000100), 0);
	TestTrue(TEXT("a generated piece names no asset"), Cache.BlockAssets(0x0200).IsEmpty());
	TArray<FProcMeshSection> Levels;
	if (TestTrue(TEXT("in-memory levels decode"), Cache.ReadLevels(*Floor, Levels)) && TestEqual(TEXT("four sections"), Levels.Num(), 4))
	{
		TestTrue(TEXT("winding kept"), Levels[0].ProcIndexBuffer == TArray<uint32>({0, 2, 1}));
		TestTrue(TEXT("basis points into playable space"), Levels[0].ProcVertexBuffer[0].Normal.Z > .99);
		TestEqual(TEXT("metric UV preserved"), Levels[0].ProcVertexBuffer[1].UV0, FVector2D(1, 0));
	}

	// Extras dress beside a cell's own record, and one can be a cell's only record.
	const TSharedRef<FJsonObject> Organ = MakeShared<FJsonObject>();
	Organ->SetStringField(TEXT("asset"), TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/SM_root"));
	const TSharedRef<FJsonObject> Route = RecordWithPiece(Organ);
	FGeneratedBlock Routed;
	Routed.Records.Add(Record);
	Routed.Records.Add(Route);
	Routed.Cells.Add({0x03000100, 0, {1}});
	Routed.Cells.Add({0x03000101, 0, {}});
	Routed.Cells.Add({0x03000102, 1, {}});
	Cache.AddBlock(0x0300, MoveTemp(Routed));
	TestTrue(TEXT("a cell carries its extra"), Cache.ExtraRecords(0x03000100) == TArray<int32>({1}));
	TestTrue(TEXT("a cell without extras has none"), Cache.ExtraRecords(0x03000101).IsEmpty());
	TestEqual(TEXT("an extra can be a cell's only record"), Cache.Find(0x03000102), 1);
	TestTrue(TEXT("the extras' assets load with the block"), Cache.BlockAssets(0x0300).Contains(
		FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/SM_root.SM_root"))));

	TArray<uint8> Truncated = TriangleLevels();
	Truncated.SetNum(Truncated.Num() - 4);
	TestFalse(TEXT("truncated levels are rejected"), AcDungeonGeneration::DecodeLevels(Truncated, Levels));
	// A piece may carry fewer levels (a swept course has one).
	TArray<uint8> Single = TriangleLevels();
	Single.SetNum(Single.Num() / 4);
	TestTrue(TEXT("a single level decodes"), AcDungeonGeneration::DecodeLevels(Single, Levels) && Levels.Num() == 1);

	// Distinct records can share a piece object (Olthoi route binds): removing one block keeps the levels the
	// other, not yet built, still needs (#8590).
	const TSharedRef<FJsonObject> Course = MakeShared<FJsonObject>();
	Course->SetStringField(TEXT("name"), TEXT("course"));
	FGeneratedBlock First;
	First.Levels.Add(&Course.Get(), MakeShared<const TArray<uint8>, ESPMode::ThreadSafe>(TriangleLevels()));
	First.Records.Add(RecordWithPiece(Course));
	First.Cells.Add({0x0A000100, 0, {}});
	FGeneratedBlock Second;
	Second.Records.Add(RecordWithPiece(Course));
	Second.Cells.Add({0x0B000100, 0, {}});
	FAcDungeonGeneratedCache Shared;
	Shared.AddBlock(0x0A00, MoveTemp(First));
	Shared.AddBlock(0x0B00, MoveTemp(Second));
	TestTrue(TEXT("removing a block frees its own record"), Shared.RemoveBlock(0x0A00) == TArray<int32>({0}));
	TestTrue(TEXT("a shared piece keeps its levels for the other block's record"), Shared.ReadLevels(*Course, Levels));
	Shared.RemoveBlock(0x0B00);
	TestFalse(TEXT("they go with the last record that names the piece"), Shared.ReadLevels(*Course, Levels));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonCalculateBasisTest, "AcBridge.Dungeons.Generation.CalculateBasis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The decoder's basis must match the engine routine it replaced (#4447): same normals, tangents and flips.
bool FAcDungeonCalculateBasisTest::RunTest(const FString&)
{
	TArray<FVector> Positions;
	TArray<FVector2D> Coordinates;
	TArray<int32> Triangles;
	// A bumpy field of quads, each with its own four corners (split as a generator's flat pieces are), so
	// every interior position is shared by four vertices with different UVs, across negative coordinates.
	FRandomStream Random(4447);
	const auto Height = [](int32 X, int32 Y) { return 40.0 * FMath::Sin(X * .7) * FMath::Cos(Y * .5); };
	for (int32 Y = 0; Y < 12; ++Y)
	{
		for (int32 X = 0; X < 12; ++X)
		{
			const int32 Base = Positions.Num();
			for (const FIntPoint Corner : {FIntPoint(0, 0), FIntPoint(1, 0), FIntPoint(1, 1), FIntPoint(0, 1)})
			{
				const int32 CornerX = X + Corner.X;
				const int32 CornerY = Y + Corner.Y;
				Positions.Add(FVector(CornerX * 50.0 - 300.0, CornerY * 50.0 - 300.0, Height(CornerX, CornerY)));
				Coordinates.Add(FVector2D(Random.FRand(), Random.FRand()));
			}
			Triangles.Append({Base, Base + 2, Base + 1, Base, Base + 3, Base + 2});
		}
	}
	// Two vertices within tolerance of each other across a grid-cell boundary, on two separate triangles.
	const int32 Straddle = Positions.Num();
	Positions.Append({FVector(1.00004, 7.5, 0.0), FVector(20.0, 7.5, 0.0), FVector(1.0, 30.0, 10.0)});
	Positions.Append({FVector(0.99997, 7.5, 0.00002), FVector(-20.0, 7.5, 5.0), FVector(1.0, -30.0, 0.0)});
	Coordinates.Append({FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1), FVector2D(.5, .5), FVector2D(0, 1), FVector2D(1, 1)});
	Triangles.Append({Straddle, Straddle + 1, Straddle + 2, Straddle + 3, Straddle + 4, Straddle + 5});
	// An unreferenced vertex on a used position takes its normal from the triangles there.
	const FVector Shared = Positions[0];
	Positions.Add(Shared);
	Coordinates.Add(FVector2D(0, 0));

	TArray<FVector> ExpectedNormals, Normals;
	TArray<FProcMeshTangent> ExpectedTangents, Tangents;
	UKismetProceduralMeshLibrary::CalculateTangentsForMesh(Positions, Triangles, Coordinates, ExpectedNormals, ExpectedTangents);
	AcDungeonGeneration::CalculateBasis(Positions, Triangles, Coordinates, Normals, Tangents);
	if (!TestEqual(TEXT("one normal per vertex"), Normals.Num(), ExpectedNormals.Num()) ||
		!TestEqual(TEXT("one tangent per vertex"), Tangents.Num(), ExpectedTangents.Num())) { return false; }
	int32 Mismatches = 0;
	for (int32 Vertex = 0; Vertex < Positions.Num(); ++Vertex)
	{
		if (!Normals[Vertex].Equals(ExpectedNormals[Vertex], 1e-4) ||
			!Tangents[Vertex].TangentX.Equals(ExpectedTangents[Vertex].TangentX, 1e-4) ||
			Tangents[Vertex].bFlipTangentY != ExpectedTangents[Vertex].bFlipTangentY)
		{
			if (++Mismatches <= 5)
			{
				AddError(FString::Printf(TEXT("vertex %d: normal %s vs %s, tangent %s vs %s"), Vertex, *Normals[Vertex].ToString(),
					*ExpectedNormals[Vertex].ToString(), *Tangents[Vertex].TangentX.ToString(), *ExpectedTangents[Vertex].TangentX.ToString()));
			}
		}
	}
	TestEqual(TEXT("every vertex matches the engine's basis"), Mismatches, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFitDistinctTest, "AcBridge.Dungeons.Generation.FitDistinct",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonFitDistinctTest::RunTest(const FString&)
{
	using FValue = AcDungeonGeneration::TSessionCache<int32>::FValue;
	FSHAHash A, B, C;
	A.Hash[0] = 1;
	B.Hash[0] = 2;
	C.Hash[0] = 3;
	AcDungeonGeneration::TSessionCache<int32> Session;
	const FValue Stored = Session.Add(B, MakeShared<const int32, ESPMode::ThreadSafe>(-1));
	TestTrue(TEXT("the first stored value wins"), Session.Add(B, MakeShared<const int32, ESPMode::ThreadSafe>(-2)) == Stored);
	// Jobs 0 and 2 share a key, job 1's key is already in the session: only jobs 0 and 3 fit, once each.
	const TArray<FSHAHash> Keys{A, B, A, C};
	TArray<int32> Calls;
	Calls.Init(0, Keys.Num());
	FCriticalSection Lock;
	TArray<bool> bFitted;
	const TArray<FValue> Fits = AcDungeonGeneration::FitDistinct(Session, Keys, [&Calls, &Lock](int32 Job)
	{
		{
			FScopeLock Guard(&Lock);
			++Calls[Job];
		}
		return FValue(MakeShared<const int32, ESPMode::ThreadSafe>(Job));
	}, &bFitted);
	TestTrue(TEXT("only the new distinct keys fit"), Calls == TArray<int32>({1, 0, 0, 1}));
	if (!TestEqual(TEXT("one result per job"), Fits.Num(), Keys.Num())) { return false; }
	TestTrue(TEXT("each fit is its first job's"), *Fits[0] == 0 && *Fits[3] == 3);
	TestTrue(TEXT("a stored value is reused"), Fits[1] == Stored);
	TestTrue(TEXT("a repeated key shares the first job's result"), Fits[2] == Fits[0]);
	TestTrue(TEXT("the fitted jobs are reported"), bFitted == TArray<bool>({true, false, false, true}));
	TestTrue(TEXT("the session keeps the new results"), Session.Find(A) == Fits[0] && Session.Find(C) == Fits[3]);

	AcDungeonGeneration::FKeyWriter Positive;
	Positive.Number(0.0);
	AcDungeonGeneration::FKeyWriter Negative;
	Negative.Number(-0.0);
	TestTrue(TEXT("negative zero keys as zero"), Positive.Finish() == Negative.Finish());
	return true;
}

// A family whose inputs are still loading, with nothing to fit once they have.
class FAcUnsettledDungeonFamily final : public IAcDungeonGenerationFamily
{
public:
	bool bSettled = false;
	int32 ForgottenFits = 0;
	const TCHAR* GetLogName() const override { return TEXT("TestFamily"); }
	bool HasSettled() override { return bSettled; }
	bool OwnsCell() const override { return true; }
	FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>&) override { return {}; }
	void Dress(UAcDungeonGenerationService&, UStaticMeshComponent&, const FAcEnvCell&, uint32, int32,
		const TMap<FName, int32>&, TFunctionRef<const FAcEnvCell*(uint16)>) override {}
	FName GetPieceTag() const override { return NAME_None; }
	FName GetBindingTag(const FJsonObject&, int32) const override { return NAME_None; }
	void OnAttached(UStaticMeshComponent&, const FJsonObject&, const TArray<UStaticMeshComponent*>&) override {}
	void ForgetFits() override { ++ForgottenFits; }
	void Reset() override {}
	void Reload() override {}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonAwaitingFamilyTest, "AcBridge.Dungeons.Generation.AwaitingFamily",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonAwaitingFamilyTest::RunTest(const FString&)
{
	// A streamer with no EnvCell export: every block has nothing to generate and is ready at once.
	UAcWorldStreamer* const Streamer = NewObject<UAcWorldStreamer>();
	UAcDungeonGenerationService* const Service = NewObject<UAcDungeonGenerationService>();
	TUniquePtr<FAcUnsettledDungeonFamily> Owned = MakeUnique<FAcUnsettledDungeonFamily>();
	FAcUnsettledDungeonFamily& Family = *Owned;
	Service->Initialize(*Streamer, MoveTemp(Owned));

	Service->Prefetch(0x1234);
	Service->Prefetch(0x5678);
	TestFalse(TEXT("a block asked for before the family settles waits"), Service->IsReady(0x1234));
	// Maintain starts the waiting blocks. Each Prefetch calls back into Maintain; walking a set that
	// still held a ready block recursed until the stack overflowed (the editor died at PIE start).
	Family.bSettled = true;
	Service->Maintain();
	TestTrue(TEXT("the first waiting block is ready once the family settles"), Service->IsReady(0x1234));
	TestTrue(TEXT("so is the second"), Service->IsReady(0x5678));
	Service->Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonReleaseUnusedTest, "AcBridge.Dungeons.Generation.ReleaseUnused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A dungeon left behind gives back its generated meshes (#8590): 271 meshes (~406 MB) of the Training Academy
// stayed resident in Holtburg. A record another block still binds stays, and a record still building waits.
bool FAcDungeonReleaseUnusedTest::RunTest(const FString&)
{
	using AcDungeonGeneration::FGeneratedBlock;
	UAcWorldStreamer* const Streamer = NewObject<UAcWorldStreamer>();
	UAcDungeonGenerationService* const Service = NewObject<UAcDungeonGenerationService>();
	Service->AddToRoot();
	ON_SCOPE_EXIT { Service->Reset(); Service->RemoveFromRoot(); };
	TUniquePtr<FAcUnsettledDungeonFamily> Owned = MakeUnique<FAcUnsettledDungeonFamily>();
	FAcUnsettledDungeonFamily& Family = *Owned;
	Family.bSettled = true;
	Service->Initialize(*Streamer, MoveTemp(Owned));

	const TSharedRef<FJsonObject> Floor = MakeShared<FJsonObject>();
	Floor->SetStringField(TEXT("name"), TEXT("floor"));
	const TSharedRef<FJsonObject> Wall = MakeShared<FJsonObject>();
	Wall->SetStringField(TEXT("name"), TEXT("wall"));
	const TSharedRef<FJsonObject> Own = RecordWithPiece(Floor);
	const TSharedRef<FJsonObject> Shared = RecordWithPiece(Wall);
	// The left block's cell carries its own record and, as an extra, one the streamed block binds too.
	FGeneratedBlock Left;
	Left.Records = {Own, Shared};
	Left.Cells.Add({0x01000100, 0, {1}});
	FGeneratedBlock Streamed;
	Streamed.Records = {Shared};
	Streamed.Cells.Add({0x02000100, 0, {}});
	Service->Cache->AddBlock(0x0100, MoveTemp(Left));
	Service->Cache->AddBlock(0x0200, MoveTemp(Streamed));
	const double Start = 1000.0;
	Service->LastUsed.Add(0x0100, Start);
	Service->LastUsed.Add(0x0200, Start);
	for (const int32 Record : {0, 1}) { Service->Built.Add(Record).Meshes.Add(NewObject<UStaticMesh>(Service)); }
	const TWeakObjectPtr<UStaticMesh> OwnMesh = Service->Built[0].Meshes[0];
	const TWeakObjectPtr<UStaticMesh> SharedMesh = Service->Built[1].Meshes[0];

	const TSet<uint32> StreamedBlocks{0x0200};
	const double Late = Start + UAcDungeonGenerationService::ReleaseDelaySeconds + 1.0;
	TestEqual(TEXT("a block left only just now is kept"), Service->ReleaseUnused(StreamedBlocks, Start + 1.0), 0);
	Service->Generating.Add(0x0300);
	TestEqual(TEXT("nothing is released while another block generates (it may reuse a cached fit)"),
		Service->ReleaseUnused(StreamedBlocks, Late), 0);
	Service->Generating.Reset();
	Service->Pending.FindOrAdd(0).bStarted = true;
	TestEqual(TEXT("a block whose record is still building waits"), Service->ReleaseUnused(StreamedBlocks, Late), 0);
	TestTrue(TEXT("so it is still generated"), Service->HasFit(0x01000100));
	Service->Pending.Reset();
	TestEqual(TEXT("past the delay only the left block's own record is released"), Service->ReleaseUnused(StreamedBlocks, Late), 1);
	TestFalse(TEXT("the left block is forgotten, so a return generates it again"), Service->HasFit(0x01000100));
	TestNull(TEXT("its own record is freed"), Service->FindRecord(0));
	TestTrue(TEXT("the streamed block keeps its fit"), Service->HasFit(0x02000100));
	TestNotNull(TEXT("and the record it shares"), Service->FindRecord(1));
	TestTrue(TEXT("with its meshes"), Service->Built.Contains(1));
	TestEqual(TEXT("the family fits a released block afresh"), Family.ForgottenFits, 1);
	TestEqual(TEXT("the streamed block is kept however long"), Service->ReleaseUnused(StreamedBlocks, Late + 100.0), 0);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("the released mesh is collected"), OwnMesh.IsValid());
	TestTrue(TEXT("the shared mesh is not"), SharedMesh.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonFinishNearestTest, "AcBridge.Dungeons.Generation.FinishNearest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Hundreds of tunnel pieces under a town finish together (#9613): each frame takes the nearest, one at least and no
// more than its time allows. A piece no cell waits for comes last, but not for ever.
bool FAcDungeonFinishNearestTest::RunTest(const FString&)
{
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	UAcWorldStreamer* const Streamer = NewObject<UAcWorldStreamer>();
	UAcDungeonGenerationService* const Service = NewObject<UAcDungeonGenerationService>();
	Service->AddToRoot();
	ON_SCOPE_EXIT { Service->Reset(); Service->RemoveFromRoot(); World->DestroyWorld(false); };
	TUniquePtr<FAcUnsettledDungeonFamily> Owned = MakeUnique<FAcUnsettledDungeonFamily>();
	Owned->bSettled = true;
	Service->Initialize(*Streamer, MoveTemp(Owned));

	// Records without pieces, on shells at these distances; the last two have no shell.
	AcDungeonGeneration::FGeneratedBlock Block;
	const double Distances[] = {9000.0, 500.0, 40000.0};
	for (int32 Record = 0; Record < 5; ++Record)
	{
		const TSharedRef<FJsonObject> Empty = MakeShared<FJsonObject>();
		Empty->SetArrayField(TEXT("pieces"), {});
		Block.Records.Add(Empty);
		Block.Cells.Add({0x01000100u + Record, Record, {}});
	}
	Service->Cache->AddBlock(0x0100, MoveTemp(Block));
	const FVector Player(100000.0, 0.0, 0.0);
	for (int32 Record : {2, 3, 4, 0, 1})
	{
		UAcDungeonGenerationService::FPending& Waiting = Service->Pending.Add(Record);
		Waiting.bStarted = true;
		if (Record < 3)
		{
			AActor* const Actor = World->SpawnActor<AActor>();
			UStaticMeshComponent* const Shell = NewObject<UStaticMeshComponent>(Actor);
			Actor->SetRootComponent(Shell);
			Shell->SetWorldLocation(Player + FVector(0.0, Distances[Record], 0.0));
			Shell->RegisterComponent();
			Waiting.Shells.Add(Shell);
		}
		Service->Finished.Add({Record, {}});
	}
	Service->Player = Player;
	const auto IsFinished = [Service](int32 Record) { return Service->Built.Contains(Record); };
	Service->FinishUntil(0.0);
	TestTrue(TEXT("a frame with no time left still finishes the nearest"), IsFinished(1) && Service->Built.Num() == 1);
	TestFalse(TEXT("so the block is not ready"), Service->IsBuilt(0x0100));
	Service->Finished.FindByPredicate([](const auto& Entry) { return Entry.Record == 4; })->QueuedSeconds -= 60.0;
	Service->FinishUntil(0.0);
	TestTrue(TEXT("one that has waited long goes first"), IsFinished(4) && Service->Built.Num() == 2);
	Service->FinishUntil(0.0);
	TestTrue(TEXT("then the next nearest"), IsFinished(0) && Service->Built.Num() == 3);
	Service->FinishUntil(0.0);
	TestTrue(TEXT("a waiting cell goes before a record none waits for"), IsFinished(2) && !IsFinished(3));
	Service->FinishBuilt(Player, true);
	TestTrue(TEXT("a loading hold completes the block"), Service->IsBuilt(0x0100) && Service->Finished.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonDeferredWithoutFitTest, "AcBridge.Dungeons.Generation.DeferredWithoutFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A cell built before the family settles is deferred. Once settled, a block with nothing to fit is ready
// at once, with no generation to finish: its deferred cells must still be dressed again, or they stay
// native for the session (a PIE started inside the Drudge Hideout drew its oculus room retail).
bool FAcDungeonDeferredWithoutFitTest::RunTest(const FString&)
{
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* const Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* const Shell = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Shell);
	Shell->RegisterComponent();

	UAcWorldStreamer* const Streamer = NewObject<UAcWorldStreamer>();
	UAcDungeonGenerationService* const Service = NewObject<UAcDungeonGenerationService>();
	TUniquePtr<FAcUnsettledDungeonFamily> Owned = MakeUnique<FAcUnsettledDungeonFamily>();
	FAcUnsettledDungeonFamily& Family = *Owned;
	Service->Initialize(*Streamer, MoveTemp(Owned));
	TArray<uint32> Redressed;
	Service->SetRedress([&Redressed](UStaticMeshComponent&, uint32 FullCellId, const TMap<FName, int32>&)
	{
		Redressed.Add(FullCellId);
	});

	const uint32 Cell = 0x019E0114;
	TestTrue(TEXT("a cell built before the family settles is deferred"), Service->Defer(*Shell, Cell, {}));
	TestEqual(TEXT("nothing is dressed while the family loads"), Redressed.Num(), 0);
	Family.bSettled = true;
	Service->Maintain();
	TestTrue(TEXT("the block is ready once the family settles"), Service->IsReady(Cell >> 16));
	TestEqual(TEXT("the deferred cell is dressed again though the block fits nothing"), Redressed, TArray<uint32>{Cell});
	TestFalse(TEXT("a later cell of the ready block is not deferred"), Service->Defer(*Shell, Cell, {}));
	Service->Maintain();
	TestEqual(TEXT("and the deferred cell is dressed only once"), Redressed.Num(), 1);

	Service->Reset();
	World->DestroyWorld(false);
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonSettledPastBudgetTest, "AcBridge.Dungeons.Generation.SettledPastBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Past the portal hold's budget IsReady answers true so the reveal goes ahead, while a cell built during the
// block's generation still draws native until the block is ready. The coverage audit asks IsSettled, which waits
// for that cell: asking IsReady reported settled native rows in a Drudge hall atlas (#4757).
bool FAcDungeonSettledPastBudgetTest::RunTest(const FString&)
{
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false);
	AActor* const Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* const Shell = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Shell);
	Shell->RegisterComponent();

	UAcWorldStreamer* const Streamer = NewObject<UAcWorldStreamer>();
	UAcDungeonGenerationService* const Service = NewObject<UAcDungeonGenerationService>();
	TUniquePtr<FAcUnsettledDungeonFamily> Owned = MakeUnique<FAcUnsettledDungeonFamily>();
	FAcUnsettledDungeonFamily& Family = *Owned;
	Service->Initialize(*Streamer, MoveTemp(Owned));
	TArray<uint32> Redressed;
	Service->SetRedress([&Redressed](UStaticMeshComponent&, uint32 FullCellId, const TMap<FName, int32>&)
	{
		Redressed.Add(FullCellId);
	});

	const uint32 Cell = 0x01CE0155;
	const uint32 Word = Cell >> 16;
	TestTrue(TEXT("a cell built while its block generates is deferred"), Service->Defer(*Shell, Cell, {}));
	TestFalse(TEXT("the hold waits for the block"), Service->IsReady(Word));
	TestFalse(TEXT("the block is not settled"), Service->IsSettled(Word));
	// The hold's budget runs out (MaxReadyWaitSeconds).
	Service->ReadyWaits.Add(Word, -1.0);
	TestTrue(TEXT("past its budget the hold reveals"), Service->IsReady(Word));
	TestFalse(TEXT("but the block is not settled while its deferred cell draws native"), Service->IsSettled(Word));
	Family.bSettled = true;
	Service->Maintain();
	TestEqual(TEXT("the deferred cell is dressed again"), Redressed, TArray<uint32>{Cell});
	TestTrue(TEXT("and then the block is settled"), Service->IsSettled(Word));
	// A record prefetched with no cell waiting on it does not hold the block; one a built cell asked for does
	// (an extra from another block, which this block's own records do not list).
	const int32 Extra = 7;
	Service->Pending.FindOrAdd(Extra);
	TestTrue(TEXT("a prefetched record nobody waits on does not unsettle the block"), Service->IsSettled(Word));
	Service->Pending[Extra].Shells.Add(Shell);
	TestFalse(TEXT("a record a cell waits on unsettles it"), Service->IsSettled(Word));

	Service->Reset();
	World->DestroyWorld(false);
	return true;
}
#endif

#endif
