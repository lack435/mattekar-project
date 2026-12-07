#include "AcCore/AcDatRegionCalendar.h"

#include <cassert>
#include <cmath>
#include <string>
#include <vector>

// The region calendar and GameTime::GetDateTimeString (re/wire/game-time.md).

template <typename ValueType>
static void Append(std::vector<uint8_t>& Bytes, const ValueType& Value)
{
	const auto* Begin = reinterpret_cast<const uint8_t*>(&Value);
	Bytes.insert(Bytes.end(), Begin, Begin + sizeof(ValueType));
}

// A packed string: its 16-bit length and bytes, padded to four from the record's start.
static void AppendString(std::vector<uint8_t>& Bytes, const std::string& Text)
{
	Append(Bytes, static_cast<uint16_t>(Text.size()));
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	Bytes.resize((Bytes.size() + 3u) & ~size_t{3u}, 0);
}

// Two seconds ahead of the clock, year 10, 8-second days, 6-day years; three two-day seasons and three times of day.
static AcCore::FRegionCalendar MakeCalendar()
{
	AcCore::FRegionCalendar Calendar;
	Calendar.ZeroTime = 2.0;
	Calendar.ZeroYear = 10;
	Calendar.DayLength = 8.0f;
	Calendar.DaysPerYear = 6;
	Calendar.YearSpec = "P.Y.";
	Calendar.TimesOfDay = {{0.0f, "Night"}, {0.25f, "Morn"}, {0.5f, "Day"}};
	Calendar.Seasons = {{0, "Thaw"}, {2, "Sow"}, {4, "Reap"}};
	return Calendar;
}

static std::vector<uint8_t> MakeRegion(const AcCore::FRegionCalendar& Calendar)
{
	std::vector<uint8_t> Bytes;
	Append(Bytes, 0x13000000u);
	Append(Bytes, 0u);
	Append(Bytes, 3u);
	Bytes.insert(Bytes.end(), 4 + 32 + 256 * 4, 0); // Empty name, legacy land defs, heights.
	Append(Bytes, Calendar.ZeroTime);
	Append(Bytes, Calendar.ZeroYear);
	Append(Bytes, Calendar.DayLength);
	Append(Bytes, Calendar.DaysPerYear);
	AppendString(Bytes, Calendar.YearSpec);
	Append(Bytes, static_cast<uint32_t>(Calendar.TimesOfDay.size()));
	for (const AcCore::FRegionCalendar::FTimeOfDay& Period : Calendar.TimesOfDay)
	{
		Append(Bytes, Period.Begin);
		Append(Bytes, Period.Begin < 0.25f ? 1u : 0u); // Night flag.
		AppendString(Bytes, Period.Name);
	}
	Append(Bytes, 2u);
	AppendString(Bytes, "Firstday");
	AppendString(Bytes, "Secondday");
	Append(Bytes, static_cast<uint32_t>(Calendar.Seasons.size()));
	for (const AcCore::FRegionCalendar::FSeason& Season : Calendar.Seasons)
	{
		Append(Bytes, Season.Begin);
		AppendString(Bytes, Season.Name);
	}
	Append(Bytes, 0u); // Parts: none.
	return Bytes;
}

static void ExpectText(const AcCore::FRegionCalendar& Calendar, double GameTime, const char* Date, const char* Time)
{
	const std::optional<AcCore::FCalendarDateTimeText> Text = AcCore::FormatCalendarDateTime(Calendar, GameTime);
	assert(Text && Text->Date == Date && Text->Time == Time);
	(void)Text;
	(void)Date;
	(void)Time;
}

static void TestDecode()
{
	const AcCore::FRegionCalendar Expected = MakeCalendar();
	const std::vector<uint8_t> Bytes = MakeRegion(Expected);
	AcCore::FRegionCalendar Calendar;
	assert(AcCore::DecodeDatRegionCalendar(Bytes.data(), Bytes.size(), Calendar));
	assert(Calendar.ZeroTime == 2.0 && Calendar.ZeroYear == 10 && Calendar.DayLength == 8.0f &&
		Calendar.DaysPerYear == 6 && Calendar.YearSpec == "P.Y.");
	assert(Calendar.TimesOfDay.size() == 3 && Calendar.TimesOfDay[1].Begin == 0.25f &&
		Calendar.TimesOfDay[2].Name == "Day");
	assert(Calendar.Seasons.size() == 3 && Calendar.Seasons[2].Begin == 4 && Calendar.Seasons[1].Name == "Sow");

	// A record cut short inside the seasons, or not a region, has no calendar.
	assert(!AcCore::DecodeDatRegionCalendar(Bytes.data(), Bytes.size() - 8, Calendar) && Calendar.Seasons.empty());
	std::vector<uint8_t> Other = Bytes;
	Other[3] = 0x12;
	assert(!AcCore::DecodeDatRegionCalendar(Other.data(), Other.size(), Calendar));
}

