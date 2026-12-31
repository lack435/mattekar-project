#include "AcCharacterModel.h"
#include "AcExperienceBarWidget.h"
#include "AcExperienceProgress.h"
#include "AcTestScratch.h"
#include "AcUiHudZones.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiThemeOverlay.h"
#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcEditHudDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudResizeGripTestHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiSkin.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiSkinMeter.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"
#include "Widgets/SVirtualWindow.h"

// #2624: the HUD's experience bar. The progress maths at a level's boundaries and the highest level, the tooltip's
// words, the bar's zone (bottom centre, two thirds of the width, clear of every other zone at the standard
// resolutions and UI Scales), and the painted bar following its zone and its model.

namespace AcExperienceBarTests
{
	/** A short table in the DAT's shape: levels 0 and 1 begin at 0, the last (4) has no next. */
	const TArray<int64> GThresholds = {0, 0, 1000, 2777, 5000};

	FBox2D Reserved(FName Id, const FVector2D& View)
	{
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(Id, View, Rect);
		return Rect;
	}

	bool Overlaps(const FBox2D& A, const FBox2D& B)
	{
		return FMath::Min(A.Max.X, B.Max.X) - FMath::Max(A.Min.X, B.Min.X) > 0.01 &&
			FMath::Min(A.Max.Y, B.Max.Y) - FMath::Max(A.Min.Y, B.Min.Y) > 0.01;
	}

	void SetCharacter(UAcCharacterModel& Model, int32 Level, int64 TotalXp, int64 AvailableXp)
	{
		FAcUiModelTestAccess::SetCharacter(Model, Level, TotalXp, AvailableXp, 0, {}, {}, {}, {}, GThresholds);
	}

	/** #2660: a profile root of its own, a character's profile active on a window manager, Edit HUD on it, and the bar. */
	struct FWidthMode
	{
		static constexpr uint32 Gid = 0x50000660u;
		FHudLayoutTestViewport Viewport;
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("ExperienceWidth"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FString Token = TEXT("v1-0000000000002660");
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* EditHud = NewObject<UAcEditHudDomain>();
		UAcCharacterModel* Model = NewObject<UAcCharacterModel>();
		UAcExperienceBarWidget* Bar = nullptr;

		FWidthMode()
		{
			FAcLocalAccountScope Account;
			Account.Token = Token;
			Account.bWritable = true;
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			WindowManager->ActivateLayoutProfile(Account, Gid);
			EditHud->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
			Bar = CreateWidget<UAcExperienceBarWidget>(Viewport.World, UAcExperienceBarWidget::StaticClass());
			if (Bar)
			{
				WindowManager->Present(Bar);
				Bar->SetCharacterModel(Model);
				SetCharacter(*Model, 2, 1444, 50);
			}
		}

		~FWidthMode()
		{
			if (Bar)
			{
				Bar->SetCharacterModel(nullptr);
				Bar->RemoveFromParent();
			}
			EditHud->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		FString CharacterFileText() const
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *FPaths::Combine(Root, TEXT("Accounts"), Token, TEXT("Layout"),
				FString::Printf(TEXT("%08X.json"), Gid)));
			return Text;
		}

		/** The bar as painted (scaled), and its canvas, in layout units. */
		bool Measure(FBox2D& OutFrame, FVector2D& OutCanvas) const
		{
			const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
			OutFrame = Facts.LiveRectLocal;
			OutCanvas = Facts.LiveParentSize;
			return Facts.bHasLiveRect;
		}

