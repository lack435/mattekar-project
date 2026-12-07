#include "AcHudPanel.h"
#include "AcJournalWidget.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicWidget.h"
#include "AcRadar.h"
#include "AcSocialWidget.h"
#include "AcTargetHud.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "AcVitalsHud.h"
#include "Kit/AcUiWindowFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Engine/UserInterfaceSettings.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P2 S13: default window placement. A window with no saved placement opens in the
// window zone (the centre band between the HUD columns), cascading from the windows already
// open, clamped to the viewport; a saved profile entry always wins, and placement never writes
// the profile.

namespace
{
	const FVector2D GPlacementViewport(1920.0, 1080.0);

	bool RectInside(const FVector2D& TopLeft, const FVector2D& Size, const FBox2D& Bounds)
	{
		return TopLeft.X >= Bounds.Min.X - 0.01 && TopLeft.Y >= Bounds.Min.Y - 0.01 &&
			TopLeft.X + Size.X <= Bounds.Max.X + 0.01 && TopLeft.Y + Size.Y <= Bounds.Max.Y + 0.01;
	}

	/** The centre anchor a default placement records for a frame of Size (the drag's contract). */
	FVector2D PlacedAnchor(const FVector2D& Size, int32 Cascade, const FVector2D& Viewport = GPlacementViewport)
	{
		const FVector2D TopLeft = UAcUiWindowManager::ComputeDefaultWindowTopLeft(Viewport, Size, Cascade);
		return (TopLeft + Size * 0.5) / Viewport;
	}

