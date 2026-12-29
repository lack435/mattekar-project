#include "AcDungeonGenerationService.h"

#include "AcBridgeLog.h"
#include "AcEnvCellBlock.h"
#include "AcHoldPacing.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerTypes.h"
#include "Async/Async.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "Util/AcMeshCollision.h"

static bool RecordFlag(const FJsonObject& Object, const TCHAR* Field)
{
	bool bValue = false;
	Object.TryGetBoolField(Field, bValue);
	return bValue;
}

// Dressing on a room's surfaces lets the camera through; its walls and floors do not.
static bool BlocksCamera(const FJsonObject& Piece)
{
	return RecordFlag(Piece, TEXT("structure")) || RecordFlag(Piece, TEXT("architecture"));
}

FAcDungeonBlockSource::FServerChanges::FServerChanges(const UAcWorldStreamer& Streamer, uint32 Word)
	: Rooms(Streamer.FindChangedRooms(Word))
	, Environments(Streamer.FindChangedEnvironments())
{
}

FAcDungeonBlockSource::FBlock FAcDungeonBlockSource::Read(const AcEnvCellBlock::FSource& Source, FServerChanges&& Changes,
	const TSharedRef<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>& Features)
{
	const TSharedRef<AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe> Block =
		MakeShared<AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>();
	Block->Word = Source.LandblockWord;
	Block->FeatureCache = Features;
	if (!AcEnvCellBlock::Read(Source, Block->Cells))
	{
		return nullptr;
	}
	// Dressing made for the exported rooms would stand in the server's new ones, whatever version they report (#10013).
	TMap<uint32, TOptional<FAcEnvCell>>& Changed = Changes.Rooms;
	if (!Changed.IsEmpty())
	{
		Block->Cells.RemoveAll([&Changed](TPair<uint32, FAcEnvCell>& Cell)
		{
			TOptional<FAcEnvCell>* Room = Changed.Find(Cell.Key);
			if (Room && Room->IsSet())
			{
				Cell.Value = MoveTemp(Room->GetValue());
				Changed.Remove(Cell.Key);
				return false;
			}
			return Room != nullptr;
		});
		for (TPair<uint32, TOptional<FAcEnvCell>>& Room : Changed)
		{
			if (Room.Value.IsSet())
			{
				Block->Cells.Emplace(Room.Key, MoveTemp(Room.Value.GetValue()));
			}
		}
	}
	if (!Changes.Environments.IsEmpty())
	{
		Block->Cells.RemoveAll([&Changes](const TPair<uint32, FAcEnvCell>& Cell)
			{ return Changes.Environments.Contains(0x0D000000u | (Cell.Value.ShapeKey >> 16)); });
	}
	Block->Index();
	return Block;
}

void FAcDungeonBlockSource::Prepare(const UAcWorldStreamer& Streamer, uint32 Word)
{
	AcEnvCellBlock::FSource Source;
	if (Prepared.Contains(Word) || !Streamer.FindEnvCellBlockSource(Word, Source) || Source.Span.Count == 0)
	{
		return;
	}
	Prepared.Add(Word, UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Source = MoveTemp(Source), Changes = FServerChanges(Streamer, Word), Shapes = Features]() mutable
	{
		return Read(Source, MoveTemp(Changes), Shapes);
	}));
}

TSharedPtr<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe> FAcDungeonBlockSource::Take(
	const UAcWorldStreamer& Streamer, uint32 Word)
{
	if (UE::Tasks::TTask<FBlock>* Reading = Prepared.Find(Word))
	{
		if (const FBlock Block = Reading->GetResult()) // runs here if no worker has started it yet
		{
			Taken.Add(Word);
			return Block;
		}
		Prepared.Remove(Word);
	}
	// Not prepared, or it did not read then.
	AcEnvCellBlock::FSource Source;
	const FBlock Block = Streamer.FindEnvCellBlockSource(Word, Source) ?
		Read(Source, FServerChanges(Streamer, Word), Features) : nullptr;
	if (Block)
	{
		Prepared.Add(Word, UE::Tasks::MakeCompletedTask<FBlock>(Block));
		Taken.Add(Word);
	}
	return Block;
}

