#include "AcUiLayoutCheck.h"
#include "AcUiHudZones.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"

namespace
{
	/** One canvas slot configuration, arranged by Slate and by the model. */
	struct FAcCanvasSlotCase
	{
		const TCHAR* Name = TEXT("");
		FAnchors Anchors = FAnchors(0.0f, 0.0f);
		FMargin Offsets = FMargin(0.0f);
		FVector2D Alignment = FVector2D::ZeroVector;
		bool bAutoSize = false;
	};
}

static const FVector2D GAcTestChildSize(200.0, 100.0);

/** Arrange Slots on a real SConstraintCanvas of ParentSize; one arranged rect per slot. */
static TArray<FBox2D> ArrangeOnSlateCanvas(TConstArrayView<FAcCanvasSlotCase> Slots, const FVector2D& ParentSize)
{
	const TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	for (const FAcCanvasSlotCase& Slot : Slots)
	{
		Canvas->AddSlot()
			.Anchors(Slot.Anchors)
			.Offset(Slot.Offsets)
			.Alignment(Slot.Alignment)
			.AutoSize(Slot.bAutoSize)
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(GAcTestChildSize.X))
				.HeightOverride(static_cast<float>(GAcTestChildSize.Y))
			];
	}
	Canvas->SlatePrepass(1.0f);
	FArrangedChildren Arranged(EVisibility::All);
	Canvas->ArrangeChildren(FGeometry::MakeRoot(ParentSize, FSlateLayoutTransform()), Arranged);
	TArray<FBox2D> Rects;
	for (int32 Index = 0; Index < Arranged.Num(); ++Index)
	{
		const FGeometry& Geometry = Arranged[Index].Geometry;
		const FVector2D Position = FVector2D(Geometry.GetAbsolutePosition());
		Rects.Add(FBox2D(Position, Position + FVector2D(Geometry.GetLocalSize())));
	}
	return Rects;
}

