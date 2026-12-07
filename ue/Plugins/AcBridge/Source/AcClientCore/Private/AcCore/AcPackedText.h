#pragma once

#include "AcCore/AcByteReader.h"

#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	// Legacy narrow packed text. See re/wire/login-messages.md.
	inline bool ReadPackedText(FByteReader& Reader, std::string& OutText)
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

		const uint8_t* Text = nullptr;
		if (!Reader.ReadBytes(Length, Text) || !Reader.AlignToFour())
		{
			return false;
		}
		if (Length > 0 && Text[Length - 1u] == 0)
		{
			--Length;
		}
		OutText.assign(reinterpret_cast<const char*>(Text), Length);
		return true;
	}

	template<typename ValueType>
	void AppendPackedValue(std::vector<uint8_t>& OutBytes, ValueType Value)
	{
		const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(&Value);
		OutBytes.insert(OutBytes.end(), Bytes, Bytes + sizeof(Value));
	}

	inline bool AppendPackedText(std::vector<uint8_t>& OutBytes, std::string_view Text)
	{
		constexpr uint16_t ExtendedLength = 0xFFFFu;
		if (Text.size() > (std::numeric_limits<uint32_t>::max)())
		{
			return false;
		}
		if (Text.size() < ExtendedLength)
		{
			AppendPackedValue(OutBytes, static_cast<uint16_t>(Text.size()));
		}
		else
		{
			AppendPackedValue(OutBytes, ExtendedLength);
			AppendPackedValue(OutBytes, static_cast<uint32_t>(Text.size()));
		}
		if (!Text.empty())
		{
			const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Text.data());
			OutBytes.insert(OutBytes.end(), Bytes, Bytes + Text.size());
		}
		OutBytes.resize(OutBytes.size() + (4u - OutBytes.size() % 4u) % 4u, 0u);
		return true;
	}
}
