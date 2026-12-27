#include "AcExternalContainerWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"

#include "Components/ScrollBoxSlot.h"

// ADR 0046 P3-15 the loot window on the kit: Escape stops Loot All and then closes (a close while a
// Take is in flight waits for it), a close still waiting for the server keeps Escape, an owned item goes
// into any container but a hook (P3-20e: by a drop, or the item menu; a hook takes one), retail's fullness bar counts the items held directly,
// the slots reflow with the window's width, and nothing is cut off at the registry minimum. The
// window is presented on a game viewport overlay the test owns with a domain that has no bridge:
// the test fills its model as snapshots would, and its requests go to a list instead of the mailbox.

// Loot All running: the first Escape stops it (the Take in flight finishes, no other is sent) and the
// window stays; the second closes it, and because that Take is still in flight the close waits for it
// and then goes by itself. Between Takes, Escape stops at once and the next Escape closes at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerEscapeStopsLootAllTest,
	"Mattekar.UI.ExternalContainer.EscapeStopsLootAllThenCloses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerEscapeStopsLootAllTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	UAcUiButton* LootAll = Window.Find<UAcUiButton>(TEXT("ContainerLootAll"));
	if (!TestNotNull(TEXT("the title row holds Loot all"), LootAll))
	{
		return false;
	}
	TestTrue(TEXT("the window shows"), Window.Container->IsEffectivelyShown());
	LootAll->OnClicked.Broadcast();
	TestEqual(TEXT("Loot all sends one Take"), Window.Sent.Num(), 1);
	TestTrue(TEXT("a Take to the preferred pack"), Window.Sent.Num() == 1 && Window.Sent[0].Action == AC_INVENTORY_ACTION_TAKE_PREFERRED);
	TestEqual(TEXT("running"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Running);
	TestEqual(TEXT("the button reads Stop"), LootAll->GetLabel().ToString(), FString(TEXT("Stop")));
	TestEqual(TEXT("the footer names the item in hand and counts"), Window.Footer(), FString(TEXT("Taking Gold Coin: 1 of 3")));

	TestEqual(TEXT("the first Escape is the window's own"), Window.PressEscape(), FString(TEXT("ExternalContainer (dismiss)")));
	TestEqual(TEXT("Loot All stops after the Take in flight"), Window.Domain->GetLootAllStatus().State,
		EAcInventoryLootAllState::Cancelling);
	TestEqual(TEXT("and says so"), Window.Footer(), FString(TEXT("Stopping after this item...")));
	TestFalse(TEXT("Stop is done with"), LootAll->GetIsEnabled());
	TestTrue(TEXT("the window stays"), Window.Container->IsEffectivelyShown());

	TestEqual(TEXT("the second Escape closes"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	TestEqual(TEXT("but nothing more is sent while the Take is in flight"), Window.Sent.Num(), 1);
	TestTrue(TEXT("the close waits for it"), Window.Domain->IsExternalCloseDeferred());
	TestEqual(TEXT("and the footer says so"), Window.Footer(), FString(TEXT("Closing after this item...")));
	TestTrue(TEXT("the window is still there"), Window.Container->IsEffectivelyShown());
	TestEqual(TEXT("a third Escape stays with the window"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	TestEqual(TEXT("and sends nothing"), Window.Sent.Num(), 1);

	// The game confirms the Take and its snapshots arrive: the coin moved to the player.
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	PublishInventory(Window.Model(), 11, {MakeItem(CoinIid, TEXT("Gold Coin"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 0),
		MakeItem(CoinIid + 2, TEXT("Copper Coin"), RootIid, 1)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("Loot All stopped"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Cancelled);
	TestEqual(TEXT("having taken one item"), Window.Domain->GetLootAllStatus().CompletedItems, 1);
	TestEqual(TEXT("the close went by itself"), Window.Sent.Num(), 2);
	TestTrue(TEXT("no second Take: the close"), Window.Sent.Num() == 2 && Window.Sent[1].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
	TestFalse(TEXT("nothing waits any more"), Window.Domain->IsExternalCloseDeferred());
	if (Window.Sent.Num() == 2)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	PublishClosed(Window.Model(), 22);
	TestFalse(TEXT("the window follows the game's close"), Window.Container->IsEffectivelyShown());
	TestNotEqual(TEXT("and Escape moves on"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));

	// Between Takes (the first reconciled, the next not yet sent): Escape stops at once, and the
	// next Escape closes at once.
	Window.Sent.Reset();
	PublishInventory(Window.Model(), 12, {});
	PublishContainer(Window.Model(), 30, ThreeCoins());
	LootAll->OnClicked.Broadcast();
	if (!TestEqual(TEXT("a new Loot All sends its Take"), Window.Sent.Num(), 1))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 13, 31));
	PublishInventory(Window.Model(), 13, {MakeItem(CoinIid, TEXT("Gold Coin"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 31, {MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 0),
		MakeItem(CoinIid + 2, TEXT("Copper Coin"), RootIid, 1)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("between Takes"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Running);
	TestEqual(TEXT("the footer counts what is taken"), Window.Footer(), FString(TEXT("Looting: 1 of 3 taken")));
	TestEqual(TEXT("only the first was sent (the next waits its interval)"), Window.Sent.Num(), 1);
	TestEqual(TEXT("Escape stops it"), Window.PressEscape(), FString(TEXT("ExternalContainer (dismiss)")));
	TestEqual(TEXT("at once"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Cancelled);
	TestEqual(TEXT("and says what it did"), Window.Footer(), FString(TEXT("Stopped looting.")));
	TestEqual(TEXT("the next Escape closes"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	TestTrue(TEXT("at once"), Window.Sent.Num() == 2 && Window.Sent[1].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
	return true;
}

// A close still waiting for the server keeps a second Escape with the loot window rather than
// letting it reach the Inventory below; the window closes when the game answers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerClosePendingTest,
	"Mattekar.UI.ExternalContainer.EscapeWhileClosePendingStaysConsumed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerClosePendingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	TestEqual(TEXT("Escape closes the loot window"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	TestTrue(TEXT("by asking the game"), Window.Sent.Num() == 1 && Window.Sent[0].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
	TestEqual(TEXT("a second Escape before the answer stays with it"), Window.PressEscape(),
		FString(TEXT("ExternalContainer (close)")));
	TestEqual(TEXT("and sends nothing more"), Window.Sent.Num(), 1);
	TestTrue(TEXT("the Inventory is still open"), Window.Inventory->IsInventoryOpen());
	if (Window.Sent.Num() == 1)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	PublishClosed(Window.Model(), 21);
	TestFalse(TEXT("the loot window closed"), Window.Container->IsEffectivelyShown());
	TestEqual(TEXT("and Escape reaches the Inventory"), Window.PressEscape(), FString(TEXT("Inventory (close)")));
	return true;
}

// Loot All whose confirmed Take never gets its snapshots stops (so a close waiting on it is not
// stuck), and says the game didn't confirm it; the waiting close then goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerSnapshotDeadlineTest,
	"Mattekar.UI.ExternalContainer.OverdueSnapshotsReleaseTheClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerSnapshotDeadlineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	Window.Find<UAcUiButton>(TEXT("ContainerLootAll"))->OnClicked.Broadcast();
	if (!TestEqual(TEXT("one Take"), Window.Sent.Num(), 1))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	TestEqual(TEXT("the frame's close waits for the Take"), Window.PressEscape(), FString(TEXT("ExternalContainer (dismiss)")));
	TestEqual(TEXT("then closes"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("still waiting for the snapshots"), Window.Sent.Num(), 1);
	FAcInventoryDomainTestAccess::ExpireSnapshotWait(*Window.Domain);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("overdue: Loot All stops"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Failed);
	TestEqual(TEXT("unconfirmed"), Window.Domain->GetLootAllStatus().StopReason, EAcInventoryLootAllStop::Unconfirmed);
	TestTrue(TEXT("and the close goes"), Window.Sent.Num() == 2 && Window.Sent[1].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
	return true;
}

// A deferred close that cannot go yet (the inventory snapshot the Take left came incomplete) keeps
// waiting rather than lapsing, and goes with the next complete snapshot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerDeferredCloseRetriesTest,
	"Mattekar.UI.ExternalContainer.DeferredCloseWaitsForCompleteSnapshots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerDeferredCloseRetriesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	Window.Find<UAcUiButton>(TEXT("ContainerLootAll"))->OnClicked.Broadcast();
	if (!TestEqual(TEXT("one Take"), Window.Sent.Num(), 1))
	{
		return false;
	}
	Window.PressEscape();
	TestEqual(TEXT("the close waits for the Take"), Window.PressEscape(), FString(TEXT("ExternalContainer (close)")));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	PublishInventory(Window.Model(), 11, {MakeItem(CoinIid, TEXT("Gold Coin"), PlayerIid, 0)}, false);
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 0),
		MakeItem(CoinIid + 2, TEXT("Copper Coin"), RootIid, 1)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("Loot All stopped"), Window.Domain->GetLootAllStatus().State, EAcInventoryLootAllState::Cancelled);
	TestEqual(TEXT("the close cannot go on an incomplete inventory"), Window.Sent.Num(), 1);
	TestTrue(TEXT("and still waits"), Window.Domain->IsExternalCloseDeferred());
	PublishInventory(Window.Model(), 12, {MakeItem(CoinIid, TEXT("Gold Coin"), PlayerIid, 0)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("the next complete snapshot sends it"),
		Window.Sent.Num() == 2 && Window.Sent[1].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
	TestFalse(TEXT("and nothing waits any more"), Window.Domain->IsExternalCloseDeferred());
	return true;
}

// P3-20e: Store and Place left the title row. The Inventory item menu's "Store in Container" puts an owned
// item into any open container that is not a hook (a chest here), at the root's first free place, and a
// hook's "Place on Hook" puts one there; a refusal is said in the loot window's footer. A bare hook shows its
// one place as an empty slot, not the empty state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerStoreIntoChestTest,
	"Mattekar.UI.ExternalContainer.StoreIntoAnyContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerStoreIntoChestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	constexpr int64 SwordIid = 0x80000200;
	PublishInventory(Window.Model(), 10, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0),
		MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 2)});
	TestNull(TEXT("no Store in the title row"), Window.Find<UAcUiButton>(TEXT("ContainerStore")));
	TestNull(TEXT("nor Place"), Window.Find<UAcUiButton>(TEXT("ContainerPlace")));
	const TArray<FAcUiMenuItem> Entries = Window.Inventory->BuildItemMenuEntries(SwordIid);
	const int32 Store = Entries.IndexOfByPredicate([](const FAcUiMenuItem& Entry)
	{
		return Entry.Label.ToString() == TEXT("Store in Container");
	});
	if (!TestTrue(TEXT("with a chest open, the item menu offers Store in container"), Store != INDEX_NONE &&
		Entries[Store].bEnabled && !MenuLabels(*Window.Inventory, SwordIid).Contains(TEXT("Place on Hook"))))
	{
		return false;
	}
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	Window.Inventory->OpenItemMenu(SwordIid, FVector2D(300.0, 300.0));
	Menu->GetItemButton(Store)->OnClicked.Broadcast();
	if (TestEqual(TEXT("choosing it sends one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestEqual(TEXT("an exact store"), Request.Action, static_cast<uint32>(AC_INVENTORY_ACTION_STORE_EXACT));
		TestEqual(TEXT("of the sword"), Request.SourceIid, static_cast<uint32>(SwordIid));
		TestEqual(TEXT("into the chest itself"), Request.DestinationIid, static_cast<uint32>(RootIid));
		TestEqual(TEXT("at its first free slot"), Request.OrdinalOrWieldLocation, 1u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_FAILED));
		TestTrue(TEXT("a refusal is said in the footer"), Window.Footer().StartsWith(TEXT("Couldn't store that")));
	}

	FContainerShape Hook;
	Hook.bHouseHook = true;
	Hook.ItemCapacity = 1;
	PublishContainer(Window.Model(), 21, {}, Hook);
	TestTrue(TEXT("a hook's menu entry is Place on hook"), MenuLabels(*Window.Inventory, SwordIid).Contains(TEXT("Place on Hook")) &&
		!MenuLabels(*Window.Inventory, SwordIid).Contains(TEXT("Store in Container")));
	TestFalse(TEXT("a hook stores nothing"), Window.Domain->StoreItemInExternalContainer(SwordIid));
	Window.Sent.Reset();
	TestTrue(TEXT("and places the item"), Window.Domain->PlaceItemOnHook(SwordIid) && Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == static_cast<uint32>(AC_INVENTORY_ACTION_PLACE_HOOK_EXACT));
	const UAcUiStateBlock* Empty = Window.Find<UAcUiStateBlock>(TEXT("ContainerEmpty"));
	TestTrue(TEXT("a bare hook shows its one place, not the empty state"),
		FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container) == 1 && Empty != nullptr && !Empty->IsVisible());
	return true;
}

// Retail's fullness bar: the items held directly over the item room, packs and what is in them not
// counted; none with nothing held or no room to count. The tooltip names the container and counts it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerFullnessTest,
	"Mattekar.UI.ExternalContainer.FullnessCountsDirectItems",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerFullnessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	TArray<FAcUiInventoryItem> Items = ThreeCoins();
	Items.Add(MakeItem(SackIid, TEXT("Sack"), RootIid, 0, true));
	Items.Add(MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0));
	Items.Add(MakeItem(SackIid + 2, TEXT("Gem"), SackIid, 1));
	FContainerShape Shape;
	Shape.ContainerCapacity = 10;
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, Items, Shape);
	const USizeBox* Identity = Window.Find<USizeBox>(TEXT("ContainerIdentity"));
	const USizeBox* Bar = Window.Find<USizeBox>(TEXT("ContainerFullness"));
	if (!TestTrue(TEXT("the identity and its bar are built"), Identity != nullptr && Bar != nullptr))
	{
		return false;
	}
	TestEqual(TEXT("three items held directly of 120"), FAcExternalContainerWidgetTestAccess::FullnessRatio(*Window.Container),
		3.0f / 120.0f);
	TestTrue(TEXT("the bar shows"), Bar->IsVisible());
	TestEqual(TEXT("the tooltip names and counts it"), UAcTooltipWidget::GetText(Identity).ToString(),
		FString(TEXT("Chest\n3 of 120 items\n1 of 10 packs")));
	Shape.ItemCapacity = static_cast<int64>(MAX_uint32);
	PublishContainer(Window.Model(), 21, Items, Shape);
	TestFalse(TEXT("unlimited room: no bar"), Bar->IsVisible());
	TestEqual(TEXT("and no item count"), UAcTooltipWidget::GetText(Identity).ToString(), FString(TEXT("Chest\n1 of 10 packs")));
	Shape.ItemCapacity = 120;
	PublishContainer(Window.Model(), 22, {MakeItem(SackIid, TEXT("Sack"), RootIid, 0, true)}, Shape);
	TestFalse(TEXT("only a pack held: no bar"), Bar->IsVisible());
	return true;
}

// The slots wrap at the scroll box's width less room for its bar: at the registry minimum a row holds
// fewer, the same slots are moved rather than rebuilt, and none spills past the scroll box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerWrapTest,
	"Mattekar.UI.ExternalContainer.WrapFollowsResize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerWrapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	TestEqual(TEXT("the bar's room is kept"), UAcExternalContainerWidget::WrapSizeForWidth(600.0f), 586.0f);
	TestEqual(TEXT("never under one slot (the Inventory's Medium, 48; the slots abut)"),
		UAcExternalContainerWidget::WrapSizeForWidth(20.0f), 48.0f);
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted wrap checks are skipped"));
		return true;
	}
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Items;
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Items.Add(MakeItem(CoinIid + Index, *FString::Printf(TEXT("Coin %d"), Index), RootIid, Index));
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, MoveTemp(Items));
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("ExternalContainer"));
	USizeBox* Frame = Window.Find<USizeBox>(TEXT("ContainerFrame"));
	const UWrapBox* Grid = Window.Find<UWrapBox>(TEXT("ContainerItems"));
	const UScrollBox* Scroll = Window.Find<UScrollBox>(TEXT("ContainerScroll"));
	if (!TestTrue(TEXT("the registry sizes the window"), Descriptor != nullptr && Frame != nullptr && Grid != nullptr &&
		Scroll != nullptr))
	{
		return false;
	}
	for (int32 Paint = 0; Paint < 3; ++Paint)
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	const float WideWrap = Grid->GetWrapSize();
	const TArray<UAcInventoryItemWidget*> Before(FAcExternalContainerWidgetTestAccess::Slots(*Window.Container));
	Frame->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
	for (int32 Paint = 0; Paint < 3; ++Paint)
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	TestTrue(FString::Printf(TEXT("a narrower window wraps sooner (%.0f -> %.0f)"), WideWrap, Grid->GetWrapSize()),
		Grid->GetWrapSize() < WideWrap - 60.0f);
	const TArray<UAcInventoryItemWidget*> After(FAcExternalContainerWidgetTestAccess::Slots(*Window.Container));
	TestTrue(TEXT("the same slots, moved not rebuilt"), Before == After && After.Num() == 20);
	const double ScrollRight = Scroll->GetCachedGeometry().GetAbsolutePosition().X +
		Scroll->GetCachedGeometry().GetAbsoluteSize().X;
	for (int32 Index = 0; Index < After.Num(); ++Index)
	{
		const FGeometry& Geometry = After[Index]->GetCachedGeometry();
		const double Right = Geometry.GetAbsolutePosition().X + Geometry.GetAbsoluteSize().X;
		TestTrue(FString::Printf(TEXT("slot %d ends inside the scroll box (%.1f <= %.1f)"), Index, Right, ScrollRight),
			Right <= ScrollRight + 0.5);
	}
	return true;
}

// At its registry minimum, at Text Scale 1 and 1.5, with Loot All running (the footer shown), no text
// the loot window shows is cut off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerFitsAtMinimumTest,
	"Mattekar.UI.ExternalContainer.FitsAtMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerFitsAtMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted text checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	Window.Find<UAcUiButton>(TEXT("ContainerLootAll"))->OnClicked.Broadcast();
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("ExternalContainer"));
	USizeBox* Frame = Window.Find<USizeBox>(TEXT("ContainerFrame"));
	if (!TestTrue(TEXT("the registry sizes the window"), Descriptor != nullptr && Frame != nullptr))
	{
		return false;
	}
	Frame->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
	Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window.Container->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		TestTrue(TEXT("the footer is painted"), Runs.ContainsByPredicate(
			[](const FAcUiTextRun& Run) { return Run.Text.StartsWith(TEXT("Taking Gold Coin")); }));
		for (const FAcUiTextRun& Run : Runs)
		{
			TestEqual(FString::Printf(TEXT("Text Scale %.1f: '%s' is not cut off"), Scale, *Run.Text), Run.OverflowPx, 0);
		}
	}
	return true;
}

