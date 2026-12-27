#include "AcUiWindowManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiDockingTestFixture.h"
#include "AcUiPresentation.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-17a: docking at runtime. A contextual window opening opens the Inventory in the next
// Slate pre-tick (never inside its visibility delegate) and docks beside it; the pair raises together,
// follows a profile push, closes together on Escape when docking opened the Inventory, and stays open
// undocked when the player closes the Inventory. A window the player placed is never moved or resized.
// The test stands in for the server: the loot window opens and closes by its published snapshots.

// The loot window opening only records that it joined: the Inventory opens in the next pre-tick,
// through its Open hook (no hook runs inside the visibility delegate), right below the tray in the
// stack, with no cascade step of its own; the pair then sits flush, the tray right-aligned under it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingOpensHostDeferredTest,
	"Mattekar.UI.WindowManager.Docking.OpensHostDeferred",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingOpensHostDeferredTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenChest();
	TestTrue(TEXT("the chest opens the loot window"), Fixture.Tray->IsVisible());
	TestEqual(TEXT("its visibility change runs no hook"), Fixture.HostOpens, 0);
	TestFalse(TEXT("so the Inventory is still closed"), Fixture.Inventory->IsVisible());
	TestTrue(TEXT("and the tray is alone in the stack"), Fixture.StackIds() == TArray<FName>{GTray});

	Fixture.WindowManager->ApplyDocking();
	TestEqual(TEXT("the pre-tick opens the Inventory once"), Fixture.HostOpens, 1);
	TestTrue(TEXT("it is open"), Fixture.Inventory->IsVisible());
	TestTrue(TEXT("directly below the tray"), Fixture.StackIds() == TArray<FName>({GInventory, GTray}));
	TestEqual(TEXT("with no cascade step of its own"), Fixture.Inventory->GetDefaultPlacementStep(), INDEX_NONE);
	Fixture.Settle();
	TestEqual(TEXT("the restack gives it the z right below the tray"),
		ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Fixture.Inventory) + 1, ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Fixture.Tray));
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Tray = Fixture.TrayRect();
	TestTrue(FString::Printf(TEXT("the Inventory at %s"), *Describe(Host)), RectEquals(Host, GHostDocked));
	TestTrue(FString::Printf(TEXT("the tray flush under it, right-aligned, at %s"), *Describe(Tray)), RectEquals(Tray, GTrayDocked));
	const FAcUiDockReport HostReport = Fixture.Dock(GInventory);
	const FAcUiDockReport TrayReport = Fixture.Dock(GTray);
	TestTrue(TEXT("the Inventory reports that docking opened it"), HostReport.bOpenedByDocking &&
		HostReport.Guests == TArray<FName>{GTray});
	// At 1080p the Inventory shrinks for it, above the stacked combat cluster (ADR 0046 P4-1).
	TestTrue(TEXT("the tray reports it is docked below, the Inventory shrunk for it"), TrayReport.bDocked &&
		TrayReport.Edge == EAcUiDockEdge::Below && TrayReport.Rung == EAcUiDockRung::HostShrunk && TrayReport.Host == GInventory);
	const UAcUiWindowFrame* TrayFrame = Fixture.Tray->GetWindowFrame();
	const UAcUiWindowFrame* HostFrame = Fixture.Inventory->GetWindowFrame();
	TestTrue(TEXT("the frames share the seam: the tray's top from 276, the Inventory's whole bottom"),
		TrayFrame != nullptr && HostFrame != nullptr && TrayFrame->GetDockedEdges().Num() == 1 &&
		TrayFrame->GetDockedEdges()[0].Side == EAcUiFrameSide::Top &&
		FMath::IsNearlyEqual(TrayFrame->GetDockedEdges()[0].From, 276.0f, 0.01f) && !TrayFrame->DrawsSeamLine() &&
		HostFrame->GetDockedEdges().Num() == 1 && HostFrame->GetDockedEdges()[0].Side == EAcUiFrameSide::Bottom &&
		HostFrame->DrawsSeamLine());

	// A window opened now does not land on the docked Inventory's step.
	Fixture.Magic->SetMagicOpen(true);
	Fixture.Settle();
	TestEqual(TEXT("Magic opens on the next cascade step"), Fixture.Magic->GetDefaultPlacementStep(), 1);
	return true;
}

// The pair raises together: activating, pressing, reopening or a keyboard claim on either brings the
// Inventory and its tray to the front, the host below.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingPairRaisesTogetherTest,
	"Mattekar.UI.WindowManager.Docking.PairRaisesTogether",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingPairRaisesTogetherTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenChest();
	Fixture.Settle();
	Fixture.Magic->SetMagicOpen(true);
	Fixture.Settle();
	const FName Magic(TEXT("Magic"));
	TestTrue(TEXT("Magic opens on top"), Fixture.StackIds() == TArray<FName>({GInventory, GTray, Magic}));
	Fixture.WindowManager->Activate(GInventory);
	Fixture.Settle();
	TestTrue(TEXT("activating the Inventory brings the pair up"), Fixture.StackIds() == TArray<FName>({Magic, GInventory, GTray}));
	Fixture.WindowManager->Activate(Magic);
	Fixture.Settle();
	TestTrue(TEXT("activating Magic puts it on top"), Fixture.StackIds() == TArray<FName>({GInventory, GTray, Magic}));
	Fixture.WindowManager->Activate(GTray);
	Fixture.Settle();
	TestTrue(TEXT("activating the tray brings the pair up, the tray last"),
		Fixture.StackIds() == TArray<FName>({Magic, GInventory, GTray}));
	Fixture.WindowManager->Activate(Magic);
	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("the Inventory's open hook runs"), Fixture.WindowManager->RunWindowHook(GInventory,
		EAcUiControlDecision::CallOpen, INDEX_NONE, Outcome));
	Fixture.Settle();
	TestTrue(TEXT("opening the open Inventory brings the pair up"), Fixture.StackIds() == TArray<FName>({Magic, GInventory, GTray}));
	TArray<UAcHudPanel*> Stack = Fixture.WindowManager->GetStack();
	for (int32 Index = 1; Index < Stack.Num(); ++Index)
	{
		TestEqual(FString::Printf(TEXT("%s sits right above %s"), *Stack[Index]->GetHudPanelId().ToString(),
			*Stack[Index - 1]->GetHudPanelId().ToString()), ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Stack[Index]),
			ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Stack[Index - 1]) + 1);
	}
	return true;
}