	/** One panel tick with a viewport-sized geometry, as the first shown frame gives it. */
	void TickPanel(UAcHudPanel& Panel, const FVector2D& Viewport = GPlacementViewport)
	{
		Panel.NativeTick(FGeometry::MakeRoot(Viewport, FSlateLayoutTransform()), 0.0f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDefaultPlacementTest,
	"Mattekar.UI.WindowManager.DefaultPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDefaultPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// 16:9 at UI Scale 1: the zone clears the vitals frame (1.5% + 260) and the 344-unit
	// awareness column (the 320-unit target frame under the radar) by the 24-unit margin, above the
	// combat cluster (AcUiHudZones).
	const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(GPlacementViewport);
	TestTrue(TEXT("the zone starts clear of the player column"), Zone.Min.X >= 1920.0 * 0.015 + 260.0 + 24.0 - 0.01);
	TestTrue(TEXT("and ends clear of the awareness column"), Zone.Max.X <= 1920.0 - 344.0 - 24.0 + 0.01);
	TestTrue(TEXT("and above the combat cluster"), Zone.Min.Y == 24.0 && Zone.Max.Y < 1080.0 - 24.0);

	const FVector2D Magic(540.0, 650.0);
	const FVector2D First = UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Magic, 0);
	TestTrue(TEXT("a window opens inside the zone"), RectInside(First, Magic, Zone));
	TestTrue(TEXT("centred across it, its top edge on the zone's top"),
		FMath::IsNearlyEqual(First.X + Magic.X * 0.5, Zone.GetCenter().X, 0.01) &&
		FMath::IsNearlyEqual(First.Y, Zone.Min.Y, 0.01));
	// Every window's top edge starts from the same line, whatever its size: the cascade steps
	// the title bars down, so a larger window opened later never covers an earlier title bar.
	const FVector2D SmallWindow(430.0, 570.0);
	const FVector2D LargeWindow(760.0, 680.0);
	for (const TPair<FVector2D, FVector2D>& Order : {TPair<FVector2D, FVector2D>(SmallWindow, LargeWindow),
		TPair<FVector2D, FVector2D>(LargeWindow, SmallWindow)})
	{
		const FVector2D Earlier = UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Order.Key, 0);
		const FVector2D Later = UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Order.Value, 1);
		TestTrue(FString::Printf(TEXT("a %.0fx%.0f window after a %.0fx%.0f one leaves its title bar a step clear"),
			Order.Value.X, Order.Value.Y, Order.Key.X, Order.Key.Y), Later.Y >= Earlier.Y + 48.0 - 0.01);
	}
	const FVector2D Second = UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Magic, 1);
	TestTrue(TEXT("the next cascades 48 down and right"), Second.Equals(First + FVector2D(48.0, 48.0), 0.01));
	TestTrue(TEXT("still inside the zone"), RectInside(Second, Magic, Zone));
	TestTrue(TEXT("the cascade starts again after eight steps"),
		UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Magic, 8).Equals(First, 0.01));
	const FVector2D Wide(1100.0, 600.0);
	for (int32 Step = 0; Step < 8; ++Step)
	{
		TestTrue(FString::Printf(TEXT("cascade step %d stays inside the zone"), Step), RectInside(
			UAcUiWindowManager::ComputeDefaultWindowTopLeft(GPlacementViewport, Wide, Step), Wide, Zone));
	}

	// UI Scale 1.5 at 1080p: the layout viewport is 1280x720. The character sheet does not fit
	// the zone, so it stays inside the viewport's margins.
	const FVector2D Small(1280.0, 720.0);
	const FVector2D Sheet(820.0, 640.0);
	const FVector2D InSmall = UAcUiWindowManager::ComputeDefaultWindowTopLeft(Small, Sheet, 3);
	TestTrue(TEXT("a window wider than the zone stays inside the viewport's margins"),
		RectInside(InSmall, Sheet, FBox2D(FVector2D(24.0, 24.0), Small - FVector2D(24.0, 24.0))));
	// Larger than the viewport (#1921): its top on the viewport's top, so its title bar stays in reach,
	// and centred across, as the canvas re-anchor places it.
	const FVector2D Oversized(1400.0, 900.0);
	TestTrue(TEXT("a window larger than the viewport keeps its top on the viewport's, centred across"),
		UAcUiWindowManager::ComputeDefaultWindowTopLeft(Small, Oversized, 2).Equals(FVector2D(-60.0, 0.0), 0.01));

	const FAcUiPanelDescriptor* Map = AcUiPanels::FindDescriptor(TEXT("Map"));
	TestTrue(TEXT("the Map sizes and centres itself"), Map && Map->DefaultZone == EAcUiZone::ViewportCentre);
	const FAcUiPanelDescriptor* Radar = AcUiPanels::FindDescriptor(TEXT("Radar"));
	TestTrue(TEXT("the radar is in the awareness column"), Radar && Radar->DefaultZone == EAcUiZone::AwarenessColumn);
	int32 ContextualRows = 0;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		// The Map, the Barber (#2903), the chess board (#3225), the book (#3987) and the feedback window (#7423)
		// open centred on screen.
		if (Descriptor.Tier == EAcUiTier::Window && Descriptor.Id != FName(TEXT("Map")) &&
			Descriptor.Id != FName(TEXT("Barber")) && Descriptor.Id != FName(TEXT("MiniGame")) &&
			Descriptor.Id != FName(TEXT("Book")) && Descriptor.Id != FName(TEXT("Feedback")))
		{
			TestEqual(FString::Printf(TEXT("%s opens in the window zone"), *Descriptor.Id.ToString()),
				static_cast<int32>(Descriptor.DefaultZone), static_cast<int32>(EAcUiZone::WindowBand));
		}
		else if (Descriptor.Tier == EAcUiTier::Contextual)
		{
			// Docking places them beside the Inventory (ADR 0046 P3), not the cascade.
			++ContextualRows;
			TestEqual(FString::Printf(TEXT("%s opens beside the Inventory, not in the cascade"), *Descriptor.Id.ToString()),
				static_cast<int32>(Descriptor.DefaultZone), static_cast<int32>(EAcUiZone::BesideInventory));
			TestTrue(FString::Printf(TEXT("%s docks to the Inventory on an edge"), *Descriptor.Id.ToString()),
				Descriptor.DockHost == FName(TEXT("Inventory")) && !Descriptor.DockEdges.IsEmpty());
		}
	}
	TestEqual(TEXT("the five contextual windows are covered"), ContextualRows, 5);
	return true;
}