// The loot window conforms before any container, with a chest, a hook, Loot All running and nothing
// inside, its item slots included (kit item slots since P3-20b). The walk reaches the title row's
// actions and the frame's close (a missed composite would conform vacuously).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceExternalContainerTest,
	"Mattekar.UI.Kit.Conformance.ExternalContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceExternalContainerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Window, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window.Container, Findings);
		int32 Reported = 0;
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: ExternalContainer %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
			++Reported;
		}
		TestEqual(FString::Printf(TEXT("%s: the loot window has no conformance finding"), *When), Reported, 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Window.Container->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Report(TEXT("before any container"));
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	Report(TEXT("a chest"));
	Window.Find<UAcUiButton>(TEXT("ContainerLootAll"))->OnClicked.Broadcast();
	Report(TEXT("Loot All running"));
	FContainerShape Hook;
	Hook.bHouseHook = true;
	Hook.ItemCapacity = 1;
	PublishContainer(Window.Model(), 21, {}, Hook);
	Report(TEXT("an empty hook"));
	for (const TCHAR* Expected : {TEXT("ContainerLootAll"), TEXT("ContainerSlotEmpty0"),
		TEXT("ContainerEmpty"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// ADR 0046 P3-17a: the loot window docked under the Inventory. An item released on the seam between
// them -- on it, or half a pixel either side, where a sub-pixel gap can let the world drop target take
// the drop -- is over the UI, and the world drop refuses it without a word; a point beside the pair is
// still the world, and a drop there reaches the transfer path.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWorldDropIgnoresPairSeamTest,
	"Mattekar.UI.Inventory.WorldDropIgnoresPairSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWorldDropIgnoresPairSeamTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted seam is skipped"));
		return true;
	}
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 AxeIid = 0x80000300;
	PublishInventory(Window.Model(), 10, {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	Window.WindowManager->ApplyDocking();
	Window.WindowManager->ApplyStack();
	for (int32 Paint = 0; Paint < 2; ++Paint)
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	FAcUiDockReport Tray;
	Window.WindowManager->DescribeDock(TEXT("ExternalContainer"), Tray);
	if (!TestTrue(TEXT("the loot window is docked below the Inventory"), Tray.bDocked && Tray.Edge == EAcUiDockEdge::Below))
	{
		return false;
	}
	const FAcHudPanelDiagnostics Host = Window.Inventory->GetHudPanelDiagnostics();
	const FVector2D HostMax = Host.FrameAbsolutePosition + Host.FrameAbsoluteSize;
	const FVector2D Seam(HostMax.X - 40.0, HostMax.Y);
	for (const double Offset : {-0.5, 0.0, 0.5})
	{
		TestTrue(FString::Printf(TEXT("%+.1f px across the seam is over the UI"), Offset),
			UAcHudPanel::IsPointerOverHud(Seam + FVector2D(0.0, Offset)));
	}
	const FVector2D Beside(Host.FrameAbsolutePosition.X - 40.0, HostMax.Y - 40.0);
	TestFalse(TEXT("left of the Inventory, above the wider tray, is the world"), UAcHudPanel::IsPointerOverHud(Beside));

	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>();
	Drag->PrimaryIid = AxeIid;
	Drag->SourceIids = {AxeIid};
	TestTrue(TEXT("a drop on the seam is taken"), Window.Inventory->DropInventoryOperationToWorld(Drag, Seam));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("and nothing is dropped or given"), Window.Sent.Num(), 0);
	TestTrue(TEXT("without a word"), Window.Inventory->GetWindowFrame()->GetStatus().IsEmpty());
	TestTrue(TEXT("a drop beside the pair is taken"), Window.Inventory->DropInventoryOperationToWorld(Drag, Beside));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("and reaches the transfer path"), Window.Sent.ContainsByPredicate(
		[](const FAcInventoryOperationRequest& Request) { return Request.Action == AC_INVENTORY_ACTION_DROP; }) ||
		!Window.Inventory->GetWindowFrame()->GetStatus().IsEmpty());
	return true;
}

