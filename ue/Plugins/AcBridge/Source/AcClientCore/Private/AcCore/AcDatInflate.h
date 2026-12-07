#pragma once

#include <cstdint>
#include <vector>

namespace AcCore
{
	bool InflateDatRecord(const std::vector<uint8_t>& Stored, std::vector<uint8_t>& OutBytes);
}
