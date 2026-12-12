#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiDockingTestFixture.h"

#include "Misc/App.h"

// Window Docking (Settings > Interface), off by default because docking confused players. Off, a contextual
// window still opens docked beside the Inventory (the built-in arrangement), but a drag never docks: the
// docked tray's title drag detaches it at once (no hold), no Inventory edge is highlighted and a release in
// reach does not re-dock it; the Inventory's drag leaves the tray where it is as a free window. A saved
// layout with a docked tray loads as it would with docking on, and loading writes nothing. Painted drags.

namespace AcUiDockingOptionTests
{
	using namespace AcUiDockingRuntimeTests;

	bool CanPaint(FAutomationTestBase& Test)
	{
		if (!FApp::CanEverRender())
		{
			Test.AddWarning(TEXT("No renderer: the painted drag is skipped"));
			return false;
		}
		return true;
	}

	/** Panel's title bar, laid out as a frame does it (a paint, a tick that applies a place, the paint after). */
	bool Title(FAutomationTestBase& Test, FDockFixture& Fixture, const UAcHudPanel& Panel, FVector2D& OutTitle)
	{
		Fixture.Paint();
		Fixture.Settle();
		Fixture.Paint();
		return Test.TestTrue(TEXT("the window has a title bar to drag"), Panel.GetWindowFrame()->FindTitleDragPoint(OutTitle));
	}
}

// Off: the docked tray opens docked, and a 20-unit drag (inside the reach that holds it with docking on) moves it
// freely, the Inventory's edge never highlighted. Dragged back into reach and released, it stays a free window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingOffGuestDragTest,
	"Mattekar.UI.WindowManager.Docking.OffGuestDragMovesFreely",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingOffGuestDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingOptionTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	Fixture.WindowManager->SetDockingEnabledForTesting(false);
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	Fixture.OpenChest();
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("the tray still opens docked beside the Inventory, %s"), *Describe(Fixture.TrayRect())),
		Fixture.Dock(GTray).bDocked && RectEquals(Fixture.InventoryRect(), GHostDocked) &&
		RectEquals(Fixture.TrayRect(), GTrayDocked));
	FVector2D TrayTitle;
	if (!Title(*this, Fixture, *Fixture.Tray, TrayTitle))
	{
		return false;
	}
	const FVector2D Delta(0.0, 20.0);
	FDockFixture::Press(*Fixture.Tray, TrayTitle);
	FDockFixture::MoveTo(*Fixture.Tray, TrayTitle + Delta);
	TestEqual(TEXT("no Inventory edge is highlighted"), static_cast<int32>(Fixture.Dock(GInventory).SnapTarget),
		static_cast<int32>(EAcUiDockEdge::None));
	FDockFixture::Release(*Fixture.Tray, TrayTitle + Delta);
	Fixture.Settle();
	const FAcUiDockReport Moved = Fixture.Dock(GTray);
	TestTrue(TEXT("a 20-unit drag undocks it: the player's"), !Moved.bDocked && Moved.UndockReason == EAcUiUndockReason::PlayerPlaced);
	TestTrue(FString::Printf(TEXT("its top-left where it was dropped, %s"), *Describe(Fixture.TrayRect())),
		Fixture.TrayRect().Min.Equals(GTrayDocked.Min + Delta, 0.05));
	TestTrue(TEXT("the Inventory stays where it was"), Fixture.InventoryRect().Min.Equals(GHostDocked.Min, 0.05));
	const FAcLayoutEntry* Saved = Profiles.Find(GTray);
	TestTrue(TEXT("the player's drag saves its place, detached"), Saved != nullptr && Saved->bHasAnchor &&
		Saved->bHasDetached && Saved->bDetached);

	// Back up into reach of the Inventory's bottom edge, and released there: still a free window.
	if (!Title(*this, Fixture, *Fixture.Tray, TrayTitle))
	{
		return false;
	}
	// 10 units under the Inventory's bottom (it has its own height back now), well inside the reach that docks it when on.
	const FVector2D Dropped = Fixture.TrayRect().Min;
	const FVector2D Back(0.0, Fixture.InventoryRect().Max.Y + 10.0 - Dropped.Y);
	FDockFixture::Press(*Fixture.Tray, TrayTitle);
	FDockFixture::MoveTo(*Fixture.Tray, TrayTitle + Back);
	TestEqual(TEXT("in reach, still no edge is highlighted"), static_cast<int32>(Fixture.Dock(GInventory).SnapTarget),
		static_cast<int32>(EAcUiDockEdge::None));
	FDockFixture::Release(*Fixture.Tray, TrayTitle + Back);
	Fixture.Settle();
	TestFalse(TEXT("released in reach, it does not dock"), Fixture.Dock(GTray).bDocked);
	TestTrue(FString::Printf(TEXT("it is where it was dropped, %s"), *Describe(Fixture.TrayRect())),
		Fixture.TrayRect().Min.Equals(Dropped + Back, 0.05));

	// Docking turned on: the next drag into reach docks it again, as it always has (a small nudge along the edge).
	Fixture.WindowManager->SetDockingEnabledForTesting(true);
	if (!Title(*this, Fixture, *Fixture.Tray, TrayTitle))
	{
		return false;
	}
	const FVector2D Nudge(-30.0, 0.0);
	FDockFixture::Press(*Fixture.Tray, TrayTitle);
	FDockFixture::MoveTo(*Fixture.Tray, TrayTitle + Nudge * 0.5);
	FDockFixture::MoveTo(*Fixture.Tray, TrayTitle + Nudge);
	TestEqual(TEXT("on, the Inventory's bottom is highlighted"), static_cast<int32>(Fixture.Dock(GInventory).SnapTarget),
		static_cast<int32>(EAcUiDockEdge::Below));
	FDockFixture::Release(*Fixture.Tray, TrayTitle + Nudge);
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("and released there it docks, %s"), *Describe(Fixture.TrayRect())),
		Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(), GTrayDocked));
	return true;
}