void FAcDungeonBlockSource::Release(TFunctionRef<bool(uint32 Word)> HaveFamiliesStarted)
{
	for (auto It = Taken.CreateIterator(); It; ++It)
	{
		if (HaveFamiliesStarted(*It))
		{
			Prepared.Remove(*It);
			It.RemoveCurrent();
		}
	}
}

void FAcDungeonBlockSource::Reset()
{
	ForgetAll();
	Features = MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
}

void UAcDungeonGenerationService::Initialize(const UAcWorldStreamer& InStreamer, TUniquePtr<IAcDungeonGenerationFamily> InFamily,
	TSharedPtr<FAcDungeonBlockSource> InBlocks)
{
	Blocks = InBlocks ? MoveTemp(InBlocks) : MakeShared<FAcDungeonBlockSource>();
	Streamer = &InStreamer;
	Family = MoveTemp(InFamily);
	// Every record is generated at run time (ADR 0055); the cache starts empty and gains blocks as they generate.
	Cache = MakeShared<FAcDungeonGeneratedCache, ESPMode::ThreadSafe>();
	// Start loading the family's inputs now, so they are usually in before the first dungeon is asked for.
	if (Family) { Family->HasSettled(); }
}

void UAcDungeonGenerationService::Reset()
{
	++Generation;
	Cache.Reset(); Pending.Reset(); Finished.Reset(); Built.Reset(); Generating.Reset(); Unannounced.Reset(); LastUsed.Reset();
	Deferred.Reset(); GeneratedLoads.Reset(); ReadyWaits.Reset(); AwaitingFamily.Reset();
	if (Family) { Family->Reset(); }
}

void UAcDungeonGenerationService::ForgetGenerated()
{
	if (!Cache) { return; }
	++Generation;
	Pending.Reset(); Finished.Reset(); Built.Reset(); Generating.Reset(); Unannounced.Reset(); LastUsed.Reset();
	Deferred.Reset(); GeneratedLoads.Reset(); ReadyWaits.Reset(); AwaitingFamily.Reset();
	Cache = MakeShared<FAcDungeonGeneratedCache, ESPMode::ThreadSafe>();
	if (Family) { Family->ForgetFits(); }
}

void UAcDungeonGenerationService::Regenerate()
{
	if (!Cache) { Cache = MakeShared<FAcDungeonGeneratedCache, ESPMode::ThreadSafe>(); }
	ForgetGenerated();
	if (Family)
	{
		Family->Reload();
		Family->HasSettled();
	}
}

bool UAcDungeonGenerationService::HasFit(uint32 FullCellId) const
{
	return Cache && Cache->Find(FullCellId) != INDEX_NONE;
}

void UAcDungeonGenerationService::Dress(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
	const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const int32 Record = Cache ? Cache->Find(FullCellId) : INDEX_NONE;
	if (Record == INDEX_NONE || !Family) { return; }
	Family->Dress(*this, Shell, Cell, FullCellId, Record, Slots, FindCell);
}

const FJsonObject* UAcDungeonGenerationService::FindRecord(int32 Record) const
{
	return Cache ? Cache->FindRecord(Record) : nullptr;
}

TArray<int32> UAcDungeonGenerationService::ExtraRecords(uint32 FullCellId) const
{
	return Cache ? Cache->ExtraRecords(FullCellId) : TArray<int32>();
}

void UAcDungeonGenerationService::Request(UStaticMeshComponent& Shell, int32 Record)
{
	if (!Cache) { return; }
	if (Built.Contains(Record)) { Attach(Shell, Record); return; }
	Pending.FindOrAdd(Record).Shells.AddUnique(&Shell);
	Maintain();
}

