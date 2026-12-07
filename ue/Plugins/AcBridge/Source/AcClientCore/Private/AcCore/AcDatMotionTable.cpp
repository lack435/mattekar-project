#include "AcCore/AcDatMotionTable.h"

#include "AcDatReader.h"
#include <utility>

namespace AcCore
{
	static FDatMotionMap ReadMotionMap(FDatReader& Reader)
	{
		FDatMotionMap Motions;
		const size_t Count = Reader.Count(8);
		for (size_t Index = 0; Index < Count && Reader.IsValid(); ++Index)
		{
			const uint32_t Key = Reader.U32();
			const uint8_t ClipCount = Reader.U8();
			FDatMotion Motion{};
			Motion.Behavior = Reader.U8();
			Motion.Presence = Reader.U8();
			Reader.Align();
			Motion.Clips.resize(Reader.Count(ClipCount, 16));
			for (FDatMotionClip& Clip : Motion.Clips)
			{
				Clip = {Reader.U32(), Reader.I32(), Reader.I32(), Reader.Float()};
			}
			if (Motion.Presence & 1)
			{
				Motion.Velocity = Reader.Vector();
			}
			if (Motion.Presence & 2)
			{
				Motion.Omega = Reader.Vector();
			}
			Motions.insert_or_assign(Key, std::move(Motion));
		}
		return Motions;
	}

	bool DecodeDatMotionTable(const uint8_t* Bytes, size_t Size, FDatMotionTable& OutTable)
	{
		OutTable = {};
		FDatReader Reader(Bytes, Size);
		FDatMotionTable Table{};
		Table.Id = Reader.U32();
		if ((Table.Id >> 24) != 9)
		{
			return false;
		}

		Table.DefaultStyle = Reader.U32();
		const size_t StyleCount = Reader.Count(8);
		for (size_t Index = 0; Index < StyleCount && Reader.IsValid(); ++Index)
		{
			const uint32_t Style = Reader.U32();
			Table.StyleDefaults.insert_or_assign(Style, Reader.U32());
		}
		Table.Cycles = ReadMotionMap(Reader);
		Table.Modifiers = ReadMotionMap(Reader);
		const size_t LinkCount = Reader.Count(8);
		for (size_t Index = 0; Index < LinkCount && Reader.IsValid(); ++Index)
		{
			const uint32_t Key = Reader.U32();
			Table.Links.insert_or_assign(Key, ReadMotionMap(Reader));
		}
		if (!Reader.IsComplete())
		{
			return false;
		}
		OutTable = std::move(Table);
		return true;
	}
}