static bool TestUiRectEqual(FAutomationTestBase& Test, const FString& What, const FBox2D& Actual,
	const FBox2D& Expected, double Tolerance = 0.01)
{
	const bool bEqual = FMath::IsNearlyEqual(Actual.Min.X, Expected.Min.X, Tolerance) &&
		FMath::IsNearlyEqual(Actual.Min.Y, Expected.Min.Y, Tolerance) &&
		FMath::IsNearlyEqual(Actual.Max.X, Expected.Max.X, Tolerance) &&
		FMath::IsNearlyEqual(Actual.Max.Y, Expected.Max.Y, Tolerance);
	Test.TestTrue(FString::Printf(TEXT("%s: got (%.2f,%.2f)-(%.2f,%.2f), expected (%.2f,%.2f)-(%.2f,%.2f)"),
		*What, Actual.Min.X, Actual.Min.Y, Actual.Max.X, Actual.Max.Y,
		Expected.Min.X, Expected.Min.Y, Expected.Max.X, Expected.Max.Y), bEqual);
	return bEqual;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckCanvasSlotParityTest,
	"Mattekar.UI.LayoutCheck.CanvasSlotParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckCanvasSlotParityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcCanvasSlotCase Slots[] = {
		{TEXT("point, alignment, auto size (radar)"), FAnchors(1.0f, 0.0f), FMargin(-24.0f, 24.0f, 0.0f, 0.0f),
			FVector2D(1.0, 0.0), true},
		{TEXT("point, fixed size"), FAnchors(0.5f, 0.5f), FMargin(10.0f, 20.0f, 300.0f, 150.0f),
			FVector2D(0.5, 0.5), false},
		{TEXT("horizontal stretch"), FAnchors(0.0f, 1.0f, 1.0f, 1.0f), FMargin(16.0f, -20.0f, 32.0f, 60.0f),
			FVector2D(0.0, 1.0), false},
		{TEXT("vertical stretch"), FAnchors(0.0f, 0.0f, 0.0f, 1.0f), FMargin(20.0f, 40.0f, 250.0f, 30.0f),
			FVector2D(0.0, 0.0), false},
		{TEXT("full stretch"), FAnchors(0.0f, 0.0f, 1.0f, 1.0f), FMargin(8.0f, 12.0f, 24.0f, 36.0f),
			FVector2D(0.0, 0.0), false},
	};
	for (const FVector2D& Parent : {FVector2D(1920.0, 1080.0), FVector2D(1280.0, 720.0)})
	{
		const TArray<FBox2D> Slate = ArrangeOnSlateCanvas(Slots, Parent);
		if (!TestEqual(TEXT("Slate arranges every slot"), Slate.Num(), static_cast<int32>(UE_ARRAY_COUNT(Slots))))
		{
			return false;
		}
		for (int32 Index = 0; Index < Slate.Num(); ++Index)
		{
			const FAcCanvasSlotCase& Slot = Slots[Index];
			const FBox2D Model = AcUiLayoutCheck::ArrangeCanvasSlot(Slot.Anchors, Slot.Offsets, Slot.Alignment,
				Slot.bAutoSize, GAcTestChildSize, Parent);
			TestUiRectEqual(*this, FString::Printf(TEXT("%s at %.0fx%.0f"), Slot.Name, Parent.X, Parent.Y),
				Model, Slate[Index]);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckSavedAnchorClampTest,
	"Mattekar.UI.LayoutCheck.SavedAnchorClamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckSavedAnchorClampTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector2D Parent(1920.0, 1080.0);
	const FVector2D Size(400.0, 300.0);
	const FBox2D EdgeCentre = AcUiLayoutCheck::ArrangeSavedAnchor(FVector2D(1.0, 0.5), Size, Parent);
	TestUiRectEqual(*this, TEXT("a right-edge centre anchor is clamped inside"), EdgeCentre,
		FBox2D(FVector2D(1520.0, 390.0), FVector2D(1920.0, 690.0)));
	// #1921: an oversized panel keeps its top (its title bar) on the viewport's and is centred across.
	const FVector2D Oversized(2000.0, 1200.0);
	const FBox2D TopPinned = AcUiLayoutCheck::ArrangeSavedAnchor(FVector2D(0.1, 0.9), Oversized, Parent);
	TestUiRectEqual(*this, TEXT("an oversized panel keeps its top on the viewport's, centred across"), TopPinned,
		FBox2D(FVector2D(-40.0, 0.0), FVector2D(1960.0, 1200.0)));
	// Taller only: its saved place across still holds.
	const FBox2D Tall = AcUiLayoutCheck::ArrangeSavedAnchor(FVector2D(0.25, 0.1), FVector2D(400.0, 1300.0), Parent);
	TestUiRectEqual(*this, TEXT("a panel only taller than the viewport keeps its place across"), Tall,
		FBox2D(FVector2D(280.0, 0.0), FVector2D(680.0, 1300.0)));

	// ApplyViewportRelativeLayout writes the clamped centre as a point anchor with (0.5, 0.5)
	// alignment and auto size; the same canvas must arrange it where the model says.
	for (const FBox2D& Model : {EdgeCentre, TopPinned, Tall})
	{
		const FVector2D ModelSize = Model.GetSize();
		const FVector2D Centre = Model.GetCenter();
		const TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
		Canvas->AddSlot()
			.Anchors(FAnchors(static_cast<float>(Centre.X / Parent.X), static_cast<float>(Centre.Y / Parent.Y)))
			.Alignment(FVector2D(0.5, 0.5))
			.AutoSize(true)
			[
				SNew(SBox)
				.WidthOverride(static_cast<float>(ModelSize.X))
				.HeightOverride(static_cast<float>(ModelSize.Y))
			];
		Canvas->SlatePrepass(1.0f);
		FArrangedChildren Arranged(EVisibility::All);
		Canvas->ArrangeChildren(FGeometry::MakeRoot(Parent, FSlateLayoutTransform()), Arranged);
		if (!TestEqual(TEXT("the canvas arranges the panel"), Arranged.Num(), 1))
		{
			return false;
		}
		const FVector2D Position = FVector2D(Arranged[0].Geometry.GetAbsolutePosition());
		TestUiRectEqual(*this, TEXT("Slate agrees with the saved-anchor model"),
			FBox2D(Position, Position + FVector2D(Arranged[0].Geometry.GetLocalSize())), Model);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckViewportMathTest,
	"Mattekar.UI.LayoutCheck.ViewportMath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckViewportMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector2D Layout = AcUiLayoutCheck::LayoutSizeFor(FIntPoint(1920, 1080), 1.0f, 1.5f);
	TestTrue(TEXT("1920x1080 at UI scale 1.5 is 1280x720 layout units"),
		FMath::IsNearlyEqual(Layout.X, 1280.0, 0.01) && FMath::IsNearlyEqual(Layout.Y, 720.0, 0.01));

	// The base's injected grip: left/top, padding (2,-18,0,0), 24x16 (RebuildWidget).
	FAcHudDragHandleFacts Handle;
	Handle.Kind = EAcHudDragHandleKind::Injected;
	Handle.Size = FVector2D(24.0, 16.0);
	Handle.HorizontalAlignment = HAlign_Left;
	Handle.VerticalAlignment = VAlign_Top;
	Handle.Padding = FMargin(2.0f, -18.0f, 0.0f, 0.0f);
	FBox2D Rect(ForceInit);
	TestTrue(TEXT("the injected handle is placed"), AcUiLayoutCheck::PlaceDragHandle(Handle,
		FBox2D(FVector2D(100.0, 0.0), FVector2D(300.0, 120.0)), Rect));
	TestUiRectEqual(*this, TEXT("the injected handle sits above the frame's top-left"), Rect,
		FBox2D(FVector2D(102.0, -18.0), FVector2D(126.0, -2.0)));
	return true;
}

/** A shown, measured panel whose frame sits at (X, Y) with size (W, H) on any canvas. */
static AcUiLayoutCheck::FPanelInput MakeUiLayoutInput(FName Id, EAcUiTier Tier, float X, float Y,
	float Width, float Height)
{
	AcUiLayoutCheck::FPanelInput Input;
	Input.Id = Id;
	Input.bRegistered = true;
	Input.Tier = Tier;
	FAcHudPanelLayoutFacts& Facts = Input.Facts;
	Facts.bHasCanvasRoot = true;
	Facts.bCapturedDefault = true;
	Facts.bAppliedSavedLayout = true;
	Facts.bShown = true;
	Facts.DefaultOffsets = FMargin(X, Y, Width, Height);
	Facts.DefaultSize = FVector2D(Width, Height);
	Facts.CurrentSize = Facts.DefaultSize;
	return Input;
}

static AcUiLayoutCheck::FCase MakeUiLayoutTestCase(const TCHAR* Label, double Width, double Height,
	bool bLive = false)
{
	AcUiLayoutCheck::FCase Case;
	Case.Label = Label;
	Case.Pixels = FIntPoint(FMath::RoundToInt(Width), FMath::RoundToInt(Height));
	Case.LayoutSize = FVector2D(Width, Height);
	Case.bLive = bLive;
	return Case;
}

static int32 CountUiLayoutFindings(const AcUiLayoutCheck::FReport& Report, AcUiLayoutCheck::EFindingKind Kind)
{
	return Report.Findings.FilterByPredicate(
		[Kind](const AcUiLayoutCheck::FFinding& Finding) { return Finding.Kind == Kind; }).Num();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckFindingsTest,
	"Mattekar.UI.LayoutCheck.Findings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckFindingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	using EKind = EFindingKind;
	const FCase Screen = MakeUiLayoutTestCase(TEXT("screen"), 1000.0, 800.0);

	// Overlap: the intersection, its area, and its share of the smaller panel.
	{
		const FReport Report = Check({MakeUiLayoutInput(TEXT("A"), EAcUiTier::Hud, 0, 0, 100, 100),
			MakeUiLayoutInput(TEXT("B"), EAcUiTier::Hud, 50, 50, 100, 100),
			MakeUiLayoutInput(TEXT("C"), EAcUiTier::Hud, 150, 0, 100, 100)}, {Screen}, FOptions());
		if (TestEqual(TEXT("one overlap; B and C only touch edges"), Report.Findings.Num(), 1))
		{
			const FFinding& Overlap = Report.Findings[0];
			TestEqual(TEXT("the overlap is A x B"), Overlap.A.ToString() + Overlap.B.ToString(), FString(TEXT("AB")));
			TestUiRectEqual(*this, TEXT("the intersection"), Overlap.Rect,
				FBox2D(FVector2D(50.0, 50.0), FVector2D(100.0, 100.0)));
			TestEqual(TEXT("the intersection area"), Overlap.Area, 2500.0);
			TestEqual(TEXT("a quarter of the smaller panel"), Overlap.Fraction, 0.25);
			TestTrue(TEXT("HUD over HUD is an error"), Overlap.Severity == ESeverity::Error);
		}
	}

	// The tier severity table.
	{
		const FPanelInput Hud = MakeUiLayoutInput(TEXT("H"), EAcUiTier::Hud, 0, 0, 1, 1);
		const FPanelInput Window = MakeUiLayoutInput(TEXT("W"), EAcUiTier::Window, 0, 0, 1, 1);
		const FPanelInput Contextual = MakeUiLayoutInput(TEXT("C"), EAcUiTier::Contextual, 0, 0, 1, 1);
		FPanelInput Mod = MakeUiLayoutInput(TEXT("M"), EAcUiTier::Hud, 0, 0, 1, 1);
		Mod.bRegistered = false;
		TestTrue(TEXT("hud x hud"), OverlapSeverity(Hud, Hud) == ESeverity::Error);
		TestTrue(TEXT("window x hud"), OverlapSeverity(Window, Hud) == ESeverity::Warning);
		TestTrue(TEXT("contextual x hud"), OverlapSeverity(Hud, Contextual) == ESeverity::Warning);
		TestTrue(TEXT("contextual x window"), OverlapSeverity(Contextual, Window) == ESeverity::Warning);
		TestTrue(TEXT("window x window"), OverlapSeverity(Window, Window) == ESeverity::Info);
		TestTrue(TEXT("contextual x contextual"), OverlapSeverity(Contextual, Contextual) == ESeverity::Info);
		TestTrue(TEXT("an unregistered panel"), OverlapSeverity(Mod, Hud) == ESeverity::Info);
	}

	// #2248: the link status dot inside the radar's frame is by design (informational); moved half out, or another
	// HUD panel moved there, it is the usual HUD-over-HUD error. Both zoned panels sit at their zones by default.
	{
		const FCase Full = MakeUiLayoutTestCase(TEXT("1080p"), 1920.0, 1080.0);
		const FPanelInput Radar = MakeUiLayoutInput(TEXT("Radar"), EAcUiTier::Hud, 0, 0, 280, 304);
		const auto OverlapOf = [&Full, &Radar](const FPanelInput& Other, ESource Source)
		{
			FOptions Options;
			Options.Source = Source;
			const FReport Report = Check({Radar, Other}, {Full}, Options);
			int32 Count = 0;
			ESeverity Severity = ESeverity::Info;
			for (const FFinding& Finding : Report.Findings)
			{
				if (Finding.Kind == EKind::Overlap)
				{
					++Count;
					Severity = Finding.Severity;
				}
			}
			return Count == 1 ? TOptional<ESeverity>(Severity) : TOptional<ESeverity>();
		};
		const FPanelInput Nested = MakeUiLayoutInput(TEXT("LinkStatus"), EAcUiTier::Hud, 0, 0, 24, 24);
		const TOptional<ESeverity> InCorner = OverlapOf(Nested, ESource::Default);
		TestTrue(TEXT("the dot in the radar's corner overlaps it once, informational: the zones nest it there"),
			InCorner.IsSet() && InCorner.GetValue() == ESeverity::Info);
		// The radar's right edge is at 1896: a dot centred on it is half out.
		FPanelInput HalfOut = Nested;
		HalfOut.Facts.bHasSavedAnchor = true;
		HalfOut.Facts.SavedAnchor = FVector2D(1896.0 / 1920.0, 60.0 / 1080.0);
		const TOptional<ESeverity> Straddling = OverlapOf(HalfOut, ESource::Current);
		TestTrue(TEXT("half out of the radar it is an error"), Straddling.IsSet() && Straddling.GetValue() == ESeverity::Error);
		FPanelInput Stranger = MakeUiLayoutInput(TEXT("Vitals"), EAcUiTier::Hud, 0, 0, 24, 24);
		Stranger.Facts.bHasSavedAnchor = true;
		Stranger.Facts.SavedAnchor = FVector2D(1870.0 / 1920.0, 60.0 / 1080.0);
		const TOptional<ESeverity> Other = OverlapOf(Stranger, ESource::Current);
		TestTrue(TEXT("another HUD panel in the same place is an error"), Other.IsSet() && Other.GetValue() == ESeverity::Error);
	}

	// A panel flush with the top edge: only its injected handle is off-screen.
	{
		FPanelInput Top = MakeUiLayoutInput(TEXT("Top"), EAcUiTier::Window, 100, 0, 200, 100);
		Top.Facts.DragHandle.Kind = EAcHudDragHandleKind::Injected;
		Top.Facts.DragHandle.Size = FVector2D(24.0, 16.0);
		Top.Facts.DragHandle.Padding = FMargin(2.0f, -18.0f, 0.0f, 0.0f);
		const FReport Report = Check({Top}, {Screen}, FOptions());
		if (TestEqual(TEXT("one finding for a handle above y=0"), Report.Findings.Num(), 1))
		{
			TestTrue(TEXT("it is drag_handle_offscreen"), Report.Findings[0].Kind == EKind::DragHandleOffscreen);
			TestTrue(TEXT("it is an error"), Report.Findings[0].Severity == ESeverity::Error);
			TestEqual(TEXT("it overflows the top"), Report.Findings[0].Overflow.Top, 18.0);
		}
	}

	// A panel past the bottom edge.
	{
		const FReport Report = Check({MakeUiLayoutInput(TEXT("Low"), EAcUiTier::Window, 0, 750, 100, 100)},
			{Screen}, FOptions());
		if (TestEqual(TEXT("one finding for a bottom overflow"), Report.Findings.Num(), 1))
		{
			TestTrue(TEXT("it is offscreen"), Report.Findings[0].Kind == EKind::Offscreen);
			TestEqual(TEXT("Overflow.Bottom"), Report.Findings[0].Overflow.Bottom, 50.0);
			TestEqual(TEXT("no other edge"), Report.Findings[0].Overflow.Top + Report.Findings[0].Overflow.Left +
				Report.Findings[0].Overflow.Right, 0.0);
		}
	}

	// Grouping: a left and a right panel overlap in 3 of 4 widths; the narrowest is worst.
	{
		FPanelInput Left = MakeUiLayoutInput(TEXT("Left"), EAcUiTier::Window, 0, 0, 400, 100);
		FPanelInput Right = MakeUiLayoutInput(TEXT("Right"), EAcUiTier::Window, 0, 0, 400, 100);
		Right.Facts.DefaultAnchors = FAnchors(1.0f, 0.0f);
		Right.Facts.DefaultAlignment = FVector2D(1.0, 0.0);
		const FReport Report = Check({Left, Right}, {MakeUiLayoutTestCase(TEXT("w700"), 700, 400),
			MakeUiLayoutTestCase(TEXT("w500"), 500, 400), MakeUiLayoutTestCase(TEXT("w900"), 900, 400),
			MakeUiLayoutTestCase(TEXT("w600"), 600, 400)}, FOptions());
		if (TestEqual(TEXT("one grouped overlap"), Report.Findings.Num(), 1))
		{
			TestEqual(TEXT("in 3 of 4 cases"), Report.Findings[0].CaseCount, 3);
			TestEqual(TEXT("worst in the 500-wide case"), Report.Findings[0].WorstCase, 1);
			TestEqual(TEXT("the worst area"), Report.Findings[0].Area, 30000.0);
		}
		TestTrue(TEXT("per-case counts are 1, 1, 0, 1"), Report.CaseFindingCounts == TArray<int32>({1, 1, 0, 1}));
	}

	// A dragged panel: default mode places it by its authored slot, but parity checks what is live.
	{
		const FVector2D LiveParent(1000.0, 800.0);
		FPanelInput Dragged = MakeUiLayoutInput(TEXT("Dragged"), EAcUiTier::Window, 0, 0, 200, 100);
		Dragged.Facts.bHasSavedAnchor = true;
		Dragged.Facts.SavedAnchor = FVector2D(0.5, 0.5);
		Dragged.Facts.bHasLiveRect = true;
		Dragged.Facts.LiveParentSize = LiveParent;
		Dragged.Facts.LiveRectLocal = FBox2D(FVector2D(400.0, 350.0), FVector2D(600.0, 450.0));
		const FCase Live = MakeUiLayoutTestCase(TEXT("live"), LiveParent.X, LiveParent.Y, true);
		const FReport Default = Check({Dragged}, {Screen, Live}, FOptions());
		TestEqual(TEXT("default mode: no model_mismatch for a dragged panel"),
			CountUiLayoutFindings(Default, EKind::ModelMismatch), 0);

		FPanelInput Drifted = Dragged;
		Drifted.Facts.LiveRectLocal = FBox2D(FVector2D(402.0, 350.0), FVector2D(602.0, 450.0));
		const FReport Mismatch = Check({Drifted}, {Screen, Live}, FOptions());
		if (TestEqual(TEXT("a 2-unit drift is a model_mismatch"), CountUiLayoutFindings(Mismatch, EKind::ModelMismatch), 1))
		{
			const FFinding* Found = Mismatch.Findings.FindByPredicate(
				[](const FFinding& Finding) { return Finding.Kind == EKind::ModelMismatch; });
			TestEqual(TEXT("only in the live case"), Found->WorstCase, 1);
			TestEqual(TEXT("in one case"), Found->CaseCount, 1);
			TestEqual(TEXT("by 2 units"), Found->Delta, 2.0);
		}
		FPanelInput Within = Dragged;
		Within.Facts.LiveRectLocal = FBox2D(FVector2D(400.3, 350.0), FVector2D(600.3, 450.0));
		TestEqual(TEXT("within tolerance is no model_mismatch"),
			CountUiLayoutFindings(Check({Within}, {Live}, FOptions()), EKind::ModelMismatch), 0);
		TestEqual(TEXT("no model_mismatch without a live case"),
			CountUiLayoutFindings(Check({Drifted}, {Screen}, FOptions()), EKind::ModelMismatch), 0);
	}

	// Unmeasured panels are never placed, so they produce no findings.
	{
		FPanelInput Missing = MakeUiLayoutInput(TEXT("Missing"), EAcUiTier::Hud, 0, 0, 100, 100);
		Missing.UnmeasuredReason = TEXT("not_constructed");
		FPanelInput Uncaptured = MakeUiLayoutInput(TEXT("Uncaptured"), EAcUiTier::Hud, 0, 0, 100, 100);
		Uncaptured.Facts.bCapturedDefault = false;
		FPanelInput Unloaded = MakeUiLayoutInput(TEXT("Unloaded"), EAcUiTier::Hud, 0, 0, 100, 100);
		Unloaded.Facts.bAppliedSavedLayout = false;
		const FPanelInput Present = MakeUiLayoutInput(TEXT("Present"), EAcUiTier::Hud, 0, 0, 100, 100);
		// Hidden: a measured size is the collapsed content's, but an authored resizable size holds.
		FPanelInput Hidden = MakeUiLayoutInput(TEXT("Hidden"), EAcUiTier::Hud, 0, 0, 100, 100);
		Hidden.Facts.bShown = false;
		FPanelInput HiddenResizable = MakeUiLayoutInput(TEXT("HiddenResizable"), EAcUiTier::Window, 0, 0, 100, 100);
		HiddenResizable.Facts.bShown = false;
		HiddenResizable.Facts.SizeSource = EAcHudLayoutSizeSource::ResizableDefault;
		FBox2D Rect(ForceInit);
		TestFalse(TEXT("a hidden measured panel is not placed"),
			Place(Hidden, Screen.LayoutSize, ESource::Default, Rect));
		TestTrue(TEXT("a hidden panel with an authored resizable size is placed"),
			Place(HiddenResizable, Screen.LayoutSize, ESource::Default, Rect));
		TestFalse(TEXT("a not-constructed panel is not placed"),
			Place(Missing, Screen.LayoutSize, ESource::Default, Rect));
		TestFalse(TEXT("a panel without a captured default is not placed"),
			Place(Uncaptured, Screen.LayoutSize, ESource::Default, Rect));
		TestTrue(TEXT("default mode does not need the saved layout"),
			Place(Unloaded, Screen.LayoutSize, ESource::Default, Rect));
		FOptions Current;
		Current.Source = ESource::Current;
		const FReport Report = Check({Missing, Uncaptured, Unloaded, Present, Hidden}, {Screen}, Current);
		TestEqual(TEXT("no findings against unmeasured panels"), Report.Findings.Num(), 0);
		TestEqual(TEXT("reason: not_constructed"), Report.Inputs[0].UnmeasuredReason, FString(TEXT("not_constructed")));
		TestEqual(TEXT("reason: no_captured_default"), Report.Inputs[1].UnmeasuredReason,
			FString(TEXT("no_captured_default")));
		TestEqual(TEXT("reason: saved_layout_not_loaded"), Report.Inputs[2].UnmeasuredReason,
			FString(TEXT("saved_layout_not_loaded")));
		TestTrue(TEXT("the measured panel has no reason"), Report.Inputs[3].UnmeasuredReason.IsEmpty());
		TestEqual(TEXT("reason: hidden_measured"), Report.Inputs[4].UnmeasuredReason,
			FString(TEXT("hidden_measured")));
	}
	return true;
}

// ADR 0046 P2: a shown panel whose own root takes clicks swallows every press over the viewport,
// not just over its frame (the C5 defect of five windows). Checked on the live state only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckRootHitTestableTest,
	"Mattekar.UI.LayoutCheck.RootHitTestable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckRootHitTestableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	const FCase Screen = MakeUiLayoutTestCase(TEXT("screen"), 1000.0, 800.0);
	const FCase Live = MakeUiLayoutTestCase(TEXT("live"), 1280.0, 720.0, true);
	FPanelInput Swallowing = MakeUiLayoutInput(TEXT("Magic"), EAcUiTier::Window, 600, 70, 540, 650);
	Swallowing.Facts.RootHitTestWidget = TEXT("AcMagicWidget");
	const FPanelInput Framed = MakeUiLayoutInput(TEXT("Inventory"), EAcUiTier::Window, 0, 0, 400, 500);
	// Not placed (its size is unknown), but its root still takes clicks.
	FPanelInput Unplaced = MakeUiLayoutInput(TEXT("Mod"), EAcUiTier::Hud, 0, 0, 100, 100);
	Unplaced.bRegistered = false;
	Unplaced.Facts.bCapturedDefault = false;
	Unplaced.Facts.RootHitTestWidget = TEXT("RootCanvas");
	FPanelInput Hidden = Swallowing;
	Hidden.Id = TEXT("Journal");
	Hidden.Facts.bShown = false;

	const FReport Report = Check({Swallowing, Framed, Unplaced, Hidden}, {Screen, Live}, FOptions());
	TArray<FFinding> Roots = Report.Findings.FilterByPredicate(
		[](const FFinding& Finding) { return Finding.Kind == EFindingKind::RootHitTestable; });
	if (TestEqual(TEXT("the two shown panels with a hit-testable root are reported"), Roots.Num(), 2))
	{
		TestEqual(TEXT("the first is Magic"), Roots[0].A, FName(TEXT("Magic")));
		TestEqual(TEXT("it names the widget that takes the clicks"), Roots[0].Widget, FName(TEXT("AcMagicWidget")));
		TestTrue(TEXT("it is an error"), Roots[0].Severity == ESeverity::Error);
		TestEqual(TEXT("only in the live case"), Roots[0].WorstCase, 1);
		TestEqual(TEXT("in one case"), Roots[0].CaseCount, 1);
		TestUiRectEqual(*this, TEXT("the root spans the live canvas"), Roots[0].Rect,
			FBox2D(FVector2D::ZeroVector, FVector2D(1280.0, 720.0)));
		TestEqual(TEXT("an unplaced panel is still checked"), Roots[1].A, FName(TEXT("Mod")));
	}
	TestEqual(TEXT("no root finding without a live case"),
		CountUiLayoutFindings(Check({Swallowing}, {Screen}, FOptions()), EFindingKind::RootHitTestable), 0);
	FOptions OnlyInventory;
	OnlyInventory.Panels = {TEXT("Inventory")};
	TestEqual(TEXT("the panel filter applies"),
		CountUiLayoutFindings(Check({Swallowing, Framed}, {Live}, OnlyInventory), EFindingKind::RootHitTestable), 0);

	const TSharedRef<FJsonObject> Json = ToJson(Check({Swallowing}, {Live}, FOptions()));
	const TArray<TSharedPtr<FJsonValue>>& Findings = Json->GetArrayField(TEXT("findings"));
	if (TestEqual(TEXT("one finding in the JSON"), Findings.Num(), 1))
	{
		const TSharedPtr<FJsonObject> Finding = Findings[0]->AsObject();
		TestEqual(TEXT("kind"), Finding->GetStringField(TEXT("kind")), FString(TEXT("root_hit_testable")));
		TestEqual(TEXT("a"), Finding->GetStringField(TEXT("a")), FString(TEXT("Magic")));
		TestEqual(TEXT("widget"), Finding->GetStringField(TEXT("widget")), FString(TEXT("AcMagicWidget")));
	}
	return true;
}

// ADR 0046 P2: two open windows at one z-order paint in whatever order they were added, so a
// click can land on the one drawn underneath. The window manager gives each its own z.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckSharedWindowZTest,
	"Mattekar.UI.LayoutCheck.SharedWindowZ",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckSharedWindowZTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	const FCase Screen = MakeUiLayoutTestCase(TEXT("screen"), 1000.0, 800.0);
	const FCase Live = MakeUiLayoutTestCase(TEXT("live"), 1280.0, 720.0, true);
	auto MakeWindow = [](const TCHAR* Id, EAcUiTier Tier, int32 ZOrder, float X)
	{
		FPanelInput Input = MakeUiLayoutInput(Id, Tier, X, 0, 100, 100);
		Input.ZOrder = ZOrder;
		return Input;
	};
	const FPanelInput Magic = MakeWindow(TEXT("Magic"), EAcUiTier::Window, 102, 0);
	const FPanelInput Journal = MakeWindow(TEXT("Journal"), EAcUiTier::Window, 102, 400);
	const FPanelInput Vendor = MakeWindow(TEXT("Vendor"), EAcUiTier::Contextual, 102, 800);
	FPanelInput Social = MakeWindow(TEXT("Social"), EAcUiTier::Window, 102, 200);
	Social.Facts.bShown = false;
	const FPanelInput Inventory = MakeWindow(TEXT("Inventory"), EAcUiTier::Window, 100, 600);
	const FPanelInput Radar = MakeWindow(TEXT("Radar"), EAcUiTier::Hud, 102, 1000);

	const FReport Report = Check({Magic, Journal, Vendor, Social, Inventory, Radar}, {Screen, Live}, FOptions());
	TArray<FFinding> Shared = Report.Findings.FilterByPredicate(
		[](const FFinding& Finding) { return Finding.Kind == EFindingKind::SharedWindowZ; });
	if (TestEqual(TEXT("each pair of shown windows at one z is reported"), Shared.Num(), 3))
	{
		TestEqual(TEXT("the first pair is Magic and Journal (a)"), Shared[0].A, FName(TEXT("Magic")));
		TestEqual(TEXT("the first pair is Magic and Journal (b)"), Shared[0].B, FName(TEXT("Journal")));
		TestEqual(TEXT("a contextual window counts"), Shared[1].B, FName(TEXT("Vendor")));
		TestEqual(TEXT("it names the shared z"), Shared[0].ZOrder, 102);
		TestTrue(TEXT("it is an error"), Shared[0].Severity == ESeverity::Error);
		TestEqual(TEXT("only in the live case"), Shared[0].WorstCase, 1);
	}
	TestEqual(TEXT("no shared-z finding without a live case"),
		CountUiLayoutFindings(Check({Magic, Journal}, {Screen}, FOptions()), EFindingKind::SharedWindowZ), 0);
	TestEqual(TEXT("distinct z-orders are clean"),
		CountUiLayoutFindings(Check({Magic, Inventory}, {Live}, FOptions()), EFindingKind::SharedWindowZ), 0);

	const TSharedRef<FJsonObject> Json = ToJson(Check({Magic, Journal}, {Live}, FOptions()));
	const TArray<TSharedPtr<FJsonValue>>& Findings = Json->GetArrayField(TEXT("findings"));
	const TSharedPtr<FJsonValue>* Found = Findings.FindByPredicate([](const TSharedPtr<FJsonValue>& Value)
	{
		return Value->AsObject()->GetStringField(TEXT("kind")) == TEXT("shared_window_z");
	});
	if (TestNotNull(TEXT("the JSON has the finding"), Found))
	{
		TestEqual(TEXT("z"), (*Found)->AsObject()->GetIntegerField(TEXT("z")), 102);
	}
	return true;
}