void UAcDungeonGenerationService::Prefetch(uint32 Word)
{
	if (!Cache) { return; }
	// The portal hold asks before the destination's cells are wanted: a block it waits on is in use.
	if (double* Used = LastUsed.Find(Word)) { *Used = FPlatformTime::Seconds(); }
	Generate(Word);
	// The block's records are known once it is generated; FinishGeneration prefetches again.
	if (Generating.Contains(Word)) { return; }
	for (const int32 Record : Cache->RecordsForBlock(Word))
	{
		if (!Built.Contains(Record)) { Pending.FindOrAdd(Record); }
	}
	Maintain();
}

bool UAcDungeonGenerationService::IsReady(uint32 Word)
{
	if (!Cache) { return true; }
	Prefetch(Word);
	// The streamer does not tick through all of a hold.
	FinishBuilt(Player, true);
	if (IsBuilt(Word))
	{
		ReadyWaits.Remove(Word);
		return true;
	}
	// The portal hold waits for the dressing only within its budget; past it the reveal goes ahead and
	// the late dressing (Defer / Redress, pending shells) fills the cells in as they finish.
	const double Now = FPlatformTime::Seconds();
	double& Since = ReadyWaits.FindOrAdd(Word, Now);
	if (Since < 0.0) { return true; }
	if (Now - Since < MaxReadyWaitSeconds) { return false; }
	UE_LOG(LogAcWorldStream, Warning, TEXT("%s: block %04X not ready after %.0f s; revealing, its rooms dress late"),
		Family->GetLogName(), Word, MaxReadyWaitSeconds);
	Since = -1.0;
	return true;
}

#if WITH_EDITOR
bool UAcDungeonGenerationService::IsSettled(uint32 Word) const
{
	if (!Cache)
	{
		return true;
	}
	if (!IsBuilt(Word) || Deferred.Contains(Word))
	{
		return false;
	}
	// A record a built cell asked for is still building: an extra from another block (ExtraRecords) is not among
	// this block's own records. Pending carries no cell, so any waiting shell counts; a prefetched record has none.
	for (const TPair<int32, FPending>& Entry : Pending)
	{
		for (const TWeakObjectPtr<UStaticMeshComponent>& Shell : Entry.Value.Shells)
		{
			if (Shell.IsValid())
			{
				return false;
			}
		}
	}
	return true;
}
#endif

bool UAcDungeonGenerationService::IsBuilt(uint32 Word) const
{
	if (!Cache->HasBlock(Word)) { return false; }
	for (const int32 Record : Cache->RecordsForBlock(Word))
	{
		if (!Built.Contains(Record)) { return false; }
	}
	return true;
}

void UAcDungeonGenerationService::Generate(uint32 Word)
{
	if (Cache->HasBlock(Word) || Generating.Contains(Word)) { return; }
	if (Family && !Family->HasSettled())
	{
		// Maintain starts the block once the family's inputs have loaded.
		AwaitingFamily.Add(Word);
		return;
	}
	const UAcWorldStreamer* Source = Streamer.Get();
	IAcDungeonGenerationFamily::FJob Job;
	if (Family && Source)
	{
		if (const TSharedPtr<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe> Block = Blocks->Take(*Source, Word))
		{
			Job = Family->MakeJob(Block.ToSharedRef());
		}
	}
	if (!Job)
	{
		// Nothing to fit here (or no bin-backed export): the block is ready and stays native to this family.
		// A cell deferred while the family's inputs were loading still owes the other dressing its turn.
		Cache->AddBlock(Word, {});
		RedressDeferred(Word);
		return;
	}
	Generating.Add(Word);
	TWeakObjectPtr<UAcDungeonGenerationService> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Word, Job = MoveTemp(Job), LogName = FString(Family->GetLogName()), Epoch = Generation]() mutable
	{
		const double Start = FPlatformTime::Seconds();
		AcDungeonGeneration::FGeneratedBlock Result = Job();
		UE_LOG(LogAcWorldStream, Log, TEXT("%s: generated block %04X (%d cells, %d records) in %.3f s"),
			*LogName, Word, Result.Cells.Num(), Result.Records.Num(), FPlatformTime::Seconds() - Start);
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Word, Result = MoveTemp(Result), Epoch]() mutable
		{
			if (UAcDungeonGenerationService* This = WeakThis.Get()) { This->FinishGeneration(Word, MoveTemp(Result), Epoch); }
		});
	});
}