		/** A press on the grip, a move of Delta canvas layout units, and the release, as the pointer would make them. */
		bool DragGrip(const FVector2D& Delta) const
		{
			FAcHudPanelResizeFacts Facts;
			TSharedPtr<SWidget> Target;
			if (!Bar->FindLayoutResizePoint(Facts, Target) || !Bar->IsLayoutResizeHandleHit(Facts.PressScreen))
			{
				return false;
			}
			const auto Event = [](const FVector2D& Position, bool bHeld)
			{
				TSet<FKey> Pressed;
				if (bHeld)
				{
					Pressed.Add(EKeys::LeftMouseButton);
				}
				return FPointerEvent(0, 0, Position, Position, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
			};
			UAcHudPanel& Panel = *Bar;
			const FVector2D Release = Facts.PressScreen + Delta * Facts.LayoutScale;
			if (!Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), Event(Facts.PressScreen, true)).IsEventHandled())
			{
				return false;
			}
			Panel.NativeOnMouseMove(Panel.GetCachedGeometry(), Event(Release, true));
			Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), Event(Release, false));
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceProgressMathTest,
	"Mattekar.UI.Experience.ProgressMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceProgressMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcExperienceBarTests::GThresholds;
	// The first XP of a level: nothing earned yet, the whole level to go.
	FAcExperienceProgress At = AcExperienceProgress::Compute(2, 1000, 7, GThresholds);
	TestTrue(TEXT("a level's start is progress"), At.State == EAcExperienceState::Progress);
	TestEqual(TEXT("nothing earned"), At.EarnedThisLevel, static_cast<int64>(0));
	TestEqual(TEXT("the level's span"), At.RequiredThisLevel, static_cast<int64>(1777));
	TestEqual(TEXT("all of it to go"), At.Remaining, static_cast<int64>(1777));
	TestEqual(TEXT("an empty fill"), At.Fraction, 0.0);
	TestEqual(TEXT("the unassigned XP is carried"), At.AvailableXp, static_cast<int64>(7));
	// One XP short of the next level: never reads full.
	At = AcExperienceProgress::Compute(2, 2776, 0, GThresholds);
	TestEqual(TEXT("one to go"), At.Remaining, static_cast<int64>(1));
	TestTrue(TEXT("almost full"), At.Fraction > 0.999 && At.Fraction < 1.0);
	TestEqual(TEXT("its percentage rounds down"), AcExperienceProgress::FormatPercent(At.Fraction).ToString(),
		FString(TEXT("99.9%")));
	// The next level's first XP starts that level over.
	At = AcExperienceProgress::Compute(3, 2777, 0, GThresholds);
	TestTrue(TEXT("the next level starts empty"), At.State == EAcExperienceState::Progress && At.EarnedThisLevel == 0 &&
		At.RequiredThisLevel == 2223 && At.Fraction == 0.0);
	TestEqual(TEXT("half way"), AcExperienceProgress::FormatPercent(AcExperienceProgress::Compute(2, 1888, 0,
		GThresholds).Fraction).ToString(), FString(TEXT("49.9%")));
	// A total the level does not match (a stale or odd snapshot) is clamped to the level, never past it.
	At = AcExperienceProgress::Compute(2, 500, 0, GThresholds);
	TestTrue(TEXT("under the level's start: empty"), At.EarnedThisLevel == 0 && At.Fraction == 0.0 && At.Remaining == 2277);
	At = AcExperienceProgress::Compute(2, 9000, 0, GThresholds);
	TestTrue(TEXT("past the next level's start: full, none to go"), At.EarnedThisLevel == 1777 && At.Fraction == 1.0 &&
		At.Remaining == 0);
	// The table's last level: full, a state of its own.
	At = AcExperienceProgress::Compute(4, 6000, 0, GThresholds);
	TestTrue(TEXT("the last level is the highest"), At.State == EAcExperienceState::HighestLevel && At.Fraction == 1.0);
	// Outside the table, or a table that does not rise: unknown, empty.
	TestTrue(TEXT("past the table: unknown"), AcExperienceProgress::Compute(5, 6000, 0, GThresholds).State ==
		EAcExperienceState::Unknown);
	TestTrue(TEXT("no table: unknown"), AcExperienceProgress::Compute(2, 1000, 0, TArray<int64>()).State ==
		EAcExperienceState::Unknown);
	const FAcExperienceProgress Flat = AcExperienceProgress::Compute(0, 0, 0, GThresholds);
	TestTrue(TEXT("a level whose next starts at the same total: unknown"), Flat.State == EAcExperienceState::Unknown &&
		Flat.Fraction == 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceTooltipTest,
	"Mattekar.UI.Experience.Tooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Levels 184 and 185 begin where the DAT's table has them: grouped digits, the percentage, the Character sheet's
	// words.
	TArray<int64> Thresholds;
	Thresholds.Init(0, 185);
	Thresholds.Add(27512210247);
	Thresholds[184] = 26795785797;
	const FAcExperienceProgress Progress = AcExperienceProgress::Compute(184, 27153998022, 21100000000, Thresholds);
	TestEqual(TEXT("mid level"), AcExperienceProgress::BuildTooltip(Progress).ToText().ToString(), FString(TEXT(
		"Level 184\n"
		"Earned this level: 358,212,225 of 716,424,450 (50.0%)\n"
		"XP to level 185: 358,212,225\n"
		"Total XP: 27,153,998,022\n"
		"Unassigned XP: 21,100,000,000")));
	const FAcExperienceProgress Highest = AcExperienceProgress::Compute(185, 191226310247, 108218032238, Thresholds);
	TestEqual(TEXT("the highest level"), AcExperienceProgress::BuildTooltip(Highest).ToText().ToString(), FString(TEXT(
		"Level 185\n"
		"Highest level reached\n"
		"Total XP: 191,226,310,247\n"
		"Unassigned XP: 108,218,032,238")));
	const FAcExperienceProgress Unknown = AcExperienceProgress::Compute(12, 5000, 0, TArray<int64>());
	TestEqual(TEXT("no table"), AcExperienceProgress::BuildTooltip(Unknown).ToText().ToString(), FString(TEXT(
		"Level 12\n"
		"XP to the next level isn't known.\n"
		"Total XP: 5,000\n"
		"Unassigned XP: 0")));
	return true;
}

// The zone on every layout the standard resolutions give (the layout is 1080 units tall at UI Scale 1.0 whatever the
// resolution, so 1280x720 to 3840x2160 at UI Scale 0.75 to 1.5 is 1280x720 to 2560x1440 units, and the wide screens):
// centred at the bottom, 4 units above the edge, 8 tall and two thirds of the width, inside the viewport and clear of
// every other zone (the lifted chat and the cluster included).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceZoneTest,
	"Mattekar.UI.Experience.DefaultPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceZoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExperienceBarTests;
	const FVector2D Layouts[] = {FVector2D(1280.0, 720.0), FVector2D(1536.0, 864.0), FVector2D(1920.0, 1080.0),
		FVector2D(2560.0, 1440.0), FVector2D(2580.0, 1080.0), FVector2D(3440.0, 1440.0)};
	for (const FVector2D& View : Layouts)
	{
		const FString Case = FString::Printf(TEXT("%.0fx%.0f"), View.X, View.Y);
		const FBox2D Bar = Reserved(TEXT("Experience"), View);
		TestTrue(Case + TEXT(": centred"), FMath::IsNearlyEqual(Bar.GetCenter().X, View.X * 0.5, 0.01));
		TestTrue(Case + TEXT(": two thirds of the width"), FMath::IsNearlyEqual(Bar.GetSize().X, View.X * 2.0 / 3.0, 0.5));
		TestTrue(Case + TEXT(": thin, at the very bottom"), FMath::IsNearlyEqual(Bar.GetSize().Y, 8.0, 0.01) &&
			FMath::IsNearlyEqual(Bar.Max.Y, View.Y - 4.0, 0.01));
		TestTrue(Case + TEXT(": inside the viewport"), Bar.Min.X >= 0.0 && Bar.Max.X <= View.X);
		for (const FName Id : AcUiHudZones::GetZonedIds())
		{
			if (Id != FName(TEXT("Experience")))
			{
				TestFalse(FString::Printf(TEXT("%s: clear of %s"), *Case, *Id.ToString()), Overlaps(Bar, Reserved(Id, View)));
			}
		}
		TestTrue(Case + TEXT(": under the combat cluster"), Bar.Min.Y >= Reserved(TEXT("ActionBar"), View).Max.Y);

		// #8324: split (luminance over XP), 12 tall on the same bottom edge, still clear of every other zone.
		FAcUiHudZoneOptions Split;
		Split.bExperienceSplit = true;
		FBox2D SplitBar(ForceInit);
		AcUiHudZones::FindReservedRect(TEXT("Experience"), View, SplitBar, Split);
		TestTrue(Case + TEXT(": split, 12 tall on the same bottom edge"),
			FMath::IsNearlyEqual(SplitBar.GetSize().Y, 12.0, 0.01) && FMath::IsNearlyEqual(SplitBar.Max.Y, View.Y - 4.0, 0.01));
		for (const FName Id : AcUiHudZones::GetZonedIds())
		{
			if (Id != FName(TEXT("Experience")))
			{
				FBox2D Other(ForceInit);
				AcUiHudZones::FindReservedRect(Id, View, Other, Split);
				TestFalse(FString::Printf(TEXT("%s: split, clear of %s"), *Case, *Id.ToString()), Overlaps(SplitBar, Other));
			}
		}
	}
	return true;
}