// ADR 0046 P3: a shown panel's text that its box cuts off is a live-case warning, one per text.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckContentOverflowTest,
	"Mattekar.UI.LayoutCheck.ContentOverflowFinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckContentOverflowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	const FCase Screen = MakeUiLayoutTestCase(TEXT("screen"), 1920.0, 1080.0);
	const FCase Live = MakeUiLayoutTestCase(TEXT("live"), 1920.0, 1080.0, true);
	FPanelInput Sheet = MakeUiLayoutInput(TEXT("CharacterSheet"), EAcUiTier::Window, 500, 100, 820, 640);
	FContentOverflow Tab;
	Tab.Text = TEXT("AUGMENTATIONS");
	Tab.Rect = FBox2D(FVector2D(640.0, 150.0), FVector2D(700.0, 170.0));
	Tab.Shortfall = 38.5;
	FContentOverflow Caption = Tab;
	Caption.Text = TEXT("TITLES");
	Caption.Shortfall = 6.0;
	// The same text in a second box (a repeated row label) is its own finding.
	FContentOverflow Repeated = Caption;
	Repeated.Rect = FBox2D(FVector2D(640.0, 400.0), FVector2D(700.0, 420.0));
	Repeated.Shortfall = 9.0;
	Sheet.ContentOverflows = {Tab, Caption, Repeated};
	FPanelInput Hidden = MakeUiLayoutInput(TEXT("Journal"), EAcUiTier::Window, 0, 0, 500, 590);
	Hidden.Facts.bShown = false;
	Hidden.ContentOverflows = {Tab};

	const FReport Report = Check({Sheet, Hidden}, {Screen, Live}, FOptions());
	TArray<FFinding> Overflows = Report.Findings.FilterByPredicate(
		[](const FFinding& Finding) { return Finding.Kind == EFindingKind::ContentOverflow; });
	if (TestEqual(TEXT("each cut-off text of the shown panel is its own finding"), Overflows.Num(), 3))
	{
		TestEqual(TEXT("the first names its panel"), Overflows[0].A, FName(TEXT("CharacterSheet")));
		TestEqual(TEXT("and its text"), Overflows[0].Text, FString(TEXT("AUGMENTATIONS")));
		TestEqual(TEXT("and how much is cut off"), Overflows[0].Shortfall, 38.5);
		TestTrue(TEXT("it is a warning"), Overflows[0].Severity == ESeverity::Warning);
		TestEqual(TEXT("only in the live case"), Overflows[0].WorstCase, 1);
		TestEqual(TEXT("in one case"), Overflows[0].CaseCount, 1);
		TestUiRectEqual(*this, TEXT("its rect is the text's box"), Overflows[0].Rect, Tab.Rect);
		TestEqual(TEXT("the second is the other text"), Overflows[1].Text, FString(TEXT("TITLES")));
		TestEqual(TEXT("the repeated text keeps its own box"), Overflows[2].Rect.Min.Y, 400.0);
		TestEqual(TEXT("and its own shortfall"), Overflows[2].Shortfall, 9.0);
	}
	TestEqual(TEXT("a closed panel's text is not reported"),
		Overflows.FilterByPredicate([](const FFinding& Finding) { return Finding.A == TEXT("Journal"); }).Num(), 0);
	TestEqual(TEXT("no content finding without a live case"),
		CountUiLayoutFindings(Check({Sheet}, {Screen}, FOptions()), EFindingKind::ContentOverflow), 0);

	const TSharedRef<FJsonObject> Json = ToJson(Check({Sheet}, {Live}, FOptions()));
	const TArray<TSharedPtr<FJsonValue>>& Findings = Json->GetArrayField(TEXT("findings"));
	const TSharedPtr<FJsonValue>* First = Findings.FindByPredicate([](const TSharedPtr<FJsonValue>& Value)
		{ return Value->AsObject()->GetStringField(TEXT("kind")) == TEXT("content_overflow"); });
	if (TestNotNull(TEXT("the JSON has a content_overflow finding"), First))
	{
		const TSharedPtr<FJsonObject> Finding = (*First)->AsObject();
		TestEqual(TEXT("it carries the text"), Finding->GetStringField(TEXT("text")), FString(TEXT("AUGMENTATIONS")));
		TestEqual(TEXT("and the shortfall"), Finding->GetNumberField(TEXT("shortfall")), 38.5);
		TestEqual(TEXT("as a warning"), Finding->GetStringField(TEXT("severity")), FString(TEXT("warning")));
	}
	return true;
}