void UAcDungeonGenerationService::FinishGeneration(uint32 Word, AcDungeonGeneration::FGeneratedBlock&& Block, uint32 Epoch)
{
	if (Epoch != Generation || !Cache) { return; }
	Generating.Remove(Word);
	Cache->AddBlock(Word, MoveTemp(Block));
	const TArray<FSoftObjectPath> Assets = Cache->BlockAssets(Word);
	if (!Assets.IsEmpty())
	{
		GeneratedLoads.Add(Word, MakeUnique<FAcPresentationAssetLoad>())->Request(Assets);
	}
	if (!Cache->RecordsForBlock(Word).IsEmpty()) { Unannounced.Add(Word); }
	// Only a block with records holds anything worth releasing; an empty one stays known (and costs nothing).
	if (!Cache->BoundRecords(Word).IsEmpty()) { LastUsed.Add(Word, FPlatformTime::Seconds()); }
	Prefetch(Word);
	AnnounceReady();
	RedressDeferred(Word);
}

void UAcDungeonGenerationService::RedressDeferred(uint32 Word)
{
	// Cells built while the block was not ready were left native; dress them now.
	TArray<FDeferred> Waiting;
	if (Deferred.RemoveAndCopyValue(Word, Waiting) && Redress)
	{
		for (const FDeferred& Cell : Waiting)
		{
			if (UStaticMeshComponent* Shell = Cell.Shell.Get(); Shell && Shell->IsRegistered()) { Redress(*Shell, Cell.FullCellId, Cell.Slots); }
		}
	}
}

void UAcDungeonGenerationService::AnnounceReady()
{
	for (auto It = Unannounced.CreateIterator(); It; ++It)
	{
		if (IsBuilt(*It))
		{
			// The release rehearsal's launch check reads this line (tools/rehearsal_launch.py olthoi_rooms).
			UE_LOG(LogAcWorldStream, Log, TEXT("%s: block %04X ready, %d owners built"), Family->GetLogName(), *It,
				Cache->RecordsForBlock(*It).Num());
			It.RemoveCurrent();
		}
	}
}

bool UAcDungeonGenerationService::IsAwaiting(uint32 FullCellId)
{
	const uint32 Word = FullCellId >> 16;
	if (!Cache || Cache->HasBlock(Word)) { return false; }
	Generate(Word);
	return !Cache->HasBlock(Word);
}

bool UAcDungeonGenerationService::Defer(UStaticMeshComponent& Shell, uint32 FullCellId, const TMap<FName, int32>& Slots)
{
	if (!IsAwaiting(FullCellId)) { return false; }
	Deferred.FindOrAdd(FullCellId >> 16).Add({&Shell, FullCellId, Slots});
	return true;
}