// The painted bar: at its zone on two viewports, hidden without a character, its fill at once on a first show or a
// level change and easing on more XP within a level, the positive fill at the highest level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceBarWidgetTest,
	"Mattekar.UI.Experience.Widget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceBarWidgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExperienceBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted experience bar is not measured"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterModel* Model = NewObject<UAcCharacterModel>();
	UAcExperienceBarWidget* Bar = CreateWidget<UAcExperienceBarWidget>(Viewport.World, UAcExperienceBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Bar->SetCharacterModel(nullptr);
		Bar->RemoveFromParent();
	};
	WindowManager->Present(Bar);
	Bar->SetCharacterModel(Model);
	TestFalse(TEXT("no character: hidden"), Bar->IsVisible());

	SetCharacter(*Model, 2, 1444, 50);
	TestTrue(TEXT("a character: shown"), Bar->IsVisible());
	TestEqual(TEXT("its first fill shows at once"), Bar->GetShownFraction(), 444.0f / 1777.0f, 0.0001f);
	TestTrue(TEXT("the tooltip names the level"), Bar->GetTooltipContent().ToText().ToString().StartsWith(TEXT("Level 2\n")));
	const FLinearColor Accent = AcUiTheme::Get().Get(TEXT("color.accent"), AcUiPresentation::IsHighContrast());
	TestTrue(TEXT("filled in horn"), Bar->GetFillColorForDiagnostics().Equals(Accent));

	const auto Measure = [this, &Viewport, Bar](const FIntPoint& Size, float Scale)
	{
		PaintHudLayoutTestViewport(Viewport, Size, nullptr, Scale);
		PaintHudLayoutTestViewport(Viewport, Size, nullptr, Scale);
		const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
		const FVector2D View = FVector2D(Size) / Scale;
		const FBox2D Zone = Reserved(TEXT("Experience"), View);
		TestTrue(FString::Printf(TEXT("%dx%d at %.2f: at its zone (%.1f,%.1f %.1fx%.1f; zone %.1f,%.1f %.1fx%.1f)"), Size.X,
			Size.Y, Scale, Facts.LiveRectLocal.Min.X, Facts.LiveRectLocal.Min.Y, Facts.LiveRectLocal.GetSize().X,
			Facts.LiveRectLocal.GetSize().Y, Zone.Min.X, Zone.Min.Y, Zone.GetSize().X, Zone.GetSize().Y),
			Facts.bHasLiveRect && Facts.LiveRectLocal.Min.Equals(Zone.Min, 0.5) && Facts.LiveRectLocal.Max.Equals(Zone.Max, 0.5));
	};
	Measure(FIntPoint(1920, 1080), 1.0f);
	Measure(FIntPoint(1280, 720), 1.0f);
	Measure(FIntPoint(1280, 720), 1.5f);

	// More XP in the same level eases there (the fill has not jumped); a level gained shows at once.
	SetCharacter(*Model, 2, 2000, 50);
	TestTrue(TEXT("more XP: the target moves"), FMath::IsNearlyEqual(Bar->GetProgress().Fraction, 1000.0 / 1777.0, 1e-6));
	TestEqual(TEXT("but the fill eases, not jumps"), Bar->GetShownFraction(), 444.0f / 1777.0f, 0.0001f);
	SetCharacter(*Model, 3, 3000, 50);
	TestEqual(TEXT("a level gained: the new level's share at once, no sweep back"), Bar->GetShownFraction(),
		223.0f / 2223.0f, 0.0001f);

	// The highest level: full, in the positive tone.
	SetCharacter(*Model, 4, 6000, 50);
	TestEqual(TEXT("the highest level is full"), Bar->GetShownFraction(), 1.0f, 0.0001f);
	const FLinearColor Positive = AcUiTheme::Get().Get(TEXT("color.positive"), AcUiPresentation::IsHighContrast());
	TestTrue(TEXT("in the positive tone"), Bar->GetFillColorForDiagnostics().Equals(Positive));
	TestTrue(TEXT("its tooltip says so"), Bar->GetTooltipContent().ToText().ToString().Contains(TEXT("Highest level reached")));
	return true;
}

// #2660: the zone's width follows the share the grip set, kept to what fits: at least a fifth, at most the width less a
// margin at either end, the default for a share that is not one; centred and at the bottom whatever the share.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceWidthShareZoneTest,
	"Mattekar.UI.Experience.WidthShareZone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceWidthShareZoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto ZoneFor = [](double Share, const FVector2D& View)
	{
		FAcUiHudZoneOptions Options;
		Options.ExperienceWidthShare = Share;
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(TEXT("Experience"), View, Rect, Options);
		return Rect;
	};
	for (const FVector2D& View : {FVector2D(1280.0, 720.0), FVector2D(1920.0, 1080.0), FVector2D(2560.0, 1440.0)})
	{
		const FString Case = FString::Printf(TEXT("%.0fx%.0f"), View.X, View.Y);
		const FBox2D Half = ZoneFor(0.5, View);
		TestEqual(Case + TEXT(": half the width"), Half.GetSize().X, FMath::RoundToDouble(View.X * 0.5), 0.01);
		TestTrue(Case + TEXT(": centred, 8 tall at the bottom"), FMath::IsNearlyEqual(Half.GetCenter().X, View.X * 0.5, 0.5) &&
			FMath::IsNearlyEqual(Half.GetSize().Y, 8.0, 0.01) && FMath::IsNearlyEqual(Half.Max.Y, View.Y - 4.0, 0.01));
		TestEqual(Case + TEXT(": never under a fifth"), ZoneFor(0.05, View).GetSize().X, FMath::RoundToDouble(View.X * 0.2), 0.01);
		const FBox2D Widest = ZoneFor(1.0, View);
		TestTrue(Case + TEXT(": never past a margin from either edge"), Widest.Min.X >= 24.0 - 0.5 && Widest.Max.X <= View.X - 24.0 + 0.5);
		TestEqual(Case + TEXT(": a share that is not one reads as two thirds"), ZoneFor(-1.0, View).GetSize().X,
			FMath::RoundToDouble(View.X * 2.0 / 3.0), 0.01);
	}
	return true;
}