// A profile push lands every window on the profile's place, and docking places the pair again on the
// next tick: around the Inventory's saved place when the profile names one (the saved Inventory is
// never moved or resized), and back where it was when it names none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingProfilePushRedocksTest,
	"Mattekar.UI.WindowManager.Docking.ProfilePushRedocks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingProfilePushRedocksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true) || !TestTrue(TEXT("the profile is active"),
		Fixture.WindowManager->GetLayoutProfiles().IsActive()))
	{
		return false;
	}
	Fixture.OpenChest();
	Fixture.Settle();
	TestTrue(TEXT("the pair docks"), RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));

	// The profile saves the Inventory at (1000, 180), 484x680 (the placement docking tests use).
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D HostSize(484.0, 680.0);
	const FVector2D Anchor = (FVector2D(1000.0, 180.0) + HostSize * 0.5) / GView;
	Profiles.SetPanelPlacement(GInventory, Anchor, &HostSize, 0.0);
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.Settle();
	const FBox2D Saved = Fixture.InventoryRect();
	TestTrue(FString::Printf(TEXT("the saved Inventory is at its place and size, %s"), *Describe(Saved)),
		RectEquals(Saved, FBox2D(FVector2D(1000.0, 180.0), FVector2D(1484.0, 860.0))));
	const FAcUiDockReport TrayReport = Fixture.Dock(GTray);
	TestTrue(TEXT("the tray has no room under it, so it docks on its left, narrowed"), TrayReport.bDocked &&
		TrayReport.Edge == EAcUiDockEdge::Left && TrayReport.Rung == EAcUiDockRung::GuestShrunk);
	TestTrue(FString::Printf(TEXT("flush against it, tops aligned: %s"), *Describe(Fixture.TrayRect())),
		RectEquals(Fixture.TrayRect(), FBox2D(FVector2D(312.8, 180.0), FVector2D(1000.0, 311.0))));
	TestTrue(TEXT("the Inventory is at the player's saved place: never moved or resized"),
		Fixture.Inventory->GetPlacementOrigin() == EAcHudPlacementOrigin::Saved && !Fixture.Inventory->IsDockPlaced());
	// UI Scale 1.25 on 1080p: no room to shrink it for the tray, and it still keeps its size.
	const FVector2D Scaled(1536.0, 864.0);
	Fixture.Settle(Scaled);
	TestTrue(FString::Printf(TEXT("at 1536x864 the saved Inventory keeps its size, %s"), *Describe(Fixture.InventoryRect(Scaled))),
		FMath::IsNearlyEqual(Fixture.InventoryRect(Scaled).GetSize().Y, 680.0, 0.01) &&
		FMath::IsNearlyEqual(Fixture.InventoryRect(Scaled).GetSize().X, 484.0, 0.01));
	TestTrue(TEXT("and the tray does not dock below it"), Fixture.Dock(GTray).Edge != EAcUiDockEdge::Below);

	// No entry: the Inventory is movable again, back at its first step with the tray under it.
	FString ResetError;
	TestTrue(TEXT("the profile resets"), Profiles.ResetToGameDefault(ResetError));
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("the pair docks where it was, %s"), *Describe(Fixture.InventoryRect())),
		RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));
	// Unsaved, the Inventory may shrink for this session: at 1080p to 664 for the tray (#8710: 120 min, ADR 0046 P4-1). At
	// UI Scale 1.25 that would take it under 480, so the tray docks on its left and it keeps its size.
	TestTrue(FString::Printf(TEXT("the unsaved Inventory shrinks to 664 for the tray, %s"), *Describe(Fixture.InventoryRect())),
		FMath::IsNearlyEqual(Fixture.InventoryRect().GetSize().Y, 664.0, 0.05) &&
		Fixture.Dock(GTray).Rung == EAcUiDockRung::HostShrunk);
	Fixture.Settle(Scaled);
	TestTrue(FString::Printf(TEXT("at 1536x864 the tray docks on its left and it keeps its size, %s"),
		*Describe(Fixture.InventoryRect(Scaled))), FMath::IsNearlyEqual(Fixture.InventoryRect(Scaled).GetSize().Y, 680.0, 0.05) &&
		Fixture.Dock(GTray).Edge == EAcUiDockEdge::Left);
	TestTrue(TEXT("its own size is kept"), Fixture.Inventory->GetDockOwnSize().Equals(HostSize, 0.01));
	TestFalse(TEXT("and docking wrote nothing to the profile"), Profiles.Find(GInventory) != nullptr &&
		Profiles.Find(GInventory)->bHasAnchor);
	return true;
}

// The pair is centred on the cascade step the Inventory opened on, and a profile push that names no
// place for it puts the pair back there, not on the first step (where another window may be).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingProfilePushKeepsHomeStepTest,
	"Mattekar.UI.WindowManager.Docking.ProfilePushKeepsHomeStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingProfilePushKeepsHomeStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	Fixture.Magic->SetMagicOpen(true);
	Fixture.Settle();
	Fixture.Domain->ToggleInventory();
	Fixture.Settle();
	TestEqual(TEXT("the player's Inventory opens on the step after Magic's"), Fixture.Inventory->GetDefaultPlacementStep(), 1);
	Fixture.OpenChest();
	Fixture.Settle();
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Tray = Fixture.TrayRect();
	TestTrue(FString::Printf(TEXT("the pair is centred on that step, not the first: %s"), *Describe(Host)),
		RectEquals(Host, FBox2D(FVector2D(876.4, 24.0), FVector2D(1360.4, 688.0))) && !RectEquals(Host, GHostDocked));
	TestTrue(TEXT("the tray flush under it"), RectEquals(Tray, FBox2D(FVector2D(600.4, 688.0), FVector2D(1360.4, 808.0))));
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.Settle();
	TestTrue(FString::Printf(TEXT("after a push that names no place for it the pair stays, %s"), *Describe(Fixture.InventoryRect())),
		RectEquals(Fixture.InventoryRect(), Host) && RectEquals(Fixture.TrayRect(), Tray));
	return true;
}

