// ADR 0062 section 11: the season schedule (which season the setting asks for at a moment) and the slow ease the
// season domain gives a change the player did not ask for.

#include "AcPresentationFrame.h"
#include "AcRegionCalendarSource.h"
#include "AcSeasonDomain.h"
#include "AcSeasonSchedule.h"
#include "AcCore/AcDatRegionCalendar.h"
#include "Util/AcConsoleVariableOverride.h"
#include "ac_bridge_protocol.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

static FAcSeasonSetting AutomaticAt(EAcSeasonPace Pace)
{
	FAcSeasonSetting Setting;
	Setting.Pace = Pace;
	return Setting;
}

/** The 2015 Dereth calendar (re/wire/game-time.md): 7620-second days, twelve 30-day months from Morningthaw. */
static AcCore::FRegionCalendar DerethCalendar()
{
	AcCore::FRegionCalendar Calendar;
	Calendar.ZeroTime = 3600.0;
	Calendar.ZeroYear = 10;
	Calendar.DayLength = 7620.0f;
	Calendar.DaysPerYear = 360;
	for (int32 Month = 0; Month < 12; ++Month)
	{
		Calendar.Seasons.push_back({Month * 30, "Month"});
	}
	Calendar.TimesOfDay.push_back({0.0f, "Darktide"});
	return Calendar;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonScheduleTest,
	"Mattekar.Seasons.Schedule.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonScheduleTest::RunTest(const FString&)
{
	using namespace AcSeasonSchedule;
	auto CalendarAt = [](const FAcSeasonSetting& Setting, const FDateTime& Now,
		const TOptional<FDerethClock>& Dereth = {})
	{
		return Resolve(Setting, Now, Dereth);
	};
	const FAcSeasonSetting Real = AutomaticAt(EAcSeasonPace::Real);

	// Real seasons: meteorological quarters by the UTC date, turning on the first of Mar, Jun, Sep and Dec.
	TestEqual(TEXT("30 Nov is Autumn"), *CalendarAt(Real, FDateTime(2026, 11, 30, 23, 59)).Calendar,
		EAcCalendarSeason::Autumn);
	TestEqual(TEXT("1 Dec is Winter"), *CalendarAt(Real, FDateTime(2026, 12, 1)).Calendar, EAcCalendarSeason::Winter);
	TestEqual(TEXT("28 Feb is still Winter"), *CalendarAt(Real, FDateTime(2027, 2, 28, 23)).Calendar,
		EAcCalendarSeason::Winter);
	const FResult Midwinter = CalendarAt(Real, FDateTime(2026, 12, 13, 12));
	TestTrue(TEXT("Winter's next change is Spring on 1 Mar"), Midwinter.NextChange.IsSet() &&
		*Midwinter.NextChange == FDateTime(2027, 3, 1) && Midwinter.NextSeason == EAcCalendarSeason::Spring);
	TestEqual(TEXT("1 Jun is Summer"), *CalendarAt(Real, FDateTime(2027, 6, 1)).Calendar, EAcCalendarSeason::Summer);
	TestEqual(TEXT("1 Sep is Autumn"), *CalendarAt(Real, FDateTime(2027, 9, 1)).Calendar, EAcCalendarSeason::Autumn);

	// The built-season map: Winter, Spring and Autumn present themselves; Summer uses the standard world look (Default)
	// and is choosable without being marked built.
	TestEqual(TEXT("Winter presents Winter"), Midwinter.Presented, EAcSeason::Winter);
	TestEqual(TEXT("Summer presents Default"), CalendarAt(Real, FDateTime(2027, 7, 1)).Presented, EAcSeason::Default);
	TestTrue(TEXT("Summer uses the default look and is choosable while remaining unbuilt"),
		!IsBuilt(EAcCalendarSeason::Summer) && UsesDefaultLook(EAcCalendarSeason::Summer) &&
		IsChoosable(EAcCalendarSeason::Summer));
	TestFalse(TEXT("built seasons do not use the default look"),
		UsesDefaultLook(EAcCalendarSeason::Winter) || UsesDefaultLook(EAcCalendarSeason::Spring) ||
		UsesDefaultLook(EAcCalendarSeason::Autumn));
	TestEqual(TEXT("1 Sep presents Autumn"), CalendarAt(Real, FDateTime(2027, 9, 1)).Presented, EAcSeason::Autumn);
	TestEqual(TEXT("1 Oct presents Autumn"), CalendarAt(Real, FDateTime(2027, 10, 1)).Presented, EAcSeason::Autumn);
	TestEqual(TEXT("30 Nov presents Autumn"), CalendarAt(Real, FDateTime(2026, 11, 30, 23, 59)).Presented,
		EAcSeason::Autumn);

	// The timed paces count from 2025-12-01 00:00 UTC, which is Winter.
	const FAcSeasonSetting SixHours = AutomaticAt(EAcSeasonPace::SixHours);
	TestEqual(TEXT("05:59 UTC is Winter"), *CalendarAt(SixHours, FDateTime(2026, 12, 13, 5, 59)).Calendar,
		EAcCalendarSeason::Winter);
	const FResult Morning = CalendarAt(SixHours, FDateTime(2026, 12, 13, 6));
	TestEqual(TEXT("06:00 UTC is Spring"), *Morning.Calendar, EAcCalendarSeason::Spring);
	TestTrue(TEXT("until 12:00"), Morning.NextChange.IsSet() && *Morning.NextChange == FDateTime(2026, 12, 13, 12));
	const FResult Evening = CalendarAt(SixHours, FDateTime(2026, 12, 13, 18));
	TestEqual(TEXT("18:00 UTC is Autumn"), *Evening.Calendar, EAcCalendarSeason::Autumn);
	TestEqual(TEXT("18:00 UTC presents Autumn"), Evening.Presented, EAcSeason::Autumn);
	const FAcSeasonSetting Daily = AutomaticAt(EAcSeasonPace::Day);
	TestEqual(TEXT("the epoch day is Winter"), *CalendarAt(Daily, FDateTime(2025, 12, 1, 12)).Calendar,
		EAcCalendarSeason::Winter);
	TestEqual(TEXT("the next day Spring"), *CalendarAt(Daily, FDateTime(2025, 12, 2)).Calendar, EAcCalendarSeason::Spring);
	const FResult BeforeEpoch = CalendarAt(Daily, FDateTime(2025, 11, 30));
	TestEqual(TEXT("a day before the epoch is Autumn"), *BeforeEpoch.Calendar, EAcCalendarSeason::Autumn);
	TestEqual(TEXT("a day before the epoch presents Autumn"), BeforeEpoch.Presented, EAcSeason::Autumn);
	const FAcSeasonSetting Monthly = AutomaticAt(EAcSeasonPace::Month);
	TestEqual(TEXT("December 2025 is Winter"), *CalendarAt(Monthly, FDateTime(2025, 12, 20)).Calendar,
		EAcCalendarSeason::Winter);
	TestEqual(TEXT("January 2026 is Spring"), *CalendarAt(Monthly, FDateTime(2026, 1, 20)).Calendar,
		EAcCalendarSeason::Spring);
	const FResult MarchMonthly = CalendarAt(Monthly, FDateTime(2026, 3, 20));
	TestEqual(TEXT("March 2026 is Autumn on the monthly pace"), *MarchMonthly.Calendar, EAcCalendarSeason::Autumn);
	TestEqual(TEXT("March 2026 presents Autumn on the monthly pace"), MarchMonthly.Presented, EAcSeason::Autumn);
	TestEqual(TEXT("December 2026 is Winter again"), *CalendarAt(Monthly, FDateTime(2026, 12, 20)).Calendar,
		EAcCalendarSeason::Winter);

	// Dereth: the server's month in lore quarters from Morningthaw. At game time 3e8 it is Verdantine (month 4).
	const AcCore::FRegionCalendar Calendar = DerethCalendar();
	const TOptional<FDerethClock> Verdantine = ReadDerethClock(Calendar, 3.0e8);
	if (TestTrue(TEXT("the calendar reads"), Verdantine.IsSet()))
	{
		TestEqual(TEXT("3e8 is Verdantine"), Verdantine->Month, 4);
		const FResult Summer = CalendarAt(AutomaticAt(EAcSeasonPace::Dereth), FDateTime(2026, 12, 13), Verdantine);
		TestEqual(TEXT("Verdantine is Summer"), *Summer.Calendar, EAcCalendarSeason::Summer);
		// Harvestgain (month 6) starts day 180; the next change is less than a quarter (about 7.9 days) away.
		TestTrue(TEXT("Autumn comes within a quarter"), Summer.NextChange.IsSet() &&
			*Summer.NextChange - FDateTime(2026, 12, 13) <= FTimespan::FromSeconds(90.0 * 7620.0) &&
			Summer.NextSeason == EAcCalendarSeason::Autumn);
	}
	const FDerethClock Harvestgain{6, 1000.0};
	const FResult DerethAutumn = CalendarAt(AutomaticAt(EAcSeasonPace::Dereth), FDateTime(2026, 7, 1), Harvestgain);
	TestEqual(TEXT("Harvestgain is Autumn"), *DerethAutumn.Calendar, EAcCalendarSeason::Autumn);
	TestEqual(TEXT("Harvestgain presents Autumn"), DerethAutumn.Presented, EAcSeason::Autumn);
	const FDerethClock Frostfell{8, 1000.0};
	TestEqual(TEXT("Frostfell presents Autumn"),
		CalendarAt(AutomaticAt(EAcSeasonPace::Dereth), FDateTime(2026, 7, 1), Frostfell).Presented, EAcSeason::Autumn);
	const FDerethClock Snowreap{9, 1000.0};
	TestEqual(TEXT("Snowreap is Winter"), *CalendarAt(AutomaticAt(EAcSeasonPace::Dereth), FDateTime(2026, 7, 1),
		Snowreap).Calendar, EAcCalendarSeason::Winter);
	TestEqual(TEXT("without the server's clock Dereth follows the real seasons"),
		*CalendarAt(AutomaticAt(EAcSeasonPace::Dereth), FDateTime(2026, 7, 1)).Calendar, EAcCalendarSeason::Summer);
	AcCore::FRegionCalendar Short = Calendar;
	Short.Seasons.resize(4);
	TestFalse(TEXT("a calendar without twelve months is not Dereth's"), ReadDerethClock(Short, 3.0e8).IsSet());

	// Choose holds its season whatever the date; Off presents the standard look.
	FAcSeasonSetting Chosen;
	Chosen.Mode = EAcSeasonMode::Choose;
	Chosen.Chosen = EAcCalendarSeason::Winter;
	const FResult ChosenWinter = CalendarAt(Chosen, FDateTime(2026, 7, 1));
	TestTrue(TEXT("Choose Winter in July is Winter and never turns"), ChosenWinter.Presented == EAcSeason::Winter &&
		ChosenWinter.Source == ESource::Chosen && !ChosenWinter.NextChange.IsSet());
	Chosen.Chosen = EAcCalendarSeason::Summer;
	const FAcSeasonSetting SteppedToAutumn = StepSettingRow(Chosen, 1);
	TestTrue(TEXT("StepSettingRow steps past Summer to Choose Autumn"),
		SteppedToAutumn.Mode == EAcSeasonMode::Choose && SteppedToAutumn.Chosen == EAcCalendarSeason::Autumn);
	TestEqual(TEXT("Choose stops at Autumn"), StepSettingRow(SteppedToAutumn, 1).Chosen,
		EAcCalendarSeason::Autumn);
	TestEqual(TEXT("Stepping back from Autumn reaches Summer"), StepSettingRow(SteppedToAutumn, -1).Chosen,
		EAcCalendarSeason::Summer);
	Chosen.Chosen = EAcCalendarSeason::Autumn;
	TestEqual(TEXT("Choose Autumn presents Autumn"), CalendarAt(Chosen, FDateTime(2026, 7, 1)).Presented,
		EAcSeason::Autumn);
	FAcSeasonSetting Off;
	Off.Mode = EAcSeasonMode::Off;
	const FResult OffResult = CalendarAt(Off, FDateTime(2026, 12, 13));
	TestTrue(TEXT("Off presents the standard look"), OffResult.Presented == EAcSeason::Default &&
		!OffResult.Calendar.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonSessionCalendarTest,
	"Mattekar.Seasons.Domain.SessionCalendar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonSessionCalendarTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT { FAcRegionCalendarSourceTestAccess::Reset(); };
	const FDateTime Now(2026, 12, 13);
	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	const auto SeasonNow = [Domain, Now]()
	{
		return *Domain->PreviewSchedule(AutomaticAt(EAcSeasonPace::Dereth), Now).Calendar;
	};
	const TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->header.lighting.flags = AC_LIGHTING_STATE_VALID;
	Frame->header.lighting.game_time = 3.0e8;
	FAcFrameContextV2 Context{};
	Context.Frame = Frame.Get();
	Context.bInWorld = true;
	Context.BridgeEpoch = 1;

	TestEqual(TEXT("before a world, December is Winter"), SeasonNow(), EAcCalendarSeason::Winter);
	FAcRegionCalendarSourceTestAccess::Set(MakeShared<AcCore::FRegionCalendar>(DerethCalendar()));
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("retail's calendar is in Verdantine, Summer"), SeasonNow(), EAcCalendarSeason::Summer);

	// Another server's calendar, a quarter of a year ahead at the same game time.
	const TSharedRef<AcCore::FRegionCalendar> Custom = MakeShared<AcCore::FRegionCalendar>(DerethCalendar());
	Custom->ZeroTime += 90.0 * Custom->DayLength;
	FAcRegionCalendarSourceTestAccess::Set(Custom);
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("another server's own calendar says Autumn"), SeasonNow(), EAcCalendarSeason::Autumn);

	// Back at character select: the scene's held clock is no server's.
	Context.bCharacterScene = true;
	Frame->header.lighting.game_time = 6500.0;
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("a character scene keeps the last world's season"), SeasonNow(), EAcCalendarSeason::Autumn);

	// The same world's clock missing for a frame keeps it; the next session starts without one.
	Context.bCharacterScene = false;
	Frame->header.lighting.flags = 0;
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("a frame without a clock keeps the season"), SeasonNow(), EAcCalendarSeason::Autumn);
	Context.BridgeEpoch = 2;
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("a new session's clock is not the last server's"), SeasonNow(), EAcCalendarSeason::Winter);
	Frame->header.lighting.flags = AC_LIGHTING_STATE_VALID;
	Frame->header.lighting.game_time = 3.0e8;
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("until it is known"), SeasonNow(), EAcCalendarSeason::Autumn);

	FAcRegionCalendarSourceTestAccess::Set(nullptr);
	Domain->UpdateDerethClockForTesting(Context);
	TestEqual(TEXT("a world without a calendar follows the real seasons"), SeasonNow(), EAcCalendarSeason::Winter);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSeasonScheduledEaseTest,
	"Mattekar.Seasons.Domain.ScheduledEase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSeasonScheduledEaseTest::RunTest(const FString&)
{
	FAcConsoleVariableOverride EaseSeconds;
	FAcConsoleVariableOverride ScheduleEaseSeconds;
	if (!TestTrue(TEXT("ease times"), EaseSeconds.Apply(TEXT("ac.Seasons.EaseSeconds"), TEXT("4")) &&
		ScheduleEaseSeconds.Apply(TEXT("ac.Seasons.ScheduleEaseSeconds"), TEXT("300"))))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		EaseSeconds.Restore();
		ScheduleEaseSeconds.Restore();
	};
	auto Asking = [](EAcSeason Season)
	{
		FAcSeasonInputs Inputs;
		Inputs.Setting = Season;
		Inputs.bAvailable = true;
		Inputs.bRemasteredWorldArt = true;
		return Inputs;
	};

	UAcSeasonDomain* Domain = NewObject<UAcSeasonDomain>();
	Domain->PublishInputsForTesting(Asking(EAcSeason::Winter));
	Domain->ArmEaseForTesting();

	// The schedule turning Winter to Spring hands over through Default over the slow ease: 150 s out, 150 s in.
	Domain->PublishInputsForTesting(Asking(EAcSeason::Spring), true);
	Domain->AdvanceEaseForTesting(4.0f);
	TestEqual(TEXT("a quick ease's time later Winter is still fading"), Domain->GetEffectiveSeason(), EAcSeason::Winter);
	TestTrue(TEXT("and has barely moved"), Domain->GetWinterWeight() > 0.99f);
	Domain->AdvanceEaseForTesting(146.0f);
	TestEqual(TEXT("half the slow ease later Winter is gone"), Domain->GetWinterWeight(), 0.0f);
	Domain->AdvanceEaseForTesting(75.0f);
	TestEqual(TEXT("and Spring is half in"), Domain->GetEffectiveSeason(), EAcSeason::Spring);
	TestTrue(TEXT("at half weight"), FMath::IsNearlyEqual(Domain->GetSpringWeight(), 0.5f, 0.01f));

	// The player turning seasons off mid-ease drains Spring at the quick pace from where it stands.
	Domain->PublishInputsForTesting(Asking(EAcSeason::Default));
	Domain->AdvanceEaseForTesting(1.0f);
	TestTrue(TEXT("the quick pace takes over without a jump"), Domain->GetSpringWeight() > 0.0f &&
		Domain->GetSpringWeight() < 0.5f);
	Domain->AdvanceEaseForTesting(2.0f);
	TestEqual(TEXT("and finishes within the quick ease"), Domain->GetEffectiveSeason(), EAcSeason::Default);

	// The player changing the setting while a scheduled ease runs toward the same season quickens it in place.
	Domain->PublishInputsForTesting(Asking(EAcSeason::Winter), true);
	Domain->AdvanceEaseForTesting(75.0f);
	const float SlowWeight = Domain->GetWinterWeight();
	TestTrue(TEXT("a scheduled ease is under way"), SlowWeight > 0.0f && SlowWeight < 1.0f);
	Domain->PublishInputsForTesting(Asking(EAcSeason::Winter));
	TestEqual(TEXT("a same-season player change keeps the weight"), Domain->GetWinterWeight(), SlowWeight);
	Domain->AdvanceEaseForTesting(4.0f);
	TestEqual(TEXT("and finishes within the quick ease"), Domain->GetWinterWeight(), 1.0f);

	// A scheduled turn from Autumn to Winter hands over through Default: 150 s out, 150 s in.
	Domain->PublishInputsForTesting(Asking(EAcSeason::Autumn));
	Domain->AdvanceEaseForTesting(4.0f);
	TestEqual(TEXT("settled in Autumn"), Domain->GetAutumnWeight(), 1.0f);
	Domain->PublishInputsForTesting(Asking(EAcSeason::Winter), true);
	Domain->AdvanceEaseForTesting(75.0f);
	TestTrue(TEXT("a quarter into the slow Autumn->Winter handoff, Autumn is half out and Winter has not begun"),
		Domain->GetEffectiveSeason() == EAcSeason::Autumn &&
		FMath::IsNearlyEqual(Domain->GetAutumnWeight(), 0.5f, 0.01f) && Domain->GetWinterWeight() == 0.0f);
	Domain->AdvanceEaseForTesting(75.0f);
	TestTrue(TEXT("at half the slow ease both weights are zero"),
		Domain->GetAutumnWeight() == 0.0f && Domain->GetWinterWeight() == 0.0f);
	Domain->AdvanceEaseForTesting(75.0f);
	TestTrue(TEXT("three quarters in, Winter is half in with no Autumn"),
		Domain->GetEffectiveSeason() == EAcSeason::Winter &&
		FMath::IsNearlyEqual(Domain->GetWinterWeight(), 0.5f, 0.01f) && Domain->GetAutumnWeight() == 0.0f);
	Domain->AdvanceEaseForTesting(75.0f);
	TestEqual(TEXT("full Winter after the full slow ease"), Domain->GetWinterWeight(), 1.0f);

	// An override takes the quick pace even when the schedule changes in the same frame.
	FAcSeasonInputs Preview = Asking(EAcSeason::Default);
	Preview.ForceAutumn = 1;
	Domain->PublishInputsForTesting(Preview, true);
	Domain->AdvanceEaseForTesting(2.0f);
	TestTrue(TEXT("Winter hands off through zero"), Domain->GetWinterWeight() == 0.0f &&
		Domain->GetAutumnWeight() == 0.0f);
	Domain->AdvanceEaseForTesting(1.0f);
	TestEqual(TEXT("Autumn is half in at three seconds"), Domain->GetAutumnWeight(), 0.5f);
	Preview.ForceAutumn = 0;
	Domain->PublishInputsForTesting(Preview, true);
	Domain->AdvanceEaseForTesting(2.0f);
	TestEqual(TEXT("ForceAutumn 0 drains to Default"), Domain->GetEffectiveSeason(), EAcSeason::Default);

	// A scheduled turn that leaves the presented season alone (Default staying Default) changes nothing.
	const uint32 Revision = Domain->GetSeasonRevision();
	Domain->PublishInputsForTesting(Asking(EAcSeason::Default), true);
	TestEqual(TEXT("no revision for an unchanged presented season"), Domain->GetSeasonRevision(), Revision);
	return true;
}

#endif
