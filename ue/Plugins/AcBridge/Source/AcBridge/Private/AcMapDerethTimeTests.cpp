#if WITH_DEV_AUTOMATION_TESTS

#include "AcMapDerethTime.h"

#include "AcCore/AcDatRegionCalendar.h"
#include "AcMapWindowTestHelpers.h"
#include "AcOriginalViewDatSource.h"
#include "AcRegionCalendarSource.h"
#include "AcTestScratch.h"
#include "AcUiPresentation.h"
#include "AcUiSettleTestHelpers.h"

#include "../../AcClientCoreTests/DatTestFile.h"
#include "../../AcClientCoreTests/RegionCalendarTestRecord.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// Dereth's date under the map (#10340): what it reads from a calendar, and what the line shows of it.

static AcCore::FRegionCalendar MakeDerethTimeCalendar()
{
	// Days of 8 seconds, six to a year, two seconds ahead of the clock.
	AcCore::FRegionCalendar Calendar;
	Calendar.ZeroTime = 2.0;
	Calendar.ZeroYear = 10;
	Calendar.DayLength = 8.0f;
	Calendar.DaysPerYear = 6;
	Calendar.YearSpec = "P.Y.";
	Calendar.TimesOfDay = {{0.0f, "Night"}, {0.5f, "Day"}};
	Calendar.Seasons = {{0, "Thaw"}, {3, "Sow"}};
	return Calendar;
}