// The pair's home is a cascade step no other open window holds: an Inventory docking opens takes the
// step a window opening now would; a home another window took while the Inventory was closed is given
// up for the next one; an Inventory docking left in place keeps holding its home; one taken off the
// viewport holds none, even before the stack is pruned; and a docked Inventory holds its home, not
// the stale default step it reopened with.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingHomeStepAvoidsOpenWindowsTest,
	"Mattekar.UI.WindowManager.Docking.HomeStepAvoidsOpenWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingHomeStepAvoidsOpenWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	const FBox2D StepOneHost(FVector2D(876.4, 24.0), FVector2D(1360.4, 688.0));
	const FBox2D StepOneTray(FVector2D(600.4, 688.0), FVector2D(1360.4, 808.0));
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		Fixture.Magic->SetMagicOpen(true);
		Fixture.Settle();
		TestEqual(TEXT("Magic holds the first step"), Fixture.Magic->GetDefaultPlacementStep(), 0);
		Fixture.OpenChest();
		Fixture.Settle();
		TestTrue(FString::Printf(TEXT("docking opens the Inventory on the next step, %s"), *Describe(Fixture.InventoryRect())),
			RectEquals(Fixture.InventoryRect(), StepOneHost) && RectEquals(Fixture.TrayRect(), StepOneTray));
		TestEqual(TEXT("Magic keeps its step"), Fixture.Magic->GetDefaultPlacementStep(), 0);
	}
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		Fixture.OpenChest();
		Fixture.Settle();
		TestTrue(TEXT("the pair starts on the first step"), RectEquals(Fixture.InventoryRect(), GHostDocked));
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		Fixture.Magic->SetMagicOpen(true);
		Fixture.Settle();
		TestEqual(TEXT("with the Inventory closed, Magic takes the first step"), Fixture.Magic->GetDefaultPlacementStep(), 0);
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		TestTrue(TEXT("the reopened Inventory docks the tray again"), Fixture.Dock(GTray).bDocked);
		TestTrue(FString::Printf(TEXT("on the next step, not over Magic, %s"), *Describe(Fixture.InventoryRect())),
			RectEquals(Fixture.InventoryRect(), StepOneHost) && RectEquals(Fixture.TrayRect(), StepOneTray));
	}
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		Fixture.OpenChest();
		Fixture.Settle();
		Fixture.CloseChest();
		Fixture.Settle();
		TestTrue(FString::Printf(TEXT("the player's Inventory stays where docking left it, %s"), *Describe(Fixture.InventoryRect())),
			Fixture.Inventory->IsVisible() && RectEquals(Fixture.InventoryRect(), GHostLeft));
		Fixture.Magic->SetMagicOpen(true);
		Fixture.Settle();
		TestEqual(TEXT("and holds its home: Magic opens on the next step"), Fixture.Magic->GetDefaultPlacementStep(), 1);
	}
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		Fixture.OpenChest();
		Fixture.Settle();
		// Taken off the viewport with no visibility event: still stacked until the next pre-tick.
		Fixture.Inventory->RemoveFromParent();
		Fixture.Magic->SetMagicOpen(true);
		TestEqual(TEXT("a removed Inventory holds no step: Magic opens on the first"), Fixture.Magic->GetDefaultPlacementStep(), 0);
	}
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		Fixture.Magic->SetMagicOpen(true);
		Fixture.Settle();
		TestEqual(TEXT("Magic takes the step the closed Inventory had"), Fixture.Magic->GetDefaultPlacementStep(), 0);
		// Docking reopens the Inventory with that step still its default, and homes the pair on the
		// next one; until the Inventory's tick, the home is the step it holds.
		Fixture.OpenChest();
		Fixture.WindowManager->ApplyDocking();
		TestEqual(TEXT("the Inventory still carries its old default step"), Fixture.Inventory->GetDefaultPlacementStep(), 0);
		Fixture.Magic->SetMagicOpen(false);
		Fixture.Magic->SetMagicOpen(true);
		TestEqual(TEXT("Magic reopens on its own step, not the pair's home"), Fixture.Magic->GetDefaultPlacementStep(), 0);
		Fixture.Settle();
		TestTrue(FString::Printf(TEXT("the pair on the next step, %s"), *Describe(Fixture.InventoryRect())),
			RectEquals(Fixture.InventoryRect(), StepOneHost) && RectEquals(Fixture.TrayRect(), StepOneTray));
	}
	return true;
}

// Escape closes the tray (its close is a server request; the test answers it); the Inventory docking
// opened closes with it in the next pre-tick, while one the player opened stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingEscapeClosesPairTest,
	"Mattekar.UI.WindowManager.Docking.EscapeClosesPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingEscapeClosesPairTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	for (const bool bPlayerOpensFirst : {false, true})
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		const FString Label = bPlayerOpensFirst ? TEXT("the player's Inventory") : TEXT("docking's Inventory");
		if (bPlayerOpensFirst)
		{
			Fixture.Domain->ToggleInventory();
			Fixture.Settle();
		}
		Fixture.OpenChest();
		Fixture.Settle();
		TestEqual(Label + TEXT(": Escape asks the tray to close first"), Fixture.PressEscape(), FString(TEXT("ExternalContainer (close)")));
		TestTrue(Label + TEXT(": a close request went to the server"), Fixture.Sent.ContainsByPredicate(
			[](const FAcInventoryOperationRequest& Request) { return Request.Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL; }));
		Fixture.CloseChest();
		TestFalse(Label + TEXT(": the tray closes on the server's answer"), Fixture.Tray->IsVisible());
		Fixture.Settle();
		TestEqual(Label + TEXT(": the Inventory stays open"), Fixture.Inventory->IsVisible(), bPlayerOpensFirst);
		TestEqual(Label + TEXT(": docking closed it only when it had opened it"), Fixture.HostCloses, bPlayerOpensFirst ? 0 : 1);
	}
	return true;
}

