#include "AcCore/AcPhysicsDat.h"

#include "AcDatReader.h"
#include <utility>

namespace AcCore
{
	static bool ReadLandBlockInfo(const uint8_t* Bytes, size_t Size, FDatLandBlockInfo& OutRecord, bool bReadStatics)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatLandBlockInfo Record;
		Record.Id = Reader.U32();
		if ((Record.Id & 0xFFFF) != 0xFFFE)
		{
			return false;
		}
		Reader.Skip(4); // EnvCell count.
		const size_t StaticCount = Reader.LimitedCount(32, MaximumStaticObjects);
		if (bReadStatics)
		{
			Record.Statics.resize(StaticCount);
			for (FDatStaticObject& Object : Record.Statics)
			{
				Object = {Reader.U32(), Reader.Frame()};
			}
		}
		else
		{
			Reader.Skip(StaticCount * 32);
		}
		const uint32_t Counts = Reader.U32();
		Record.Buildings.resize(Reader.Count(Counts & 0xFFFF, 40));
		for (FDatBuilding& Building : Record.Buildings)
		{
			Building.ModelId = Reader.U32();
			Building.Position = Reader.Frame();
			Reader.Skip(4); // Building leaves.
			Building.Entrances.resize(Reader.LimitedCount(8, MaximumShortIds));
			for (FDatBuildingEntrance& Entrance : Building.Entrances)
			{
				Entrance.Flags = Reader.U16();
				Entrance.OtherCellId = Reader.U16();
				Entrance.OtherPortalId = Reader.I16();
				Entrance.VisibleCells.resize(Reader.Count(Reader.U16(), 2));
				for (uint16_t& Cell : Entrance.VisibleCells)
				{
					Cell = Reader.U16();
				}
				Reader.Align();
			}
		}
		if (Counts & 0x10000)
		{
			Reader.Skip(Reader.Count(Reader.U32() & 0xFFFF, 8) * 8); // Restrictions.
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = std::move(Record);
		return true;
	}

	bool DecodeDatLandBlockInfo(const uint8_t* Bytes, size_t Size, FDatLandBlockInfo& OutRecord)
	{
		return ReadLandBlockInfo(Bytes, Size, OutRecord, true);
	}

	bool DecodeDatBuildingEntrances(const uint8_t* Bytes, size_t Size, std::vector<FDatBuilding>& OutBuildings)
	{
		FDatLandBlockInfo Record;
		OutBuildings.clear();
		if (!ReadLandBlockInfo(Bytes, Size, Record, false))
		{
			return false;
		}
		OutBuildings = std::move(Record.Buildings);
		return true;
	}

	bool DecodeDatEnvCell(const uint8_t* Bytes, size_t Size, FDatEnvCell& OutRecord)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatEnvCell Record{};
		Record.Id = Reader.U32();
		const uint32_t CellNumber = Record.Id & 0xFFFF;
		if (CellNumber < 0x0100 || CellNumber >= 0xFFFE)
		{
			return false;
		}
		Record.Flags = Reader.U32();
		Reader.Skip(4); // Repeated cell id.
		const size_t SurfaceCount = Reader.U8();
		const uint32_t PortalCount = Reader.U8();
		const uint32_t VisibleCount = Reader.U16();
		Record.Surfaces.resize(SurfaceCount);
		for (uint32_t& Surface : Record.Surfaces)
		{
			Surface = 0x08000000u | Reader.U16();
		}
		Record.EnvironmentId = 0x0D000000 | Reader.U16();
		Record.CellStructure = Reader.U16();
		Record.Position = Reader.Frame();
		Record.Portals.resize(Reader.Count(PortalCount, 8));
		for (FDatCellPortal& Portal : Record.Portals)
		{
			Portal = {Reader.U16(), Reader.U16(), Reader.U16(), Reader.I16()};
		}
		Record.VisibleCells.resize(Reader.Count(VisibleCount, 2));
		for (uint16_t& Cell : Record.VisibleCells)
		{
			Cell = Reader.U16();
		}
		if (Record.Flags & 2)
		{
			Record.StaticObjects.resize(Reader.LimitedCount(32, MaximumStaticObjects));
			for (FDatStaticObject& Object : Record.StaticObjects)
			{
				Object = {Reader.U32(), Reader.Frame()};
			}
		}
		if (Record.Flags & 8)
		{
			Record.RestrictionObjectId = Reader.U32();
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = std::move(Record);
		return true;
	}

	bool DecodeDatLandBlock(const uint8_t* Bytes, size_t Size, FDatLandBlock& OutRecord)
	{
		OutRecord = {};
		FDatReader Reader(Bytes, Size);
		FDatLandBlock Record{};
		Record.Id = Reader.U32();
		if ((Record.Id & 0xFFFF) != 0xFFFF)
		{
			return false;
		}
		Record.bHasObjects = Reader.U32() != 0;
		for (uint16_t& Terrain : Record.Terrain)
		{
			Terrain = Reader.U16();
		}
		for (uint8_t& Height : Record.Heights)
		{
			Height = Reader.U8();
		}
		Reader.Align();
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutRecord = Record;
		return true;
	}

	bool DecodeDatLandHeightTable(const uint8_t* Bytes, size_t Size, std::array<float, 256>& OutHeights)
	{
		FDatReader Reader(Bytes, Size);
		return ReadDatRegionHeights(Reader, OutHeights);
	}

	bool ReadDatRegionHeights(FDatReader& Reader, std::array<float, 256>& OutHeights)
	{
		OutHeights = {};
		const uint32_t Id = Reader.U32();
		Reader.Skip(4); // Region number.
		if (Id >> 24 != 0x13 || Reader.U32() != 3)
		{
			return false;
		}
		Reader.SkipPackedString();
		Reader.Skip(32); // Legacy land definitions.
		std::array<float, 256> Heights{};
		for (float& Height : Heights)
		{
			Height = Reader.Float();
		}
		if (!Reader.IsValid())
		{
			return false;
		}
		OutHeights = Heights;
		return true;
	}
}