static void TestDates()
{
	const AcCore::FRegionCalendar Calendar = MakeCalendar();
	// The calendar's zero: two seconds into year 10's first day, a quarter of the way through it.
	ExpectText(Calendar, 0.0, "Thaw 1, 10 P.Y.", "Morn");
	// A time of day starts at its fraction: just before half the day it is still the morning.
	ExpectText(Calendar, 1.999, "Thaw 1, 10 P.Y.", "Morn");
	ExpectText(Calendar, 2.0, "Thaw 1, 10 P.Y.", "Day");
	// The last moment of a season's last day, then the next season's first day, which starts at night.
	ExpectText(Calendar, 13.999, "Thaw 2, 10 P.Y.", "Day");
	ExpectText(Calendar, 14.0, "Sow 1, 10 P.Y.", "Night");
	// The year's last day rolls over into the next year's first season.
	ExpectText(Calendar, 45.999, "Reap 2, 10 P.Y.", "Day");
	ExpectText(Calendar, 46.0, "Thaw 1, 11 P.Y.", "Night");
	const std::optional<AcCore::FCalendarDate> Date = AcCore::FindCalendarDate(Calendar, 46.0);
	assert(Date && Date->Year == 11 && Date->DayOfYear == 0 && Date->Season == 0 && Date->TimeOfDay == 0);
	// Before the calendar's zero the year floors down: the year before's last day.
	ExpectText(Calendar, -3.0, "Reap 2, 9 P.Y.", "Day");
	(void)Date;
}

static void TestBounds()
{
	AcCore::FRegionCalendar Calendar = MakeCalendar();
	// A time-of-day name of 30 characters or more shows as a space; 29 fit.
	Calendar.TimesOfDay[1].Name = std::string(29, 'm');
	ExpectText(Calendar, 0.0, "Thaw 1, 10 P.Y.", std::string(29, 'm').c_str());
	Calendar.TimesOfDay[1].Name = std::string(30, 'm');
	ExpectText(Calendar, 0.0, "Thaw 1, 10 P.Y.", " ");
	// The date with its separators counted as 9 must stay under 60: "1", "10" and "P.Y." leave a season name 43.
	Calendar.Seasons[0].Name = std::string(43, 's');
	ExpectText(Calendar, 0.0, (std::string(43, 's') + " 1, 10 P.Y.").c_str(), " ");
	Calendar.Seasons[0].Name = std::string(44, 's');
	ExpectText(Calendar, 0.0, " ", " ");

	// No days, seasons or times of day, or no finite time: no date.
	Calendar = MakeCalendar();
	assert(!AcCore::FormatCalendarDateTime(Calendar, std::nan("")));
	Calendar.Seasons.clear();
	assert(!AcCore::FormatCalendarDateTime(Calendar, 0.0));
	Calendar = MakeCalendar();
	Calendar.TimesOfDay.clear();
	assert(!AcCore::FormatCalendarDateTime(Calendar, 0.0));
	Calendar = MakeCalendar();
	Calendar.DayLength = 0.0f;
	assert(!AcCore::FormatCalendarDateTime(Calendar, 0.0));
}

// Dereth's calendar as the 2015 portal DAT has it, at a server clock of about 3e8 seconds.
static void TestDereth()
{
	AcCore::FRegionCalendar Calendar;
	Calendar.ZeroTime = 3600.0;
	Calendar.ZeroYear = 10;
	Calendar.DayLength = 7620.0f;
	Calendar.DaysPerYear = 360;
	Calendar.YearSpec = "P.Y.";
	const char* Times[] = {"Darktide", "Darktide-and-Half", "Foredawn", "Foredawn-and-Half", "Dawnsong",
		"Dawnsong-and-Half", "Morntide", "Morntide-and-Half", "Midsong", "Midsong-and-Half", "Warmtide",
		"Warmtide-and-Half", "Evensong", "Evensong-and-Half", "Gloaming", "Gloaming-and-Half"};
	for (int32_t Index = 0; Index < 16; ++Index)
	{
		Calendar.TimesOfDay.push_back({static_cast<float>(Index) / 16.0f, Times[Index]});
	}
	const char* Seasons[] = {"Morningthaw", "Solclaim", "Seedsow", "Leafdawning", "Verdantine", "Thistledown",
		"HarvestGain", "Leafcull", "Frostfell", "Snowreap", "Coldeve", "Wintersebb"};
	for (int32_t Index = 0; Index < 12; ++Index)
	{
		Calendar.Seasons.push_back({Index * 30, Seasons[Index]});
	}
	ExpectText(Calendar, 3.0e8, "Verdantine 11, 119 P.Y.", "Midsong");
	ExpectText(Calendar, 3.2e8, "Leafcull 26, 126 P.Y.", "Foredawn-and-Half");
}

int main()
{
	TestDecode();
	TestDates();
	TestBounds();
	TestDereth();
	return 0;
}
