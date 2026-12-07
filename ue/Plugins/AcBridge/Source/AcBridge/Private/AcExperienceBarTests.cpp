#include "AcCharacterModel.h"
#include "AcExperienceBarWidget.h"
#include "AcExperienceProgress.h"
#include "AcUiHudZones.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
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
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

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
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ExperienceWidth"),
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

#endif