int32 UAcDungeonGenerationService::ReleaseUnused(const TSet<uint32>& StreamedBlocks, double Now)
{
	// A block still generating may reuse a cached fit whose sections only the cache holds strongly: releasing
	// now could leave its pinned geometry empty. Wait until no generation is in flight.
	if (!Cache || !Generating.IsEmpty()) { return 0; }
	TArray<uint32> Unused;
	for (TPair<uint32, double>& Entry : LastUsed)
	{
		if (StreamedBlocks.Contains(Entry.Key)) { Entry.Value = Now; }
		else if (Now - Entry.Value >= ReleaseDelaySeconds) { Unused.Add(Entry.Key); }
	}
	int32 Released = 0;
	bool bReleasedRecords = false;
	for (const uint32 Word : Unused)
	{
		// A record building on a worker reads its record's pieces: let it finish first.
		const bool bBuilding = Cache->BoundRecords(Word).ContainsByPredicate([this](int32 Record)
		{
			const FPending* Waiting = Pending.Find(Record);
			return Waiting && Waiting->bStarted;
		});
		if (bBuilding) { continue; }
		int32 Meshes = 0;
		const TArray<int32> Freed = Cache->RemoveBlock(Word);
		for (const int32 Record : Freed)
		{
			if (const FAcDungeonBuiltRecord* RecordBuilt = Built.Find(Record)) { Meshes += RecordBuilt->Meshes.Num(); }
			Built.Remove(Record);
			Pending.Remove(Record);
		}
		LastUsed.Remove(Word);
		GeneratedLoads.Remove(Word);
		ReadyWaits.Remove(Word);
		Deferred.Remove(Word);
		Unannounced.Remove(Word);
		bReleasedRecords |= !Freed.IsEmpty();
		Released += Meshes;
		UE_LOG(LogAcWorldStream, Log, TEXT("%s: released block %04X, %d owners, %d meshes"), Family ? Family->GetLogName() : TEXT(""),
			Word, Freed.Num(), Meshes);
	}
	// The family's cached fits point at geometry freed once built; a released block must fit afresh.
	if (bReleasedRecords && Family) { Family->ForgetFits(); }
	return Released;
}

void UAcDungeonGenerationService::Maintain()
{
	if (!Cache) { return; }
	// Settle the family as soon as its inputs load, not when the first dungeon asks (#8623).
	if (AwaitingFamily.IsEmpty() && Family) { Family->HasSettled(); }
	if (!AwaitingFamily.IsEmpty() && Family && Family->HasSettled())
	{
		// Prefetch calls back into Maintain. Take the set first: a block with nothing to generate is
		// ready at once, and walking a set still holding it recursed until the stack overflowed.
		const TSet<uint32> Settled = MoveTemp(AwaitingFamily);
		AwaitingFamily.Reset();
		for (const uint32 Word : Settled) { Prefetch(Word); }
	}
	for (const TPair<uint32, TUniquePtr<FAcPresentationAssetLoad>>& Load : GeneratedLoads)
	{
		if (!Load.Value->IsComplete()) { return; }
	}
	// Nearest first: the workers take them in this order.
	TArray<TPair<double, int32>> Waiting;
	for (const TPair<int32, FPending>& Entry : Pending)
	{
		if (!Entry.Value.bStarted) { Waiting.Emplace(GetDistanceSquared(Entry.Key), Entry.Key); }
	}
	Waiting.Sort();
	for (const TPair<double, int32>& Next : Waiting) { Begin(Next.Value); }
}

double UAcDungeonGenerationService::GetDistanceSquared(int32 Record) const
{
	double Nearest = TNumericLimits<double>::Max();
	if (const FPending* Waiting = Pending.Find(Record))
	{
		for (const TWeakObjectPtr<UStaticMeshComponent>& Weak : Waiting->Shells)
		{
			if (const UStaticMeshComponent* Shell = Weak.Get())
			{
				Nearest = FMath::Min(Nearest, Shell->Bounds.GetBox().ComputeSquaredDistanceToPoint(Player));
			}
		}
	}
	return Nearest;
}

void UAcDungeonGenerationService::FinishBuilt(const FVector& PlayerLocation, bool bCovered)
{
	Player = PlayerLocation;
	if (Finished.IsEmpty()) { return; }
	constexpr double PlaySeconds = 0.002;
	// Behind a loading screen, and for a piece the player can reach within seconds: neither may wait long.
	constexpr double UrgentSeconds = 0.004;
	constexpr double UrgentDistance = 3000.0;
	double Nearest = TNumericLimits<double>::Max();
	for (const FFinished& Entry : Finished) { Nearest = FMath::Min(Nearest, GetDistanceSquared(Entry.Record)); }
	const double Budget = bCovered ? AcHoldPacing::ScaleSeconds(UrgentSeconds, AcHoldPacing::GetBudgetScale())
		: Nearest < FMath::Square(UrgentDistance) ? UrgentSeconds : PlaySeconds;
	// Every family's records come out of one frame's time.
	static uint64 BudgetFrame = 0;
	static double SpentSeconds = 0.0;
	if (BudgetFrame != GFrameCounter)
	{
		BudgetFrame = GFrameCounter;
		SpentSeconds = 0.0;
	}
	if (SpentSeconds >= Budget) { return; }
	const double Start = FPlatformTime::Seconds();
	FinishUntil(Start + Budget - SpentSeconds);
	SpentSeconds += FPlatformTime::Seconds() - Start;
}