// Default placement across the resolutions and UI scales players use: the layout viewport comes
// from the project's DPI curve and the UI Scale, as the live layout check computes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDefaultPlacementMatrixTest,
	"Mattekar.UI.WindowManager.DefaultPlacementMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDefaultPlacementMatrixTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const UUserInterfaceSettings* Settings = GetDefault<UUserInterfaceSettings>();
	const float ApplicationScale = Settings->ApplicationScale;
	const FIntPoint Resolutions[] = {
		FIntPoint(1280, 720), FIntPoint(1920, 1080), FIntPoint(2560, 1440), FIntPoint(3440, 1440)};
	const float UiScales[] = {0.75f, 1.0f, 1.5f};
	// Magic, Social, Journal as authored, and a character-sheet-sized frame.
	const FVector2D Frames[] = {
		FVector2D(540.0, 650.0), FVector2D(430.0, 570.0), FVector2D(500.0, 590.0), FVector2D(820.0, 640.0)};
	TMap<FString, FVector2D> AnchorsByScaleAndFrame;
	for (const FIntPoint& Pixels : Resolutions)
	{
		const float DpiScale = Settings->GetDPIScaleBasedOnSize(Pixels);
		const float CurveScale = ApplicationScale > 0.0f ? DpiScale / ApplicationScale : DpiScale;
		for (const float UiScale : UiScales)
		{
			const FVector2D View = AcUiLayoutCheck::LayoutSizeFor(Pixels, CurveScale, UiScale);
			const FString Case = FString::Printf(TEXT("%dx%d@%.2f"), Pixels.X, Pixels.Y, UiScale);
			if (!TestTrue(FString::Printf(TEXT("%s has a layout viewport"), *Case), View.X > 1.0 && View.Y > 1.0))
			{
				continue;
			}
			const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(View);
			// The zone's own edges (FAcUiWindowZoneClearsHudColumnsTest measures the painted HUD
			// columns against them).
			const double PlayerColumnRight = Zone.Min.X;
			const double AwarenessColumnLeft = Zone.Max.X;
			for (int32 FrameIndex = 0; FrameIndex < static_cast<int32>(UE_ARRAY_COUNT(Frames)); ++FrameIndex)
			{
				const FVector2D& Frame = Frames[FrameIndex];
				const bool bFitsZoneX = Frame.X <= Zone.Max.X - Zone.Min.X;
				const bool bFitsZoneY = Frame.Y <= Zone.Max.Y - Zone.Min.Y;
				FVector2D Previous(ForceInit);
				for (int32 Step = 0; Step < 4; ++Step)
				{
					const FString Label = FString::Printf(TEXT("%s %.0fx%.0f step %d"), *Case, Frame.X, Frame.Y, Step);
					const FVector2D TopLeft = UAcUiWindowManager::ComputeDefaultWindowTopLeft(View, Frame, Step);
					TestTrue(Label + TEXT(": inside the viewport"),
						RectInside(TopLeft, Frame, FBox2D(FVector2D::ZeroVector, View)));
					if (bFitsZoneX)
					{
						TestTrue(Label + TEXT(": clear of the player column"), TopLeft.X >= PlayerColumnRight - 0.01);
						TestTrue(Label + TEXT(": clear of the awareness column"),
							TopLeft.X + Frame.X <= AwarenessColumnLeft + 0.01);
					}
					else
					{
						TestTrue(Label + TEXT(": wider than the zone, inside the viewport's margins"),
							TopLeft.X >= FMath::Min(24.0, (View.X - Frame.X) * 0.5) - 0.01 &&
							TopLeft.X + Frame.X <= View.X - FMath::Min(24.0, (View.X - Frame.X) * 0.5) + 0.01);
					}
					if (bFitsZoneX && bFitsZoneY)
					{
						TestTrue(Label + TEXT(": inside the window zone"), RectInside(TopLeft, Frame, Zone));
					}
					if (Step > 0)
					{
						const FVector2D Delta = TopLeft - Previous;
						TestTrue(Label + TEXT(": cascades down and right, by at most one step"),
							Delta.X >= -0.01 && Delta.Y >= -0.01 && Delta.X <= 48.01 && Delta.Y <= 48.01);
					}
					Previous = TopLeft;
					if (Step == 0)
					{
						// At one UI Scale every 16:9 resolution is the same layout viewport, so a
						// window opens at the same relative place on each.
						if (Pixels.X * 9 == Pixels.Y * 16)
						{
							const FString Key = FString::Printf(TEXT("%.2f/%d"), UiScale, FrameIndex);
							const FVector2D Anchor = (TopLeft + Frame * 0.5) / View;
							if (const FVector2D* Seen = AnchorsByScaleAndFrame.Find(Key))
							{
								TestTrue(Label + TEXT(": the same relative place as the other 16:9 resolutions"),
									Seen->Equals(Anchor, 0.002));
							}
							else
							{
								AnchorsByScaleAndFrame.Add(Key, Anchor);
							}
						}
					}
				}
			}
			// With the band wide enough, the four windows of the live check each cascade.
			const FVector2D Magic = Frames[0];
			if (Zone.Max.X - Zone.Min.X >= Magic.X + 3.0 * 48.0 && Zone.Max.Y - Zone.Min.Y >= Magic.Y + 3.0 * 48.0)
			{
				TestTrue(Case + TEXT(": the fourth window sits three steps from the first"),
					UAcUiWindowManager::ComputeDefaultWindowTopLeft(View, Magic, 3).Equals(
						UAcUiWindowManager::ComputeDefaultWindowTopLeft(View, Magic, 0) + FVector2D(144.0, 144.0), 0.01));
			}
		}
	}
	return true;
}