// ADR 0046 P3-18: the Vendor on the kit docks on the Inventory's left, flush and tops aligned, and the
// two frames share the seam (the Inventory's hairline is the one line). One Escape closes the Vendor
// through the client; when the snapshot says the session ended it collapses, and the Inventory
// docking opened closes with it in the next pre-tick, while one the player opened stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingVendorBesideInventoryTest,
	"Mattekar.UI.WindowManager.Docking.VendorBesideInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingVendorBesideInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	for (const bool bPlayerOpensFirst : {false, true})
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		const FString Label = bPlayerOpensFirst ? TEXT("the player's Inventory") : TEXT("docking's Inventory");
		if (bPlayerOpensFirst)
		{
			Fixture.Domain->ToggleInventory();
			Fixture.Settle();
		}
		Fixture.OpenVendor();
		Fixture.Settle();
		TestTrue(Label + TEXT(": the vendor's answer opens the Vendor and the Inventory"),
			Fixture.Vendor->IsVisible() && Fixture.Inventory->IsVisible());
		TestEqual(Label + TEXT(": docking opened the Inventory only when it was closed"), Fixture.HostOpens,
			bPlayerOpensFirst ? 0 : 1);
		TestTrue(Label + TEXT(": the Vendor above it"), Fixture.StackIds() == TArray<FName>({GInventory, GVendor}));
		const FAcUiDockReport Report = Fixture.Dock(GVendor);
		TestTrue(Label + TEXT(": docked on the Inventory's left"), Report.bDocked &&
			Report.Edge == EAcUiDockEdge::Left && Report.Host == GInventory);
		const FBox2D Host = Fixture.InventoryRect();
		const FBox2D Vendor = Fixture.VendorRect();
		TestTrue(FString::Printf(TEXT("%s: flush against its left edge, tops aligned: %s beside %s"), *Label,
			*Describe(Vendor), *Describe(Host)), FMath::IsNearlyEqual(Vendor.Max.X, Host.Min.X, 0.01) &&
			FMath::IsNearlyEqual(Vendor.Min.Y, Host.Min.Y, 0.01));
		const UAcUiWindowFrame* VendorFrame = Fixture.Vendor->GetWindowFrame();
		const UAcUiWindowFrame* HostFrame = Fixture.Inventory->GetWindowFrame();
		TestTrue(Label + TEXT(": the frames share the seam, the Vendor's right and the Inventory's left"),
			VendorFrame != nullptr && HostFrame != nullptr && VendorFrame->GetDockedEdges().Num() == 1 &&
			VendorFrame->GetDockedEdges()[0].Side == EAcUiFrameSide::Right && !VendorFrame->DrawsSeamLine() &&
			HostFrame->GetDockedEdges().Num() == 1 && HostFrame->GetDockedEdges()[0].Side == EAcUiFrameSide::Left &&
			HostFrame->DrawsSeamLine());

		TestEqual(Label + TEXT(": one Escape closes the Vendor"), Fixture.PressEscape(), FString(TEXT("Vendor (close)")));
		TestTrue(Label + TEXT(": through the client"), Fixture.Sent.ContainsByPredicate(
			[](const FAcInventoryOperationRequest& Request) { return Request.Action == AC_INVENTORY_ACTION_VENDOR_CLOSE; }));
		Fixture.EndVendorSession();
		TestFalse(Label + TEXT(": the Vendor closes when the session ends"), Fixture.Vendor->IsVisible());
		Fixture.Settle();
		TestEqual(Label + TEXT(": the Inventory stays open"), Fixture.Inventory->IsVisible(), bPlayerOpensFirst);
		TestEqual(Label + TEXT(": docking closed it only when it had opened it"), Fixture.HostCloses,
			bPlayerOpensFirst ? 0 : 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingVendorFitsSmallViewportTest,
	"Mattekar.UI.WindowManager.Docking.VendorFitsSmallViewport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingVendorFitsSmallViewportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	// Layout units for the 1024x768 viewport at 150% UI Scale from #6847.
	const FVector2D Viewport(960.8, 720.6);
	Fixture.Settle(Viewport);
	Fixture.OpenVendor();
	Fixture.Settle(Viewport);
	TestTrue(TEXT("Vendor opens without room to dock beside Inventory"),
		Fixture.Vendor->IsVisible() && !Fixture.Dock(GVendor).bDocked);
	const FBox2D Vendor = Fixture.VendorRect(Viewport);
	TestTrue(FString::Printf(TEXT("the whole undocked frame fits the viewport: %s"), *Describe(Vendor)),
		Vendor.GetSize().Equals(Fixture.Vendor->GetDockOwnSize(), 0.01) && Vendor.GetSize().X > 0.0 &&
		Vendor.Min.X >= -0.01 && Vendor.Min.Y >= -0.01 &&
		Vendor.Max.X <= Viewport.X + 0.01 && Vendor.Max.Y <= Viewport.Y + 0.01);
	return true;
}

// #6481: in Original View the contextual windows are retail's pages and the Inventory is the player's: a vendor or
// a container opening and ending leaves it as the player had it, open or closed. One docking opened in Remastered
// becomes the player's on the way in, and stays when its guest ends there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingOriginalViewKeepsInventoryTest,
	"Mattekar.UI.WindowManager.Docking.OriginalViewKeepsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingOriginalViewKeepsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	for (const bool bChest : {false, true})
	{
		for (const bool bPlayerOpensFirst : {false, true})
		{
			FDockFixture Fixture;
			if (!Fixture.Open(*this))
			{
				return false;
			}
			const FString Label = FString(bChest ? TEXT("a chest") : TEXT("a vendor")) +
				(bPlayerOpensFirst ? TEXT(", Inventory open") : TEXT(", Inventory closed"));
			Fixture.WindowManager->SetOriginalViewPresentedForTesting(true);
			if (bPlayerOpensFirst)
			{
				Fixture.Domain->ToggleInventory();
				Fixture.Settle();
			}
			bChest ? Fixture.OpenChest() : Fixture.OpenVendor();
			Fixture.Settle();
			TestEqual(Label + TEXT(": opening leaves the Inventory as it was"), Fixture.Inventory->IsVisible(),
				bPlayerOpensFirst);
			TestEqual(Label + TEXT(": docking opened nothing"), Fixture.HostOpens, 0);
			bChest ? Fixture.CloseChest() : Fixture.EndVendorSession();
			Fixture.Settle();
			TestEqual(Label + TEXT(": its end leaves the Inventory as it was"), Fixture.Inventory->IsVisible(),
				bPlayerOpensFirst);
			TestEqual(Label + TEXT(": docking closed nothing"), Fixture.HostCloses, 0);
		}
	}

	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenVendor();
	Fixture.Settle();
	TestEqual(TEXT("Remastered: the vendor opens the Inventory"), Fixture.HostOpens, 1);
	Fixture.WindowManager->SetOriginalViewPresentedForTesting(true);
	Fixture.EndVendorSession();
	Fixture.Settle();
	TestTrue(TEXT("Original View: the vendor ending leaves the Inventory open"), Fixture.Inventory->IsVisible());
	TestEqual(TEXT("docking closed nothing"), Fixture.HostCloses, 0);
	Fixture.WindowManager->SetOriginalViewPresentedForTesting(false);
	Fixture.OpenVendor(4);
	Fixture.EndVendorSession(4);
	Fixture.Settle();
	TestTrue(TEXT("back in Remastered it is the player's, kept past the next vendor"), Fixture.Inventory->IsVisible());
	return true;
}