// P3-20d: a loot item's right-click opens the window's item menu (ContainerItemMenu): Take, and Take to the
// open pack. Choosing Take sends it and closes the menu; the menu closes when its item leaves the container.
// The item slots are pooled and named by place (ContainerItem0, ...), so tooling reaches them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerItemMenuTest,
	"Mattekar.UI.ExternalContainer.ItemMenuTakes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerItemMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	UAcUiContextMenu* Menu = FAcExternalContainerWidgetTestAccess::ItemMenu(*Window.Container);
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Slots = FAcExternalContainerWidgetTestAccess::Slots(*Window.Container);
	if (!TestTrue(TEXT("the window has its item menu and three slots"), Menu != nullptr && Slots.Num() == 3))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	const UAcInventoryItemWidget* First = Slots[0];
	TestEqual(TEXT("slots are named by place"), First->GetName(), FString(TEXT("ContainerItem0")));
	TestTrue(TEXT("a right-click opens the item's menu"), Window.Container->OpenItemMenu(CoinIid + 1, FVector2D(300.0, 300.0)));
	TestTrue(TEXT("Take, then Take to the open pack, then Inspect (#7127)"), Menu->GetItemCount() == 3 &&
		Menu->GetItems()[0].Label.ToString() == TEXT("Take") && Menu->GetItems()[1].Label.ToString() == TEXT("Take to the Open Pack") &&
		Menu->GetItems()[2].Label.EqualTo(AcInventoryHelpers::InspectLabel()));
	Window.Sent.Reset();
	Menu->GetItemButton(0)->OnClicked.Broadcast();
	TestFalse(TEXT("choosing closes the menu"), Menu->IsOpen());
	TestTrue(TEXT("and takes the item"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == static_cast<uint32>(AC_INVENTORY_ACTION_TAKE_PREFERRED) &&
		Window.Sent[0].SourceIid == static_cast<uint32>(CoinIid + 1));
	Window.Container->OpenItemMenu(CoinIid + 2, FVector2D(300.0, 300.0));
	TArray<FAcUiInventoryItem> Fewer = ThreeCoins();
	Fewer.Pop();
	PublishContainer(Window.Model(), 21, Fewer);
	TestFalse(TEXT("its item gone, the menu closes"), Menu->IsOpen());
	TestTrue(TEXT("the pooled slot is the same widget"), Slots.Num() == 2 && Slots[0] == First);
	return true;
}