// The window manager places a window that opens with no saved placement, cascading from the
// windows already open; a profile entry wins; the placement is never written to the profile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlacesUnplacedWindowsTest,
	"Mattekar.UI.WindowManager.PlacesUnplacedWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlacesUnplacedWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("WindowPlacement"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000bb");
	Scope.bWritable = true;
	WindowManager->ActivateLayoutProfile(Scope, 0x50000001u);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	if (!TestTrue(TEXT("the profile is active"), Profiles.IsActive()))
	{
		return false;
	}

	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Social && Journal))
	{
		return false;
	}
	UAcHudPanel* const Windows[] = {Magic, Social, Journal};
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Window : Windows)
		{
			Window->RemoveFromParent();
		}
	};
	for (UAcHudPanel* Window : Windows)
	{
		WindowManager->Present(Window);
	}

	Magic->SetMagicOpen(true);
	TickPanel(*Magic);
	const FAcHudPanelLayoutFacts MagicFacts = Magic->MeasureLayoutFacts();
	TestTrue(TEXT("the first window takes the zone's centre"), MagicFacts.bHasSavedAnchor &&
		MagicFacts.SavedAnchor.Equals(PlacedAnchor(MagicFacts.CurrentSize, 0), 0.0005));
	TestNull(TEXT("the placement is not written to the profile"), Profiles.Find(TEXT("Magic")));
	TestFalse(TEXT("and no write is pending"), Profiles.HasPendingWrite());
	TestEqual(TEXT("the window reports its default placement"), MagicFacts.DefaultPlacementCascade, 0);
	// A new viewport size (UI Scale 1.5) places it again for that viewport, not by the old anchor.
	const FVector2D Scaled(1280.0, 720.0);
	TickPanel(*Magic, Scaled);
	TestTrue(TEXT("a viewport change re-places a window still at its default placement"),
		Magic->MeasureLayoutFacts().SavedAnchor.Equals(PlacedAnchor(MagicFacts.CurrentSize, 0, Scaled), 0.0005));
	TickPanel(*Magic);
	TestFalse(TEXT("still without writing the profile"), Profiles.HasPendingWrite());

	Social->SetSocialOpen(true);
	TickPanel(*Social);
	const FAcHudPanelLayoutFacts SocialFacts = Social->MeasureLayoutFacts();
	TestTrue(TEXT("the second cascades from it"), SocialFacts.bHasSavedAnchor &&
		SocialFacts.SavedAnchor.Equals(PlacedAnchor(SocialFacts.CurrentSize, 1), 0.0005));

	// Reopened, a window keeps this session's place rather than cascading again.
	Magic->SetMagicOpen(false);
	Magic->SetMagicOpen(true);
	TickPanel(*Magic);
	TestTrue(TEXT("a reopened window keeps its place"),
		Magic->MeasureLayoutFacts().SavedAnchor.Equals(MagicFacts.SavedAnchor, 0.0005));

	// A saved placement always wins: the profile's entry, pushed on the next generation.
	const FVector2D Saved(0.3, 0.4);
	Profiles.SetPanelPlacement(TEXT("Journal"), Saved, nullptr, 0.0);
	WindowManager->PushLayoutProfile();
	Journal->SetJournalOpen(true);
	TickPanel(*Journal);
	TestTrue(TEXT("a window with a profile entry opens where the entry puts it"),
		Journal->MeasureLayoutFacts().SavedAnchor.Equals(Saved, 0.0005));
	// The push put the open windows without an entry back into the zone.
	TickPanel(*Magic);
	TestTrue(TEXT("a push keeps an open window without an entry in the zone"),
		Magic->MeasureLayoutFacts().bHasSavedAnchor);
	return true;
}