// The player's close of the Inventory leaves the tray open where it is, undocked; the Inventory
// reopening docks it again, and it is then the player's (the tray leaving keeps it open).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingHostClosedByPlayerLeavesGuestTest,
	"Mattekar.UI.WindowManager.Docking.HostClosedByPlayerLeavesGuest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingHostClosedByPlayerLeavesGuestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	for (const bool bCloseControl : {false, true})
	{
		FDockFixture Fixture;
		if (!Fixture.Open(*this))
		{
			return false;
		}
		const FString Label = bCloseControl ? TEXT("close control") : TEXT("Inventory key");
		Fixture.OpenChest();
		Fixture.Settle();
		if (bCloseControl)
		{
			Fixture.Inventory->GetWindowFrame()->GetCloseButton()->OnClicked.Broadcast();
		}
		else
		{
			Fixture.Domain->ToggleInventory();
		}
		Fixture.Settle();
		TestFalse(Label + TEXT(": the Inventory closes"), Fixture.Inventory->IsVisible());
		TestTrue(Label + TEXT(": the tray stays open"), Fixture.Tray->IsVisible());
		const FAcUiDockReport Held = Fixture.Dock(GTray);
		TestTrue(Label + TEXT(": undocked, because the host closed"), !Held.bDocked && Held.UndockReason == EAcUiUndockReason::HostClosed);
		// Its top-left kept, at its own 760x131 again.
		const FBox2D TrayLeft(GTrayDocked.Min, GTrayDocked.Min + FVector2D(760.0, 131.0));
		TestTrue(FString::Printf(TEXT("%s: where it was, %s"), *Label, *Describe(Fixture.TrayRect())), RectEquals(Fixture.TrayRect(), TrayLeft));
		TestTrue(Label + TEXT(": its frame has no seam"), Fixture.Tray->GetWindowFrame()->GetDockedEdges().IsEmpty());
		Fixture.Domain->ToggleInventory();
		Fixture.Settle();
		TestTrue(Label + TEXT(": the Inventory reopens"), Fixture.Inventory->IsVisible());
		TestTrue(Label + TEXT(": the tray docks again"), Fixture.Dock(GTray).bDocked);
		TestTrue(FString::Printf(TEXT("%s: the pair where it was, %s"), *Label, *Describe(Fixture.InventoryRect())),
			RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));
		TestFalse(Label + TEXT(": the player's Inventory now"), Fixture.Dock(GInventory).bOpenedByDocking);
		Fixture.CloseChest();
		Fixture.Settle();
		TestTrue(Label + TEXT(": the tray leaving keeps it open"), Fixture.Inventory->IsVisible());
		TestTrue(FString::Printf(TEXT("%s: where docking left it, %s"), *Label, *Describe(Fixture.InventoryRect())),
			RectEquals(Fixture.InventoryRect(), GHostLeft));
		// A new chest docks around the same home: the pair does not creep.
		Fixture.OpenChest();
		Fixture.Settle();
		TestTrue(Label + TEXT(": the next chest docks in the same place"),
			RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));
	}
	return true;
}

// Two guests, one per edge: the tray below and Crafting on the left, each at its size; the Inventory
// stays until both leave.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingTwoGuestsTest,
	"Mattekar.UI.WindowManager.Docking.TwoGuests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingTwoGuestsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenChest();
	Fixture.Settle();
	Fixture.Crafting->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Fixture.Settle();
	TestTrue(TEXT("the stack is the Inventory, the tray, then Crafting"),
		Fixture.StackIds() == TArray<FName>({GInventory, GTray, GCrafting}));
	const FAcUiDockReport Tray = Fixture.Dock(GTray);
	const FAcUiDockReport Crafting = Fixture.Dock(GCrafting);
	// The zone ends above the stacked combat cluster (ADR 0046 P4-1): the Inventory shrinks to 664 for the tray.
	TestTrue(TEXT("the tray docks below, at its minimum height"), Tray.bDocked && Tray.Edge == EAcUiDockEdge::Below &&
		Tray.Rung == EAcUiDockRung::HostShrunk && Fixture.TrayRect().GetSize().Equals(FVector2D(760.0, 120.0), 0.01));
	TestTrue(TEXT("Crafting docks on the left at its size"), Crafting.bDocked && Crafting.Edge == EAcUiDockEdge::Left &&
		Crafting.Rung == EAcUiDockRung::Defaults && Fixture.CraftingRect().GetSize().Equals(FVector2D(520.0, 560.0), 0.01));
	const FBox2D Host = Fixture.InventoryRect();
	TestTrue(TEXT("Crafting against the Inventory's left edge, tops aligned"),
		FMath::IsNearlyEqual(Fixture.CraftingRect().Max.X, Host.Min.X, 0.01) &&
		FMath::IsNearlyEqual(Fixture.CraftingRect().Min.Y, Host.Min.Y, 0.01));
	Fixture.CloseChest();
	Fixture.Settle();
	TestTrue(TEXT("the tray leaving keeps the Inventory for Crafting"), Fixture.Inventory->IsVisible() && Fixture.Dock(GCrafting).bDocked &&
		Fixture.Dock(GCrafting).Edge == EAcUiDockEdge::Left);
	FAcUiControlOutcome Outcome;
	Fixture.WindowManager->RunWindowHook(GCrafting, EAcUiControlDecision::CallClose, INDEX_NONE, Outcome);
	Fixture.Settle();
	TestFalse(TEXT("Crafting leaving closes it"), Fixture.Inventory->IsVisible());
	TestEqual(TEXT("once"), Fixture.HostCloses, 1);
	return true;
}

// ADR 0046 P3: a contextual window counts as placed by the player only when saved as dragged away from
// the Inventory (`detached`). A saved place without it -- every entry written before docking -- does
// not keep the loot tray from docking, and docking leaves that entry in the file as it is (where the
// tray cannot dock, it opens at that place). A detached tray opens where the player put it, undocked
// (player_placed), and the Inventory still opens for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingPlayerPlacedKeptTest,
	"Mattekar.UI.WindowManager.Docking.PlayerPlacedKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingPlayerPlacedKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	// The player saved the tray at the bottom-left before docking existed: an anchor, no `detached`.
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D TraySize(760.0, 190.0);
	const FVector2D TrayAnchor = (FVector2D(100.0, 800.0) + TraySize * 0.5) / GView;
	Profiles.SetPanelPlacement(GTray, TrayAnchor, &TraySize, 0.0);
	Profiles.Flush();
	const FString Written = Fixture.ReadProfileFiles();
	TestTrue(TEXT("the profile file holds the tray's saved place"), Written.Contains(TEXT("ExternalContainer")));
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	Fixture.Settle();
	TestTrue(TEXT("a saved place without detached docks"), Fixture.Dock(GTray).bDocked);
	TestTrue(FString::Printf(TEXT("the pair where docking puts it, %s"), *Describe(Fixture.TrayRect())),
		RectEquals(Fixture.InventoryRect(), GHostDocked) && RectEquals(Fixture.TrayRect(), GTrayDocked));
	// No room at UI Scale 1.5 on 1080p: the tray opens at the profile's place, not its authored one.
	const FVector2D Small(1280.0, 720.0);
	Fixture.Settle(Small);
	FVector2D Anchor;
	TestTrue(TEXT("with no room it opens where the profile places it"), Fixture.Dock(GTray).UndockReason ==
		EAcUiUndockReason::NoRoom && !Fixture.Tray->IsDockPlaced() && Fixture.Tray->GetSavedLayoutAnchor(Anchor) &&
		Anchor.Equals(TrayAnchor, 0.0001));
	// #9506: the pad's mark goes into the Inventory the tray lies over.
	const TArray<FName> TrayOver = {GInventory, GTray};
	const TArray<FName> InventoryOver = {GTray, GInventory};
	Fixture.WindowManager->Activate(GInventory);
	Fixture.Settle(Small);
	TestEqual(TEXT("a press on the Inventory leaves the tray over it"), Fixture.StackIds(), TrayOver);
	Fixture.WindowManager->BringForward(GInventory);
	Fixture.Settle(Small);
	TestEqual(TEXT("brought forward it is over the tray"), Fixture.StackIds(), InventoryOver);
	TArray<FAcUiEscapeWindow> Closes;
	Fixture.WindowManager->DescribeEscapeWindows(Closes);
	TestTrue(TEXT("which still closes first"), Closes.Num() == 2 && Closes.Last().Id == GTray);
	Fixture.WindowManager->BringForward(GTray);
	Fixture.Settle(Small);
	TestEqual(TEXT("and the tray back over it"), Fixture.StackIds(), TrayOver);
	Fixture.WindowManager->BringForward(GInventory);
	Fixture.Settle();
	TestTrue(TEXT("and docks again when there is room"), Fixture.Dock(GTray).bDocked);
	Fixture.Settle();
	TestEqual(TEXT("beside it, in the order of any docked pair"), Fixture.StackIds(), TrayOver);
	const FAcLayoutEntry* Legacy = Profiles.Find(GTray);
	TestTrue(TEXT("docking left the entry as it was"), Legacy != nullptr && Legacy->bHasAnchor &&
		Legacy->Anchor.Equals(TrayAnchor, 0.0001) && !Legacy->bHasDetached && !Profiles.HasPendingWrite());
	Profiles.Flush();
	TestEqual(TEXT("and the file is untouched"), Fixture.ReadProfileFiles(), Written);

	// Dragged away from the Inventory (saved with `detached`): it opens where the player put it.
	Fixture.CloseChest();
	Fixture.Settle();
	Profiles.SetPanelPlacement(GTray, TrayAnchor, &TraySize, 0.0, true);
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.OpenChest();
	Fixture.Settle();
	const FAcUiDockReport Placed = Fixture.Dock(GTray);
	TestTrue(TEXT("the Inventory still opens for the tray"), Fixture.Inventory->IsVisible() && Fixture.HostOpens == 2);
	TestTrue(TEXT("but a detached tray stays where the player put it, undocked"), !Placed.bDocked &&
		Placed.UndockReason == EAcUiUndockReason::PlayerPlaced);
	TestTrue(FString::Printf(TEXT("at %s"), *Describe(Fixture.TrayRect())),
		RectEquals(Fixture.TrayRect(), FBox2D(FVector2D(100.0, 800.0), FVector2D(860.0, 990.0)), 0.05));
	TestFalse(TEXT("and it is not grouped with the Inventory"), Fixture.Dock(GInventory).bHost);
	return true;
}