void UAcDungeonGenerationService::FinishUntil(double Deadline)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcDungeonFinishBuilt);
	// Nearer pieces that keep arriving may not hold one back for ever: its block could not be released.
	constexpr double LongestWaitSeconds = 10.0;
	const double Now = FPlatformTime::Seconds();
	TArray<TPair<double, int32>> Order;
	for (const FFinished& Entry : Finished)
	{
		Order.Emplace(Now - Entry.QueuedSeconds > LongestWaitSeconds ? 0.0 : GetDistanceSquared(Entry.Record), Entry.Record);
	}
	Order.Sort();
	for (const TPair<double, int32>& Next : Order)
	{
		// Finishing one can dress cells and so change the list: look each up again.
		const int32 Index = Finished.IndexOfByPredicate([&Next](const FFinished& Entry) { return Entry.Record == Next.Value; });
		if (Index != INDEX_NONE)
		{
			FFinished Entry = MoveTemp(Finished[Index]);
			Finished.RemoveAtSwap(Index);
			Finish(Entry.Record, MoveTemp(Entry.Data));
		}
		if (FPlatformTime::Seconds() >= Deadline) { return; }
	}
}

void UAcDungeonGenerationService::Begin(int32 Record)
{
	Pending[Record].bStarted = true;
	TArray<const FJsonObject*> Pieces;
	for (const TSharedPtr<FJsonValue>& Value : Cache->FindRecord(Record)->GetArrayField(TEXT("pieces")))
	{
		Pieces.Add(Value->AsObject().Get());
	}
	const TSharedRef<TArray<AcHoltburgDetailMesh::FRenderData>, ESPMode::ThreadSafe> Output =
		MakeShared<TArray<AcHoltburgDetailMesh::FRenderData>, ESPMode::ThreadSafe>();
	TWeakObjectPtr<UAcDungeonGenerationService> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Record, Pieces, Output, Source = Cache, Epoch = Generation]()
	{
		for (const FJsonObject* Piece : Pieces)
		{
			AcHoltburgDetailMesh::FRenderData& Data = Output->AddDefaulted_GetRef();
			if (Piece->HasField(TEXT("asset"))) { continue; }
			TArray<FProcMeshSection> Levels;
			if (!Source->ReadLevels(*Piece, Levels)) { break; }
			const int32 Count = Levels.Num();
			TArray<FMeshDescription> Descriptions;
			Descriptions.SetNum(Count);
			TArray<const FMeshDescription*> Pointers;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (!AcHoltburgDetailMesh::BuildDescription(MakeArrayView(&Levels[Index], 1), Descriptions[Index])) { break; }
				Pointers.Add(&Descriptions[Index]);
			}
			if (Pointers.Num() != Count) { break; }
			Data = AcHoltburgDetailMesh::BuildRenderData(Pointers, 1, AcHoltburgDetailMesh::ECpuCopy::Shape);
			if (!Data.IsValid()) { break; }
			if (BlocksCamera(*Piece)) { AcHoltburgDetailMesh::CookCollision(Data, Count - 1); }
			if (Count == 1) { continue; }
			// One swap distance between each pair of levels.
			const TArray<TSharedPtr<FJsonValue>>* Distances = nullptr;
			if (!Piece->TryGetArrayField(TEXT("swaps_cm"), Distances) || Distances->Num() != Count - 1) { Data = {}; break; }
			// Distances the generator measured (or its donor's), converted for this mesh's actual bounds.
			for (int32 Level = 1; Level < Count; ++Level)
			{
				Data.Mesh->ScreenSize[Level].Default = static_cast<float>(AcDungeonGeneration::ScreenSizeAt(
					Data.Mesh->Bounds.SphereRadius, (*Distances)[Level - 1]->AsNumber()));
			}
			Data.Mesh->ScreenSize[0].Default = FMath::Max(1.f, Data.Mesh->ScreenSize[1].Default * 1.01f);
		}
		for (AcHoltburgDetailMesh::FRenderData& Data : *Output)
		{
			AcHoltburgDetailMesh::UploadBuffers(Data);
		}
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Record, Output, Epoch]()
		{
			UAcDungeonGenerationService* This = WeakThis.Get();
			if (This && This->Generation == Epoch) { This->Finished.Add({Record, MoveTemp(*Output)}); }
		});
	});
}

