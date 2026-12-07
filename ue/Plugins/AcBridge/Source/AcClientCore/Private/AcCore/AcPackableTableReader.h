#pragma once

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPackableTable.h"

#include <cstring>
#include <utility>
#include <vector>

namespace AcCore
{
	template<typename ValueType>
	bool ReadPackableScalar(FByteReader& Reader, ValueType& OutValue)
	{
		const uint8_t* Bytes = nullptr;
		if (!Reader.ReadBytes(sizeof(ValueType), Bytes))
		{
			return false;
		}
		std::memcpy(&OutValue, Bytes, sizeof(ValueType));
		return true;
	}

	inline bool ReadPackableName(FByteReader& Reader, FPackedName& OutName)
	{
		uint16_t ShortLength = 0;
		if (!Reader.ReadU16(ShortLength))
		{
			return false;
		}

		uint32_t Length = ShortLength;
		if (ShortLength == 0xFFFFu && !Reader.ReadU32(Length))
		{
			return false;
		}

		const uint8_t* Bytes = nullptr;
		if (!Reader.ReadBytes(Length, Bytes) || !Reader.AlignToFour())
		{
			return false;
		}

		OutName.bWireHadTrailingNull = Length != 0 && Bytes[Length - 1] == 0;
		OutName.Text.assign(reinterpret_cast<const char*>(Bytes), Length - OutName.bWireHadTrailingNull);
		return true;
	}

	template<typename ValueType>
	bool ReadPackableTable(FByteReader& Reader, size_t MinimumValueSize,
		bool (*ReadValue)(FByteReader&, ValueType&), FPackableTable<ValueType>& OutTable,
		std::vector<uint32_t>* OutInsertionOrder = nullptr)
	{
		uint16_t Count = 0;
		if (!Reader.ReadU16(Count) || !Reader.ReadU16(OutTable.WireBucketCount)
			|| (OutTable.WireBucketCount == 0 && Count != 0)
			|| Count > Reader.GetRemaining() / (sizeof(uint32_t) + MinimumValueSize))
		{
			return false;
		}

		for (uint16_t Index = 0; Index < Count; ++Index)
		{
			uint32_t Key = 0;
			ValueType Value{};
			if (!Reader.ReadU32(Key) || !ReadValue(Reader, Value)
				|| !OutTable.Entries.emplace(Key, std::move(Value)).second)
			{
				return false;
			}
			if (OutInsertionOrder)
			{
				OutInsertionOrder->push_back(Key);
			}
		}
		return true;
	}

	template<typename ValueType>
	bool ReadOptionalPackableTable(FByteReader& Reader, uint32_t Mask, uint32_t Flag,
		FPackableTable<ValueType>& OutTable,
		bool (*ReadValue)(FByteReader&, ValueType&) = ReadPackableScalar<ValueType>,
		size_t MinimumValueSize = sizeof(ValueType))
	{
		return (Mask & Flag) == 0 || ReadPackableTable(Reader, MinimumValueSize, ReadValue, OutTable);
	}
}
