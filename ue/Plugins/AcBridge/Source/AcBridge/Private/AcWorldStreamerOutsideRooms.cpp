// Which of a landblock's SeenOutside rooms exist for a viewer outside them (#9343).

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsDat.h"

#include <filesystem>

void UAcWorldStreamer::CollectRoomsSeenFromOutside(TConstArrayView<uint16> SeenOutsideRooms,
	const std::vector<AcCore::FDatBuilding>& Buildings, TArray<uint16>& OutRooms)
{
	OutRooms.Reset();
	TSet<uint16> Listed;
	for (const AcCore::FDatBuilding& Building : Buildings)
	{
		for (const AcCore::FDatBuildingEntrance& Entrance : Building.Entrances)
		{
			Listed.Add(Entrance.OtherCellId);
			for (const uint16 Cell : Entrance.VisibleCells)
			{
				Listed.Add(Cell);
			}
		}
	}
	for (const uint16 Room : SeenOutsideRooms)
	{
		if (Listed.Contains(Room))
		{
			OutRooms.Add(Room);
		}
	}
}

const TArray<uint16>& UAcWorldStreamer::FindRoomsSeenFromOutside(uint32 LandblockWord)
{
	static const TArray<uint16> None;
	const TArray<uint16>* SeenOutsideRooms = State().BuildingCellsByBlock.Find(LandblockWord);
	if (!SeenOutsideRooms)
	{
		return None;
	}
	if (const TArray<uint16>* Known = State().RoomsSeenFromOutside.Find(LandblockWord))
	{
		return *Known;
	}
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty())
	{
		return *SeenOutsideRooms; // the retail client's backend: no DATs to ask
	}
	return State().RoomsSeenFromOutside.Add(LandblockWord, ReadRoomsSeenFromOutside(LandblockWord, *SeenOutsideRooms));
}

TArray<uint16> UAcWorldStreamer::ReadRoomsSeenFromOutside(uint32 LandblockWord,
	TConstArrayView<uint16> SeenOutsideRooms) const
{
	const FString* Directory = FindWorldDatDirectory();
	if (!Directory || Directory->IsEmpty())
	{
		return TArray<uint16>(SeenOutsideRooms);
	}
	constexpr size_t MaximumRecordBytes = 4 * 1024 * 1024;
	const uint32 InfoId = (LandblockWord << 16) | 0xFFFEu;
	const std::filesystem::path CellDat(*(*Directory / TEXT("client_cell_1.dat")));
	std::vector<uint8> Bytes;
	std::vector<AcCore::FDatBuilding> Buildings;
	const AcCore::EDatOverlayRecord Overlay = AcCore::ReadWorldDatOverlayRecord(InfoId, Bytes);
	bool bKnown = Overlay == AcCore::EDatOverlayRecord::Purged;
	if (Overlay == AcCore::EDatOverlayRecord::Available ||
		(Overlay == AcCore::EDatOverlayRecord::Absent &&
			AcCore::FDatContainer::ReadInstalledRecord(CellDat, InfoId, Bytes, MaximumRecordBytes)))
	{
		bKnown = AcCore::DecodeDatBuildingEntrances(Bytes.data(), Bytes.size(), Buildings);
	}
	else if (Overlay == AcCore::EDatOverlayRecord::Absent)
	{
		// A block may have rooms and no record of its buildings; the ground it always has tells that from an unreadable DAT.
		bKnown = AcCore::FDatContainer::ReadInstalledRecord(CellDat, InfoId | 1u, Bytes, MaximumRecordBytes);
	}
	if (!bKnown)
	{
		return TArray<uint16>(SeenOutsideRooms);
	}
	TArray<uint16> Rooms;
	CollectRoomsSeenFromOutside(SeenOutsideRooms, Buildings, Rooms);
	return Rooms;
}

void UAcWorldStreamer::ForgetRoomsSeenFromOutside(uint32 LandblockWord)
{
	if (State().RoomsSeenFromOutside.Remove(LandblockWord))
	{
		State().StreamSteadyKey = {};
	}
}

bool UAcWorldStreamer::IsRoomUnseenFromOutside(uint32 CellId) const
{
	const uint32 LandblockWord = CellId >> 16;
	const uint16 Room = static_cast<uint16>(CellId);
	const TArray<uint16>* Seen = State().RoomsSeenFromOutside.Find(LandblockWord);
	const TArray<uint16>* SeenOutsideRooms = State().BuildingCellsByBlock.Find(LandblockWord);
	return Seen && SeenOutsideRooms && SeenOutsideRooms->Contains(Room) && !Seen->Contains(Room) &&
		!State().EnvCellActors.Contains(CellId) && !State().PendingEnvCellBuilds.Contains(CellId);
}