// The player's drag of the docked Inventory makes it theirs: from then on docking never moves or
// resizes it, and the tray docks against wherever it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingDraggedHostKeptTest,
	"Mattekar.UI.WindowManager.Docking.DraggedHostKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingDraggedHostKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drag is skipped"));
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	// Tooling's scope: the drag moves the window this session and writes no profile.
	const FAcUiToolingLayoutScope Tooling;
	Fixture.OpenChest();
	Fixture.Settle();
	PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, 1080));
	FVector2D Title;
	if (!TestTrue(TEXT("the docked Inventory has a title bar to drag"),
		Fixture.Inventory->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	const auto Pointer = [](const FVector2D& Position, bool bDown, bool bMove)
	{
		TSet<FKey> Pressed;
		if (bDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, 0, Position, Position, Pressed, bMove ? EKeys::Invalid : EKeys::LeftMouseButton,
			0.0f, FModifierKeysState());
	};
	// Right, to where only the left edge has room for the tray (a placed host is never shrunk for it).
	const FVector2D Delta(150.0, 0.0);
	const FGeometry& Geometry = Fixture.Inventory->GetCachedGeometry();
	Fixture.Inventory->NativeOnPreviewMouseButtonDown(Geometry, Pointer(Title, true, false));
	Fixture.Inventory->NativeOnMouseMove(Geometry, Pointer(Title + Delta, true, true));
	Fixture.Inventory->NativeOnMouseButtonUp(Geometry, Pointer(Title + Delta, false, false));
	Fixture.Settle();
	// At its own size again with its top-left where it was dropped (its title under the pointer): the drag ends
	// its docked placement, and with it this session's shrink to 634, so it grows down from there (#2207).
	const FVector2D TopLeft = GHostDocked.Min + Delta;
	const FBox2D Expected(TopLeft, TopLeft + FVector2D(484.0, 680.0));
	TestTrue(FString::Printf(TEXT("the Inventory is where the player dropped it, %s"), *Describe(Fixture.InventoryRect())),
		RectEquals(Fixture.InventoryRect(), Expected, 0.05));
	TestEqual(TEXT("it is the player's now"), static_cast<int32>(Fixture.Inventory->GetPlacementOrigin()),
		static_cast<int32>(EAcHudPlacementOrigin::Player));
	const FAcUiDockReport Tray = Fixture.Dock(GTray);
	TestTrue(TEXT("the tray still docks against it"), Tray.bDocked);
	TestTrue(TEXT("flush"), Tray.Edge == EAcUiDockEdge::Below
		? FMath::IsNearlyEqual(Fixture.TrayRect().Min.Y, Expected.Max.Y, 0.05) &&
			FMath::IsNearlyEqual(Fixture.TrayRect().Max.X, Expected.Max.X, 0.05)
		: FMath::IsNearlyEqual(Fixture.TrayRect().Max.X, Expected.Min.X, 0.05));
	// An unsaved Inventory shrinks for the tray (at 1080p, to 634); the player's keeps its size.
	const FVector2D Scaled(1536.0, 864.0);
	Fixture.Settle(Scaled);
	TestTrue(FString::Printf(TEXT("at 1536x864 it keeps its size, %s"), *Describe(Fixture.InventoryRect(Scaled))),
		Fixture.InventoryRect(Scaled).GetSize().Equals(FVector2D(484.0, 680.0), 0.05));
	TestNotEqual(TEXT("and no rung shrinks it"), static_cast<int32>(Fixture.Dock(GTray).Rung), static_cast<int32>(EAcUiDockRung::HostShrunk));
	return true;
}

// ac_ui state reports docking by the names the gallery and the docs use: a docked guest's host, edge
// and rung, an undocked guest's reason, and the host's guests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingStateJsonTest,
	"Mattekar.UI.WindowManager.Docking.StateJson",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingStateJsonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	FAcUiPanelState Guest;
	Guest.Id = GTray;
	Guest.bDocked = true;
	Guest.DockHost = GInventory;
	Guest.DockEdge = EAcUiDockEdge::Below;
	Guest.DockRung = EAcUiDockRung::HostShrunk;
	const TSharedRef<FJsonObject> GuestJson = AcUiPanels::PanelStateToJson(Guest);
	TestTrue(TEXT("a docked guest"), GuestJson->GetBoolField(TEXT("docked")) &&
		GuestJson->GetStringField(TEXT("dock_host")) == TEXT("Inventory") &&
		GuestJson->GetStringField(TEXT("dock_edge")) == TEXT("below") &&
		GuestJson->GetStringField(TEXT("dock_rung")) == TEXT("host_shrunk") &&
		GuestJson->HasTypedField<EJson::Null>(TEXT("undock_reason")));
	Guest.bDocked = false;
	Guest.DockEdge = EAcUiDockEdge::None;
	Guest.DockRung = EAcUiDockRung::None;
	for (const TPair<EAcUiUndockReason, const TCHAR*> Reason : {TPair<EAcUiUndockReason, const TCHAR*>(EAcUiUndockReason::NoRoom,
		TEXT("no_room")), TPair<EAcUiUndockReason, const TCHAR*>(EAcUiUndockReason::EdgeHeld, TEXT("edge_held")),
		TPair<EAcUiUndockReason, const TCHAR*>(EAcUiUndockReason::HostClosed, TEXT("host_closed")),
		TPair<EAcUiUndockReason, const TCHAR*>(EAcUiUndockReason::PlayerPlaced, TEXT("player_placed"))})
	{
		Guest.UndockReason = Reason.Key;
		const TSharedRef<FJsonObject> Json = AcUiPanels::PanelStateToJson(Guest);
		TestTrue(FString::Printf(TEXT("undocked: %s"), Reason.Value), !Json->GetBoolField(TEXT("docked")) &&
			Json->GetStringField(TEXT("undock_reason")) == Reason.Value && Json->HasTypedField<EJson::Null>(TEXT("dock_edge")));
	}
	FAcUiPanelState Host;
	Host.Id = GInventory;
	Host.DockGuests = {GTray, GCrafting};
	Host.bOpenedByDocking = true;
	Host.DockTarget = EAcUiDockEdge::Below;
	const TSharedRef<FJsonObject> HostJson = AcUiPanels::PanelStateToJson(Host);
	const TArray<TSharedPtr<FJsonValue>>& Guests = HostJson->GetArrayField(TEXT("dock_guests"));
	TestTrue(TEXT("the host's guests and opener"), HostJson->GetBoolField(TEXT("opened_by_docking")) && Guests.Num() == 2 &&
		Guests[0]->AsString() == TEXT("ExternalContainer") && HostJson->HasTypedField<EJson::Null>(TEXT("dock_host")));
	TestTrue(TEXT("and the edge a dragged guest would re-dock to"), HostJson->GetStringField(TEXT("dock_target")) == TEXT("below") &&
		GuestJson->HasTypedField<EJson::Null>(TEXT("dock_target")));
	return true;
}

