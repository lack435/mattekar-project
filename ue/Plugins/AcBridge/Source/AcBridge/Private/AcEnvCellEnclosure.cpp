#include "AcEnvCellEnclosure.h"

#include "AcWorldStreamerTypes.h"

bool AcEnvCellEnclosure::IsBuildingRoom(const TMap<uint32, FAcEnvCell>& Cells, uint32 FullCellId)
{
	const FAcEnvCell* Start = Cells.Find(FullCellId);
	bool bSeenOutside = false;
	if (!Start || !Start->TryGetSeenOutside(bSeenOutside) || bSeenOutside)
	{
		return false;
	}
	const uint32 Block = FullCellId & 0xFFFF0000u;
	TArray<uint32, TInlineAllocator<MaxBuildingRoomCells + 1>> Region{FullCellId};
	bool bOpensOntoSurface = false;
	for (int32 Next = 0; Next < Region.Num(); ++Next)
	{
		const FAcEnvCell* Cell = Cells.Find(Region[Next]);
		if (!Cell)
		{
			continue;
		}
		for (const FAcEnvCellPortal& Portal : Cell->Portals)
		{
			if (Portal.OtherCell == 0xFFFF)
			{
				continue;
			}
			const uint32 OtherId = Block | Portal.OtherCell;
			const FAcEnvCell* Other = Cells.Find(OtherId);
			bool bOtherSeenOutside = false;
			if (!Other || !Other->TryGetSeenOutside(bOtherSeenOutside))
			{
				continue;
			}
			if (bOtherSeenOutside)
			{
				bOpensOntoSurface = true;
			}
			else if (!Region.Contains(OtherId))
			{
				if (Region.Num() == MaxBuildingRoomCells)
				{
					return false;
				}
				Region.Add(OtherId);
			}
		}
	}
	return bOpensOntoSurface;
}

static bool SeesEnclosedCellsOnly(const TMap<uint32, FAcEnvCell>& Cells, uint32 Block, const FAcEnvCell& Cell)
{
	bool bSeenOutside = false;
	if (!Cell.TryGetSeenOutside(bSeenOutside) || bSeenOutside)
	{
		return false;
	}
	for (const int32 Index : Cell.Visible)
	{
		const FAcEnvCell* Other = Cells.Find(Block | static_cast<uint32>(Index));
		if (!Other || !Other->TryGetSeenOutside(bSeenOutside) || bSeenOutside)
		{
			return false;
		}
	}
	return true;
}

bool AcEnvCellEnclosure::IsSkyOutOfSight(const TMap<uint32, FAcEnvCell>& Cells, uint32 FullCellId)
{
	const uint32 Block = FullCellId & 0xFFFF0000u;
	const FAcEnvCell* Start = Cells.Find(FullCellId);
	if (!Start || !SeesEnclosedCellsOnly(Cells, Block, *Start))
	{
		return false;
	}
	for (const int32 Index : Start->Visible)
	{
		if (!SeesEnclosedCellsOnly(Cells, Block, Cells.FindChecked(Block | static_cast<uint32>(Index))))
		{
			return false;
		}
	}
	return true;
}