// The window zone clears the HUD columns as they are painted, not as the zone's own constants
// say: the vitals frame (player column) and the radar and target frame (awareness column) are
// built on the owned overlay, painted at several viewport sizes and measured.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowZoneClearsHudColumnsTest,
	"Mattekar.UI.WindowManager.ZoneClearsHudColumns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowZoneClearsHudColumnsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted HUD columns are not measured"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	UAcTargetHudWidget* Target = CreateWidget<UAcTargetHudWidget>(Viewport.World, UAcTargetHudWidget::StaticClass());
	UAcRadarWidget* Radar = CreateWidget<UAcRadarWidget>(Viewport.World, UAcRadarWidget::StaticClass());
	if (!TestTrue(TEXT("the HUD columns are created"), Vitals && Target && Radar))
	{
		return false;
	}
	UAcHudPanel* const Columns[] = {Vitals, Target, Radar};
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Column : Columns)
		{
			Column->RemoveFromParent();
		}
	};
	for (UAcHudPanel* Column : Columns)
	{
		WindowManager->Present(Column);
		Column->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	Radar->SetRadarVisible(true);
	for (const FIntPoint Size : {FIntPoint(1920, 1080), FIntPoint(2560, 1080), FIntPoint(1280, 720)})
	{
		const FString Case = FString::Printf(TEXT("%dx%d"), Size.X, Size.Y);
		PaintHudLayoutTestViewport(Viewport, Size);
		PaintHudLayoutTestViewport(Viewport, Size);
		const FAcHudPanelLayoutFacts VitalsFacts = Vitals->MeasureLayoutFacts();
		const FAcHudPanelLayoutFacts TargetFacts = Target->MeasureLayoutFacts();
		const FAcHudPanelLayoutFacts RadarFacts = Radar->MeasureLayoutFacts();
		if (!TestTrue(Case + TEXT(": the columns are laid out"),
			VitalsFacts.bHasLiveRect && TargetFacts.bHasLiveRect && RadarFacts.bHasLiveRect &&
			VitalsFacts.LiveParentSize.Equals(FVector2D(Size), 0.5)))
		{
			return false;
		}
		const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(VitalsFacts.LiveParentSize);
		const double PlayerColumnRight = VitalsFacts.LiveRectLocal.Max.X;
		const double AwarenessColumnLeft = FMath::Min(TargetFacts.LiveRectLocal.Min.X, RadarFacts.LiveRectLocal.Min.X);
		TestTrue(FString::Printf(TEXT("%s: the zone starts a margin clear of the vitals frame (zone %.1f, vitals end %.1f)"),
			*Case, Zone.Min.X, PlayerColumnRight), Zone.Min.X >= PlayerColumnRight + 24.0 - 0.5);
		TestTrue(FString::Printf(TEXT("%s: and ends a margin clear of the radar and target (zone %.1f, column %.1f)"),
			*Case, Zone.Max.X, AwarenessColumnLeft), Zone.Max.X <= AwarenessColumnLeft - 24.0 + 0.5);
		TestTrue(Case + TEXT(": the target frame sits in the awareness column, under the radar"),
			TargetFacts.LiveRectLocal.Min.Y >= RadarFacts.LiveRectLocal.Min.Y);
	}
	return true;
}

