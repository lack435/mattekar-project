#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiDockingTestFixture.h"

#include "Misc/App.h"

// ADR 0046 P3-17b: detach and re-dock, with the player's layout profile active and writable. The loot
// tray is in reach of the Inventory's bottom edge while its top is within DockReach (40 units) of it and
// the two overlap across by a third of the narrower. A docked tray's title drag holds while in reach (it
// stays docked, a slide along the edge included, and nothing is written); pulled out of reach it is the
// player's, and its release saves its place with `detached`. Released in reach again, however it is lined
// up, it docks at its docked place, and its entry keeps only its size; a profile reset re-docks it. A
// docked tray's resize saves its size only, and nothing docking computes is ever written. Painted drags.

namespace AcUiDockingSnapTests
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

	/**
	 * The tray's title bar, laid out as a frame does it: a paint (the geometry a saved place is applied
	 * from), a tick that applies it, and the paint that lays it out there.
	 */
	bool TrayTitle(FAutomationTestBase& Test, FDockFixture& Fixture, FVector2D& OutTitle)
	{
		Fixture.Paint();
		Fixture.Settle();
		Fixture.Paint();
		return Test.TestTrue(TEXT("the tray has a title bar to drag"),
			Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(OutTitle));
	}
}

// A drag of the docked tray that keeps it in reach -- 20 units down, or 150 along the Inventory's edge --
// springs back docked and writes nothing; its grip resize saves its size only; a pull 45 units away from
// the edge undocks it where it was dropped, saved with its anchor and `detached`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingUndockPersistsDetachedTest,
	"Mattekar.UI.WindowManager.Docking.UndockPersistsDetached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingUndockPersistsDetachedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingSnapTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	Fixture.OpenChest();
	Fixture.Settle();
	FVector2D Title;
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	// Within the hold: it stays docked, and nothing is written.
	FDockFixture::Drag(*Fixture.Tray, Title, FVector2D(0.0, 20.0));
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("a 20-unit drag springs back docked, %s"), *Describe(Fixture.TrayRect())),
		Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(), GTrayDocked));
	TestTrue(TEXT("and writes nothing"), Profiles.Find(GTray) == nullptr && !Profiles.HasPendingWrite());
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	FDockFixture::Drag(*Fixture.Tray, Title, FVector2D(-150.0, 0.0));
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("a 150-unit slide along the edge stays docked in its place, %s"), *Describe(Fixture.TrayRect())),
		Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(), GTrayDocked));
	TestTrue(TEXT("and writes nothing either"), Profiles.Find(GTray) == nullptr && !Profiles.HasPendingWrite());

	// The grip: a size, saved alone; it stays docked at that size.
	Fixture.Paint();
	FVector2D Grip;
	if (!TestTrue(TEXT("the docked tray has a grip"), Fixture.Tray->GetWindowFrame()->FindResizeGripPoint(Grip)))
	{
		return false;
	}
	FDockFixture::Drag(*Fixture.Tray, Grip, FVector2D(-40.0, 10.0));
	Fixture.Settle();
	const FAcLayoutEntry* Sized = Profiles.Find(GTray);
	TestTrue(TEXT("the resized tray stays docked"), Fixture.Dock(GTray).bDocked);
	// Docked at 1080p the tray is at its 150 minimum above the combat cluster (ADR 0046 P4-1): the grip's
	// 10 down saves 160, and docking keeps it at 150 for this session.
	const FVector2D OwnSize(720.0, 160.0);
	TestTrue(FString::Printf(TEXT("its entry is its size only: %s"), Sized != nullptr ? *Sized->Size.ToString() : TEXT("none")),
		Sized != nullptr && Sized->bHasSize && Sized->Size.Equals(OwnSize, 0.5) && !Sized->bHasAnchor &&
		!Sized->bHasDetached);
	TestTrue(FString::Printf(TEXT("docked at that width, %s"), *Describe(Fixture.TrayRect())),
		Fixture.TrayRect().GetSize().Equals(FVector2D(720.0, 150.0), 0.5) &&
		FMath::IsNearlyEqual(Fixture.TrayRect().Max.X, Fixture.InventoryRect().Max.X, 0.05) &&
		FMath::IsNearlyEqual(Fixture.TrayRect().Min.Y, Fixture.InventoryRect().Max.Y, 0.05));

	// Pulled out of reach: undocked where it was dropped, saved with its place and `detached`. Painted first, as
	// a frame would be, so the press reads the resized tray.
	Fixture.Paint();
	const FBox2D Docked = Fixture.TrayRect();
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	const FVector2D Delta(-120.0, 45.0);
	FDockFixture::Drag(*Fixture.Tray, Title, Delta);
	Fixture.Settle();
	const FAcUiDockReport Away = Fixture.Dock(GTray);
	TestTrue(TEXT("pulled 45 units away from the edge, it undocks, the player's now"), !Away.bDocked &&
		Away.UndockReason == EAcUiUndockReason::PlayerPlaced);
	// Its top-left where it was dropped (its title under the pointer), at its own size again (#2207).
	const FBox2D Dropped(Docked.Min + Delta, Docked.Min + Delta + OwnSize);
	TestTrue(FString::Printf(TEXT("where it was dropped, %s"), *Describe(Fixture.TrayRect())),
		RectEquals(Fixture.TrayRect(), Dropped, 0.05));
	const FAcLayoutEntry* Detached = Profiles.Find(GTray);
	TestTrue(TEXT("saved with its place and detached"), Detached != nullptr && Detached->bHasAnchor &&
		Detached->Anchor.Equals(Dropped.GetCenter() / GView, 0.001) && Detached->bHasDetached && Detached->bDetached &&
		Detached->bHasSize);
	Profiles.Flush();
	const FString Written = Fixture.ReadProfileFiles();
	TestTrue(TEXT("the file says so"), Written.Contains(TEXT("\"ExternalContainer\"")) && Written.Contains(TEXT("\"detached\"")));
	TestFalse(TEXT("and holds no place for the Inventory"), Written.Contains(TEXT("\"Inventory\"")));
	return true;
}

