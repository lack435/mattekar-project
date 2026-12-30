#include "AcSeasonSettingsText.h"

#include "Internationalization/Internationalization.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Timespan.h"

// Under this long the next change is counted in hours, at or over it in days.
static constexpr double SeasonHoursUntilDays = 48.0;

FText AcSeasonSettingsText::ModeName(EAcSeasonMode Mode)
{
	switch (Mode)
	{
	case EAcSeasonMode::Choose: return NSLOCTEXT("MattekarSettings", "SeasonModeChoose", "Choose");
	case EAcSeasonMode::Off: return NSLOCTEXT("MattekarSettings", "SeasonModeOff", "Off");
	default: return NSLOCTEXT("MattekarSettings", "SeasonModeAutomatic", "Automatic");
	}
}

FText AcSeasonSettingsText::PaceName(EAcSeasonPace Pace)
{
	switch (Pace)
	{
	case EAcSeasonPace::Dereth: return NSLOCTEXT("MattekarSettings", "SeasonPaceDereth", "With Dereth's Calendar");
	case EAcSeasonPace::Month: return NSLOCTEXT("MattekarSettings", "SeasonPaceMonth", "Every Month");
	case EAcSeasonPace::Day: return NSLOCTEXT("MattekarSettings", "SeasonPaceDay", "Every Day");
	case EAcSeasonPace::SixHours: return NSLOCTEXT("MattekarSettings", "SeasonPaceSixHours", "Every 6 Hours");
	default: return NSLOCTEXT("MattekarSettings", "SeasonPaceReal", "With the Real Seasons");
	}
}

FText AcSeasonSettingsText::SeasonName(EAcCalendarSeason Season)
{
	switch (Season)
	{
	case EAcCalendarSeason::Winter: return NSLOCTEXT("MattekarSettings", "SeasonWinter", "Winter");
	case EAcCalendarSeason::Spring: return NSLOCTEXT("MattekarSettings", "SeasonSpring", "Spring");
	case EAcCalendarSeason::Summer: return NSLOCTEXT("MattekarSettings", "SeasonSummer", "Summer");
	default: return NSLOCTEXT("MattekarSettings", "SeasonAutumn", "Autumn");
	}
}

FText AcSeasonSettingsText::ChangeDate(const FDateTime& Utc)
{
	// The schedule turns on UTC dates (ADR 0062 section 11), so the date is shown as it is, not moved to local time.
	// The pattern is localizable, so a culture can order the day before the month.
	return FText::AsDateTime(Utc, NSLOCTEXT("MattekarSettings", "SeasonChangeDatePattern", "MMM d").ToString(),
		FText::GetInvariantTimeZone());
}

/** "Spring arrives Mar 1 (in 78 days)", "Spring arrives in 5 hours", or "Spring arrives in under an hour". */
static FText SeasonArrivalText(EAcCalendarSeason Next, const FDateTime& When, const FDateTime& Now)
{
	const FText Season = AcSeasonSettingsText::SeasonName(Next);
	const FTimespan Remaining = When - Now;
	if (Remaining.GetTotalHours() >= SeasonHoursUntilDays)
	{
		// Whole calendar days between the two UTC dates, the same days the date names.
		const int32 Days = (When.GetDate() - Now.GetDate()).GetDays();
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonArrivesInDays",
			"{0} arrives {1} (in {2} {2}|plural(one=day,other=days))"), Season, AcSeasonSettingsText::ChangeDate(When),
			FText::AsNumber(Days));
	}
	if (Remaining.GetTotalMinutes() < 60.0)
	{
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonArrivesUnderAnHour", "{0} arrives in under an hour"),
			Season);
	}
	const int32 Hours = FMath::Max(1, FMath::RoundToInt(Remaining.GetTotalHours()));
	return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonArrivesInHours",
		"{0} arrives in {1} {1}|plural(one=hour,other=hours)"), Season, FText::AsNumber(Hours));
}

FText AcSeasonSettingsText::Status(const FAcSeasonSetting& Setting, const AcSeasonSchedule::FResult& Schedule,
	const FDateTime& Now)
{
	using AcSeasonSchedule::ESource;
	if (Setting.Mode == EAcSeasonMode::Off || !Schedule.Calendar.IsSet())
	{
		return NSLOCTEXT("MattekarSettings", "SeasonStatusOff", "Seasons are off. The world keeps its usual look.");
	}
	const EAcCalendarSeason Season = *Schedule.Calendar;
	const bool bNext = Schedule.Source == ESource::Schedule && Schedule.NextChange.IsSet();
	if (!AcSeasonSchedule::IsChoosable(Season))
	{
		if (bNext)
		{
			return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusUnbuiltNext",
				"Now: {0} -- shown as the usual look until it is ready; {1}"), SeasonName(Season),
				SeasonArrivalText(Schedule.NextSeason, *Schedule.NextChange, Now));
		}
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusUnbuilt",
			"Now: {0} -- shown as the usual look until it is ready"), SeasonName(Season));
	}
	if (AcSeasonSchedule::UsesDefaultLook(Season))
	{
		if (Schedule.Source == ESource::Chosen)
		{
			return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusDefaultChosen",
				"Now: {0} (standard world look) -- stays until you change it"), SeasonName(Season));
		}
		if (bNext)
		{
			return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusDefaultNext",
				"Now: {0} (standard world look) -- {1}"), SeasonName(Season),
				SeasonArrivalText(Schedule.NextSeason, *Schedule.NextChange, Now));
		}
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusDefault",
			"Now: {0} (standard world look)"), SeasonName(Season));
	}
	if (Schedule.Source == ESource::Chosen)
	{
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusChosen", "Now: {0} -- stays until you change it"),
			SeasonName(Season));
	}
	if (bNext)
	{
		return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusNext", "Now: {0} -- {1}"), SeasonName(Season),
			SeasonArrivalText(Schedule.NextSeason, *Schedule.NextChange, Now));
	}
	return FText::Format(NSLOCTEXT("MattekarSettings", "SeasonStatusNow", "Now: {0}"), SeasonName(Season));
}