// Off: the Inventory's drag moves the Inventory alone; the tray docked under it stays where it is, at its own size,
// as a free window, and nothing is saved for it. (On, the tray follows: DraggedHostKept.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingOffHostDragTest,
	"Mattekar.UI.WindowManager.Docking.OffHostDragLeavesGuests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingOffHostDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingOptionTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	Fixture.WindowManager->SetDockingEnabledForTesting(false);
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	Fixture.OpenChest();
	Fixture.Settle();
	FVector2D HostTitle;
	if (!Title(*this, Fixture, *Fixture.Inventory, HostTitle))
	{
		return false;
	}
	const FVector2D Delta(150.0, 0.0);
	FDockFixture::Drag(*Fixture.Inventory, HostTitle, Delta);
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("the Inventory is where it was dropped, %s"), *Describe(Fixture.InventoryRect())),
		Fixture.InventoryRect().Min.Equals(GHostDocked.Min + Delta, 0.05));
	const FAcUiDockReport Tray = Fixture.Dock(GTray);
	TestTrue(TEXT("the tray is no longer docked: a free window"), !Tray.bDocked && Tray.UndockReason == EAcUiUndockReason::PlayerPlaced);
	TestFalse(TEXT("the Inventory has no group"), Fixture.Dock(GInventory).bHost);
	TestTrue(FString::Printf(TEXT("the tray stays where it was, %s"), *Describe(Fixture.TrayRect())),
		Fixture.TrayRect().Min.Equals(GTrayDocked.Min, 0.05));
	TestTrue(TEXT("nothing is saved for the tray"), Profiles.Find(GTray) == nullptr);
	// A later frame changes nothing: docking does not take it back.
	Fixture.Settle();
	TestTrue(TEXT("and it stays put"), !Fixture.Dock(GTray).bDocked && Fixture.TrayRect().Min.Equals(GTrayDocked.Min, 0.05));
	// A title drag given up before its release (the capture lost) leaves it as it was: the place is still the session's.
	FVector2D TrayTitle;
	if (!Title(*this, Fixture, *Fixture.Tray, TrayTitle))
	{
		return false;
	}
	FDockFixture::Press(*Fixture.Tray, TrayTitle);
	FDockFixture::MoveTo(*Fixture.Tray, TrayTitle + FVector2D(-60.0, -60.0));
	Fixture.Tray->NativeOnMouseCaptureLost(FCaptureLostEvent(0, 0));
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("a given-up drag leaves it where it was, %s"), *Describe(Fixture.TrayRect())),
		Fixture.TrayRect().Min.Equals(GTrayDocked.Min, 0.05));
	// Its grip resize saves its size only: the place its host's drag left it at is for this session.
	Fixture.Paint();
	FVector2D Grip;
	if (!TestTrue(TEXT("the freed tray has a grip"), Fixture.Tray->GetWindowFrame()->FindResizeGripPoint(Grip)))
	{
		return false;
	}
	FDockFixture::Drag(*Fixture.Tray, Grip, FVector2D(-40.0, 10.0));
	Fixture.Settle();
	const FAcLayoutEntry* Sized = Profiles.Find(GTray);
	TestTrue(TEXT("its resize saves its size, not its place"), Sized != nullptr && Sized->bHasSize && !Sized->bHasAnchor);
	return true;
}

// Off, a saved layout with a docked tray (the Inventory at a saved place, the tray's entry its size only) loads as it
// would with docking on: the tray beside the Inventory, both on screen, neither stacked on the other, and loading
// writes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingOffLoadsDockedProfileTest,
	"Mattekar.UI.WindowManager.Docking.OffLoadsDockedProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingOffLoadsDockedProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	Fixture.WindowManager->SetDockingEnabledForTesting(false);
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D HostSize(484.0, 680.0);
	const FVector2D HostTopLeft(1000.0, 180.0);
	Profiles.SetPanelPlacement(GInventory, (HostTopLeft + HostSize * 0.5) / GView, &HostSize, 0.0);
	Fixture.WindowManager->RecordPanelSize(GTray, FVector2D(760.0, 190.0));
	Profiles.Flush();
	const FString Before = Fixture.ReadProfileFiles();
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	Fixture.Settle();
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Tray = Fixture.TrayRect();
	TestTrue(FString::Printf(TEXT("the Inventory is at its saved place, %s"), *Describe(Host)),
		RectEquals(Host, FBox2D(HostTopLeft, HostTopLeft + HostSize)));
	TestTrue(FString::Printf(TEXT("the tray beside it, %s"), *Describe(Tray)), Fixture.Dock(GTray).bDocked);
	const FBox2D View(FVector2D::ZeroVector, GView);
	TestTrue(TEXT("both on screen"), View.IsInside(Host) && View.IsInside(Tray));
	const FBox2D Overlap = Host.Overlap(Tray);
	TestTrue(TEXT("neither over the other"), !Overlap.bIsValid || Overlap.GetArea() < 1.0);
	Profiles.Flush();
	TestEqual(TEXT("loading wrote nothing"), Fixture.ReadProfileFiles(), Before);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
