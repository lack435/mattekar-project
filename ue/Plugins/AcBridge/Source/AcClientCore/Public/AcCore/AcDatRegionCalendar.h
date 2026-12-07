#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace AcCore
{
	class FDatContainer;

	// The region's calendar: the GameTime part of the region record (re/wire/game-time.md).
	struct FRegionCalendar
	{
		struct FTimeOfDay
		{
			// Where the period starts, as a fraction of the day.
			float Begin = 0.0f;
			std::string Name;
		};

		struct FSeason
		{
			// The day of the year the season starts on (zero-based).
			int32_t Begin = 0;
			std::string Name;
		};

		double ZeroTime = 0.0;
		int32_t ZeroYear = 0;
		float DayLength = 0.0f;
		int32_t DaysPerYear = 0;
		std::string YearSpec;
		std::vector<FTimeOfDay> TimesOfDay;
		std::vector<FSeason> Seasons;
	};

	// The calendar's indices at a game time, as the client's GameTime keeps them.
	struct FCalendarDate
	{
		int32_t Year = 0;
		// Zero-based.
		int32_t DayOfYear = 0;
		uint32_t Season = 0;
		uint32_t TimeOfDay = 0;
	};

	// GameTime::GetDateTimeString's two strings: "<season> <day>, <year> <year spec>" and the time of day's name.
	struct FCalendarDateTimeText
	{
		std::string Date;
		std::string Time;
	};

	// The calendar of the portal DAT's region record 0x13000000.
	AC_CORE_API bool ReadDatRegionCalendar(const FDatContainer& Portal, FRegionCalendar& OutCalendar);
	AC_CORE_API bool DecodeDatRegionCalendar(const uint8_t* Bytes, size_t Size, FRegionCalendar& OutCalendar);
	// The year, day, season and time of day at a synchronized game time; none for a calendar without days, seasons or
	// times of day, or a time that is not finite.
	AC_CORE_API std::optional<FCalendarDate> FindCalendarDate(const FRegionCalendar& Calendar, double GameTime);
	// The date and time strings the client shows at a synchronized game time; none where FindCalendarDate has none.
	AC_CORE_API std::optional<FCalendarDateTimeText> FormatCalendarDateTime(const FRegionCalendar& Calendar,
		double GameTime);
}
