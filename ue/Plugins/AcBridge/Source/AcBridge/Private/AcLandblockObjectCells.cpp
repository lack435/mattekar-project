#include "AcLandblockObjectCells.h"

static constexpr int32 AcObjectCellsHeaderBytes = 12;
static constexpr int32 AcObjectCellsRecordBytes = 8;

static uint16 ReadObjectCellsU16(const uint8* Bytes)
{
	return static_cast<uint16>(Bytes[0] | (Bytes[1] << 8));
}

static uint32 ReadObjectCellsU32(const uint8* Bytes)
{
	return static_cast<uint32>(Bytes[0]) | (static_cast<uint32>(Bytes[1]) << 8) |
		(static_cast<uint32>(Bytes[2]) << 16) | (static_cast<uint32>(Bytes[3]) << 24);
}

bool FAcLandblockObjectCells::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	Cells.Reset();
	if (Bytes.Num() < AcObjectCellsHeaderBytes || FMemory::Memcmp(Bytes.GetData(), "ACOC", 4) != 0)
	{
		OutError = TEXT("not an ACOC blob");
		return false;
	}
	const uint32 Version = ReadObjectCellsU32(Bytes.GetData() + 4);
	if (Version != 1)
	{
		OutError = FString::Printf(TEXT("unsupported ACOC version %u"), Version);
		return false;
	}
	const uint32 Count = ReadObjectCellsU32(Bytes.GetData() + 8);
	if (static_cast<int64>(Count) * AcObjectCellsRecordBytes != Bytes.Num() - AcObjectCellsHeaderBytes)
	{
		OutError = FString::Printf(TEXT("ACOC count %u disagrees with its %d bytes"), Count, Bytes.Num());
		return false;
	}
	Cells.Reserve(static_cast<int32>(Count));
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const uint8* Record = Bytes.GetData() + AcObjectCellsHeaderBytes + Index * AcObjectCellsRecordBytes;
		const uint16 Word = ReadObjectCellsU16(Record);
		const uint16 Cell = ReadObjectCellsU16(Record + 2);
		const uint32 PlacementId = ReadObjectCellsU32(Record + 4);
		if (Cell < 0x0100 || PlacementId == 0)
		{
			Cells.Reset();
			OutError = FString::Printf(TEXT("ACOC record %u names cell 0x%04X, placement %u"), Index, Cell, PlacementId);
			return false;
		}
		Cells.Add((static_cast<uint64>(Word) << 32) | PlacementId, Cell);
	}
	return true;
}

uint32 FAcLandblockObjectCells::FindCell(uint32 LandblockWord, uint32 PlacementId) const
{
	if (PlacementId == 0) { return 0; }
	const uint16* Cell = Cells.Find((static_cast<uint64>(LandblockWord & 0xFFFFu) << 32) | PlacementId);
	return Cell ? ((LandblockWord & 0xFFFFu) << 16) | *Cell : 0;
}