// A detached tray released in reach of the Inventory's bottom edge -- here left-aligned under it, 20 units
// down -- docks again at its docked place, right-aligned, and its entry keeps only its size (its place and
// `detached` dropped: the player's own re-dock). Dragged away again, a profile reset re-docks it and its
// entry goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingSnapAndResetRedockTest,
	"Mattekar.UI.WindowManager.Docking.SnapAndResetRedock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingSnapAndResetRedockTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingSnapTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D TraySize(760.0, 190.0);
	Profiles.SetPanelPlacement(GTray, (FVector2D(100.0, 100.0) + TraySize * 0.5) / GView, &TraySize, 0.0, true);
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	Fixture.Settle();
	TestEqual(TEXT("the detached tray opens undocked"), static_cast<int32>(Fixture.Dock(GTray).UndockReason),
		static_cast<int32>(EAcUiUndockReason::PlayerPlaced));
	FVector2D Title;
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	// Drop it 20 units under the Inventory, left edges aligned.
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Tray = Fixture.TrayRect();
	const FVector2D Delta = FVector2D(Host.Min.X, Host.Max.Y + 20.0) - Tray.Min;
	FDockFixture::Press(*Fixture.Tray, Title);
	FDockFixture::MoveTo(*Fixture.Tray, Title + Delta * 0.5);
	FDockFixture::MoveTo(*Fixture.Tray, Title + Delta);
	FBox2D Live;
	Fixture.Inventory->GetFrameCanvasRect(Live);
	TestTrue(FString::Printf(TEXT("at the edge the Inventory's bottom is highlighted (the Inventory at %s, the tray dropped at %s)"),
		*Describe(Live), *Describe(FBox2D(Tray.Min + Delta, Tray.Max + Delta))),
		Fixture.Dock(GInventory).SnapTarget == EAcUiDockEdge::Below);
	FDockFixture::Release(*Fixture.Tray, Title + Delta);
	Fixture.Settle();
	TestTrue(TEXT("released left-aligned under the Inventory's edge, it docks again"), Fixture.Dock(GTray).bDocked);
	TestTrue(FString::Printf(TEXT("the pair where docking puts it, %s"), *Describe(Fixture.TrayRect())),
		RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));
	const FAcLayoutEntry* Redocked = Profiles.Find(GTray);
	TestTrue(TEXT("its entry keeps only its size"), Redocked != nullptr && !Redocked->bHasAnchor && !Redocked->bHasDetached &&
		Redocked->bHasSize && Redocked->Size.Equals(TraySize, 0.5));

	// Away again, then the player's profile reset: it docks, and its entry is gone.
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	FDockFixture::Drag(*Fixture.Tray, Title, FVector2D(-200.0, 100.0));
	Fixture.Settle();
	TestTrue(TEXT("dragged away again, it is detached"), !Fixture.Dock(GTray).bDocked && Profiles.Find(GTray) != nullptr &&
		Profiles.Find(GTray)->bDetached);
	FString Error;
	TestTrue(TEXT("the profile resets"), Profiles.ResetToGameDefault(Error));
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("a reset re-docks it, %s"), *Describe(Fixture.TrayRect())), Fixture.Dock(GTray).bDocked &&
		RectEquals(Fixture.TrayRect(), GTrayDocked) && Profiles.Find(GTray) == nullptr);
	return true;
}