// #7127: a left click selects a loot item and the menu's Inspect examines it; a slot with no menu (a trade item, a
// staged item) examines on a right press. Each goes to the client as its select or examine command.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerSelectExamineTest,
	"Mattekar.UI.ExternalContainer.SelectAndExamine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerSelectExamineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	TArray<TPair<uint32, uint32>> Commands;
	FAcInventoryDomainTestAccess::RecordObjectCommands(*Window.Domain, Commands);
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	UAcUiContextMenu* Menu = FAcExternalContainerWidgetTestAccess::ItemMenu(*Window.Container);
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Slots = FAcExternalContainerWidgetTestAccess::Slots(*Window.Container);
	if (!TestTrue(TEXT("the window has its item menu and slots"), Menu != nullptr && Slots.Num() == 3))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	const auto TileOf = [](const UAcInventoryItemWidget& Widget)
	{
		UAcUiItemSlot* Found = nullptr;
		Widget.ForEachKitControl([&Found](UWidget& Control) { Found = Found ? Found : Cast<UAcUiItemSlot>(&Control); });
		return Found;
	};
	UAcUiItemSlot* Tile = TileOf(*Slots[1]);
	if (!TestNotNull(TEXT("the loot slot has its tile"), Tile))
	{
		return false;
	}
	const int64 Shown = Slots[1]->GetItemIid();
	Tile->OnSlotClicked().Broadcast(*Tile, Tile->GetPayload());
	TestTrue(TEXT("a left click selects the loot item through the client"), Commands.Num() == 1 &&
		Commands[0].Key == static_cast<uint32>(AC_USE_VERB_SELECT) && Commands[0].Value == static_cast<uint32>(Shown));
	Window.Container->OpenItemMenu(Shown, FVector2D(300.0, 300.0));
	Menu->GetItemButton(Menu->GetItemCount() - 1)->OnClicked.Broadcast();
	TestTrue(TEXT("Inspect examines it"), Commands.Num() == 2 &&
		Commands[1].Key == static_cast<uint32>(AC_USE_VERB_EXAMINE) && Commands[1].Value == static_cast<uint32>(Shown));

	// A trade's item has no menu: its right press examines (an item the player does not own: the client's examine).
	UAcInventoryItemWidget* Trade = CreateWidget<UAcInventoryItemWidget>(Window.Viewport.World, UAcInventoryItemWidget::StaticClass());
	Trade->TakeWidget();
	constexpr int64 OfferedIid = 0x80000900;
	Trade->InitializeTradeItem(Window.Domain, MakeItem(OfferedIid, TEXT("Robe"), RootIid, 0), 32);
	UAcUiItemSlot* TradeTile = TileOf(*Trade);
	if (!TestNotNull(TEXT("the trade slot has its tile"), TradeTile))
	{
		return false;
	}
	TradeTile->OnSlotRightPressed().Broadcast(*TradeTile, TradeTile->GetPayload(), FVector2D(300.0, 300.0));
	TestTrue(TEXT("a trade item's right press examines it"), Commands.Num() == 3 &&
		Commands[2].Key == static_cast<uint32>(AC_USE_VERB_EXAMINE) && Commands[2].Value == static_cast<uint32>(OfferedIid));
	TestFalse(TEXT("and opens no menu"), Menu->IsOpen());

	// An owned item examines through the detail request; while another detail request is in flight that request
	// refuses, and the examine still reaches the client as its own command.
	constexpr int64 OwnedIid = 0x80000901;
	PublishInventory(Window.Model(), 11, {MakeItem(OwnedIid, TEXT("Cloak"), PlayerIid, 0)});
	ON_SCOPE_EXIT { FAcInventoryDomainTestAccess::SetPendingDetail(*Window.Domain, 0); };
	Trade->InitializeTradeItem(Window.Domain, MakeItem(OwnedIid, TEXT("Cloak"), PlayerIid, 0), 32);
	UAcUiItemSlot* OwnedTile = TileOf(*Trade);
	if (!TestNotNull(TEXT("the owned slot has its tile"), OwnedTile))
	{
		return false;
	}
	const int32 Before = Commands.Num();
	OwnedTile->OnSlotRightPressed().Broadcast(*OwnedTile, OwnedTile->GetPayload(), FVector2D(300.0, 300.0));
	TestEqual(TEXT("an idle detail request carries the owned item's examine itself"), Commands.Num(), Before);
	FAcInventoryDomainTestAccess::SetPendingDetail(*Window.Domain, OfferedIid);
	OwnedTile->OnSlotRightPressed().Broadcast(*OwnedTile, OwnedTile->GetPayload(), FVector2D(300.0, 300.0));
	TestTrue(TEXT("a busy detail request falls back to the client's examine"), Commands.Num() == Before + 1 &&
		Commands.Last().Key == static_cast<uint32>(AC_USE_VERB_EXAMINE) && Commands.Last().Value == static_cast<uint32>(OwnedIid));
	return true;
}