void UAcDungeonGenerationService::Finish(int32 Record, TArray<AcHoltburgDetailMesh::FRenderData>&& Data)
{
	if (!Cache) { return; }
	FPending Waiting;
	if (!Pending.RemoveAndCopyValue(Record, Waiting)) { return; }
	ON_SCOPE_EXIT { AnnounceReady(); };
	// Built (or failed) once: its generated geometry is no longer needed. Building it again takes a fresh generation.
	ON_SCOPE_EXIT { Cache->ReleaseLevels(Record); };
	TArray<TObjectPtr<UStaticMesh>>& BuiltMeshes = Built.Add(Record).Meshes;
	const TArray<TSharedPtr<FJsonValue>>& Pieces = Cache->FindRecord(Record)->GetArrayField(TEXT("pieces"));
	if (Data.Num() != Pieces.Num())
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("%s: owner %d geometry failed; retaining native shell"), Family->GetLogName(), Record);
		return;
	}
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const FJsonObject& Piece = *Pieces[Index]->AsObject();
		UStaticMesh* Mesh = nullptr;
		FString Path;
		if (Piece.TryGetStringField(TEXT("asset"), Path)) { Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path); }
		else if (Data[Index].IsValid())
		{
			UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(Piece.GetStringField(TEXT("material")));
			if (Material)
			{
				Mesh = AcHoltburgDetailMesh::Create(this, MoveTemp(Data[Index]), MakeArrayView(&Material, 1),
					!RecordFlag(Piece, TEXT("untraced")));
				// The coarsest level carries collision (camera queries on structure).
				if (Mesh) { Mesh->LODForCollision = Mesh->GetNumLODs() - 1; }
			}
		}
		if (!Mesh)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("%s: owner %d piece %s unavailable; retaining native shell"),
				Family->GetLogName(), Record, *Piece.GetStringField(TEXT("name")));
			BuiltMeshes.Reset();
			return;
		}
		BuiltMeshes.Add(Mesh);
	}
	for (const TWeakObjectPtr<UStaticMeshComponent>& Weak : Waiting.Shells)
	{
		if (UStaticMeshComponent* Shell = Weak.Get(); Shell && Shell->IsRegistered()) { Attach(*Shell, Record); }
	}
	UE_LOG(LogAcWorldStream, Log, TEXT("%s: owner %d ready, %d pieces"), Family->GetLogName(), Record, BuiltMeshes.Num());
}

