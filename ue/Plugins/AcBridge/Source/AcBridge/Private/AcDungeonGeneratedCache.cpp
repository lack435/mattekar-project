#include "AcDungeonGeneratedCache.h"

#include "Dom/JsonValue.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "ProceduralMeshComponent.h"

void FAcDungeonGeneratedCache::AddBlock(uint32 Word, AcDungeonGeneration::FGeneratedBlock&& Block)
{
	Blocks.Add(Word);
	{
		FWriteScopeLock Guard(LevelsLock);
		Levels.Append(Block.Levels);
		Sections.Append(Block.Sections);
	}
	// A record object shared with an earlier block keeps its index, and so its built meshes.
	TArray<int32> Indices;
	for (const TSharedPtr<FJsonObject>& Record : Block.Records)
	{
		int32 Index = INDEX_NONE;
		if (const int32* Known = Record ? RecordIndex.Find(Record.Get()) : nullptr) { Index = *Known; }
		else if (Record)
		{
			Index = Records.Add(Record);
			RecordIndex.Add(Record.Get(), Index);
		}
		Indices.Add(Index);
	}
	for (const AcDungeonGeneration::FGeneratedBlock::FCell& Cell : Block.Cells)
	{
		if ((Cell.FullCellId >> 16) != Word || !Indices.IsValidIndex(Cell.Record) || Indices[Cell.Record] == INDEX_NONE) { continue; }
		FBoundCell& Bound = Cells.Add(Cell.FullCellId);
		BlockCells.FindOrAdd(Word).AddUnique(Cell.FullCellId);
		Bound.Record = Indices[Cell.Record];
		for (const int32 Extra : Cell.Extras)
		{
			if (Indices.IsValidIndex(Extra) && Indices[Extra] != INDEX_NONE) { Bound.Extras.Add(Indices[Extra]); }
		}
	}
}

int32 FAcDungeonGeneratedCache::Find(uint32 FullCellId) const
{
	const FBoundCell* Bound = Cells.Find(FullCellId);
	return Bound ? Bound->Record : INDEX_NONE;
}

const FJsonObject* FAcDungeonGeneratedCache::FindRecord(int32 Index) const
{
	return Records.IsValidIndex(Index) ? Records[Index].Get() : nullptr;
}

TArray<int32> FAcDungeonGeneratedCache::ExtraRecords(uint32 FullCellId) const
{
	TArray<int32> Result;
	if (const FBoundCell* Bound = Cells.Find(FullCellId))
	{
		for (const int32 Index : Bound->Extras) { if (FindRecord(Index)) { Result.AddUnique(Index); } }
	}
	return Result;
}

TArray<int32> FAcDungeonGeneratedCache::RecordsForBlock(uint32 Word) const
{
	TArray<int32> Result;
	if (const TArray<uint32>* BlockCellIds = BlockCells.Find(Word))
	{
		for (const uint32 Cell : *BlockCellIds) { Result.AddUnique(Cells[Cell].Record); }
	}
	return Result;
}

static void AddRecordAssets(const FJsonObject& Record, TArray<FSoftObjectPath>& OutAssets)
{
	for (const TSharedPtr<FJsonValue>& Value : Record.GetArrayField(TEXT("pieces")))
	{
		for (const TCHAR* Field : {TEXT("asset"), TEXT("material")})
		{
			FString Path;
			if (Value->AsObject()->TryGetStringField(Field, Path)) { OutAssets.AddUnique(FSoftObjectPath(Path + TEXT(".") + FPaths::GetBaseFilename(Path))); }
		}
	}
}

TArray<FSoftObjectPath> FAcDungeonGeneratedCache::BlockAssets(uint32 Word) const
{
	TArray<FSoftObjectPath> Result;
	TSet<int32> Seen;
	if (const TArray<uint32>* BlockCellIds = BlockCells.Find(Word))
	{
		for (const uint32 Cell : *BlockCellIds)
		{
			const FBoundCell& Bound = Cells[Cell];
			TArray<int32> BoundRecords{Bound.Record};
			BoundRecords.Append(Bound.Extras);
			for (const int32 Record : BoundRecords)
			{
				bool bSeen = false;
				Seen.Add(Record, &bSeen);
				if (const FJsonObject* Object = bSeen ? nullptr : FindRecord(Record)) { AddRecordAssets(*Object, Result); }
			}
		}
	}
	return Result;
}

bool FAcDungeonGeneratedCache::ReadRawLevels(const FJsonObject& Piece, TArray<uint8>& OutRaw) const
{
	TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe> Found;
	{
		FReadScopeLock Guard(LevelsLock);
		if (const TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>* Stored = Levels.Find(&Piece)) { Found = *Stored; }
	}
	if (!Found) { return false; }
	OutRaw = *Found;
	return true;
}

void FAcDungeonGeneratedCache::ReleaseLevels(int32 Record)
{
	const FJsonObject* Object = FindRecord(Record);
	if (!Object) { return; }
	FWriteScopeLock Guard(LevelsLock);
	for (const TSharedPtr<FJsonValue>& Piece : Object->GetArrayField(TEXT("pieces")))
	{
		Levels.Remove(Piece->AsObject().Get());
		Sections.Remove(Piece->AsObject().Get());
	}
}

bool FAcDungeonGeneratedCache::ReadLevels(const FJsonObject& Piece, TArray<FProcMeshSection>& OutLevels) const
{
	{
		FReadScopeLock Guard(LevelsLock);
		if (const TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>* Built = Sections.Find(&Piece))
		{
			OutLevels = **Built;
			return !OutLevels.IsEmpty() && OutLevels.Num() <= AcDungeonGeneration::MaxLevels;
		}
	}
	TArray<uint8> Raw;
	return ReadRawLevels(Piece, Raw) && AcDungeonGeneration::DecodeLevels(Raw, OutLevels);
}