// #2300: a stack of more than one in the loot window offers Take Some... on its menu. The Inventory opens and
// asks how many, 1 to all but one from half, as the target frame's Take Some asks for a ground stack; Take
// sends SPLIT_FROM_WORLD of that stack, naming the container session the player saw, into the main pack's
// end. A single item and a pack offer only Take.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerTakeSomeTest,
	"Mattekar.UI.ExternalContainer.TakeSome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerTakeSomeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 PyrealsIid = CoinIid + 10;
	constexpr int64 ChestPackIid = CoinIid + 11;
	FAcUiInventoryItem Pyreals = MakeItem(PyrealsIid, TEXT("Pyreal"), RootIid, 1);
	Pyreals.StackSize = 25;
	Pyreals.MaxStackSize = 25000;
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), Pyreals,
		MakePack(ChestPackIid, TEXT("Sack"), 0, 24)});
	UAcUiContextMenu* Menu = FAcExternalContainerWidgetTestAccess::ItemMenu(*Window.Container);
	if (!TestNotNull(TEXT("the window has its item menu"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	TestTrue(TEXT("a single item offers no Take Some"), Window.Container->OpenItemMenu(CoinIid, FVector2D(300.0, 300.0)) &&
		Menu->GetItemCount() == 3);
	TestFalse(TEXT("nor does a pack"), Window.Domain->IsExternalStack(ChestPackIid));
	if (!TestTrue(TEXT("a stack's menu opens"), Window.Container->OpenItemMenu(PyrealsIid, FVector2D(300.0, 300.0))) ||
		!TestTrue(TEXT("with Take Some... before Inspect"), Menu->GetItemCount() == 4 &&
			Menu->GetItems()[2].Label.ToString() == TEXT("Take Some...")))
	{
		return false;
	}
	Window.Sent.Reset();
	Menu->GetItemButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("choosing it sends nothing yet"), Window.Sent.Num(), 0);
	UAcUiConfirmation* Prompt = Cast<UAcUiConfirmation>(Window.Inventory->WidgetTree->FindWidget(TEXT("InventoryPrompt")));
	if (!TestTrue(TEXT("the Inventory asks how many"), Prompt && Prompt->IsPending() && Prompt->IsAskingQuantity()))
	{
		return false;
	}
	TestTrue(TEXT("the Inventory is open to ask it"), Window.Inventory->IsInventoryOpen());
	TestEqual(TEXT("the question names the stack"), Prompt->GetQuestion().ToString(), FString(TEXT("Take how many Pyreal?")));
	TestEqual(TEXT("starting at half"), Prompt->GetQuantity(), 12);
	TestEqual(TEXT("up to all but one"), Prompt->GetQuantityStepper()->GetMaximum(), 24);
	Prompt->Confirm();
	if (!TestEqual(TEXT("Take sends one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest& Take = Window.Sent[0];
	TestTrue(TEXT("SPLIT_FROM_WORLD of the chest's stack, 12, into the main pack's end"),
		Take.Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD && Take.SourceIid == static_cast<uint32>(PyrealsIid) &&
		Take.Quantity == 12u && Take.DestinationIid == PlayerIid && Take.OrdinalOrWieldLocation == 0u &&
		Take.TargetIid == 0u && Take.Flags == 0u);
	TestTrue(TEXT("naming the container session the player saw"), Take.ExternalGeneration == 20u &&
		Take.InventoryGeneration == 10u);

	// Refused before anything is sent: more than the stack, and the answer to a question whose container
	// closed under it (never a take from the ground instead).
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Take, AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	PublishInventory(Window.Model(), 11, {});
	Window.Sent.Reset();
	TestFalse(TEXT("more than the stack is not taken"), Window.Domain->TakePartOfStack(PyrealsIid, 26, 25));
	if (!TestTrue(TEXT("asked again"), Window.Container->AskTakeSome(PyrealsIid) && Prompt->IsPending()))
	{
		return false;
	}
	PublishClosed(Window.Model(), 22);
	Prompt->Confirm();
	TestFalse(TEXT("a closed container's stack is not asked about"), Window.Container->AskTakeSome(PyrealsIid));
	TestFalse(TEXT("nor taken"), Window.Domain->TakePartOfContainerStack(PyrealsIid, 5, 25));
	TestEqual(TEXT("nothing was sent"), Window.Sent.Num(), 0);
	return true;
}

// P3-20e: empty slots follow the Inventory grid's rule: enough to fill the view (at least one past the
// items), never more than the room left (none in a full chest); a hook shows one while bare and none
// while it holds its item. The slot under a drag, filled or empty, shows what a drop would do (retail's).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerEmptySlotsTest,
	"Mattekar.UI.ExternalContainer.EmptySlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerEmptySlotsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {MakeItem(0x80000200, TEXT("Sword"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	const int32 Roomy = FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container);
	TestTrue(FString::Printf(TEXT("a chest with room shows empty slots (%d)"), Roomy), Roomy >= 1 && Roomy <= 117);
	const UAcUiItemSlot* First = FAcExternalContainerWidgetTestAccess::EmptySlot(*Window.Container, 0);
	TestTrue(TEXT("named by place, empty"), First != nullptr && First->GetName() == TEXT("ContainerSlotEmpty0") && First->IsEmpty());
	FContainerShape Full;
	Full.ItemCapacity = 3;
	PublishContainer(Window.Model(), 21, ThreeCoins(), Full);
	TestEqual(TEXT("a full chest shows none"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container), 0);
	FContainerShape TwoLeft;
	TwoLeft.ItemCapacity = 5;
	PublishContainer(Window.Model(), 22, ThreeCoins(), TwoLeft);
	TestTrue(TEXT("never more than the room left"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container) <= 2 &&
		FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container) >= 1);
	FContainerShape Hook;
	Hook.bHouseHook = true;
	Hook.ItemCapacity = 1;
	PublishContainer(Window.Model(), 23, {}, Hook);
	TestEqual(TEXT("a bare hook shows one"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container), 1);
	PublishContainer(Window.Model(), 24, {MakeItem(CoinIid, TEXT("Trophy"), RootIid, 0)}, Hook);
	TestEqual(TEXT("a hung hook none"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(*Window.Container), 0);
	PublishContainer(Window.Model(), 25, ThreeCoins());
	TestEqual(TEXT("a drag of an owned item shows accept"),
		Window.Container->PreviewDropForTooling(OwnedDrag(*Window.Container, {0x80000200})), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("on the first empty slot"), FAcExternalContainerWidgetTestAccess::EmptySlot(*Window.Container, 0) != nullptr &&
		FAcExternalContainerWidgetTestAccess::EmptySlot(*Window.Container, 0)->GetDropFeedback() == EAcUiItemSlotDrop::Accept);
	Window.Container->ClearDropPreview();
	TestTrue(TEXT("cleared when the drag goes"),
		FAcExternalContainerWidgetTestAccess::EmptySlot(*Window.Container, 0)->GetDropFeedback() == EAcUiItemSlotDrop::None);
	if (FApp::CanEverRender())
	{
		// A drag carrying several items keeps its stack picture over the loot window (a drop there stores them).
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		const UUserWidget* Loot = Window.Container;
		const UWidget* Frame = Loot->WidgetTree->FindWidget(TEXT("ContainerFrame"));
		const FGeometry& Geometry = Frame->GetCachedGeometry();
		const FVector2D Centre = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
		TestTrue(TEXT("the loot window counts as a place several items may be dropped"),
			Window.Container->TakesDroppedSelectionAt(Centre) && Window.Inventory->IsPointerOverMultiItemDropTarget(Centre));
		// The slot under the pointer shows the verdict, a filled one as well as an empty one (retail's).
		UDragDropOperation* Drag = OwnedDrag(*Window.Container, {0x80000200});
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Items = FAcExternalContainerWidgetTestAccess::Slots(*Window.Container);
		const UAcUiItemSlot* Coin = Items.Num() > 1 && Items[1] != nullptr ? Items[1]->GetTile() : nullptr;
		const UAcUiItemSlot* Other = Items.Num() > 0 && Items[0] != nullptr ? Items[0]->GetTile() : nullptr;
		if (TestTrue(TEXT("the coins have slots"), Coin != nullptr && Other != nullptr))
		{
			const FGeometry& CoinGeometry = Coin->GetCachedGeometry();
			const FVector2D OnCoin = FVector2D(CoinGeometry.LocalToAbsolute(FVector2D(CoinGeometry.GetLocalSize()) * 0.5));
			FAcExternalContainerWidgetTestAccess::DragOverAt(*Window.Container, Drag, OnCoin);
			TestTrue(TEXT("over a filled loot slot: it shows accept, and only it"),
				Coin->GetDropFeedback() == EAcUiItemSlotDrop::Accept && Other->GetDropFeedback() == EAcUiItemSlotDrop::None);
			Window.Container->ClearDropPreview();
			TestEqual(TEXT("cleared when the drag goes"), Coin->GetDropFeedback(), EAcUiItemSlotDrop::None);
		}
	}
	return true;
}

// P3-20e: one owned item dropped on the loot window is stored (a hook: placed on it); a worn item, a pack on
// a hook, several items on a hook, and a drop while a request runs are refused without a request and the
// footer says why; a loot item dropped back on its own window stays.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerDropStoresTest,
	"Mattekar.UI.ExternalContainer.DropStores",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerDropStoresTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	constexpr int64 SwordIid = 0x80000200;
	constexpr int64 HelmIid = 0x80000201;
	constexpr int64 SackIid = 0x80000202;
	FAcUiInventoryItem Helm = MakeItem(HelmIid, TEXT("Helm"), PlayerIid, 0);
	Helm.bWielded = true;
	Helm.CurrentWieldLocation = 0x1;
	Helm.ValidWieldLocations = 0x1;
	PublishInventory(Window.Model(), 10, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0), Helm,
		MakeItem(SackIid, TEXT("Sack"), PlayerIid, 0, true)});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	UAcExternalContainerWidget& Container = *Window.Container;
	TestTrue(TEXT("a worn item's drag shows reject"),
		Window.Inventory->ExternalDropFeedback(OwnedDrag(Container, {HelmIid})) == EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("a worn item's drop is the window's"), FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {HelmIid})));
	TestTrue(TEXT("and refused, nothing sent"), Window.Sent.IsEmpty() && Window.Footer() == TEXT("Take it off before you put it away."));
	TestTrue(TEXT("an owned item's drop"), FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SwordIid})));
	if (TestEqual(TEXT("sends one store"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("of the sword into the chest's first free place"), Window.Sent[0].Action == AC_INVENTORY_ACTION_STORE_EXACT &&
			Window.Sent[0].SourceIid == static_cast<uint32>(SwordIid) && Window.Sent[0].DestinationIid == static_cast<uint32>(RootIid) &&
			Window.Sent[0].OrdinalOrWieldLocation == 3u);
	}
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SackIid}));
	TestTrue(TEXT("a drop while a request runs sends nothing more"), Window.Sent.Num() == 1 &&
		Window.Footer() == TEXT("Wait for your last change to finish."));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 10, 20));
	Window.Sent.Reset();

	FContainerShape Hook;
	Hook.bHouseHook = true;
	Hook.ItemCapacity = 1;
	PublishContainer(Window.Model(), 21, {}, Hook);
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SackIid}));
	TestTrue(TEXT("a pack can't go on a hook"), Window.Sent.IsEmpty() && Window.Footer() == TEXT("A pack can't go on a hook."));
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SwordIid, SackIid}));
	TestTrue(TEXT("nor several items"), Window.Sent.IsEmpty() && Window.Footer() == TEXT("A hook holds one item."));
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SwordIid}));
	TestTrue(TEXT("one item is placed on the hook"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_PLACE_HOOK_EXACT && Window.Sent[0].SourceIid == static_cast<uint32>(SwordIid));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 10, 21));
	Window.Sent.Reset();

	PublishContainer(Window.Model(), 22, ThreeCoins());
	TestTrue(TEXT("with a chest open and idle, the item menu offers Store in container"),
		MenuLabels(*Window.Inventory, SwordIid).Contains(TEXT("Store in Container")));
	TestTrue(TEXT("Loot all starts"), Window.Domain->StartLootAll() && Window.Sent.Num() == 1);
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SwordIid}));
	// (The footer keeps Loot All's progress line while it runs.)
	TestEqual(TEXT("while it runs nothing is stored (it could be taken straight back)"), Window.Sent.Num(), 1);
	TestFalse(TEXT("nor offered in the item menu"), MenuLabels(*Window.Inventory, SwordIid).Contains(TEXT("Store in Container")));
	Window.Domain->CancelLootAll();
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_FAILED));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Sent.Reset();
	UAcExternalInventoryDragOperation* Back = NewObject<UAcExternalInventoryDragOperation>(&Container);
	Back->SourceIid = CoinIid;
	TestTrue(TEXT("a loot item dropped back on its window is taken"), FAcExternalContainerWidgetTestAccess::Drop(Container, Back));
	TestTrue(TEXT("and stays where it is"), Window.Sent.IsEmpty());
	return true;
}

