#pragma once

#include <cstdint>
#include <string_view>

namespace AcCore
{
	inline uint32_t HashSpellString(std::string_view Text)
	{
		uint32_t Hash = 0;
		for (unsigned char Byte : Text)
		{
			if (Byte == 0)
			{
				break;
			}
			const int32_t SignedByte = Byte < 128 ? Byte : static_cast<int32_t>(Byte) - 256;
			Hash = (Hash << 4) + static_cast<uint32_t>(SignedByte);
			const uint32_t High = Hash & 0xF0000000u;
			Hash = (Hash ^ (High >> 24)) & 0x0FFFFFFFu;
		}
		return Hash;
	}
}