// #2660 (review 31): in Edit HUD the grip above the bar's right end sets its width only, in whole percents of the
// viewport's width, both ends moving so it keeps its centre and its zone; clamped to a fifth and to a margin from
// either edge. Done writes the share as its `size` with no `anchor`, so a smaller viewport keeps the proportion;
// Size % still applies beside it and the grip's travel is divided by it; Cancel puts the saved share back; a profile
// width that is no share reads as two thirds; Reset element puts back two thirds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceWidthGripTest,
	"Mattekar.UI.Experience.EditHudGripSetsWidth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceWidthGripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExperienceBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted experience bar is not measured"));
		return true;
	}
	FWidthMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	FBox2D Frame(ForceInit);
	FVector2D Canvas = FVector2D::ZeroVector;
	{
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
		Window.Paint();
		Window.Paint();
		if (!TestTrue(TEXT("the bar is laid out"), Mode.Measure(Frame, Canvas)))
		{
			return false;
		}
		const double Width = Canvas.X;
		TestEqual(TEXT("two thirds wide by default"), Frame.GetSize().X, FMath::RoundToDouble(Width * 2.0 / 3.0), 0.5);
		TestFalse(TEXT("locked, the grip is not there"), Mode.DragGrip(FVector2D(96.0, 0.0)));
		if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		TestTrue(TEXT("the bar keeps Size % beside its grip"), Mode.Bar->CanScaleElement());
		FBox2D Grip(ForceInit);
		AcHudResizeGripTests::ExpectGripClear(*this, TEXT("1920x1080"), *Mode.Bar, Window,
			{TEXT("ExperienceFrame"), TEXT("HudDragHandle")}, Grip);
		TestTrue(TEXT("the grip sits above the bar"), Grip.Max.Y <= Mode.Bar->GetCachedGeometry().LocalToAbsolute(
			FVector2D(0.0, Frame.Min.Y)).Y + 0.5);

		// Dragged to a width, in whole percents: both ends move, the height and the bottom stay.
		const auto DragToPercent = [this, &Mode, &Window, &Frame, &Canvas](int32 Percent, const TCHAR* What)
		{
			const double Wanted = FMath::RoundToDouble(Canvas.X * Percent / 100.0);
			const bool bDragged = Mode.DragGrip(FVector2D((Wanted - Frame.GetSize().X) * 0.5, -3.0));
			Window.Paint();
			Window.Paint();
			FBox2D Before = Frame;
			Mode.Measure(Frame, Canvas);
			TestTrue(FString::Printf(TEXT("%s: dragged"), What), bDragged);
			TestEqual(FString::Printf(TEXT("%s: %d%% of the width"), What, Percent), Frame.GetSize().X, Wanted, 0.5);
			TestEqual(FString::Printf(TEXT("%s: the share"), What), Mode.Bar->GetWidthShare(), Percent / 100.0, 1e-9);
			TestTrue(FString::Printf(TEXT("%s: centred still (%s)"), What, *Frame.ToString()),
				FMath::IsNearlyEqual(Frame.GetCenter().X, Canvas.X * 0.5, 0.5));
			TestTrue(FString::Printf(TEXT("%s: as thin, at the bottom"), What), FMath::IsNearlyEqual(Frame.GetSize().Y, 8.0, 0.01) &&
				FMath::IsNearlyEqual(Frame.Max.Y, Before.Max.Y, 0.01));
		};
		DragToPercent(77, TEXT("wider"));
		// Far narrower or wider than fits: clamped.
		TestTrue(TEXT("dragged far in"), Mode.DragGrip(FVector2D(-Canvas.X, 0.0)));
		Window.Paint();
		Window.Paint();
		Mode.Measure(Frame, Canvas);
		TestEqual(TEXT("never under a fifth"), Frame.GetSize().X, FMath::RoundToDouble(Canvas.X * 0.2), 0.5);
		TestTrue(TEXT("dragged far out"), Mode.DragGrip(FVector2D(Canvas.X, 0.0)));
		Window.Paint();
		Window.Paint();
		Mode.Measure(Frame, Canvas);
		TestTrue(FString::Printf(TEXT("never past a margin from either edge (%s)"), *Frame.ToString()),
			Frame.Min.X >= 24.0 - 0.5 && Frame.Max.X <= Canvas.X - 24.0 + 0.5 && Frame.GetSize().X > Canvas.X * 0.9);
		DragToPercent(50, TEXT("half"));
		TestTrue(TEXT("Done"), Mode.EditHud->Done());
		const FAcLayoutEntry* Saved = Mode.WindowManager->GetLayoutProfiles().Find(TEXT("Experience"));
		TestTrue(TEXT("Done saved the share as its size, and no place"), Saved && Saved->bHasSize &&
			FMath::IsNearlyEqual(Saved->Size.X, 0.5, 1e-9) && FMath::IsNearlyEqual(Saved->Size.Y, 8.0, 1e-9) && !Saved->bHasAnchor);
		const FString Written = Mode.CharacterFileText();
		TestTrue(FString::Printf(TEXT("the file has it: %s"), *Written), Written.Contains(TEXT("\"Experience\"")));

		// Size % applies beside the share; a grip's travel is divided by it; Cancel puts the saved share back.
		if (!TestTrue(TEXT("Edit HUD opens again"), Mode.EditHud->Begin()))
		{
			return false;
		}
		TestTrue(TEXT("Size 150%"), Mode.EditHud->SetElementScale(TEXT("Experience"), 1.5));
		Window.Paint();
		Window.Paint();
		Mode.Measure(Frame, Canvas);
		TestEqual(TEXT("painted half the width at 150%"), Frame.GetSize().X, FMath::RoundToDouble(Canvas.X * 0.5) * 1.5, 0.5);
		TestTrue(TEXT("still centred"), FMath::IsNearlyEqual(Frame.GetCenter().X, Canvas.X * 0.5, 0.5));
		const double Unscaled = FMath::RoundToDouble(Canvas.X * 0.5);
		TestTrue(TEXT("the grip drags out"), Mode.DragGrip(FVector2D(Canvas.X * 0.03 * 1.5 * 0.5, 0.0)));
		Window.Paint();
		Window.Paint();
		TestEqual(TEXT("three percent wider, the travel divided by the scale"), Mode.Bar->GetWidthShare(), 0.53, 1e-9);
		TestTrue(TEXT("the grip drags far out at 150%"), Mode.DragGrip(FVector2D(Canvas.X, 0.0)));
		Window.Paint();
		Window.Paint();
		Mode.Measure(Frame, Canvas);
		TestTrue(FString::Printf(TEXT("painted, it keeps a margin from either edge (%s)"), *Frame.ToString()),
			Frame.Min.X >= 24.0 - 0.5 && Frame.Max.X <= Canvas.X - 24.0 + 0.5 && Frame.GetSize().X > Canvas.X * 0.9);
		TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
		Window.Paint();
		Window.Paint();
		TestEqual(TEXT("Cancel puts back the saved share"), Mode.Bar->GetWidthShare(), 0.5, 1e-9);
		Mode.Measure(Frame, Canvas);
		TestEqual(TEXT("at 100%"), Frame.GetSize().X, Unscaled, 0.5);
		TestTrue(TEXT("and the file is as Done left it"), Mode.CharacterFileText() == Written);
	}

	// Another viewport: the same share of it.
	{
		const AcUiPointerTests::FUiPointerTestWindow Small(Mode.Viewport.Layer, FIntPoint(1280, 720));
		Small.Paint();
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		TestTrue(FString::Printf(TEXT("a smaller viewport (%s)"), *Canvas.ToString()), Canvas.X < 1500.0);
		TestEqual(TEXT("half of it"), Frame.GetSize().X, FMath::RoundToDouble(Canvas.X * 0.5), 0.5);
		TestTrue(TEXT("centred on it"), FMath::IsNearlyEqual(Frame.GetCenter().X, Canvas.X * 0.5, 0.5));

		// A profile width that is no share (units) reads as two thirds; a share past the bounds applies clamped.
		FAcLayoutEntry Units;
		Units.bHasSize = true;
		Units.Size = FVector2D(900.0, 8.0);
		Mode.Bar->ApplyLayoutEntry(&Units);
		TestEqual(TEXT("units read as two thirds"), Mode.Bar->GetWidthShare(), AcUiHudZones::GExperienceDefaultWidthShare, 1e-9);
		FAcLayoutEntry Tiny;
		Tiny.bHasSize = true;
		Tiny.Size = FVector2D(0.05, 8.0);
		Mode.Bar->ApplyLayoutEntry(&Tiny);
		Small.Paint();
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		TestEqual(TEXT("a tiny share is kept as read"), Mode.Bar->GetWidthShare(), 0.05, 1e-9);
		TestEqual(TEXT("and applied as a fifth"), Frame.GetSize().X, FMath::RoundToDouble(Canvas.X * 0.2), 0.5);

		// Reset element: two thirds again, and the entry has no size.
		Mode.WindowManager->PushLayoutProfile();
		if (!TestTrue(TEXT("Edit HUD opens a third time"), Mode.EditHud->Begin()))
		{
			return false;
		}
		TestTrue(TEXT("Reset element"), Mode.EditHud->ResetElement(TEXT("Experience")));
		Small.Paint();
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		TestEqual(TEXT("Reset: two thirds"), Mode.Bar->GetWidthShare(), AcUiHudZones::GExperienceDefaultWidthShare, 1e-9);
		TestEqual(TEXT("Reset: two thirds wide"), Frame.GetSize().X, FMath::RoundToDouble(Canvas.X * 2.0 / 3.0), 0.5);
		TestTrue(TEXT("Done"), Mode.EditHud->Done());
		const FAcLayoutEntry* After = Mode.WindowManager->GetLayoutProfiles().Find(TEXT("Experience"));
		TestTrue(TEXT("no size saved"), !After || !After->bHasSize);

		// A bar moved off centre keeps the margin on its nearer side when dragged wide.
		if (!TestTrue(TEXT("Edit HUD opens a fourth time"), Mode.EditHud->Begin()))
		{
			return false;
		}
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		FAcLayoutEntry OffCentre;
		OffCentre.bHasAnchor = true;
		OffCentre.Anchor = FVector2D(0.4, Frame.GetCenter().Y / Canvas.Y);
		Mode.Bar->ApplyLayoutEntry(&OffCentre);
		Small.Paint();
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		TestTrue(TEXT("moved off centre"), FMath::IsNearlyEqual(Frame.GetCenter().X, Canvas.X * 0.4, 1.0));
		TestTrue(TEXT("the grip drags far out off centre"), Mode.DragGrip(FVector2D(Canvas.X, 0.0)));
		Small.Paint();
		Small.Paint();
		Mode.Measure(Frame, Canvas);
		TestTrue(FString::Printf(TEXT("off centre, it keeps a margin from either edge (%s)"), *Frame.ToString()),
			Frame.Min.X >= 24.0 - 0.5 && Frame.Max.X <= Canvas.X - 24.0 + 0.5 && Frame.GetSize().X > Canvas.X * 0.6);
		TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	}
	return true;
}