// P3-20e (ADR 0017 s20, 2026-09-28): several owned items dropped on the loot window are stored one at a time,
// each into the container's next free place once the last is reconciled; a Protected item stays in the pack;
// the selection bar's Store in container shows only while a container (not a hook) is open.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerDropSelectionStoresEachTest,
	"Mattekar.UI.ExternalContainer.DropSelectionStoresEach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerDropSelectionStoresEachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	constexpr int64 A = 0x80000300;
	constexpr int64 B = 0x80000301;
	constexpr int64 Kept = 0x80000302;
	PublishInventory(Window.Model(), 10, {MakeItem(A, TEXT("Axe"), PlayerIid, 0), MakeItem(B, TEXT("Bow"), PlayerIid, 1),
		MakeItem(Kept, TEXT("Heirloom"), PlayerIid, 2)});
	Window.Model().SetProtected(Kept, true);
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0)});
	Window.Inventory->SelectItemFromInput(A, true, false);
	Window.Inventory->SelectItemFromInput(B, true, false);
	const UAcUiButton* StoreSelected = Window.Inventory->WidgetTree->FindWidget<UAcUiButton>(TEXT("InventoryStoreSelected"));
	TestTrue(TEXT("the selection bar offers Store in container"), StoreSelected != nullptr && StoreSelected->IsVisible() &&
		StoreSelected->GetIsEnabled());
	UAcExternalContainerWidget& Container = *Window.Container;
	TestTrue(TEXT("the selection's drop is the window's"),
		FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {A, B, Kept})));
	if (!TestEqual(TEXT("the first store goes"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the axe into the first free place"), Window.Sent[0].Action == AC_INVENTORY_ACTION_STORE_EXACT &&
		Window.Sent[0].SourceIid == static_cast<uint32>(A) && Window.Sent[0].OrdinalOrWieldLocation == 1u);
	TestTrue(TEXT("a bulk store runs"), Window.Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Running &&
		Window.Domain->GetBulkMoveStatus().bStore && Window.Domain->GetBulkMoveStatus().PlannedOperations == 2);
	// The game moves the axe: the inventory's snapshot and the result arrive; the container's comes later,
	// and the next store waits for it (its next free place is read from it).
	PublishInventory(Window.Model(), 11, {MakeItem(B, TEXT("Bow"), PlayerIid, 1), MakeItem(Kept, TEXT("Heirloom"), PlayerIid, 2)});
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("the next store waits for the container's snapshot"), Window.Sent.Num(), 1);
	TestFalse(TEXT("meanwhile no other store can go (the menu offers none)"), Window.Domain->CanStoreItem(Kept) ||
		Window.Domain->StoreItemInExternalContainer(Kept));
	TestEqual(TEXT("and nothing more is sent"), Window.Sent.Num(), 1);
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakeItem(A, TEXT("Axe"), RootIid, 1)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	if (!TestEqual(TEXT("then the next"), Window.Sent.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("the bow into the next free place"), Window.Sent[1].SourceIid == static_cast<uint32>(B) &&
		Window.Sent[1].OrdinalOrWieldLocation == 2u);
	PublishInventory(Window.Model(), 12, {MakeItem(Kept, TEXT("Heirloom"), PlayerIid, 2)});
	PublishContainer(Window.Model(), 22, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakeItem(A, TEXT("Axe"), RootIid, 1),
		MakeItem(B, TEXT("Bow"), RootIid, 2)});
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED, 12, 22));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("the protected item stays: two stores in all"), Window.Sent.Num(), 2);
	TestTrue(TEXT("the store completed"), Window.Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Completed);
	const UAcUiWindowFrame* Frame = Window.Inventory->GetWindowFrame();
	TestTrue(TEXT("the Inventory's footer says so"), Frame != nullptr && Frame->GetStatus().ToString() == TEXT("Stored 2 items."));
	// A preview whose container changed before it started (the selection bar asks first) expires: nothing is sent.
	PublishInventory(Window.Model(), 13, {MakeItem(A + 10, TEXT("Axe"), PlayerIid, 0), MakeItem(B + 10, TEXT("Bow"), PlayerIid, 1)});
	TestTrue(TEXT("a store previews"), Window.Domain->PreviewBulkMove({A + 10}, RootIid));
	PublishContainer(Window.Model(), 23, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakeItem(A, TEXT("Axe"), RootIid, 1),
		MakeItem(B, TEXT("Bow"), RootIid, 2), MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 3)});
	TestFalse(TEXT("the container changed: it does not start"), Window.Domain->StartBulkMove());
	TestEqual(TEXT("and nothing is sent"), Window.Sent.Num(), 2);
	// A container that closes while a store waits for its snapshots: the run fails, never reads as done.
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {A + 10, B + 10}));
	if (TestEqual(TEXT("a second selection's first store goes"), Window.Sent.Num(), 3))
	{
		PublishInventory(Window.Model(), 14, {MakeItem(B + 10, TEXT("Bow"), PlayerIid, 1)});
		PublishClosed(Window.Model(), 24);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[2], AC_INVENTORY_OPERATION_SUCCEEDED, 14, 24));
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("the container closed: the store fails, nothing more is sent"), Window.Sent.Num() == 3 &&
			Window.Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Failed);
		Window.Inventory->SetInventoryOpen(false);
		Window.Inventory->SetInventoryOpen(true);
		TestEqual(TEXT("and the Inventory still says so when it is opened again"),
			Frame ? Frame->GetStatus().ToString() : FString(),
			FString(TEXT("Storing items stopped: the game didn't confirm a store.")));
	}
	FContainerShape Hook;
	Hook.bHouseHook = true;
	Hook.ItemCapacity = 1;
	PublishContainer(Window.Model(), 25, {}, Hook);
	Window.Inventory->SelectItemFromInput(B + 10, true, false);
	TestFalse(TEXT("a hook takes no selection: the button hides"), StoreSelected != nullptr && StoreSelected->IsVisible());
	return true;
}

// #1800, retail's gmExternalContainerUI: the grid shows one container's items at a time, never a pack; the
// root's packs stand in the strip; a click on a pack shows its items (it is ringed), a click on the root's
// icon shows the root's again (ringed while it has packs to tell it from).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerPacksOneAtATimeTest,
	"Mattekar.UI.ExternalContainer.PacksShowOneContainerAtATime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerPacksOneAtATimeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	FContainerShape Shape;
	Shape.ContainerCapacity = 4;
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakePack(SackIid, TEXT("Sack"), 0, 24),
		MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0), MakeItem(SackIid + 2, TEXT("Gem"), SackIid, 1)}, Shape);
	UAcExternalContainerWidget& Container = *Window.Container;
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Grid = FAcExternalContainerWidgetTestAccess::Slots(Container);
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Strip = FAcExternalContainerWidgetTestAccess::Packs(Container);
	UAcUiItemSlot* Root = FAcExternalContainerWidgetTestAccess::RootTile(Container);
	if (!TestTrue(TEXT("the root's icon has a slot"), Root != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("the root shown: one item in the grid, no pack"), Grid.Num() == 1 && Grid[0]->GetItemIid() == CoinIid);
	TestTrue(TEXT("the strip holds the sack, named by place"), Strip.Num() == 1 && Strip[0]->GetItemIid() == SackIid &&
		Strip[0]->GetName() == TEXT("ContainerPack0"));
	TestEqual(TEXT("the root is shown"), Container.GetShownContainerIid(), RootIid);
	TestTrue(TEXT("the root is ringed (it has packs), the sack not"), Root->IsOpen() && !Strip[0]->GetTile()->IsOpen());
	TestEqual(TEXT("the sack's tooltip counts it"), UAcTooltipWidget::GetText(Strip[0]->GetTile()).ToString(),
		FString(TEXT("Sack\n2 of 24 items")));
	Click(*Strip[0]->GetTile());
	TestEqual(TEXT("a click on the sack shows it"), Container.GetShownContainerIid(), SackIid);
	TestTrue(TEXT("the grid holds the sack's two items"), Grid.Num() == 2 && Grid[0]->GetItemIid() == SackIid + 1 &&
		Grid[1]->GetItemIid() == SackIid + 2);
	TestTrue(TEXT("the sack is ringed, the root not"), Strip.Num() == 1 && Strip[0]->GetTile()->IsOpen() && !Root->IsOpen());
	Click(*Root);
	TestEqual(TEXT("a click on the root's icon shows the root"), Container.GetShownContainerIid(), RootIid);
	TestTrue(TEXT("its one item again"), Grid.Num() == 1 && Grid[0]->GetItemIid() == CoinIid);
	PublishContainer(Window.Model(), 21, ThreeCoins(), Shape);
	TestTrue(TEXT("no packs: the strip is empty and the root not ringed"), Strip.IsEmpty() && !Root->IsOpen());
	return true;
}

// A shown pack that leaves (taken, or gone from the snapshot) falls back to the root (retail's
// OpenFirstContainer), and a new container opens on its root.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerShownPackGoneTest,
	"Mattekar.UI.ExternalContainer.ShownPackGoneFallsBackToRoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerShownPackGoneTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	const TArray<FAcUiInventoryItem> WithSack = {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0),
		MakePack(SackIid, TEXT("Sack"), 0, 24), MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0)};
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, WithSack);
	UAcExternalContainerWidget& Container = *Window.Container;
	Container.ShowContainer(SackIid);
	TestEqual(TEXT("the sack is shown"), Container.GetShownContainerIid(), SackIid);
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0)});
	TestEqual(TEXT("the sack gone: the root is shown"), Container.GetShownContainerIid(), RootIid);
	TestTrue(TEXT("with its item"), FAcExternalContainerWidgetTestAccess::Slots(Container).Num() == 1);
	PublishContainer(Window.Model(), 22, WithSack);
	TestEqual(TEXT("the sack back: the root stays shown"), Container.GetShownContainerIid(), RootIid);
	Container.ShowContainer(SackIid);
	PublishClosed(Window.Model(), 23);
	PublishContainer(Window.Model(), 24, WithSack);
	TestEqual(TEXT("reopened: the root is shown"), Container.GetShownContainerIid(), RootIid);
	Container.ShowContainer(SackIid + 1);
	TestEqual(TEXT("an item is not a container to show"), Container.GetShownContainerIid(), RootIid);
	return true;
}