// ADR 0046 P3-17a: the current layout's docked group is laid out again in each case, as docking would
// lay it out there, so the Inventory and its docked loot window are flush (no overlap) wherever the tray
// docks, and the live model matches what Slate shows. Without docking facts, the same two windows at
// their own places overlap; where the tray cannot dock (1280x720) it keeps its own place (and covers
// the Inventory, as undocked windows may).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckDockedSeamIsNotOverlapTest,
	"Mattekar.UI.LayoutCheck.DockedSeamIsNotOverlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckDockedSeamIsNotOverlapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	const FName Inventory(TEXT("Inventory"));
	const FName Tray(TEXT("ExternalContainer"));
	const auto PairOverlaps = [&](const FReport& Report)
	{
		return Report.Findings.ContainsByPredicate([&](const FFinding& Finding)
		{
			return Finding.Kind == EFindingKind::Overlap &&
				((Finding.A == Inventory && Finding.B == Tray) || (Finding.A == Tray && Finding.B == Inventory));
		});
	};
	// Their own places overlap: the tray over the Inventory's bottom.
	FPanelInput Host = MakeUiLayoutInput(Inventory, EAcUiTier::Window, 800.0f, 24.0f, 484.0f, 680.0f);
	FPanelInput Guest = MakeUiLayoutInput(Tray, EAcUiTier::Contextual, 600.0f, 600.0f, 760.0f, 190.0f);
	const TArray<FCase> DockingCases = {MakeUiLayoutTestCase(TEXT("1536x864"), 1536.0, 864.0),
		MakeUiLayoutTestCase(TEXT("1920x1080"), 1920.0, 1080.0), MakeUiLayoutTestCase(TEXT("2560x1440"), 2560.0, 1440.0),
		MakeUiLayoutTestCase(TEXT("3440x1440"), 3440.0, 1440.0)};
	FOptions Options;
	Options.Source = ESource::Current;
	TestTrue(TEXT("without docking facts the two overlap"), PairOverlaps(Check({Host, Guest}, DockingCases, Options)));

	// Docked: the Inventory movable at its first step, the tray below it.
	Host.Dock.bHost = true;
	Host.Dock.Guests = {Tray};
	Host.Dock.Group.HostId = Inventory;
	Host.Dock.Group.HostSize = FVector2D(484.0, 680.0);
	Host.Dock.Group.Guests.Emplace(Tray, FVector2D(760.0, 190.0));
	Guest.Dock.bGuest = true;
	Guest.Dock.bDocked = true;
	Guest.Dock.Host = Inventory;
	Guest.Dock.Edge = EAcUiDockEdge::Below;
	// Slate shows the pair where docking put it in the 1920x1080 viewport.
	const FVector2D Live(1920.0, 1080.0);
	const FAcUiDockedLayout LiveLayout = UAcUiWindowManager::ComputeDockedLayout(
		UAcUiWindowManager::MakeDockInputs(Host.Dock.Group, Live));
	for (TPair<FPanelInput*, FBox2D> Shown : {TPair<FPanelInput*, FBox2D>(&Host, LiveLayout.HostRect),
		TPair<FPanelInput*, FBox2D>(&Guest, LiveLayout.Guests[0].Rect)})
	{
		Shown.Key->Facts.bHasLiveRect = true;
		Shown.Key->Facts.LiveRectLocal = Shown.Value;
		Shown.Key->Facts.LiveParentSize = Live;
	}
	TArray<FCase> Cases = DockingCases;
	Cases.Add(MakeUiLayoutTestCase(TEXT("live"), Live.X, Live.Y, true));
	const FReport Docked = Check({Host, Guest}, Cases, Options);
	TestFalse(TEXT("docked, the seam is no overlap in any case the tray docks in"), PairOverlaps(Docked));
	TestEqual(TEXT("and the live model matches Slate"), CountUiLayoutFindings(Docked, EFindingKind::ModelMismatch), 0);
	// The authored defaults do not dock (docking places only the current layout).
	Options.Source = ESource::Default;
	TestTrue(TEXT("the default layout keeps their own places"), PairOverlaps(Check({Host, Guest}, DockingCases, Options)));
	// At 1280x720 the tray has no room to dock and keeps its own place, over the Inventory.
	Options.Source = ESource::Current;
	TestTrue(TEXT("at 1280x720 the undocked tray covers the Inventory"),
		PairOverlaps(Check({Host, Guest}, {MakeUiLayoutTestCase(TEXT("1280x720"), 1280.0, 720.0)}, Options)));
	return true;
}