// #8324: the bar by the character and its Mode: XP alone until luminance unlocks, then luminance over XP, 12 tall with
// the zone following, then luminance alone at the table's highest level; its colours; a forced Mode kept in the profile;
// the right-click menu outside Edit HUD only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceSplitTest,
	"Mattekar.UI.Experience.Split",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExperienceBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted experience bar is not measured"));
		return true;
	}
	FWidthMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	UAcExperienceBarWidget& Bar = *Mode.Bar;
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	FBox2D Frame(ForceInit);
	FVector2D Canvas = FVector2D::ZeroVector;
	TestTrue(TEXT("no luminance: XP alone"), Bar.GetShape() == FAcExperienceBarShape{true, false});
	TestTrue(TEXT("laid out"), Mode.Measure(Frame, Canvas));
	TestEqual(TEXT("one bar, 8 tall"), Frame.GetSize().Y, 8.0, 0.01);

	// Nalicana's test done: the server sets a cap, and the bar splits.
	FAcUiModelTestAccess::SetLuminance(*Mode.Model, 250000, 1000000);
	SetCharacter(*Mode.Model, 2, 1444, 50);
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("luminance: split"), Bar.GetShape().IsSplit());
	TestEqual(TEXT("the bank's share at once"), Bar.GetShownLuminanceFraction(), 0.25f, 0.0001f);
	Mode.Measure(Frame, Canvas);
	TestEqual(TEXT("two bars, 12 tall"), Frame.GetSize().Y, 12.0, 0.01);
	TestTrue(TEXT("the zone follows"), Mode.WindowManager->GetHudZoneOptions().bExperienceSplit);
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	TestTrue(TEXT("the bank in the info tone"),
		Bar.GetLuminanceFillColorForDiagnostics().Equals(AcUiTheme::Get().Get(TEXT("color.info"), bHighContrast)));
	TestTrue(TEXT("the tooltip shows the bank"), Bar.GetTooltipContent().ToText().ToString().Contains(
		TEXT("Luminance: 250,000 of 1,000,000 (25.0%)")));
	TestTrue(TEXT("the menu opens on a right-click"), Bar.OpenBarMenu(Canvas * 0.5));

	// A resize while split saves the single bar's height, never the split's.
	if (!TestTrue(TEXT("Edit HUD opens split"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the grip drags while split"), Mode.DragGrip(FVector2D(Canvas.X * 0.05, 0.0)));
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("Done"), Mode.EditHud->Done());
	const FAcLayoutEntry* Resized = Mode.WindowManager->GetLayoutProfiles().Find(TEXT("Experience"));
	TestTrue(TEXT("the saved height is the single bar's"), Resized && Resized->bHasSize &&
		FMath::IsNearlyEqual(Resized->Size.Y, 8.0, 1e-9));
	Mode.Measure(Frame, Canvas);
	TestEqual(TEXT("still split, 12 tall"), Frame.GetSize().Y, 12.0, 0.01);

	// The table's highest level: luminance alone, full and warning.
	FAcUiModelTestAccess::SetLuminance(*Mode.Model, 1000000, 1000000);
	SetCharacter(*Mode.Model, 4, 6000, 0);
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the highest level: luminance alone"), Bar.GetShape() == FAcExperienceBarShape{false, true});
	Mode.Measure(Frame, Canvas);
	TestEqual(TEXT("one bar again"), Frame.GetSize().Y, 8.0, 0.01);
	TestFalse(TEXT("the zone with it"), Mode.WindowManager->GetHudZoneOptions().bExperienceSplit);
	TestTrue(TEXT("a full bank in the warning tone"),
		Bar.GetLuminanceFillColorForDiagnostics().Equals(AcUiTheme::Get().Get(TEXT("color.warning"), bHighContrast)));

	// Mode XP forces XP alone; Done keeps it.
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
	{
		return false;
	}
	TestFalse(TEXT("no menu in Edit HUD"), Bar.OpenBarMenu(Canvas * 0.5));
	TestTrue(TEXT("Mode XP"), Mode.EditHud->SetElementOption(TEXT("Experience"), TEXT("mode"), 1));
	TestTrue(TEXT("XP alone"), Bar.GetShape() == FAcExperienceBarShape{true, false});
	TestTrue(TEXT("Done"), Mode.EditHud->Done());
	TestTrue(TEXT("the file keeps it"), Mode.CharacterFileText().Contains(TEXT("\"xp\"")));
	TestTrue(TEXT("Edit HUD again"), Mode.EditHud->Begin());
	TestTrue(TEXT("Mode Auto"), Mode.EditHud->SetElementOption(TEXT("Experience"), TEXT("mode"), 0));
	TestTrue(TEXT("Auto: luminance alone again"), Bar.GetShape() == FAcExperienceBarShape{false, true});
	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	TestTrue(TEXT("Cancel puts XP back"), Bar.GetShape() == FAcExperienceBarShape{true, false});
	return true;
}

// #8689: the ACUI bottom XP bar plans 10 equal bubble segments (9 crisp 1-unit dividers) at any width without
// stretching a fixed-size bitmap, respecting LTR/RTL fill ownership.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceAcuiSegmentedPlanTest,
	"Mattekar.UI.Experience.AcuiSegmentedPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceAcuiSegmentedPlanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	for (const float Width : {300.0f, 1276.0f, 1703.0f, 2289.0f})
	{
		const FString Label = FString::Printf(TEXT("%.0fu"), Width);
		const AcUiSkinMeter::FSegmentedPlan Ltr = AcUiSkinMeter::PlanSegmented(Width, 6.0f, 0.55f, false, 10);
		TestEqual(Label + TEXT(" LTR: 9 dividers for 10 bubbles"), Ltr.Dividers.Num(), 9);
		TestTrue(Label + TEXT(" LTR: fill starts at 0 and spans 55%"),
			FMath::IsNearlyEqual(Ltr.FillLeft, 0.0f, 0.01f) && FMath::IsNearlyEqual(Ltr.FillWidth, Width * 0.55f, 0.01f));
		if (Ltr.Dividers.Num() == 9)
		{
			for (int32 Index = 0; Index < 9; ++Index)
			{
				const float ExpectedX = FMath::RoundToFloat(Width * (static_cast<float>(Index + 1) / 10.0f));
				TestEqual(FString::Printf(TEXT("%s divider %d position"), *Label, Index + 1),
					Ltr.Dividers[Index].X, ExpectedX, 0.01f);
				TestEqual(FString::Printf(TEXT("%s divider %d fill state at 55%%"), *Label, Index + 1),
					Ltr.Dividers[Index].bOnFill, Index < 5);
			}
		}
		const AcUiSkinMeter::FSegmentedPlan Rtl = AcUiSkinMeter::PlanSegmented(Width, 6.0f, 0.55f, true, 10);
		TestEqual(Label + TEXT(" RTL: 9 dividers"), Rtl.Dividers.Num(), 9);
		TestTrue(Label + TEXT(" RTL: fill anchored to right"),
			FMath::IsNearlyEqual(Rtl.FillLeft, Width * 0.45f, 0.01f) && FMath::IsNearlyEqual(Rtl.FillWidth, Width * 0.55f, 0.01f));
		if (Rtl.Dividers.Num() == 9)
		{
			for (int32 Index = 0; Index < 9; ++Index)
			{
				TestEqual(FString::Printf(TEXT("%s RTL divider %d fill state"), *Label, Index + 1),
					Rtl.Dividers[Index].bOnFill, Index >= 4);
			}
		}
	}
	const AcUiSkinMeter::FSegmentedPlan Empty = AcUiSkinMeter::PlanSegmented(1276.0f, 6.0f, 0.0f, false, 10);
	TestEqual(TEXT("empty bar still marks all 9 bubble dividers on the track"), Empty.Dividers.Num(), 9);
	for (const AcUiSkinMeter::FSegmentedDivider& Divider : Empty.Dividers)
	{
		TestFalse(TEXT("empty divider is not on fill"), Divider.bOnFill);
	}
	const AcUiSkinMeter::FSegmentedPlan Full = AcUiSkinMeter::PlanSegmented(1276.0f, 6.0f, 1.0f, false, 10);
	TestEqual(TEXT("full bar keeps all 9 bubble dividers"), Full.Dividers.Num(), 9);
	for (const AcUiSkinMeter::FSegmentedDivider& Divider : Full.Dividers)
	{
		TestTrue(TEXT("full divider is on fill"), Divider.bOnFill);
	}
	// Non-integral UI scales and fractional origins snap divider edges and widths to whole output pixels.
	for (const float Scale : {0.75f, 1.25f, 1.5f})
	{
		const float OriginX = 205.3f;
		const AcUiSkinMeter::FSegmentedPlan Scaled = AcUiSkinMeter::PlanSegmented(1020.0f, 4.0f, 0.55f, false, 10, Scale, OriginX);
		const float ExpectedPixelWidth = FMath::Max(1.0f, FMath::RoundToFloat(Scale));
		const FString ScaleLabel = FString::Printf(TEXT("scale %.2f"), Scale);
		TestEqual(ScaleLabel + TEXT(": divider pixel width is an exact integer"),
			Scaled.DividerWidth * Scale, ExpectedPixelWidth, 0.001f);
		TestEqual(ScaleLabel + TEXT(": 9 dividers"), Scaled.Dividers.Num(), 9);
		for (int32 Index = 0; Index < Scaled.Dividers.Num(); ++Index)
		{
			const float OutputX = OriginX + Scaled.Dividers[Index].X * Scale;
			TestEqual(FString::Printf(TEXT("%s divider %d snaps to an integer output pixel"), *ScaleLabel, Index + 1),
				OutputX, FMath::RoundToFloat(OutputX), 0.001f);
		}
	}
	return true;
}

