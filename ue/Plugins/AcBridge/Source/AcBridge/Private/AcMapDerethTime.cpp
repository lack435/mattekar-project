#include "AcMapDerethTime.h"

#include "AcCore/AcDatRegionCalendar.h"
#include "Containers/ArrayView.h"
#include <optional>

FAcMapDerethTime AcMapDerethTime::Read(const AcCore::FRegionCalendar* Calendar, double GameTime)
{
	FAcMapDerethTime Time;
	const std::optional<AcCore::FCalendarDate> Date = Calendar ? AcCore::FindCalendarDate(*Calendar, GameTime) : std::nullopt;
	const std::optional<AcCore::FCalendarDateTimeText> Text = Date
		? AcCore::FormatCalendarDateTime(*Calendar, GameTime) : std::nullopt;
	if (!Text)
	{
		return Time;
	}
	// The calendar's names are the DAT's 8-bit strings; one too long for retail's own buffer is a space.
	Time.Hour = FString(Text->Time.c_str()).TrimStartAndEnd();
	Time.Day = FString(Text->Date.c_str()).TrimStartAndEnd();
	Time.Year = FString::Printf(TEXT("%d %s"), Date->Year, *FString(Calendar->YearSpec.c_str())).TrimStartAndEnd();
	if (!Time.Day.RemoveFromEnd(TEXT(", ") + Time.Year, ESearchCase::CaseSensitive))
	{
		Time.Year.Reset();
	}
	return Time;
}

TArray<FText> AcMapDerethTime::Lines(const FAcMapDerethTime& Time)
{
	TArray<FText> Lines;
	const auto Add = [&Lines](TConstArrayView<FString> Parts)
	{
		TArray<FString> Said;
		for (const FString& Part : Parts)
		{
			if (!Part.IsEmpty())
			{
				Said.Add(Part);
			}
		}
		const FText Line = FText::FromString(FString::Join(Said, TEXT(", ")));
		if (!Line.IsEmpty() && (Lines.IsEmpty() || !Lines.Last().EqualTo(Line)))
		{
			Lines.Add(Line);
		}
	};
	Add({Time.Hour, Time.Day, Time.Year});
	Add({Time.Hour, Time.Day});
	Add({Time.Day});
	return Lines;
}
