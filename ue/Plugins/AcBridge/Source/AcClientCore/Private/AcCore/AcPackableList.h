#pragma once

#include "AcCore/AcByteReader.h"

#include <utility>
#include <vector>

namespace AcCore
{
	// A retail PackableList uses a signed loop bound. The caller supplies an
	// empty list and commits it only if every entry reads successfully.
	template <typename EntryType>
	bool ReadPackableList(FByteReader& Reader, size_t MinimumEntrySize,
		bool (*ReadEntry)(FByteReader&, EntryType&), std::vector<EntryType>& OutList)
	{
		int32_t WireCount = 0;
		if (!Reader.ReadI32(WireCount))
		{
			return false;
		}
		if (WireCount <= 0)
		{
			return true;
		}

		const size_t Count = static_cast<size_t>(WireCount);
		if (Count > Reader.GetRemaining() / MinimumEntrySize)
		{
			return false;
		}
		OutList.reserve(Count);
		for (size_t Index = 0; Index < Count; ++Index)
		{
			EntryType Entry{};
			if (!ReadEntry(Reader, Entry))
			{
				return false;
			}
			OutList.push_back(std::move(Entry));
		}
		return true;
	}
}