// A window takes the cascade step after the highest an open window holds, so one opened after
// another closed never lands on a window still open; a profile push leaves each window at its
// default placement on its own step (a reset or revert moves nothing the profile does not name);
// the contextual windows are not placed at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiCascadeStepsTest,
	"Mattekar.UI.WindowManager.CascadeSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiCascadeStepsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	UAcVendorWidget* Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Social && Journal && Vendor))
	{
		return false;
	}
	UAcHudPanel* const Windows[] = {Magic, Social, Journal, Vendor};
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Window : Windows)
		{
			Window->RemoveFromParent();
		}
	};
	for (UAcHudPanel* Window : {static_cast<UAcHudPanel*>(Magic), static_cast<UAcHudPanel*>(Social),
		static_cast<UAcHudPanel*>(Journal)})
	{
		WindowManager->Present(Window);
	}
	Magic->SetMagicOpen(true);
	TickPanel(*Magic);
	Social->SetSocialOpen(true);
	TickPanel(*Social);
	TestEqual(TEXT("the first window takes step 0"), Magic->GetDefaultPlacementStep(), 0);
	TestEqual(TEXT("the second step 1"), Social->GetDefaultPlacementStep(), 1);
	Magic->SetMagicOpen(false);
	Journal->SetJournalOpen(true);
	TickPanel(*Journal);
	TestEqual(TEXT("a window opened after one closed takes the step after the open windows', not one still held"),
		Journal->GetDefaultPlacementStep(), 2);
	const FVector2D SocialAnchor = Social->MeasureLayoutFacts().SavedAnchor;
	const FVector2D JournalAnchor = Journal->MeasureLayoutFacts().SavedAnchor;
	TestFalse(TEXT("so it does not open on the open window"), SocialAnchor.Equals(JournalAnchor, 0.001));

	// The stack is Social (0) then Journal (1), not their steps (1, 2): a push keeps the steps.
	TestTrue(TEXT("the stack order differs from the steps"),
		WindowManager->GetStackIndex(Social) == 0 && WindowManager->GetStackIndex(Journal) == 1);
	WindowManager->PushLayoutProfile();
	TickPanel(*Social);
	TickPanel(*Journal);
	TestEqual(TEXT("a push keeps a default-placed window on its step"), Social->GetDefaultPlacementStep(), 1);
	TestEqual(TEXT("and the other on its own"), Journal->GetDefaultPlacementStep(), 2);
	TestTrue(TEXT("so neither window moves"), Social->MeasureLayoutFacts().SavedAnchor.Equals(SocialAnchor, 0.0005) &&
		Journal->MeasureLayoutFacts().SavedAnchor.Equals(JournalAnchor, 0.0005));

	// A contextual window takes no cascade step; with no Inventory to dock to (this test presents
	// none, and runs no docking) it keeps its authored place.
	WindowManager->Present(Vendor);
	Vendor->SetVisibility(ESlateVisibility::Visible);
	TickPanel(*Vendor);
	TestTrue(TEXT("the vendor window is stacked"), WindowManager->GetStackIndex(Vendor) != INDEX_NONE);
	TestEqual(TEXT("but takes no default placement"), Vendor->GetDefaultPlacementStep(), INDEX_NONE);
	TestFalse(TEXT("and keeps its authored place"), Vendor->MeasureLayoutFacts().bHasSavedAnchor);
	return true;
}

