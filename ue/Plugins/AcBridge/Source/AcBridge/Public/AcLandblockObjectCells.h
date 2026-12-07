#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

/**
 * datpipe's landblock_object_cells.bin (ACOC v1, LandblockObjectCells.cs): the landblock statics
 * whose origin stands inside one of their landblock's EnvCells (retail CEnvCell::point_in_cell).
 * Retail lists some interior fixtures -- ceiling lanterns, shop lamps -- among the landblock's
 * outdoor statics, so the placement list alone cannot say a lamp is indoors (#3080).
 */
class FAcLandblockObjectCells
{
public:
	/** Replace the set from an ACOC v1 blob; on failure the set is left empty. */
	bool Parse(TConstArrayView<uint8> Bytes, FString& OutError);

	/** The full id of the EnvCell containing this landblock static, or 0 when it stands outside. */
	uint32 FindCell(uint32 LandblockWord, uint32 PlacementId) const;

	int32 Num() const { return Cells.Num(); }

private:
	/** (landblock word << 32 | placement id) -> cell index. */
	TMap<uint64, uint16> Cells;
};