// Docking writes nothing it computes: not the pair's places, not a session shrink, not a re-dock after the
// Inventory closes and opens, at any viewport.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingComputedPairNeverWrittenTest,
	"Mattekar.UI.WindowManager.Docking.ComputedPairNeverWritten",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingComputedPairNeverWrittenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	Fixture.OpenChest();
	for (const FVector2D View : {GView, FVector2D(1536.0, 864.0), FVector2D(1280.0, 720.0), FVector2D(2064.0, 864.0), GView})
	{
		Fixture.Settle(View);
		if (View == GView)
		{
			TestEqual(TEXT("at 1920x1080 the Inventory shortens for the tray, this session only"),
				static_cast<int32>(Fixture.Dock(GTray).Rung), static_cast<int32>(EAcUiDockRung::HostShrunk));
		}
	}
	Fixture.Domain->ToggleInventory();
	Fixture.Settle();
	Fixture.Domain->ToggleInventory();
	Fixture.Settle();
	Fixture.CloseChest();
	Fixture.Settle();
	Fixture.OpenChest();
	Fixture.Settle();
	TestTrue(TEXT("the pair docked throughout"), Fixture.Dock(GTray).bDocked);
	TestFalse(TEXT("no write is waiting"), Profiles.HasPendingWrite());
	TestTrue(TEXT("no entry for either window"), Profiles.Find(GInventory) == nullptr && Profiles.Find(GTray) == nullptr);
	Profiles.Flush();
	const FString Written = Fixture.ReadProfileFiles();
	TestTrue(TEXT("and no file names them"), !Written.Contains(TEXT("\"Inventory\"")) && !Written.Contains(TEXT("\"ExternalContainer\"")));
	return true;
}

