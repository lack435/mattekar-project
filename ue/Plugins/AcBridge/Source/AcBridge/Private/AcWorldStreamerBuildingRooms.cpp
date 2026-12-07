#include "AcWorldStreamer.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Util/AcFrameMath.h"

// A building's rooms for its shell's Lumen cards (#4095): the shell's room side is carded only
// where one of these rooms, or open air, sees it (FRuntimeMeshGeometry::bCardsFromBothWindings).

// A placed frame in the landblock's UE frame: C = (x,-y,z) * 100 from the landblock origin, the
// rotation conjugated by C, exactly as the streamer places buildings and cells.
static FTransform3f LandblockFrame(const FVector& AcPos, const FQuat& AcRot)
{
	return FTransform3f(
		FQuat4f(AcRot.X, -AcRot.Y, AcRot.Z, -AcRot.W),
		FVector3f(AcPos.X, -AcPos.Y, AcPos.Z) * AcUtil::AcToUe);
}

void UAcWorldStreamer::MarkBuildingShell(uint32 LandblockWord, const FAcScenePlacement& Building)
{
	if (!Assets)
	{
		return;
	}
	Assets->MarkBuildingShellSetup(Building.ModelId, [this, LandblockWord, &Building](TArray<FAcShellRoom>& OutRooms)
	{
		return GatherBuildingShellRooms(LandblockWord, Building, OutRooms);
	});
}

bool UAcWorldStreamer::GatherBuildingShellRooms(uint32 LandblockWord, const FAcScenePlacement& Building,
	TArray<FAcShellRoom>& OutRooms) const
{
	OutRooms.Reset();
	// A building's cells share its frame (the prefab light service groups them the same way).
	constexpr double SameFrameMeters = 0.01;
	const FTransform3f BuildingFrame = LandblockFrame(Building.AcPos, Building.AcRot);
	TArray<TPair<uint16, FAcShellRoom>> Ordered;
	auto Consider = [&](uint16 Index, const FAcEnvCell& Cell)
	{
		if (!Cell.AcPos.Equals(Building.AcPos, SameFrameMeters))
		{
			return;
		}
		FAcShellRoom Room;
		Room.ShapeKey = Cell.ShapeKey;
		Room.CellToShell = LandblockFrame(Cell.AcPos, Cell.AcRot).GetRelativeTransform(BuildingFrame);
		Ordered.Emplace(Index, Room);
	};
	bool bRead = false;
	if (EnvCellsBin.IsBacked())
	{
		TArray<TPair<uint16, FAcEnvCell>> Cells;
		uint32 Declared = 0;
		bRead = ReadEnvCellBlock(LandblockWord, Cells, Declared);
		if (bRead)
		{
			for (const TPair<uint16, FAcEnvCell>& Cell : Cells) { Consider(Cell.Key, Cell.Value); }
		}
	}
	if (!bRead)
	{
		// The cells already parsed for this landblock, when its bin read failed or there is no bin.
		for (const TPair<uint32, FAcEnvCell>& Cell : EnvCellsByCell)
		{
			if ((Cell.Key >> 16) == LandblockWord)
			{
				Consider(static_cast<uint16>(Cell.Key & 0xFFFF), Cell.Value);
				bRead = true;
			}
		}
	}
	if (!bRead && EnvCellsBin.IsBacked())
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("building shell 0x%08X: cells of 0x%04X did not read; its whole room side is carded"),
			Building.ModelId, LandblockWord);
		return false;
	}
	// Cell index order: the rooms enter the shell's cache key.
	Ordered.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
	OutRooms.Reserve(Ordered.Num());
	for (const TPair<uint16, FAcShellRoom>& Room : Ordered) { OutRooms.Add(Room.Value); }
	return true;
}