// ADR 0046 P4: a zoned HUD panel at its authored place is placed from its zone's slot for each case, not
// from the slot it was built with, so the narrow rule is checked per viewport; a saved place still wins.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckZonedPanelTest,
	"Mattekar.UI.LayoutCheck.ZonedPanelFromZone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckZonedPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiLayoutCheck;
	// The jump meter as built: its slot at the reference viewport's zone, 720x34, auto-sized.
	FPanelInput JumpBar = MakeUiLayoutInput(TEXT("JumpBar"), EAcUiTier::Hud, 0.0f, -236.0f, 0.0f, 0.0f);
	JumpBar.Facts.DefaultAnchors = FAnchors(0.5f, 1.0f);
	JumpBar.Facts.DefaultAlignment = FVector2D(0.5, 1.0);
	JumpBar.Facts.bDefaultAutoSize = true;
	JumpBar.Facts.DefaultSize = FVector2D(720.0, 34.0);
	JumpBar.Facts.CurrentSize = JumpBar.Facts.DefaultSize;
	for (const FVector2D& View : {FVector2D(1920.0, 1080.0), FVector2D(1536.0, 864.0), FVector2D(1280.0, 720.0)})
	{
		FBox2D Expected(ForceInit);
		AcUiHudZones::FindReservedRect(TEXT("JumpBar"), View, Expected);
		for (const ESource Source : {ESource::Default, ESource::Current})
		{
			FBox2D Placed(ForceInit);
			TestTrue(FString::Printf(TEXT("%.0fx%.0f %s: placed"), View.X, View.Y, SourceJsonName(Source)),
				Place(JumpBar, View, Source, Placed));
			TestUiRectEqual(*this, FString::Printf(TEXT("%.0fx%.0f %s: at its zone"), View.X, View.Y, SourceJsonName(Source)),
				Placed, Expected);
		}
	}
	// At 1600 the cluster slides right of the centre: 822, not 800.
	FBox2D Narrow(ForceInit);
	Place(JumpBar, FVector2D(1600.0, 900.0), ESource::Default, Narrow);
	TestEqual(TEXT("at 1600x900 it sits right of the centre"), Narrow.GetCenter().X, 822.0, 0.01);
	// The player's place wins in the current layout.
	FPanelInput Saved = JumpBar;
	Saved.Facts.bHasSavedAnchor = true;
	Saved.Facts.SavedAnchor = FVector2D(0.25, 0.5);
	FBox2D Moved(ForceInit);
	Place(Saved, FVector2D(1536.0, 864.0), ESource::Current, Moved);
	TestUiRectEqual(*this, TEXT("a saved place wins"), Moved,
		FBox2D(FVector2D(384.0 - 360.0, 432.0 - 17.0), FVector2D(384.0 + 360.0, 432.0 + 17.0)));
	// A skin that stretches its frame keeps its authored slot (the panel leaves it, too).
	FPanelInput Stretched = MakeUiLayoutInput(TEXT("JumpBar"), EAcUiTier::Hud, 100.0f, 50.0f, 100.0f, 60.0f);
	Stretched.Facts.DefaultAnchors = FAnchors(0.0f, 0.0f, 1.0f, 0.0f);
	Stretched.Facts.DefaultSize = FVector2D(1336.0, 60.0);
	FBox2D Kept(ForceInit);
	Place(Stretched, FVector2D(1536.0, 864.0), ESource::Default, Kept);
	TestUiRectEqual(*this, TEXT("a stretched skin keeps its own slot"), Kept,
		FBox2D(FVector2D(100.0, 50.0), FVector2D(1436.0, 50.0 + 60.0)));
	return true;
}