void UAcDungeonGenerationService::Attach(UStaticMeshComponent& Shell, int32 Record)
{
	const TArray<TObjectPtr<UStaticMesh>>& BuiltMeshes = Built[Record].Meshes;
	const FJsonObject& Specification = *Cache->FindRecord(Record);
	const FName BindingTag = Family->GetBindingTag(Specification, Record);
	if (BuiltMeshes.IsEmpty() || Shell.ComponentHasTag(BindingTag)) { return; }
	const TArray<TSharedPtr<FJsonValue>>& Pieces = Specification.GetArrayField(TEXT("pieces"));
	// Resolve the complete bundle before changing the source presentation.
	TArray<UMaterialInterface*> Materials;
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		FString Path;
		UMaterialInterface* Material = Pieces[Index]->AsObject()->TryGetStringField(TEXT("material"), Path)
			? AcTownDecorationAssets::Resolve<UMaterialInterface>(Path) : BuiltMeshes[Index]->GetMaterial(0);
		if (!Material) { return; }
		Materials.Add(Material);
	}
	const FName PieceTag = Family->GetPieceTag();
	TArray<UStaticMeshComponent*> Added;
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const FJsonObject& Piece = *Pieces[Index]->AsObject();
		FTransform Transform = FTransform::Identity;
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Piece.TryGetArrayField(TEXT("translation"), Values) && Values->Num() == 3)
		{
			Transform.SetTranslation(FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber()));
		}
		if (Piece.TryGetArrayField(TEXT("rotation"), Values) && Values->Num() == 4)
		{
			Transform.SetRotation(FQuat((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), (*Values)[2]->AsNumber(), (*Values)[3]->AsNumber()));
		}
		double Scale = 1;
		if (Piece.TryGetNumberField(TEXT("scale"), Scale))
		{
			double LengthScale = Scale;
			Piece.TryGetNumberField(TEXT("scale_z"), LengthScale);
			Transform.SetScale3D(FVector(Scale, Scale, LengthScale));
		}
		// Shallow dressing over the drawn native shell by default; a piece can keep the engine's own GI participation.
		const EAcPresentationLighting Lighting = RecordFlag(Piece, TEXT("retain_source")) ? EAcPresentationLighting::RetainSource
			: EAcPresentationLighting::SourceProxy;
		UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, BuiltMeshes[Index],
			Lighting, NAME_None, Transform);
		if (!Component)
		{
			for (UStaticMeshComponent* Created : Added) { Created->DestroyComponent(); }
			return;
		}
		Component->SetMaterial(0, Materials[Index]);
		Component->ComponentTags.Add(PieceTag);
		Component->ComponentTags.Add(FName(*Piece.GetStringField(TEXT("name"))));
		if (!BlocksCamera(Piece)) { AcUtil::OptOutOfCameraCollision(*Component); }
		if (RecordFlag(Piece, TEXT("no_shadow"))) { Component->SetCastShadow(false); }
		// Dressing over a native shell that stays drawn: the shell answers shadow and GI rays (#3444).
		if (RecordFlag(Piece, TEXT("untraced"))) { Component->SetVisibleInRayTracing(false); }
		if (RecordFlag(Piece, TEXT("gel_film")))
		{
			Component->SetTranslucentSortPriority(Component->TranslucencySortPriority + 1);
		}
		Component->SetEvaluateWorldPositionOffset(true);
		const TSharedPtr<FJsonObject>* Parameters = nullptr;
		if (Piece.TryGetObjectField(TEXT("parameters"), Parameters))
		{
			if (UMaterialInstanceDynamic* Material = Component->CreateDynamicMaterialInstance(0))
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Parameter : (*Parameters)->Values)
				{
					if (Parameter.Value->Type == EJson::Number) { Material->SetScalarParameterValue(FName(*Parameter.Key), Parameter.Value->AsNumber()); }
					else if (Parameter.Value->Type == EJson::Array && Parameter.Value->AsArray().Num() >= 3)
					{
						const TArray<TSharedPtr<FJsonValue>>& Colour = Parameter.Value->AsArray();
						Material->SetVectorParameterValue(FName(*Parameter.Key), FLinearColor(Colour[0]->AsNumber(), Colour[1]->AsNumber(), Colour[2]->AsNumber()));
					}
				}
			}
		}
		Added.Add(Component);
	}
	if (RecordFlag(Specification, TEXT("replace_source")))
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Shell, nullptr, EAcPresentationLighting::SourceProxy);
	}
	Family->OnAttached(Shell, Specification, Added);
	Shell.ComponentTags.AddUnique(BindingTag);
}
