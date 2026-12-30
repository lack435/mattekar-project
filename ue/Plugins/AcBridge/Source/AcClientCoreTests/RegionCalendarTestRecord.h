#pragma once

#include "AcCore/AcDatRegionCalendar.h"

#include <cstdint>
#include <string>
#include <vector>

namespace AcCoreTest
{
	template <typename ValueType>
	inline void AppendValue(std::vector<uint8_t>& Bytes, const ValueType& Value)
	{
		const auto* Begin = reinterpret_cast<const uint8_t*>(&Value);
		Bytes.insert(Bytes.end(), Begin, Begin + sizeof(ValueType));
	}

	// A packed string: its 16-bit length and bytes, padded to four from the record's start.
	inline void AppendPackedString(std::vector<uint8_t>& Bytes, const std::string& Text)
	{
		AppendValue(Bytes, static_cast<uint16_t>(Text.size()));
		Bytes.insert(Bytes.end(), Text.begin(), Text.end());
		Bytes.resize((Bytes.size() + 3u) & ~size_t{3u}, 0);
	}

	// The region record 0x13000000 with a calendar and nothing else in it.
	inline std::vector<uint8_t> MakeRegionRecord(const AcCore::FRegionCalendar& Calendar)
	{
		std::vector<uint8_t> Bytes;
		AppendValue(Bytes, 0x13000000u);
		AppendValue(Bytes, 0u);
		AppendValue(Bytes, 3u);
		Bytes.insert(Bytes.end(), 4 + 32 + 256 * 4, 0); // Empty name, legacy land defs, heights.
		AppendValue(Bytes, Calendar.ZeroTime);
		AppendValue(Bytes, Calendar.ZeroYear);
		AppendValue(Bytes, Calendar.DayLength);
		AppendValue(Bytes, Calendar.DaysPerYear);
		AppendPackedString(Bytes, Calendar.YearSpec);
		AppendValue(Bytes, static_cast<uint32_t>(Calendar.TimesOfDay.size()));
		for (const AcCore::FRegionCalendar::FTimeOfDay& Period : Calendar.TimesOfDay)
		{
			AppendValue(Bytes, Period.Begin);
			AppendValue(Bytes, Period.Begin < 0.25f ? 1u : 0u); // Night flag.
			AppendPackedString(Bytes, Period.Name);
		}
		AppendValue(Bytes, 2u);
		AppendPackedString(Bytes, "Firstday");
		AppendPackedString(Bytes, "Secondday");
		AppendValue(Bytes, static_cast<uint32_t>(Calendar.Seasons.size()));
		for (const AcCore::FRegionCalendar::FSeason& Season : Calendar.Seasons)
		{
			AppendValue(Bytes, Season.Begin);
			AppendPackedString(Bytes, Season.Name);
		}
		AppendValue(Bytes, 0u); // Parts: none.
		return Bytes;
	}
}
