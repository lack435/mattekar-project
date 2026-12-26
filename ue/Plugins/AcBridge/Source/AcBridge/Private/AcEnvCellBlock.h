#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FAcEnvCellPortals;

/**
 * One landblock's rooms as the export holds them, before any server DAT overlay. The largest hold several hundred rooms and
 * take 15 to 25 ms to read while an arrival keeps every worker allocating, so a read runs on any thread (#9328).
 */
namespace AcEnvCellBlock
{
	/** Everything one read needs, copied from the streamer, so that a reload during the read changes nothing under it. */
	struct FSource
	{
		FString Path;
		/** Empty for a landblock without rooms. */
		FAcPlacementBin::FSpan Span;
		uint32 LandblockWord = 0;
		uint32 PlacementRecordBytes = 0;
		bool bHasPlacementIds = false;
		/** Never changed once loaded; a reload replaces it. */
		TSharedPtr<const FAcEnvCellPortals, ESPMode::ThreadSafe> Portals;
	};

	void ParsePlacementRecords(const uint8* Records, uint32 Count, bool bHasPlacementIds, TArray<FAcScenePlacement>& Out);
	/** Any thread: the rooms in a block's bytes, in file order, without their openings. Stops at a truncated room. */
	void Decode(TConstArrayView<uint8> Bytes, uint32 Count, uint32 PlacementRecordBytes, bool bHasPlacementIds,
		TArray<TPair<uint16, FAcEnvCell>>& OutCells);
	/** Any thread: read the block through a file handle of its own, openings included, in file order by full cell id. */
	bool Read(const FSource& Source, TArray<TPair<uint32, FAcEnvCell>>& OutCells);
}
