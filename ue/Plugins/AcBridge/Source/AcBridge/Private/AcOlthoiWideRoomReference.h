#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"

struct FAcEnvCell;
struct FProcMeshSection;

/**
 * An ACOF v1 reference the Python oracle wrote (python -m tools.world_art.olthoi_wide_room_cache), read
 * only by the parity command (ac.OlthoiWideRoomParity) to check the run-time generator. The rooms the game
 * shows come from the generator alone (ADR 0055); native fitting data never enters the shipped Base.
 */
class FAcOlthoiWideRoomReference final
{
public:
	bool Load(const FString& Path);
	bool Parse(TArray<uint8>&& Data);
	/** The cell's record when its recorded shape, finishes, pose and neighbours still match Cell, else INDEX_NONE. */
	int32 Find(uint32 FullCellId, const FAcEnvCell& Cell) const;
	const FJsonObject* FindRecord(int32 Index) const;
	/** The route records bound beside the cell's own, in binding order. */
	TArray<int32> RouteRecords(uint32 FullCellId) const;
	/** One piece's level bytes, decompressed. */
	bool ReadRawLevels(const FJsonObject& Piece, TArray<uint8>& OutRaw) const;
	bool ReadLevels(const FJsonObject& Piece, TArray<FProcMeshSection>& OutLevels) const;
	/** The cell bindings in one block, (full cell id, record), in index order. */
	TArray<TPair<uint32, int32>> CellsForBlock(uint32 Word) const;

private:
	TArray<uint8> Bytes;
	TSharedPtr<FJsonObject> Cells;
	TArray<TSharedPtr<FJsonValue>> OwnerRecords;
	TMap<uint32, TArray<TPair<uint32, int32>>> BlockCells;
	int64 BodyOffset = 0;
};