// Where the window zone clips the docked tray short of a saved Inventory's right edge (an Inventory saved
// across the zone's right edge), the tray re-docks at the place the ladder gives it, not at the Inventory's
// bottom-right corner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingSnapToZoneClippedPlaceTest,
	"Mattekar.UI.WindowManager.Docking.SnapToZoneClippedPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingSnapToZoneClippedPlaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingSnapTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	// The Inventory saved across the window zone's right edge: 300 units inside it, 184 past it, and 600 tall
	// so the tray has room under it above the combat cluster (ADR 0046 P4-1).
	const FVector2D View = GView;
	const FIntPoint Pixels(1920, 1080);
	const FVector2D HostSize(484.0, 600.0);
	const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(View);
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	Profiles.SetPanelPlacement(GInventory, (FVector2D(Zone.Max.X - 300.0, 24.0) + HostSize * 0.5) / View, &HostSize, 0.0);
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	// A paint (the geometry a saved place is applied from), a tick, and the paint that lays it out.
	const auto Layout = [&Fixture, &View, &Pixels]()
	{
		PaintHudLayoutTestViewport(Fixture.Viewport, Pixels);
		Fixture.Settle(View);
		PaintHudLayoutTestViewport(Fixture.Viewport, Pixels);
	};
	Fixture.Settle(View);
	Layout();
	const FBox2D Host = Fixture.InventoryRect(View);
	const FBox2D Docked = Fixture.TrayRect(View);
	const FAcUiDockReport Report = Fixture.Dock(GTray);
	if (!TestTrue(FString::Printf(TEXT("the tray docks below, clipped short of the Inventory's right edge (%s under %s)"),
		*Describe(Docked), *Describe(Host)), Report.bDocked && Report.Edge == EAcUiDockEdge::Below &&
		Docked.Max.X < Host.Max.X - UAcUiWindowManager::DockReach))
	{
		return false;
	}
	FVector2D Title;
	if (!TestTrue(TEXT("the tray has a title bar"), Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	const FVector2D Away(-200.0, -400.0);
	FDockFixture::Drag(*Fixture.Tray, Title, Away);
	Fixture.Settle(View);
	TestEqual(TEXT("dragged away, it is the player's"), static_cast<int32>(Fixture.Dock(GTray).UndockReason),
		static_cast<int32>(EAcUiUndockReason::PlayerPlaced));
	Layout();
	if (!TestTrue(TEXT("the moved tray has a title bar"), Fixture.Tray->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	FDockFixture::Drag(*Fixture.Tray, Title, FVector2D(3.0, 2.0) - Away);
	Fixture.Settle(View);
	TestTrue(FString::Printf(TEXT("released at its clipped docked place, it docks there again, %s"), *Describe(Fixture.TrayRect(View))),
		Fixture.Dock(GTray).bDocked && RectEquals(Fixture.TrayRect(View), Docked, 0.5));
	return true;
}

// The user's live test: an Inventory the player placed at (561.2, 140.1), 533.8x604.4 (here 116.1 higher, so
// the tray still fits under it above the combat cluster, ADR 0046 P4-1), and a detached tray 560x154.24
// (wider than the Inventory) dropped left-aligned under it, 26.5 units below its bottom edge.
// In reach: the Inventory's edge lights up, and the release docks the tray under it, right edges aligned.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingRedockPlayerLiveGeometryTest,
	"Mattekar.UI.WindowManager.Docking.RedockPlayerLiveGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingRedockPlayerLiveGeometryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingSnapTests;
	if (!CanPaint(*this))
	{
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D HostTopLeft(561.2, 24.0);
	const FVector2D HostSize(533.8, 604.4);
	const FVector2D TraySize(560.0, 154.24);
	Profiles.SetPanelPlacement(GInventory, (HostTopLeft + HostSize * 0.5) / GView, &HostSize, 0.0);
	Profiles.SetPanelPlacement(GTray, (FVector2D(100.0, 100.0) + TraySize * 0.5) / GView, &TraySize, 0.0, true);
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	Fixture.Settle();
	FVector2D Title;
	if (!TrayTitle(*this, Fixture, Title))
	{
		return false;
	}
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Tray = Fixture.TrayRect();
	TestTrue(FString::Printf(TEXT("the saved Inventory at %s and the detached tray at %s"), *Describe(Host), *Describe(Tray)),
		RectEquals(Host, FBox2D(HostTopLeft, HostTopLeft + HostSize), 0.05) && !Fixture.Dock(GTray).bDocked);
	const FVector2D Delta = FVector2D(561.7, Host.Max.Y + 26.5) - Tray.Min;
	FDockFixture::Press(*Fixture.Tray, Title);
	FDockFixture::MoveTo(*Fixture.Tray, Title + Delta * 0.5);
	FDockFixture::MoveTo(*Fixture.Tray, Title + Delta);
	TestTrue(TEXT("left-aligned 26.5 units under the Inventory, its bottom edge is highlighted"),
		Fixture.Dock(GInventory).SnapTarget == EAcUiDockEdge::Below);
	FDockFixture::Release(*Fixture.Tray, Title + Delta);
	Fixture.Settle();
	const FAcUiDockReport Docked = Fixture.Dock(GTray);
	const FBox2D TrayRect = Fixture.TrayRect();
	TestTrue(FString::Printf(TEXT("released there it docks below, right-aligned, %s"), *Describe(TrayRect)),
		Docked.bDocked && Docked.Edge == EAcUiDockEdge::Below && FMath::IsNearlyEqual(TrayRect.Max.X, Host.Max.X, 0.05) &&
		FMath::IsNearlyEqual(TrayRect.Min.Y, Host.Max.Y, 0.05));
	TestTrue(TEXT("the Inventory is not moved or resized"), RectEquals(Fixture.InventoryRect(), Host, 0.05));
	const FAcLayoutEntry* Entry = Profiles.Find(GTray);
	TestTrue(TEXT("and the tray's entry keeps only its size"), Entry != nullptr && !Entry->bHasAnchor && !Entry->bHasDetached &&
		Entry->bHasSize && Entry->Size.Equals(TraySize, 0.5));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