// The empty slots follow the container shown: the pack's own room, not the root's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerEmptySlotsFollowPackTest,
	"Mattekar.UI.ExternalContainer.EmptySlotsFollowShownPack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerEmptySlotsFollowPackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	FContainerShape Shape;
	Shape.ItemCapacity = 1;
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakePack(SackIid, TEXT("Sack"), 0, 3),
		MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0)}, Shape);
	UAcExternalContainerWidget& Container = *Window.Container;
	TestEqual(TEXT("the root is full: no empty slot"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container), 0);
	Container.ShowContainer(SackIid);
	const int32 InSack = FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container);
	TestTrue(FString::Printf(TEXT("the sack has room for two more (%d)"), InSack), InSack >= 1 && InSack <= 2);
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakePack(SackIid, TEXT("Sack"), 0, 1),
		MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0)}, Shape);
	TestEqual(TEXT("a full sack shows none"), FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container), 0);
	return true;
}

// A drop while a pack is shown stores into it (STORE_EXACT: target the root, destination the pack, its first
// free place); a drop on a pack cell stores into that pack; a pack dropped into a pack is refused and the
// footer says why; several items run a bulk store into the pack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerDropStoresIntoPackTest,
	"Mattekar.UI.ExternalContainer.DropStoresIntoShownPack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerDropStoresIntoPackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	constexpr int64 SwordIid = 0x80000200;
	constexpr int64 AxeIid = 0x80000201;
	constexpr int64 BagIid = 0x80000202;
	FContainerShape Shape;
	Shape.ContainerCapacity = 4;
	PublishInventory(Window.Model(), 10, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1),
		MakeItem(BagIid, TEXT("Bag"), PlayerIid, 0, true)});
	const TArray<FAcUiInventoryItem> Held = {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakePack(SackIid, TEXT("Sack"), 0, 24),
		MakeItem(SackIid + 1, TEXT("Scroll"), SackIid, 0)};
	PublishContainer(Window.Model(), 20, Held, Shape);
	UAcExternalContainerWidget& Container = *Window.Container;

	FAcExternalContainerWidgetTestAccess::DropOnPack(Container, OwnedDrag(Container, {SwordIid}), SackIid);
	if (TestEqual(TEXT("a drop on the sack's cell sends one store"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Request = Window.Sent[0];
		TestTrue(TEXT("target the chest, destination the sack, its first free place"),
			Request.Action == AC_INVENTORY_ACTION_STORE_EXACT && Request.TargetIid == static_cast<uint32>(RootIid) &&
			Request.DestinationIid == static_cast<uint32>(SackIid) && Request.OrdinalOrWieldLocation == 1u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED, 10, 20));
	}
	Window.Sent.Reset();
	// (The game refused it after all: the next snapshots show nothing moved.)
	PublishInventory(Window.Model(), 11, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1),
		MakeItem(BagIid, TEXT("Bag"), PlayerIid, 0, true)});
	PublishContainer(Window.Model(), 21, Held, Shape);
	Container.ShowContainer(SackIid);
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {AxeIid}));
	TestTrue(TEXT("a drop on the window while the sack is shown stores into the sack"), Window.Sent.Num() == 1 &&
		Window.Sent[0].DestinationIid == static_cast<uint32>(SackIid) && Window.Sent[0].TargetIid == static_cast<uint32>(RootIid));
	if (Window.Sent.Num() == 1)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	}
	Window.Sent.Reset();
	PublishInventory(Window.Model(), 12, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1),
		MakeItem(BagIid, TEXT("Bag"), PlayerIid, 0, true)});
	PublishContainer(Window.Model(), 22, Held, Shape);
	TestEqual(TEXT("a pack's drag over the sack shows reject"),
		Window.Inventory->ExternalDropFeedback(OwnedDrag(Container, {BagIid}), SackIid), EAcUiItemSlotDrop::Reject);
	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {BagIid}));
	TestTrue(TEXT("a pack can't go in a pack: nothing sent, the footer says why"), Window.Sent.IsEmpty() &&
		Window.Footer() == TEXT("A pack can't go in a pack."));

	if (FApp::CanEverRender())
	{
		// A drag over a pack cell shows that pack's verdict (retail's drop-in arrow when it takes it), and
		// only there.
		Container.ShowContainer(RootIid);
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Strip = FAcExternalContainerWidgetTestAccess::Packs(Container);
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Grid = FAcExternalContainerWidgetTestAccess::Slots(Container);
		UAcUiItemSlot* SackTile = Strip.Num() == 1 ? Strip[0]->GetTile() : nullptr;
		UAcUiItemSlot* CoinTile = Grid.Num() == 1 ? Grid[0]->GetTile() : nullptr;
		if (TestTrue(TEXT("the sack and the coin have cells"), SackTile != nullptr && CoinTile != nullptr))
		{
			const FGeometry& Geometry = SackTile->GetCachedGeometry();
			const FVector2D OnSack = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
			FAcExternalContainerWidgetTestAccess::DragOverAt(Container, OwnedDrag(Container, {SwordIid}), OnSack);
			TestTrue(TEXT("an item over the sack: into it, and only there"),
				SackTile->GetDropFeedback() == EAcUiItemSlotDrop::Into && CoinTile->GetDropFeedback() == EAcUiItemSlotDrop::None);
			FAcExternalContainerWidgetTestAccess::DragOverAt(Container, OwnedDrag(Container, {BagIid}), OnSack);
			TestEqual(TEXT("a pack over the sack: refused"), SackTile->GetDropFeedback(), EAcUiItemSlotDrop::Reject);
			Container.ClearDropPreview();
			TestEqual(TEXT("cleared when the drag goes"), SackTile->GetDropFeedback(), EAcUiItemSlotDrop::None);
		}
		Container.ShowContainer(SackIid);
	}

	FAcExternalContainerWidgetTestAccess::Drop(Container, OwnedDrag(Container, {SwordIid, AxeIid}));
	if (TestEqual(TEXT("two items: the first store of a bulk store goes"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("into the sack's first free place"), Window.Sent[0].Action == AC_INVENTORY_ACTION_STORE_EXACT &&
			Window.Sent[0].TargetIid == static_cast<uint32>(RootIid) &&
			Window.Sent[0].DestinationIid == static_cast<uint32>(SackIid) && Window.Sent[0].OrdinalOrWieldLocation == 1u);
		TestTrue(TEXT("a bulk store into the sack runs"), Window.Domain->GetBulkMoveStatus().bStore &&
			Window.Domain->GetBulkMoveStatus().DestinationIid == SackIid &&
			Window.Domain->GetBulkMoveStatus().PlannedOperations == 2);
		Window.Domain->CancelBulkMove();
	}
	return true;
}

// #2036: a loot item a Take is moving out fades as an Inventory item does, from the request until the move
// lands (the item leaves the container) or fails; the rest stay lit. A request made through the domain (a drag
// to the Inventory, Loot all) fades it too, not only the window's own Take.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerTakeFadesItemTest,
	"Mattekar.UI.ExternalContainer.TakeFadesItemUntilItLands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerTakeFadesItemTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Grid = FAcExternalContainerWidgetTestAccess::Slots(*Window.Container);
	const auto PendingIids = [&Grid]()
	{
		TArray<int64> Iids;
		for (const UAcInventoryItemWidget* Widget : Grid)
		{
			if (Widget != nullptr && Widget->GetTile() != nullptr && Widget->GetTile()->IsPending())
			{
				Iids.Add(Widget->GetItemIid());
			}
		}
		return Iids;
	};
	TestTrue(TEXT("nothing fades at rest"), PendingIids().IsEmpty());
	TestTrue(TEXT("Take sends a request"), Window.Container->TakePreferred(CoinIid) && Window.Sent.Num() == 1);
	TestEqual(TEXT("only the item being taken fades"), PendingIids(), TArray<int64>{CoinIid});
	if (Window.Sent.Num() == 1)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED, 11, 21));
	}
	PublishInventory(Window.Model(), 11, {MakeItem(CoinIid, TEXT("Gold Coin"), PlayerIid, 0)});
	PublishContainer(Window.Model(), 21, {MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 0),
		MakeItem(CoinIid + 2, TEXT("Copper Coin"), RootIid, 1)});
	TestEqual(TEXT("the item landed: two items left"), Grid.Num(), 2);
	TestTrue(TEXT("and nothing fades"), PendingIids().IsEmpty());

	TestTrue(TEXT("a Take through the domain"), Window.Domain->TakeItemPreferred(CoinIid + 2) && Window.Sent.Num() == 2);
	TestEqual(TEXT("fades its item too"), PendingIids(), TArray<int64>{CoinIid + 2});
	if (Window.Sent.Num() == 2)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_FAILED));
	}
	TestTrue(TEXT("a failed Take lights it again"), PendingIids().IsEmpty());
	return true;
}