// Painted: windows of different sizes opened in either order each keep part of their title bar
// uncovered by the windows opened after them, and Magic's uncovered part still takes a title drag.
// At 1920x1080 (UI Scale 1) every top is a full step below the earlier ones (24, 72, 120). At the
// layout viewports of UI Scale 1.25 and 1.5 on 1080p (1536x864, 1280x720) the tallest frames do not
// fit the window zone and the step down runs out; the cascade then goes right instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiCascadeKeepsTitleBarsClearTest,
	"Mattekar.UI.WindowManager.CascadeKeepsTitleBarsClear",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiCascadeKeepsTitleBarsClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted cascade is not measured"));
		return true;
	}
	for (const FIntPoint PaintSize : {FIntPoint(1920, 1080), FIntPoint(1536, 864), FIntPoint(1280, 720)})
	{
		const bool bRoomy = PaintSize.X == 1920;
		for (const bool bSmallFirst : {true, false})
		{
			const FString Order = FString::Printf(TEXT("%dx%d %s"), PaintSize.X, PaintSize.Y,
				bSmallFirst ? TEXT("small to large") : TEXT("large to small"));
			FHudLayoutTestViewport Viewport;
			UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
			UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
			UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
			UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
			if (!TestTrue(TEXT("the windows are created"), Magic && Social && Journal))
			{
				return false;
			}
			// Social (430x570) < Magic (540x650) < the Journal given the Inventory's 760x680 frame.
			TArray<UAcHudPanel*> Opened = {Social, Magic, Journal};
			if (!bSmallFirst)
			{
				Algo::Reverse(Opened);
			}
			ON_SCOPE_EXIT
			{
				for (UAcHudPanel* Window : Opened)
				{
					Window->RemoveFromParent();
				}
			};
			for (UAcHudPanel* Window : Opened)
			{
				WindowManager->Present(Window);
			}
			USizeBox* JournalFrame = Cast<USizeBox>(Journal->WidgetTree->FindWidget(TEXT("JournalFrame")));
			if (!TestNotNull(TEXT("the journal has its frame"), JournalFrame))
			{
				return false;
			}
			JournalFrame->SetWidthOverride(760.0f);
			JournalFrame->SetHeightOverride(680.0f);
			for (UAcHudPanel* Window : Opened)
			{
				if (Window == Magic) Magic->SetMagicOpen(true);
				else if (Window == Social) Social->SetSocialOpen(true);
				else Journal->SetJournalOpen(true);
				TickPanel(*Window, FVector2D(PaintSize));
			}
			PaintHudLayoutTestViewport(Viewport, PaintSize);
			PaintHudLayoutTestViewport(Viewport, PaintSize);
			TArray<FBox2D> Rects;
			for (UAcHudPanel* Window : Opened)
			{
				const FAcHudPanelLayoutFacts Facts = Window->MeasureLayoutFacts();
				TestTrue(FString::Printf(TEXT("%s: %s is laid out"), *Order, *Window->GetHudPanelId().ToString()),
					Facts.bHasLiveRect);
				Rects.Add(Facts.LiveRectLocal);
			}
			for (int32 Earlier = 0; Earlier < Opened.Num(); ++Earlier)
			{
				const FString Name = Opened[Earlier]->GetHudPanelId().ToString();
				if (bRoomy)
				{
					// On the step's top, unless that would take it past the zone's bottom above the combat
					// cluster (ADR 0046 P4-1: the 680-tall journal on the third step), where it stops.
					const double ZoneBottom = UAcUiWindowManager::GetDefaultWindowZone(FVector2D(PaintSize)).Max.Y;
					const double StepTop = FMath::Min(24.0 + 48.0 * Earlier, ZoneBottom - Rects[Earlier].GetSize().Y);
					TestTrue(FString::Printf(TEXT("%s: %s opens on the step's top (%.1f)"), *Order, *Name, Rects[Earlier].Min.Y),
						FMath::IsNearlyEqual(Rects[Earlier].Min.Y, StepTop, 0.5));
				}
				// Along the title bar, 12 units down: how much no later window covers.
				const double Y = Rects[Earlier].Min.Y + 12.0;
				double Uncovered = 0.0;
				double FirstUncovered = -1.0;
				for (double X = Rects[Earlier].Min.X + 1.0; X < Rects[Earlier].Max.X - 1.0; X += 2.0)
				{
					bool bCovered = false;
					for (int32 Later = Earlier + 1; Later < Opened.Num(); ++Later)
					{
						bCovered = bCovered || Rects[Later].IsInsideOrOn(FVector2D(X, Y));
					}
					if (!bCovered)
					{
						Uncovered += 2.0;
						FirstUncovered = FirstUncovered < 0.0 ? X : FirstUncovered;
					}
				}
				TestTrue(FString::Printf(TEXT("%s: %s (at %s) keeps %.0f units of its title bar uncovered (needs 24)"), *Order,
					*Name, *Rects[Earlier].Min.ToString(), Uncovered), Uncovered >= 24.0);
				if (Opened[Earlier] == Magic && FirstUncovered >= 0.0)
				{
					const FVector2D Title(FirstUncovered + 10.0, Y);
					TestTrue(FString::Printf(TEXT("%s: Magic's uncovered title bar takes a title drag"), *Order),
						Magic->IsLayoutDragHandleHit(Title));
				}
			}
		}
	}
	return true;
}

// A window reopened at its default placement keeps its place, unless another window opened on its
// step while it was closed: then it is placed again, below the open windows, instead of opening
// right over that window (open Social, close it, open Magic on the freed step, reopen Social).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiCascadeReopenOnTakenStepTest,
	"Mattekar.UI.WindowManager.CascadeReopenOnTakenStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiCascadeReopenOnTakenStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Social))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Social->RemoveFromParent();
	};
	WindowManager->Present(Social);
	WindowManager->Present(Magic);
	Social->SetSocialOpen(true);
	TickPanel(*Social);
	const FVector2D FirstPlace = Social->MeasureLayoutFacts().SavedAnchor;
	TestEqual(TEXT("Social opens on step 0"), Social->GetDefaultPlacementStep(), 0);
	Social->SetSocialOpen(false);
	Magic->SetMagicOpen(true);
	TickPanel(*Magic);
	TestEqual(TEXT("Magic takes the step Social left"), Magic->GetDefaultPlacementStep(), 0);

	Social->SetSocialOpen(true);
	TickPanel(*Social);
	const FAcHudPanelLayoutFacts Reopened = Social->MeasureLayoutFacts();
	TestEqual(TEXT("reopened on a step Magic now holds, Social is placed again after it"), Reopened.DefaultPlacementCascade, 1);
	TestFalse(TEXT("so it does not open over Magic"), Reopened.SavedAnchor.Equals(FirstPlace, 0.0005));
	TestTrue(TEXT("but a step below it"), Reopened.SavedAnchor.Equals(PlacedAnchor(Reopened.CurrentSize, 1), 0.0005));

	// A window reopened on a step that is still its own keeps its place.
	const FVector2D MagicPlace = Magic->MeasureLayoutFacts().SavedAnchor;
	Magic->SetMagicOpen(false);
	Magic->SetMagicOpen(true);
	TickPanel(*Magic);
	TestEqual(TEXT("Magic, reopened on its own step, keeps it"), Magic->GetDefaultPlacementStep(), 0);
	TestTrue(TEXT("and its place"), Magic->MeasureLayoutFacts().SavedAnchor.Equals(MagicPlace, 0.0005));
	return true;
}