// #2402: with the vitals in their Horizontal row, the Current layout places the row and the column under it; the
// Default layout is the shipped HUD's, Stacked: the stacked frame's zone and the effects indicator under it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckVitalsLayoutTest,
	"Mattekar.UI.LayoutCheck.DefaultLayoutIsStackedVitals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckVitalsLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiLayoutCheck::ESource;
	const FVector2D View(1920.0, 1080.0);
	FAcUiHudZoneOptions Row;
	Row.bVitalsHorizontal = true;
	AcUiLayoutCheck::FPanelInput Vitals = MakeUiLayoutInput(TEXT("Vitals"), EAcUiTier::Hud, 0, 0, 426, 72);
	Vitals.Facts.ZoneOptions = Row;
	Vitals.Facts.bTakesZoneWidth = true;
	Vitals.Facts.bDefaultAutoSize = true;
	AcUiLayoutCheck::FPanelInput Effects = MakeUiLayoutInput(TEXT("Effects"), EAcUiTier::Hud, 0, 0, 150, 28);
	Effects.Facts.ZoneOptions = Row;
	Effects.Facts.bDefaultAutoSize = true;
	const auto Placed = [this, &View](const AcUiLayoutCheck::FPanelInput& Input, ESource Source)
	{
		FBox2D Rect(ForceInit);
		TestTrue(Input.Id.ToString() + TEXT(" is placed"), AcUiLayoutCheck::Place(Input, View, Source, Rect));
		return Rect;
	};
	const auto Zone = [&View](FName Id, const FAcUiHudZoneOptions& Options)
	{
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(Id, View, Rect, Options);
		return Rect;
	};
	const FBox2D CurrentVitals = Placed(Vitals, ESource::Current);
	TestTrue(TEXT("current: the row, as wide as its zone"), CurrentVitals.Min.Equals(Zone(TEXT("Vitals"), Row).Min, 0.01) &&
		FMath::IsNearlyEqual(CurrentVitals.GetSize().X, 426.0, 0.01) && FMath::IsNearlyEqual(CurrentVitals.GetSize().Y, 72.0, 0.01));
	TestTrue(TEXT("current: the indicator moved up under the row"),
		Placed(Effects, ESource::Current).Min.Equals(Zone(TEXT("Effects"), Row).Min, 0.01));
	const FBox2D DefaultVitals = Placed(Vitals, ESource::Default);
	const FBox2D StackedZone = Zone(TEXT("Vitals"), FAcUiHudZoneOptions());
	TestTrue(TEXT("default: the stacked frame's zone"), DefaultVitals.Min.Equals(StackedZone.Min, 0.01) &&
		DefaultVitals.GetSize().Equals(StackedZone.GetSize(), 0.01));
	TestTrue(TEXT("default: the indicator under the stacked vitals"),
		Placed(Effects, ESource::Default).Min.Equals(Zone(TEXT("Effects"), FAcUiHudZoneOptions()).Min, 0.01));
	// The report says the size it places for each source.
	for (const ESource Source : {ESource::Default, ESource::Current})
	{
		AcUiLayoutCheck::FOptions Options;
		Options.Source = Source;
		const TSharedRef<FJsonObject> Json = AcUiLayoutCheck::ToJson(AcUiLayoutCheck::Check({Vitals},
			{MakeUiLayoutTestCase(TEXT("1920x1080"), View.X, View.Y)}, Options));
		const TArray<TSharedPtr<FJsonValue>>* Panels = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
		FString SizeSource;
		const bool bFound = Json->TryGetArrayField(TEXT("panels"), Panels) && Panels->Num() == 1 &&
			(*Panels)[0]->AsObject()->TryGetArrayField(TEXT("size"), Size) && Size->Num() == 2 &&
			(*Panels)[0]->AsObject()->TryGetStringField(TEXT("size_source"), SizeSource);
		const FVector2D Expected = Source == ESource::Default ? StackedZone.GetSize() : FVector2D(426.0, 72.0);
		TestTrue(FString::Printf(TEXT("%s: the report's vitals size is %.0fx%.0f"),
			Source == ESource::Default ? TEXT("default") : TEXT("current"), Expected.X, Expected.Y), bFound &&
			FMath::IsNearlyEqual((*Size)[0]->AsNumber(), Expected.X, 0.01) &&
			FMath::IsNearlyEqual((*Size)[1]->AsNumber(), Expected.Y, 0.01) &&
			SizeSource == (Source == ESource::Default ? TEXT("zone_default") : TEXT("measured")));
	}
	return true;
}