// #1856: a guest with no room beside a saved Inventory (the Vendor at UI Scale 1.25) opens where it would,
// and may overlap the Inventory, but never over the start of its title bar: it goes a cascade step below the
// Inventory's top (or, with no room below, a step right of the title bar's left end). A session place: the
// profile is not written, and the Inventory is not moved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingUndockedGuestClearsHostTitleBarTest,
	"Mattekar.UI.WindowManager.Docking.UndockedGuestClearsHostTitleBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingUndockedGuestClearsHostTitleBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	// The rule alone, with #1856's numbers: canvas 1541x864, the Inventory saved at (0.5228, 0.3751) at
	// 533.79x604.37, the Vendor's then-authored place (0.18, 0.08) at 840x620.
	const FVector2D Canvas(1541.0, 864.0);
	const FVector2D HostSize(533.79, 604.37);
	const FVector2D HostMin = FVector2D(0.5228, 0.3751) * Canvas - HostSize * 0.5;
	const FBox2D Host(HostMin, HostMin + HostSize);
	const FVector2D VendorMin = FVector2D(0.18, 0.08) * Canvas;
	const FBox2D Vendor(VendorMin, VendorMin + FVector2D(840.0, 620.0));
	FVector2D TopLeft;
	TestTrue(TEXT("#1856: the Vendor's top reaches into the Inventory's title bar, so it moves"),
		UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(Canvas, Host, Vendor, TopLeft));
	TestTrue(FString::Printf(TEXT("a step below the Inventory's top, where it was across (%.1f, %.1f)"), TopLeft.X, TopLeft.Y),
		FMath::IsNearlyEqual(TopLeft.Y, Host.Min.Y + 48.0, 0.01) && FMath::IsNearlyEqual(TopLeft.X, Vendor.Min.X, 0.01));
	const FBox2D Low(FVector2D(Host.Min.X, 300.0), FVector2D(Host.Max.X, 900.0));
	TestTrue(TEXT("with no room below, a step right of the title bar's left end"),
		UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(Canvas, Low, FBox2D(FVector2D(200.0, 250.0), FVector2D(1040.0, 870.0)),
			TopLeft) && FMath::IsNearlyEqual(TopLeft.X, Low.Min.X + 48.0, 0.01) && FMath::IsNearlyEqual(TopLeft.Y, 250.0, 0.01));
	TestFalse(TEXT("a guest below the title bar stays"), UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(Canvas, Host,
		FBox2D(Vendor.Min + FVector2D(0.0, 100.0), Vendor.Max + FVector2D(0.0, 100.0)), TopLeft));
	TestFalse(TEXT("and so does one right of the title bar's left end"), UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(
		Canvas, Host, FBox2D(FVector2D(Host.Min.X + 60.0, 0.0), FVector2D(Host.Min.X + 900.0, 620.0)), TopLeft));
	TestFalse(TEXT("where neither fits, the overlap is accepted"), UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(
		Canvas, Host, FBox2D(FVector2D(0.0, 0.0), Canvas), TopLeft));

	// Live: the Inventory saved high enough that the Vendor's authored place covers its title bar.
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.WindowManager->GetLayoutProfiles();
	const FVector2D SavedAnchor((Host.Min.X + HostSize.X * 0.5) / Canvas.X, (40.0 + HostSize.Y * 0.5) / Canvas.Y);
	Profiles.SetPanelPlacement(GInventory, SavedAnchor, &HostSize, 0.0);
	Profiles.Flush();
	const FString Written = Fixture.ReadProfileFiles();
	Fixture.WindowManager->PushLayoutProfile();
	Fixture.Domain->ToggleInventory();
	Fixture.Settle(Canvas);
	Fixture.OpenVendor();
	Fixture.Settle(Canvas);
	const FAcUiDockReport Report = Fixture.Dock(GVendor);
	TestTrue(TEXT("no room beside the saved Inventory: undocked"), !Report.bDocked && Report.UndockReason == EAcUiUndockReason::NoRoom);
	// The live Vendor has its own authored anchor. Check that docking preserves the X it would open at.
	FBox2D VendorUndocked(ForceInit);
	if (!TestTrue(TEXT("the Vendor has an undocked placement"), Fixture.Vendor->ComputeUndockedRect(Canvas, VendorUndocked)))
	{
		return false;
	}
	const FBox2D InventoryNow = Fixture.InventoryRect(Canvas);
	const FBox2D VendorNow = Fixture.VendorRect(Canvas);
	TestTrue(FString::Printf(TEXT("the Inventory stays where it was saved, %s"), *Describe(InventoryNow)),
		FMath::IsNearlyEqual(InventoryNow.Min.Y, 40.0, 0.05));
	TestTrue(FString::Printf(TEXT("the Vendor opens a step below its top, %s"), *Describe(VendorNow)),
		FMath::IsNearlyEqual(VendorNow.Min.Y, InventoryNow.Min.Y + 48.0, 0.05) &&
		FMath::IsNearlyEqual(VendorNow.Min.X, VendorUndocked.Min.X, 0.05));
	TestFalse(TEXT("docking placed it for the session only: nothing to write"), Profiles.HasPendingWrite());
	Profiles.Flush();
	TestEqual(TEXT("and the file is untouched"), Fixture.ReadProfileFiles(), Written);
	return true;
}