// #8689: under ACUI the bottom XP bar uses a light thin border + 45% black ground + crisp 10-segment token fill
// (never stretching meter_xp), stays 8u single and 12u split (matching Mattekar/Classic, clear of Chat), preserves
// legacy color.accent on older themes without meter.xp, and leaves Mattekar and Classic untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExperienceAcuiRenderingTest,
	"Mattekar.UI.Experience.AcuiRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExperienceAcuiRenderingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExperienceBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the ACUI experience bar paint check is skipped"));
		return true;
	}
	IConsoleVariable* SkinVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Skin"));
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the skin switch exists"), SkinVariable))
	{
		return false;
	}
	// The paint cases below read what the bar draws into the list they pass, which a cached paint (#10450) does not fill.
	IConsoleVariable* PanelCache = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiPanelCache"));
	if (!TestNotNull(TEXT("the panel cache switch exists"), PanelCache))
	{
		return false;
	}
	const int32 PanelCacheBefore = PanelCache->GetInt();
	PanelCache->SetWithCurrentPriority(0);
	const FString SkinBefore = SkinVariable->GetString();
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
		PanelCache->SetWithCurrentPriority(PanelCacheBefore);
		SkinVariable->Set(*SkinBefore, ECVF_SetByConsole);
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		AcUiTheme::Reload();
	};

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterModel* Model = NewObject<UAcCharacterModel>();
	UAcExperienceBarWidget* Bar = CreateWidget<UAcExperienceBarWidget>(Viewport.World, UAcExperienceBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Bar->SetCharacterModel(nullptr);
		Bar->RemoveFromParent();
	};
	WindowManager->Present(Bar);
	Bar->SetCharacterModel(Model);
	SetCharacter(*Model, 2, 1977, 50); // ~55% through level 2

	// Mattekar and Classic: meter.xp matches color.accent and keeps 8u single / 12u split height.
	SkinVariable->Set(TEXT(""), ECVF_SetByConsole);
	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		AcUiPresentation::SetUiStyleOverride(Style);
		AcUiTheme::Reload();
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080), nullptr, 1.0f);
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080), nullptr, 1.0f);
		const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
		TestEqual(TEXT("non-ACUI single bar stays 8u tall"), Facts.LiveRectLocal.GetSize().Y, 8.0, 0.01);
		TestTrue(TEXT("non-ACUI fill colour matches color.accent"),
			Bar->GetFillColorForDiagnostics().Equals(AcUiTheme::Get().Get(TEXT("color.accent"), false), 0.001f));
	}

	// Legacy v1-v14 themes (and overlays) that customize color.accent without supplying meter.xp keep their accent.
	{
		const FString LegacyV14 = TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":14,\"color\":{\"accent\":{\"normal\":\"#33aa88\",\"highContrast\":\"#55ddaa\"}}}");
		AcUiTheme::Apply(AcUiTheme::Resolve(LegacyV14, FString(), TEXT("legacy-v14.json")));
		TestTrue(TEXT("v14 theme without meter.xp preserves custom color.accent"),
			Bar->GetFillColorForDiagnostics().Equals(FLinearColor(FColor(0x33, 0xaa, 0x88)), 0.001f));

		const FString ExplicitV15 = TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":15,\"color\":{\"accent\":\"#33aa88\"},\"meter\":{\"xp\":\"#ad7f3c\"}}");
		AcUiTheme::Apply(AcUiTheme::Resolve(ExplicitV15, FString(), TEXT("explicit-v15.json")));
		TestTrue(TEXT("v15 theme supplying meter.xp uses meter.xp over color.accent"),
			Bar->GetFillColorForDiagnostics().Equals(FLinearColor(FColor(0xad, 0x7f, 0x3c)), 0.001f));

		UAcUiThemeOverlay* AccentOnlyOverlay = NewObject<UAcUiThemeOverlay>();
		AccentOnlyOverlay->Colors.Add(TEXT("color.accent"), FAcUiThemeOverlayColor{TEXT("#44bb99"), TEXT("#66eebb")});
		const TArray<const UAcUiThemeOverlay*> OverlayList{AccentOnlyOverlay};
		AcUiTheme::Apply(AcUiTheme::Resolve(ExplicitV15, FString(), TEXT("explicit-v15.json"), OverlayList));
		TestTrue(TEXT("overlay customizing only color.accent still tints XP bar"),
			Bar->GetFillColorForDiagnostics().Equals(FLinearColor(FColor(0x44, 0xbb, 0x99)), 0.001f));
	}

	// ACUI: crisp 8u single / 12u split, scale-snapped bubble dividers, 45% black ground, never stretches meter_xp.
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Acui);
	AcUiTheme::Reload();
	if (!AcUiSkin::Find(TEXT("frame_thin")))
	{
		AddWarning(TEXT("ACUI's kit is not imported here: ACUI experience bar paint checks are skipped"));
		return true;
	}
	TestTrue(TEXT("ACUI fill colour uses meter.xp"),
		Bar->GetFillColorForDiagnostics().Equals(AcUiTheme::Get().Get(TEXT("meter.xp"), false), 0.001f));

	const AcUiSkin::FPiece* XpFull = AcUiSkin::Find(TEXT("meter_xp"), TEXT("full"));

	struct FPaintCase
	{
		FIntPoint Size;
		float Scale;
	};
	const TArray<FPaintCase> PaintCases = {
		{FIntPoint(1920, 1080), 1.0f},
		{FIntPoint(1920, 1080), 1.25f},
		{FIntPoint(2560, 1440), 1.5f},
	};
	for (const FPaintCase& Case : PaintCases)
	{
		PaintHudLayoutTestViewport(Viewport, Case.Size, nullptr, Case.Scale);
		PaintHudLayoutTestViewport(Viewport, Case.Size, nullptr, Case.Scale);
		const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
		const FString Label = FString::Printf(TEXT("%dx%d@%.2f"), Case.Size.X, Case.Size.Y, Case.Scale);
		// The meter draws from the set for this scale.
		const FSlateBrush* XpFullBrush = XpFull ? XpFull->PickSet(Case.Scale).Brush : nullptr;
		const FSlateShaderResourceProxy* XpFullProxy = XpFullBrush
			? XpFullBrush->GetRenderingResource(XpFullBrush->ImageSize, 1.0f).GetResourceProxy() : nullptr;
		TestTrue(Label + TEXT(": ACUI single bar is 8u tall (matches Mattekar/Classic, clear of Chat)"),
			Facts.bHasLiveRect && FMath::IsNearlyEqual(Facts.LiveRectLocal.GetSize().Y, AcUiHudZones::GExperienceHeight, 0.01));

		const TSharedPtr<SWidget> SlateRoot = Bar->GetCachedWidget();
		if (TestTrue(Label + TEXT(": has Slate widget"), SlateRoot.IsValid()))
		{
			const FVector2D LayoutUnits(static_cast<double>(Case.Size.X) / Case.Scale,
				static_cast<double>(Case.Size.Y) / Case.Scale);
			const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(Case.Size));
			FHittestGrid Grid;
			const FPaintArgs Args(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f);
			const FGeometry RootGeometry = FGeometry::MakeRoot(LayoutUnits, FSlateLayoutTransform(Case.Scale));
			SlateRoot->SlatePrepass(Case.Scale);
			FSlateWindowElementList Elements(Window);
			SlateRoot->Paint(Args, RootGeometry, FSlateRect(0.0f, 0.0f, static_cast<float>(Case.Size.X), static_cast<float>(Case.Size.Y)),
				Elements, 0, FWidgetStyle(), true);

			const float ExpectedPixelWidth = FMath::Max(1.0f, FMath::RoundToFloat(Case.Scale));
			const float ExpectedLocalWidth = ExpectedPixelWidth / Case.Scale;
			int32 ThinDividers = 0;
			bool bAllDividersSnapped = true;
			bool bStretchedMeterXp = false;
			for (const FSlateBoxElement& Box : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Box)>())
			{
				if (XpFullProxy && Box.GetResourceProxy() == XpFullProxy)
				{
					bStretchedMeterXp = true;
				}
				if (FMath::IsNearlyEqual(Box.GetLocalSize().X, ExpectedLocalWidth, 0.05f) && Box.GetLocalSize().Y >= 3.5f)
				{
					++ThinDividers;
					const float OutputX = Box.GetRenderTransform().TransformPoint(FVector2f::ZeroVector).X;
					const float OutputW = Box.GetLocalSize().X * FMath::Abs(Box.GetRenderTransform().TransformVector(FVector2f(1.0f, 0.0f)).X);
					if (!FMath::IsNearlyEqual(OutputX, FMath::RoundToFloat(OutputX), 0.01f)
						|| !FMath::IsNearlyEqual(OutputW, ExpectedPixelWidth, 0.01f))
					{
						bAllDividersSnapped = false;
					}
				}
			}
			TestFalse(Label + TEXT(": never stretches meter_xp bitmap across the screen"), bStretchedMeterXp);
			TestEqual(Label + TEXT(": draws 9 crisp pixel-snapped bubble dividers"), ThinDividers, 9);
			TestTrue(Label + TEXT(": divider origins and widths land on whole output pixels"), bAllDividersSnapped);
			const int32 GradientCount = Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Gradient)>().Num();
			TestTrue(Label + TEXT(": paints token vertical gradient fill"), GradientCount >= 1);
		}
	}

	// Split mode (luminance + XP) under ACUI stays 12u tall so it never overlaps Chat.
	FAcUiModelTestAccess::SetLuminance(*Model, 550000, 1000000);
	SetCharacter(*Model, 2, 1977, 50);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080), nullptr, 1.0f);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080), nullptr, 1.0f);
	TestEqual(TEXT("ACUI split bar stays 12u tall"), Bar->MeasureLayoutFacts().LiveRectLocal.GetSize().Y, 12.0, 0.01);
	return true;
}

#endif
