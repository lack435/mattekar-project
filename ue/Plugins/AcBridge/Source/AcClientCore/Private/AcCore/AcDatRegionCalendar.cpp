#include "AcCore/AcDatRegionCalendar.h"
#include "AcCore/AcDatContainer.h"
#include "AcDatReader.h"
#include <array>
#include <cmath>
#include <utility>

namespace AcCore
{
	bool ReadDatRegionCalendar(const FDatContainer& Portal, FRegionCalendar& OutCalendar)
	{
		constexpr uint32_t RegionId = 0x13000000u;
		std::vector<uint8_t> Bytes;
		if (!Portal.ReadBytes(RegionId, Bytes))
		{
			OutCalendar = {};
			return false;
		}
		return DecodeDatRegionCalendar(Bytes.data(), Bytes.size(), OutCalendar);
	}

	bool DecodeDatRegionCalendar(const uint8_t* Bytes, size_t Size, FRegionCalendar& OutCalendar)
	{
		OutCalendar = {};
		FDatReader Reader(Bytes, Size);
		std::array<float, 256> Heights{};
		FRegionCalendar Result;
		if (!ReadDatRegionHeights(Reader, Heights) || !Reader.GetByteReader().ReadF64(Result.ZeroTime))
		{
			return false;
		}
		Result.ZeroYear = Reader.I32();
		Result.DayLength = Reader.Float();
		Result.DaysPerYear = Reader.I32();
		Result.YearSpec = Reader.PackedString();
		Result.TimesOfDay.resize(Reader.Count(12));
		for (FRegionCalendar::FTimeOfDay& Period : Result.TimesOfDay)
		{
			Period.Begin = Reader.Float();
			Reader.Skip(4); // Night flag.
			Period.Name = Reader.PackedString();
		}
		for (size_t Count = Reader.Count(4); Count && Reader.IsValid(); --Count)
		{
			Reader.SkipPackedString(); // Weekdays: the date does not name them.
		}
		Result.Seasons.resize(Reader.Count(8));
		for (FRegionCalendar::FSeason& Season : Result.Seasons)
		{
			Season.Begin = Reader.I32();
			Season.Name = Reader.PackedString();
		}
		if (!Reader.IsValid())
		{
			return false;
		}
		OutCalendar = std::move(Result);
		return true;
	}

	// The client's float-to-integer conversion: toward zero, the low 32 bits of the 64-bit result, and 0 out of range.
	static uint32_t TruncateLow32(double Value)
	{
		constexpr double Limit = 9223372036854775808.0;
		if (!(Value >= -Limit && Value < Limit))
		{
			return 0u;
		}
		return static_cast<uint32_t>(static_cast<int64_t>(Value));
	}

	// The client's period search: from the first period, step on while the next one starts at or before the value.
	template <typename IsBeforeStartType>
	static uint32_t FindPeriod(size_t Count, const IsBeforeStartType& IsBeforeStart)
	{
		uint32_t Index = 0;
		while (Index + 1u < Count && !IsBeforeStart(Index + 1u))
		{
			++Index;
		}
		return Index;
	}

	std::optional<FCalendarDate> FindCalendarDate(const FRegionCalendar& Calendar, double GameTime)
	{
		if (!std::isfinite(GameTime) || !std::isfinite(Calendar.ZeroTime) || !std::isfinite(Calendar.DayLength) ||
			!(Calendar.DayLength > 0.0f) || Calendar.DaysPerYear <= 0 || Calendar.Seasons.empty() ||
			Calendar.TimesOfDay.empty())
		{
			return std::nullopt;
		}
		// GameTime::CalcDayBegin: the year and the day within it from the calendar's zero, in double precision.
		const double DayLength = Calendar.DayLength;
		const double YearLength = DayLength * static_cast<double>(Calendar.DaysPerYear);
		const double Absolute = GameTime + Calendar.ZeroTime;
		const double YearFloor = std::floor(Absolute / YearLength);
		const double Remainder = Absolute - YearFloor * YearLength;
		FCalendarDate Date;
		Date.Year = static_cast<int32_t>(TruncateLow32(YearFloor) + static_cast<uint32_t>(Calendar.ZeroYear));
		Date.DayOfYear = static_cast<int32_t>(TruncateLow32(std::floor(Remainder / DayLength)));
		Date.Season = FindPeriod(Calendar.Seasons.size(),
			[&Calendar, &Date](uint32_t Index) { return Date.DayOfYear < Calendar.Seasons[Index].Begin; });
		// GameTime::CalcTimeOfDay: the day's fraction from where the day began.
		const double DayBegin = GameTime - (Remainder - static_cast<double>(Date.DayOfYear) * DayLength);
		const double Fraction = (GameTime - DayBegin) / DayLength;
		Date.TimeOfDay = FindPeriod(Calendar.TimesOfDay.size(),
			[&Calendar, Fraction](uint32_t Index) { return Fraction < Calendar.TimesOfDay[Index].Begin; });
		return Date;
	}

	std::optional<FCalendarDateTimeText> FormatCalendarDateTime(const FRegionCalendar& Calendar, double GameTime)
	{
		const std::optional<FCalendarDate> Date = FindCalendarDate(Calendar, GameTime);
		if (!Date)
		{
			return std::nullopt;
		}
		// The client's buffers: a time-of-day name of 30 characters or more, or a date of 60 or more with its separators
		// counted as 9, shows as a space.
		FCalendarDateTimeText Text;
		const std::string& TimeName = Calendar.TimesOfDay[Date->TimeOfDay].Name;
		Text.Time = TimeName.size() < 30u ? TimeName : std::string(" ");
		const FRegionCalendar::FSeason& Season = Calendar.Seasons[Date->Season];
		// The day of the season counts from 1, in wrapping 32-bit arithmetic.
		const int32_t DayOfSeason = static_cast<int32_t>(
			static_cast<uint32_t>(Date->DayOfYear) - static_cast<uint32_t>(Season.Begin) + 1u);
		const std::string Day = std::to_string(DayOfSeason);
		const std::string Year = std::to_string(Date->Year);
		if (Season.Name.size() + Day.size() + Year.size() + Calendar.YearSpec.size() + 9u >= 60u)
		{
			Text.Date = " ";
		}
		else
		{
			Text.Date = Season.Name + " " + Day + ", " + Year + " " + Calendar.YearSpec;
		}
		return Text;
	}
}
