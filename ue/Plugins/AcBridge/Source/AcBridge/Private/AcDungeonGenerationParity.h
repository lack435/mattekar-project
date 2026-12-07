#pragma once

#if WITH_EDITOR
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

/**
 * The family-agnostic half of a generated family's parity and order-independence checks (#4449): the
 * orders a check visits blocks in, and the comparison of two generated records with their pieces' levels.
 * A live session visits blocks in any order, so a family's session cache must give the same records
 * whichever block fills it first; ac.OlthoiWideRoomParity is the first user.
 */
namespace AcDungeonGenerationParity
{
	/** One piece's level bytes, as a record's source stores them. */
	using FLevelReader = TFunctionRef<bool(const FJsonObject& Piece, TArray<uint8>& OutRaw)>;

	/** The block orders: file (the export's), reverse, or shuffle (seeded). */
	bool IsBlockOrder(const FString& Order);
	void OrderBlocks(TArray<uint32>& Words, const FString& Order, int32 Seed);

	/**
	 * Whether two records match: every field but the levels' storage (offset, size, raw_size,
	 * generated_levels) to float64 rounding, lights within 1e-3 and swaps_cm within 1e-3 relative; then
	 * each generated piece's levels: positions within 0.01 cm, UVs 1e-4, colours 1/255, counts and indices
	 * identical. OutDetail names the first difference.
	 */
	bool SameRecord(const FJsonObject& Expected, FLevelReader ReadExpected, const FJsonObject& Actual, FLevelReader ReadActual,
		FString& OutDetail);
}
#endif