// #2454: with the vitals Compact (stacked, so not taking their zone's width), the Current layout places the short column
// at its measured size and the column under it moved up; the Default layout stays the shipped HUD's, Standard and
// Stacked: the stacked frame's zone size, reported as zone_default, and the effects indicator under it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiLayoutCheckVitalsCompactTest,
	"Mattekar.UI.LayoutCheck.DefaultLayoutIsStandardVitals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiLayoutCheckVitalsCompactTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiLayoutCheck::ESource;
	const FVector2D View(1920.0, 1080.0);
	FAcUiHudZoneOptions Compact;
	Compact.bVitalsCompact = true;
	AcUiLayoutCheck::FPanelInput Vitals = MakeUiLayoutInput(TEXT("Vitals"), EAcUiTier::Hud, 0, 0, 260, 80);
	Vitals.Facts.ZoneOptions = Compact;
	Vitals.Facts.bDefaultAutoSize = true;
	AcUiLayoutCheck::FPanelInput Effects = MakeUiLayoutInput(TEXT("Effects"), EAcUiTier::Hud, 0, 0, 150, 28);
	Effects.Facts.ZoneOptions = Compact;
	Effects.Facts.bDefaultAutoSize = true;
	const auto Placed = [this, &View](const AcUiLayoutCheck::FPanelInput& Input, ESource Source)
	{
		FBox2D Rect(ForceInit);
		TestTrue(Input.Id.ToString() + TEXT(" is placed"), AcUiLayoutCheck::Place(Input, View, Source, Rect));
		return Rect;
	};
	const auto Zone = [&View](FName Id, const FAcUiHudZoneOptions& Options)
	{
		FBox2D Rect(ForceInit);
		AcUiHudZones::FindReservedRect(Id, View, Rect, Options);
		return Rect;
	};
	const FBox2D CurrentVitals = Placed(Vitals, ESource::Current);
	TestTrue(TEXT("current: the Compact column at its measured size"), CurrentVitals.Min.Equals(Zone(TEXT("Vitals"), Compact).Min, 0.01) &&
		CurrentVitals.GetSize().Equals(FVector2D(260.0, 80.0), 0.01));
	TestTrue(TEXT("current: the indicator moved up under it"),
		Placed(Effects, ESource::Current).Min.Equals(Zone(TEXT("Effects"), Compact).Min, 0.01));
	const FBox2D StackedZone = Zone(TEXT("Vitals"), FAcUiHudZoneOptions());
	const FBox2D DefaultVitals = Placed(Vitals, ESource::Default);
	TestTrue(TEXT("default: the Standard stacked frame's zone"), DefaultVitals.Min.Equals(StackedZone.Min, 0.01) &&
		DefaultVitals.GetSize().Equals(StackedZone.GetSize(), 0.01));
	TestTrue(TEXT("default: the indicator under the Standard vitals"),
		Placed(Effects, ESource::Default).Min.Equals(Zone(TEXT("Effects"), FAcUiHudZoneOptions()).Min, 0.01));
	AcUiLayoutCheck::FOptions Options;
	Options.Source = ESource::Default;
	const TSharedRef<FJsonObject> Json = AcUiLayoutCheck::ToJson(AcUiLayoutCheck::Check({Vitals},
		{MakeUiLayoutTestCase(TEXT("1920x1080"), View.X, View.Y)}, Options));
	const TArray<TSharedPtr<FJsonValue>>* Panels = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Size = nullptr;
	FString SizeSource;
	TestTrue(TEXT("the Default report's vitals size is the Standard zone's"), Json->TryGetArrayField(TEXT("panels"), Panels) &&
		Panels->Num() == 1 && (*Panels)[0]->AsObject()->TryGetArrayField(TEXT("size"), Size) && Size->Num() == 2 &&
		(*Panels)[0]->AsObject()->TryGetStringField(TEXT("size_source"), SizeSource) &&
		FMath::IsNearlyEqual((*Size)[0]->AsNumber(), StackedZone.GetSize().X, 0.01) &&
		FMath::IsNearlyEqual((*Size)[1]->AsNumber(), StackedZone.GetSize().Y, 0.01) && SizeSource == TEXT("zone_default"));
	// The Standard vitals keep their measured size in the Default layout, as before.
	AcUiLayoutCheck::FPanelInput Shipped = MakeUiLayoutInput(TEXT("Vitals"), EAcUiTier::Hud, 0, 0, 260, 132);
	Shipped.Facts.bDefaultAutoSize = true;
	TestTrue(TEXT("default: the Standard vitals at their measured size"),
		Placed(Shipped, ESource::Default).GetSize().Equals(FVector2D(260.0, 132.0), 0.01));
	return true;
}

#endif