// #8710: docking respects the host's live effective resize minimum (Equipment open, text scale, icon size)
// rather than only the static registry minimum (300 for collapsed Equipment), so shrinking the Inventory for
// a docked tray at a compact viewport never leaves less than one grid row visible.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingHostShrinkRespectsEffectiveMinimumTest,
	"Mattekar.UI.WindowManager.Docking.HostShrinkRespectsEffectiveMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingHostShrinkRespectsEffectiveMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	// Pure MakeDockInputs + solver contract: an effective host minimum above 480 stops HostShrunk from
	// shrinking below it when room below the host is too tight.
	{
		FAcUiDockGroupFacts Facts;
		Facts.HostId = GInventory;
		Facts.HostSize = FVector2D(484.0, 680.0);
		Facts.HostMinSize = FVector2D(400.0, 520.0);
		Facts.Guests.Emplace(GTray, FVector2D(760.0, 131.0));
		// At 1920x910 the window zone is 614 tall (24..638), leaving 614 - 120 = 494 for the host:
		// above the 480 static floor, but below the 520 effective minimum, so the tray moves left.
		const FVector2D TightView(1920.0, 910.0);
		const FAcUiDockInputs Inputs = UAcUiWindowManager::MakeDockInputs(Facts, TightView);
		TestTrue(TEXT("MakeDockInputs carries the effective host minimum"),
			FMath::IsNearlyEqual(Inputs.HostMinSize.Y, 520.0, 0.01));
		const FAcUiDockedLayout Layout = UAcUiWindowManager::ComputeDockedLayout(Inputs);
		TestTrue(FString::Printf(TEXT("host does not shrink below 520 (got %.1f)"), Layout.HostRect.GetSize().Y),
			Layout.HostRect.GetSize().Y >= 520.0 - 0.05);
		TestTrue(TEXT("tray falls back to the left edge instead of crushing the host"),
			Layout.Guests.Num() == 1 && Layout.Guests[0].IsDocked() && Layout.Guests[0].Edge == EAcUiDockEdge::Left);
	}

	if (!FApp::CanEverRender())
	{
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	AcUiPresentation::SetTextScaleOverride(1.5f);
	FAcInventoryWidgetTestAccess::ChooseIconSize(*Fixture.Inventory, 2);
	Fixture.OpenChest();
	Fixture.Settle();
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		Fixture.Paint();
		Fixture.Settle();
	}
	const double EffectiveMin = Fixture.Inventory->GetEffectiveResizeMinimumSize().Y;
	TestTrue(FString::Printf(TEXT("open Equipment at Text Scale 1.5 / 64px icons lifts effective minimum above 480 (%.1f)"),
		EffectiveMin), EffectiveMin > 480.0);
	// Choose a compact viewport where Room - 120 sits strictly below EffectiveMin (and above 480).
	const FBox2D RefZone = UAcUiWindowManager::GetDefaultWindowZone(GView);
	const double ChromeLoss = GView.Y - RefZone.GetSize().Y;
	const double TargetRoom = FMath::Max(482.0, EffectiveMin - 12.0) + 120.0;
	const FVector2D CompactView(1920.0, FMath::CeilToDouble(TargetRoom + ChromeLoss));
	Fixture.Settle(CompactView);
	PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, static_cast<int32>(CompactView.Y)));
	Fixture.Settle(CompactView);
	PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, static_cast<int32>(CompactView.Y)));
	const FBox2D HostRect = Fixture.InventoryRect(CompactView);
	TestTrue(FString::Printf(TEXT("docked Inventory keeps at least its effective minimum (%.1f >= %.1f)"),
		HostRect.GetSize().Y, EffectiveMin), HostRect.GetSize().Y >= EffectiveMin - 0.5);
	TestTrue(FString::Printf(TEXT("and keeps at least one grid row visible (%d)"),
		FAcInventoryWidgetTestAccess::VisibleGridRows(*Fixture.Inventory)),
		FAcInventoryWidgetTestAccess::VisibleGridRows(*Fixture.Inventory) >= 1);

	// Docked bootstrap: with room for the 396px fallback + 131px tray (540px zone) but NOT for the expanded
	// chrome (> 396px), re-expanding Equipment from a player-sized 300px collapsed height must advance past
	// the 396px fallback until ItemScroll is measurable, then settle at >= the real effective minimum.
	const FVector2D FallbackRoomView(1920.0, FMath::CeilToDouble(540.0 + ChromeLoss));
	Fixture.Inventory->SetEquipmentOpenForTooling(false);
	FAcLayoutEntry CollapsedSize;
	CollapsedSize.bHasSize = true;
	CollapsedSize.Size = FVector2D(484.0, 300.0);
	Fixture.Inventory->ApplyLayoutEntry(&CollapsedSize);
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		Fixture.Settle(FallbackRoomView);
		PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, static_cast<int32>(FallbackRoomView.Y)));
	}
	Fixture.Inventory->SetEquipmentOpenForTooling(TOptional<bool>());
	for (int32 Pass = 0; Pass < 8; ++Pass)
	{
		Fixture.Settle(FallbackRoomView);
		PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, static_cast<int32>(FallbackRoomView.Y)));
	}
	const double DockedExpandedMin = Fixture.Inventory->GetEffectiveResizeMinimumSize().Y;
	const FBox2D DockedExpandedRect = Fixture.InventoryRect(FallbackRoomView);
	TestTrue(FString::Printf(TEXT("docked bootstrap measures real overhead past 396px (min %.1f > 450)"),
		DockedExpandedMin), DockedExpandedMin > 450.0);
	TestTrue(FString::Printf(TEXT("docked re-expanded Inventory reaches effective min (%.1f >= %.1f, rows %d)"),
		DockedExpandedRect.GetSize().Y, DockedExpandedMin,
		FAcInventoryWidgetTestAccess::VisibleGridRows(*Fixture.Inventory)),
		DockedExpandedRect.GetSize().Y >= DockedExpandedMin - 0.5 &&
		FAcInventoryWidgetTestAccess::VisibleGridRows(*Fixture.Inventory) >= 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