// #7752: ExternalContainer's item slots and already-pooled empty slots follow Inventory's shared
// icon size live (Small 32 / Medium 48 / Large 64), while the root identity icon stays 48 px and
// the pack strip stays 36 px.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerIconSizeFollowsInventoryTest,
	"Mattekar.UI.ExternalContainer.IconSizeFollowsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerIconSizeFollowsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	constexpr int64 SackIid = 0x80000300;
	FContainerShape Shape;
	Shape.ContainerCapacity = 4;
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0),
		MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 1), MakePack(SackIid, TEXT("Sack"), 0, 24)}, Shape);

	UAcExternalContainerWidget& Container = *Window.Container;
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	const auto ExpectSlotSizes = [this, &Container](int32 Expected, const TCHAR* Label)
	{
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Grid = FAcExternalContainerWidgetTestAccess::Slots(Container);
		TestTrue(FString::Printf(TEXT("%s: item slots present"), Label), Grid.Num() == 2);
		for (const UAcInventoryItemWidget* Slot : Grid)
		{
			TestTrue(FString::Printf(TEXT("%s: item slot is %d px"), Label, Expected),
				Slot != nullptr && Slot->GetTile() != nullptr && Slot->GetTile()->GetTileSize() == Expected);
		}
		const int32 EmptyCount = FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container);
		TestTrue(FString::Printf(TEXT("%s: empty slots present"), Label), EmptyCount > 0);
		for (int32 Index = 0; Index < EmptyCount; ++Index)
		{
			const UAcUiItemSlot* Empty = FAcExternalContainerWidgetTestAccess::EmptySlot(Container, Index);
			TestTrue(FString::Printf(TEXT("%s: pooled empty slot %d is %d px"), Label, Index, Expected),
				Empty != nullptr && Empty->GetTileSize() == Expected);
		}
		const UAcUiItemSlot* Root = FAcExternalContainerWidgetTestAccess::RootTile(Container);
		TestTrue(FString::Printf(TEXT("%s: root identity icon stays 48 px"), Label),
			Root != nullptr && Root->GetTileSize() == 48);
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Strip = FAcExternalContainerWidgetTestAccess::Packs(Container);
		TestTrue(FString::Printf(TEXT("%s: pack strip tile stays 36 px"), Label),
			Strip.Num() == 1 && Strip[0] != nullptr && Strip[0]->GetTile() != nullptr &&
			Strip[0]->GetTile()->GetTileSize() == 36);
	};

	ExpectSlotSizes(48, TEXT("default Medium"));

	// Legacy fallback with differing per-view sizes: toggling one-bag updates already-open shared grids live.
	Window.Domain->SetViewPreferences(EAcInventoryView::PhysicalBags, EAcInventorySort::Physical,
		EAcInventoryFilter::All, false, 48);
	Window.Domain->SetViewPreferences(EAcInventoryView::OneBag, EAcInventorySort::Manual,
		EAcInventoryFilter::All, false, 64);
	Window.Domain->SetOneBag(true);
	ExpectSlotSizes(64, TEXT("legacy OneBag toggle (64)"));
	Window.Domain->SetOneBag(false);
	ExpectSlotSizes(48, TEXT("legacy PhysicalBags toggle (48)"));

	FAcInventoryWidgetTestAccess::ChooseIconSize(*Window.Inventory, 2);
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	ExpectSlotSizes(64, TEXT("Large (64)"));
	const int32 LargeEmptyCount = FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container);

	FAcInventoryWidgetTestAccess::ChooseIconSize(*Window.Inventory, 0);
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	ExpectSlotSizes(32, TEXT("Small (32)"));
	if (FApp::CanEverRender())
	{
		TestTrue(FString::Printf(TEXT("Small fits more slots in the view than Large (%d > %d)"),
			FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container), LargeEmptyCount),
			FAcExternalContainerWidgetTestAccess::EmptySlotCount(Container) > LargeEmptyCount);
	}
	TestTrue(TEXT("WrapSizeForWidth floor tracks the slot size"),
		UAcExternalContainerWidget::WrapSizeForWidth(40.0f, 64) >
		UAcExternalContainerWidget::WrapSizeForWidth(40.0f, 32));
	return true;
}

// #8710: ExternalContainer fits its height to its occupied rows (1..3) with >= 14 units of bottom
// clearance for ACUI's overhanging slot glow and no spurious scrollbar, scrolls overflow past 3 rows,
// and permits shrinking down to its smaller 120-unit minimum height while scrolling.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerContentDrivenSizingAndMinimumTest,
	"Mattekar.UI.ExternalContainer.ContentDrivenSizingAndMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerContentDrivenSizingAndMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted sizing checks are skipped"));
		return true;
	}
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("ExternalContainer"));
	USizeBox* Frame = Window.Find<USizeBox>(TEXT("ContainerFrame"));
	UScrollBox* ItemScroll = Window.Find<UScrollBox>(TEXT("ContainerScroll"));
	UWrapBox* ItemGrid = Window.Find<UWrapBox>(TEXT("ContainerItems"));
	if (!TestTrue(TEXT("the container exposes frame, scroll box and grid"),
		Descriptor != nullptr && Frame != nullptr && ItemScroll != nullptr && ItemGrid != nullptr))
	{
		return false;
	}
	const auto PaintSettled = [&Window]()
	{
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
	};

	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, ThreeCoins());
	PaintSettled();
	const float OneRowHeight = Frame->GetHeightOverride();
	TestTrue(FString::Printf(TEXT("one row fits compactly (%.1f <= 140)"), OneRowHeight), OneRowHeight <= 140.0f);
	const UScrollBoxSlot* GridScrollSlot = Cast<UScrollBoxSlot>(ItemGrid->Slot);
	const float ScrollHeight = static_cast<float>(ItemScroll->GetCachedGeometry().GetLocalSize().Y);
	TestTrue(FString::Printf(TEXT("scroll viewport keeps >= 14 units below row 0 (%.1f - 48 >= 14)"), ScrollHeight),
		ScrollHeight - 48.0f >= AcInventoryWidgetParts::SlotBottomPadding - 0.5f);
	TestTrue(FString::Printf(TEXT("one fitted row shows no scrollbar (end %.2f <= 0.5)"), ItemScroll->GetScrollOffsetOfEnd()),
		ItemScroll->GetScrollOffsetOfEnd() <= 0.5f);

	// Shrinking a 1-row container all the way to its 120 minimum must NOT show a scrollbar for empty padding.
	TestTrue(FString::Printf(TEXT("minimum height is 120 (got %.1f)"), Descriptor->MinSize.Y),
		FMath::IsNearlyEqual(Descriptor->MinSize.Y, 120.0, 0.5));
	Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	PaintSettled();
	TestTrue(FString::Printf(TEXT("one row at minimum height shows no scrollbar (end %.2f <= 0.5)"),
		ItemScroll->GetScrollOffsetOfEnd()), ItemScroll->GetScrollOffsetOfEnd() <= 0.5f);
	// Restore fitted height so auto-fit grows cleanly for subsequent snapshots.
	Frame->SetHeightOverride(OneRowHeight);
	PaintSettled();

	// 20 items fill two rows at 760w: height grows by one row and stays unclipped without scrolling.
	TArray<FAcUiInventoryItem> TwoRows;
	TwoRows.Reserve(20);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		TwoRows.Add(MakeItem(CoinIid + Index, *FString::Printf(TEXT("Coin %d"), Index), RootIid, Index));
	}
	PublishContainer(Window.Model(), 21, TwoRows);
	PaintSettled();
	const float TwoRowHeight = Frame->GetHeightOverride();
	TestTrue(FString::Printf(TEXT("two rows grow taller than one row (%.1f vs %.1f)"), TwoRowHeight, OneRowHeight),
		TwoRowHeight >= OneRowHeight + 40.0f && TwoRowHeight <= OneRowHeight + 60.0f);
	TestTrue(FString::Printf(TEXT("two fitted rows show no scrollbar (end %.2f <= 0.5)"), ItemScroll->GetScrollOffsetOfEnd()),
		ItemScroll->GetScrollOffsetOfEnd() <= 0.5f);

	// 60 items exceed three rows: auto-fit caps at 3 rows, scrolls the rest, and keeps >= 14 units of bottom padding.
	TArray<FAcUiInventoryItem> Overflow;
	Overflow.Reserve(60);
	for (int32 Index = 0; Index < 60; ++Index)
	{
		Overflow.Add(MakeItem(CoinIid + Index, *FString::Printf(TEXT("Loot %d"), Index), RootIid, Index));
	}
	PublishContainer(Window.Model(), 22, Overflow);
	PaintSettled();
	const float ThreeRowHeight = Frame->GetHeightOverride();
	TestTrue(FString::Printf(TEXT("overflow caps near three rows (%.1f <= 240)"), ThreeRowHeight),
		ThreeRowHeight > TwoRowHeight + 20.0f && ThreeRowHeight <= 240.0f);
	TestTrue(FString::Printf(TEXT("overflow grid scrolls (end %.1f > 1)"), ItemScroll->GetScrollOffsetOfEnd()),
		ItemScroll->GetScrollOffsetOfEnd() > 1.0f);
	TestTrue(TEXT("scrolling grid keeps >= 14 units of bottom padding for ACUI's slot glow"),
		GridScrollSlot != nullptr && GridScrollSlot->GetPadding().Bottom >= AcInventoryWidgetParts::SlotBottomPadding - 0.1f);

	// Shrinking an overflowing container to its 120 minimum keeps it scrollable.
	Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	PaintSettled();
	TestTrue(TEXT("at minimum height, an overflowing grid still scrolls"), ItemScroll->GetScrollOffsetOfEnd() > 1.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