// #1921: a player-saved size taller than a later, smaller viewport (a 1040-unit Journal, then UI Scale
// 1.5 on 1080p: 1280x720) keeps the window's top, and so its title bar, on the viewport, where a drag
// takes it; it overflows the bottom at its own size rather than centring the title bar off the top.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiOversizedWindowKeepsTitleBarTest,
	"Mattekar.UI.WindowManager.OversizedWindowKeepsTitleBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiOversizedWindowKeepsTitleBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted window is not measured"));
		return true;
	}
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("WindowPlacement"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000bc");
	Scope.bWritable = true;
	WindowManager->ActivateLayoutProfile(Scope, 0x50000002u);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestTrue(TEXT("the profile is active and the journal created"), Profiles.IsActive() && Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT { Journal->RemoveFromParent(); };
	WindowManager->Present(Journal);

	// Saved centred at 1080p (UI Scale 1), where 760x1040 fits.
	const FVector2D SavedSize(760.0, 1040.0);
	Profiles.SetPanelPlacement(TEXT("Journal"), FVector2D(0.5, 0.5), &SavedSize, 0.0);
	WindowManager->PushLayoutProfile();
	Journal->SetJournalOpen(true);
	const FIntPoint Small(1280, 720);
	TickPanel(*Journal, FVector2D(Small));
	PaintHudLayoutTestViewport(Viewport, Small);
	TickPanel(*Journal, FVector2D(Small));
	PaintHudLayoutTestViewport(Viewport, Small);
	PaintHudLayoutTestViewport(Viewport, Small);

	const FAcHudPanelLayoutFacts Facts = Journal->MeasureLayoutFacts();
	if (!TestTrue(TEXT("the journal is laid out at 1280x720"), Facts.bHasLiveRect &&
		Facts.LiveParentSize.Equals(FVector2D(Small), 0.5)))
	{
		return false;
	}
	const FBox2D& Rect = Facts.LiveRectLocal;
	TestTrue(FString::Printf(TEXT("it keeps its saved size (%.0f tall)"), Rect.GetSize().Y),
		FMath::IsNearlyEqual(Rect.GetSize().Y, SavedSize.Y, 0.5));
	TestTrue(FString::Printf(TEXT("its top is on the viewport's top (%.1f)"), Rect.Min.Y),
		FMath::IsNearlyEqual(Rect.Min.Y, 0.0, 0.5));
	TestTrue(FString::Printf(TEXT("and it keeps its saved place across (centre %.1f)"), Rect.GetCenter().X),
		FMath::IsNearlyEqual(Rect.GetCenter().X, Small.X * 0.5, 0.5));
	TestTrue(TEXT("the layout check's model places it there too"), AcUiLayoutCheck::ArrangeSavedAnchor(
		Facts.SavedAnchor, Facts.CurrentSize, Facts.LiveParentSize).Equals(Rect, 0.5));

	FVector2D Title = FVector2D::ZeroVector;
	TSharedPtr<SWidget> TitleWidget;
	float LayoutScale = 0.0f;
	if (TestTrue(TEXT("the journal has a title bar to drag"), Journal->FindLayoutDragPoint(Title, TitleWidget, LayoutScale)))
	{
		TestTrue(FString::Printf(TEXT("its title bar is on the viewport (at %s)"), *Title.ToString()),
			Title.Y >= 0.0 && Title.Y <= Small.Y && Title.X >= 0.0 && Title.X <= Small.X);
		TestTrue(TEXT("and takes a title drag"), Journal->IsLayoutDragHandleHit(Title));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
