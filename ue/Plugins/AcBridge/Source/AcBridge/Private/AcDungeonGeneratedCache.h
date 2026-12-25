#pragma once

#include "AcDungeonGeneration.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

struct FProcMeshSection;

/**
 * One family's generated blocks for a session (ADR 0055, #4449): which record each generated cell binds,
 * and the in-memory levels of every generated piece. Records index the order they were first added.
 * The game thread adds blocks; the mesh workers read levels while it does.
 */
class FAcDungeonGeneratedCache final
{
public:
	/** Merge one block's generation. A record object an earlier block added keeps its index. Game thread. */
	void AddBlock(uint32 Word, AcDungeonGeneration::FGeneratedBlock&& Block);
	bool HasBlock(uint32 Word) const { return Blocks.Contains(Word); }
	/** The cell's owner record, or INDEX_NONE. A generated record was fit to this very cell, so it needs no pose check. */
	int32 Find(uint32 FullCellId) const;
	const FJsonObject* FindRecord(int32 Index) const;
	/** The records dressed beside the cell's own, in binding order. */
	TArray<int32> ExtraRecords(uint32 FullCellId) const;
	/** The owner records of the block's cells, each once, in binding order. */
	TArray<int32> RecordsForBlock(uint32 Word) const;
	/** Every material and saved asset the block's records name: the block's asset admission. */
	TArray<FSoftObjectPath> BlockAssets(uint32 Word) const;
	/** Thread-safe: one generated piece's level bytes. */
	bool ReadRawLevels(const FJsonObject& Piece, TArray<uint8>& OutRaw) const;
	/** Thread-safe: one generated piece's levels, as built or decoded from its bytes. */
	bool ReadLevels(const FJsonObject& Piece, TArray<FProcMeshSection>& OutLevels) const;
	/** Game thread, once a record's meshes are built: drop its pieces' generated geometry (a session builds a record once). */
	void ReleaseLevels(int32 Record);
	/**
	 * Game thread: forget a block (#8590). Its records no other block still binds (as owner or extra) are freed:
	 * FindRecord answers null for them, and they are returned so the caller can drop what it built from them.
	 */
	TArray<int32> RemoveBlock(uint32 Word);
	/** The records the block's cells bind, as owner or extra, each once. */
	TArray<int32> BoundRecords(uint32 Word) const;

private:
	/** Forget these pieces' geometry; a worker frees it. */
	void DropLevels(const TArray<const FJsonObject*>& Pieces);
	struct FBoundCell
	{
		int32 Record = INDEX_NONE;
		TArray<int32> Extras;
	};
	TSet<uint32> Blocks;
	TMap<uint32, FBoundCell> Cells;
	/** Bound cells by block, for RecordsForBlock. */
	TMap<uint32, TArray<uint32>> BlockCells;
	TArray<TSharedPtr<FJsonObject>> Records;
	TMap<const FJsonObject*, int32> RecordIndex;
	/** Read by the mesh workers while the game thread appends. */
	mutable FRWLock LevelsLock;
	TMap<const FJsonObject*, TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>> Levels;
	TMap<const FJsonObject*, TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>> Sections;
};