static FString JoinDerethTimeLines(const FAcMapDerethTime& Time)
{
	TArray<FString> Lines;
	for (const FText& Line : AcMapDerethTime::Lines(Time))
	{
		Lines.Add(Line.ToString());
	}
	return FString::Join(Lines, TEXT(" | "));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDerethTimeReadTest,
	"Mattekar.UI.Map.DerethTimeRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDerethTimeReadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcCore::FRegionCalendar Calendar = MakeDerethTimeCalendar();
	TestEqual(TEXT("the hour, the day and the year, then less of it"),
		JoinDerethTimeLines(AcMapDerethTime::Read(&Calendar, 50.0)), FString(TEXT("Day, Thaw 1, 11 P.Y. | Day, Thaw 1 | Thaw 1")));
	Calendar.Seasons[0].Name = "Frost, Early";
	Calendar.YearSpec = "";
	TestEqual(TEXT("a server's own names, a comma in one and no year name"),
		JoinDerethTimeLines(AcMapDerethTime::Read(&Calendar, 50.0)),
		FString(TEXT("Day, Frost, Early 1, 11 | Day, Frost, Early 1 | Frost, Early 1")));
	Calendar.TimesOfDay[1].Name = std::string(30, 'x');
	TestEqual(TEXT("an hour too long for retail's own buffer is left out"),
		JoinDerethTimeLines(AcMapDerethTime::Read(&Calendar, 50.0)), FString(TEXT("Frost, Early 1, 11 | Frost, Early 1")));
	TestEqual(TEXT("no calendar, no date"), JoinDerethTimeLines(AcMapDerethTime::Read(nullptr, 50.0)), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDerethTimeSessionTest,
	"Mattekar.UI.Map.DerethTimeSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDerethTimeSessionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Root = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(AcTestScratch::Dir(), TEXT("DerethTimeSession"), FGuid::NewGuid().ToString()));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const auto Write = [&Root](const TCHAR* Name, const char* Season)
	{
		AcCore::FRegionCalendar Calendar = MakeDerethTimeCalendar();
		Calendar.Seasons[0].Name = Season;
		const FString Directory = Root / Name;
		return IFileManager::Get().MakeDirectory(*Directory, true) && AcCoreTest::WriteMovementDat(
			*(Directory / TEXT("client_portal.dat")), {{0x13000000u, AcCoreTest::MakeRegionRecord(Calendar)}});
	};
	if (!TestTrue(TEXT("write two servers' DATs"), Write(TEXT("First"), "Thaw") && Write(TEXT("Second"), "Emberfall")))
	{
		return false;
	}
	const auto DayOn = [&Root](const TCHAR* Name)
	{
		const AcOriginalView::FDatSource Source{Name ? Root / Name : FString(), true};
		return AcMapDerethTime::Read(AcRegionCalendarSource::FindIn(Source), 50.0).Day;
	};
	TestEqual(TEXT("one server's names"), DayOn(TEXT("First")), FString(TEXT("Thaw 1")));
	TestEqual(TEXT("then another's"), DayOn(TEXT("Second")), FString(TEXT("Emberfall 1")));
	TestTrue(TEXT("DATs that don't open leave no date, not the last server's"), DayOn(TEXT("Missing")).IsEmpty());
	TestEqual(TEXT("and back"), DayOn(TEXT("First")), FString(TEXT("Thaw 1")));
	TestTrue(TEXT("no session, no date"), DayOn(nullptr).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapDerethTimeLineTest,
	"Mattekar.UI.Map.DerethTimeLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapDerethTimeLineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted line checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UTextBlock* Date = Open.Find<UTextBlock>(TEXT("MapDate"));
	UTextBlock* Position = Open.Find<UTextBlock>(TEXT("MapCoordinates"));
	USizeBox* Frame = Open.Find<USizeBox>(TEXT("MapFrame"));
	if (!TestNotNull(TEXT("the date"), Date) || !TestNotNull(TEXT("the position"), Position) ||
		!TestNotNull(TEXT("the frame"), Frame))
	{
		return false;
	}
	FAcUiModelTestAccess::SetMapPlayer(Open.Model(), true);
	const auto Resize = [Frame](float Width, float Height)
	{
		Frame->SetWidthOverride(Width);
		Frame->SetHeightOverride(Height);
	};
	const auto Shown = [Date]() { return Date->IsVisible() ? Date->GetText().ToString() : FString(); };
	const auto Paint = [&Open]() { PaintHudLayoutTestViewport(Open.Viewport, FIntPoint(1920, 1080)); };

	Paint();
	TestTrue(TEXT("no date known: nothing beside the position"), Shown().IsEmpty());
	const double LineHeight = Position->GetCachedGeometry().GetLocalSize().Y;

	// Retail's own longest names.
	const FAcMapDerethTime Longest{TEXT("Darktide-and-Half"), TEXT("Verdantine 30"), TEXT("112 P.Y.")};
	const FString Full = TEXT("Darktide-and-Half, Verdantine 30, 112 P.Y.");
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("the date arrives"), [&]() { Open.Map->SetDerethTime(Longest); }});
	Steps.Add({TEXT("the smallest window"), [&]() { Resize(640.0f, 480.0f); }});
	Steps.Add({TEXT("a wide one again"), [&]() { Resize(1100.0f, 760.0f); }});
	AcUiSettleTests::CheckSteps(*this, *Open.Window, Paint, Steps);
	TestEqual(TEXT("a wide window says all of it"), Shown(), Full);
	TestTrue(TEXT("in the position's font"), Date->GetFont() == Position->GetFont());
	TestTrue(TEXT("and its color"), Date->GetColorAndOpacity() == Position->GetColorAndOpacity());
	TestEqual(TEXT("the line grows no taller for it"), static_cast<double>(Position->GetCachedGeometry().GetLocalSize().Y), LineHeight, 0.5);

	// The smallest window at the largest text: the date gives way, the position never does.
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Resize(640.0f, 480.0f);
	const auto CheckFits = [&](const TCHAR* When)
	{
		Paint();
		Paint();
		const FGeometry PositionPlace = Position->GetCachedGeometry();
		TestTrue(FString::Printf(TEXT("%s: the position has room for all of '%s'"), When, *Position->GetText().ToString()),
			Position->GetDesiredSize().X <= PositionPlace.GetLocalSize().X + 0.5);
		if (Date->IsVisible())
		{
			TestTrue(FString::Printf(TEXT("%s: so has the date, '%s'"), When, *Shown()),
				Date->GetDesiredSize().X <= Date->GetCachedGeometry().GetLocalSize().X + 0.5);
		}
	};
	CheckFits(TEXT("outdoors"));
	AddInfo(FString::Printf(TEXT("640 x 480 at Text Scale 1.5: '%s' beside '%s'"), *Shown(), *Position->GetText().ToString()));
	FAcMapDerethTime Custom{TEXT("The Long Hour Before Morning"), TEXT("Harvestgain-of-the-Elders 30"), TEXT("1112 P.Y.")};
	Open.Map->SetDerethTime(Custom);
	CheckFits(TEXT("a server's longer names"));
	TestFalse(TEXT("the year goes first"), Shown().Contains(Custom.Year));
	Custom.Day = FString::ChrN(200, TEXT('W'));
	Open.Map->SetDerethTime(Custom);
	CheckFits(TEXT("a day no line holds"));
	TestTrue(TEXT("then no date is shown, not a cut one"), Shown().IsEmpty());

	Open.Map->SetDerethTime(FAcMapDerethTime());
	Paint();
	TestTrue(TEXT("out of the world the date goes"), Shown().IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
