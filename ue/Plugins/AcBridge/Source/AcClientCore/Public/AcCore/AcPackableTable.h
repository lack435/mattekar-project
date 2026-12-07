#pragma once

#include <cstdint>
#include <map>

namespace AcCore
{
	template<typename ValueType>
	struct FPackableTable
	{
		uint16_t WireBucketCount = 0;
		std::map<uint32_t, ValueType> Entries;
	};
}
