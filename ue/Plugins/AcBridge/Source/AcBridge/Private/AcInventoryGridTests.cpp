#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidgetParts.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Debugging/SlateDebugging.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20b: the grid's empty slots. One shows after its items for every free slot in the pack
// (#3485, as retail; the scroll bar reaches those past the view; none in a full pack), and a drop
// on one lands at the pack's end: an owned item moves there, a loot item is taken there, a worn one
// leaves the doll for it, and with every pack shown as one an item coming in goes to the first pack
// with room while an owned one only changes the player's order. A pack is refused among the items; an
// empty pack slot takes a container's pack.

namespace AcInventoryGridTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 AxeIid = 0x80000101;
	constexpr int64 BowIid = 0x80000102;
	constexpr int64 CapIid = 0x80000103;
	constexpr int64 ClubIid = 0x80000104;
	constexpr int64 ScrollIid = 0x80000105;
	constexpr int64 RootIid = 0x80001000;
	constexpr int64 CoinIid = 0x80001001;
	constexpr int64 ChestPackIid = 0x80001002;
	constexpr int32 Session = 9;

	/** A complete snapshot whose main pack holds MainCapacity items. */
	void PublishRoom(UAcUiInventoryModel& Model, TArray<FAcUiInventoryItem> Items, int32 MainCapacity)
	{
		static uint64 Generation = 1000;
		Model.ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, ++Generation, 500, 10000, 0,
			90, 5, MainCapacity, 7, Items.Num(), 0, Items.Num(), MoveTemp(Items));
	}

	/** The main pack's three items, a worn club, and the sack (room for 24) with a scroll in it. */
	TArray<FAcUiInventoryItem> Kit()
	{
		FAcUiInventoryItem Club = MakeItem(ClubIid, TEXT("Club"), PlayerIid, 0);
		Club.bWielded = true;
		Club.CurrentWieldLocation = 0x100000;
		return {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), MakeItem(BowIid, TEXT("Bow"), PlayerIid, 1),
			MakeItem(CapIid, TEXT("Cap"), PlayerIid, 2), Club, MakePack(SackIid, TEXT("Synthetic Sack"), 0),
			MakeItem(ScrollIid, TEXT("Scroll"), SackIid, 0)};
	}

	/** An open chest holding a coin and a pack. */
	void PublishChest(UAcUiInventoryModel& Model)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = true;
		Container.Generation = 50;
		Container.RootIid = RootIid;
		Container.SessionGeneration = Session;
		Container.ItemCapacity = 120;
		Container.ContainerCapacity = 1;
		Container.Name = TEXT("Chest");
		FAcUiInventoryItem Pack = MakeItem(ChestPackIid, TEXT("Chest Pack"), RootIid, 0);
		Pack.bContainerSlot = true;
		Pack.ItemCapacity = 24;
		Model.ReplaceExternalSnapshot(Container, {MakeItem(CoinIid, TEXT("Coin"), RootIid, 0), Pack});
	}

	UDragDropOperation* Owned(UAcInventoryWidget& Inventory, TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Inventory);
		Operation->PrimaryIid = Iids[0];
		Operation->SourceIids = MoveTemp(Iids);
		return Operation;
	}

	UDragDropOperation* Loot(UAcInventoryWidget& Inventory, int64 Iid)
	{
		UAcExternalInventoryDragOperation* Operation = NewObject<UAcExternalInventoryDragOperation>(&Inventory);
		Operation->SourceIid = Iid;
		Operation->SourceRootIid = RootIid;
		Operation->SourceSessionGeneration = Session;
		return Operation;
	}

	bool Sent(const FAcInventoryOperationRequest& Request, int32 Action, int64 Source, int64 Destination, uint32 Ordinal)
	{
		return static_cast<int32>(Request.Action) == Action && Request.SourceIid == static_cast<uint32>(Source) &&
			Request.DestinationIid == static_cast<uint32>(Destination) && Request.OrdinalOrWieldLocation == Ordinal;
	}

	FVector2D Middle(const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
	}
}

// The fill-the-view rule the salvage, trade, housing and container grids keep: empty slots fill the view after
// the items, one more once the items fill it, never more than the room left, none when full. Then the
// Inventory's own grid (#3485): as retail, an empty slot for every free slot in the pack, past the view (the
// scroll bar reaches them), none in a full pack; every pack as one counts the room in all of them. A resize
// changes neither the count nor any item.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEmptyCellsTest,
	"Mattekar.UI.Inventory.EmptyCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEmptyCellsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGridTests;
	using AcInventoryWidgetParts::EmptyCellCount;
	TestEqual(TEXT("three items in a view of 8 x 10: 77 empty slots fill it"), EmptyCellCount(3, 8, 10, 99, false), 77);
	TestEqual(TEXT("a full view: one more"), EmptyCellCount(80, 8, 10, 99, false), 1);
	TestEqual(TEXT("past it: still one"), EmptyCellCount(85, 8, 10, 99, false), 1);
	TestEqual(TEXT("never more than the room left"), EmptyCellCount(3, 8, 10, 5, false), 5);
	TestEqual(TEXT("none in a full pack"), EmptyCellCount(3, 8, 10, 0, false), 0);
	TestEqual(TEXT("before the grid is laid out: one"), EmptyCellCount(3, 8, 0, 99, false), 1);
	TestEqual(TEXT("a list: one empty row"), EmptyCellCount(5, 1, 10, 9, true), 1);
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out empty slots are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	PublishRoom(Window.Model(), Kit(), 102);
	Window.Paint();
	const int32 Columns = FAcInventoryWidgetTestAccess::GridColumns(Inventory);
	TArray<UAcUiItemSlot*> Cells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
	TestEqual(TEXT("the main pack's 99 free slots all show after its three items"), Cells.Num(), 99);
	TestTrue(TEXT("named by their place, empty, at the grid's size"), Cells.Num() > 0 &&
		Cells[0]->GetName() == TEXT("InventoryEmpty0") && Cells[0]->IsEmpty() && Cells[0]->GetTileSize() == 48);
	const UUniformGridSlot* FirstCell = Cells.Num() > 0 ? Cast<UUniformGridSlot>(Cells[0]->Slot) : nullptr;
	TestTrue(TEXT("the first follows the last item"), FirstCell != nullptr &&
		FirstCell->GetRow() * Columns + FirstCell->GetColumn() == 3);
	const UUniformGridSlot* LastCell = Cells.Num() > 0 ? Cast<UUniformGridSlot>(Cells.Last()->Slot) : nullptr;
	TestTrue(TEXT("the last is the pack's last slot"), LastCell != nullptr &&
		LastCell->GetRow() * Columns + LastCell->GetColumn() == 101);

	// A resize changes neither the empty slots nor any item; the grid scrolls through the slots past the view.
	const uint64 Rebuilds = FAcInventoryWidgetTestAccess::RebuildCount(Inventory);
	USizeBox* Frame = Find<USizeBox>(Inventory, TEXT("InventoryFrame"));
	if (TestNotNull(TEXT("the window's frame"), Frame))
	{
		Frame->SetHeightOverride(460.0f);
		Window.Paint();
		TestEqual(TEXT("a shorter window shows the same empty slots"), FAcInventoryWidgetTestAccess::EmptyCells(Inventory).Num(), 99);
		TestEqual(TEXT("with no item rebuilt"), FAcInventoryWidgetTestAccess::RebuildCount(Inventory), Rebuilds);
		const UScrollBox* Scroll = Find<UScrollBox>(Inventory, TEXT("InventoryItemScroll"));
		TestTrue(TEXT("and scrolls to the ones past its view"), Scroll != nullptr && Scroll->GetScrollOffsetOfEnd() > 0.0f);
	}

	// A pack one short of full: one empty slot; a full pack: none.
	TArray<FAcUiInventoryItem> Full;
	for (int32 Index = 0; Index < 40; ++Index)
	{
		Full.Add(MakeItem(0x80000400 + Index, *FString::Printf(TEXT("Item %d"), Index), PlayerIid, Index));
	}
	PublishRoom(Window.Model(), Full, 41);
	Window.Paint();
	TestEqual(TEXT("room for one: one"), FAcInventoryWidgetTestAccess::EmptyCells(Inventory).Num(), 1);
	PublishRoom(Window.Model(), Full, 40);
	Window.Paint();
	TestEqual(TEXT("a full pack: none"), FAcInventoryWidgetTestAccess::EmptyCells(Inventory).Num(), 0);

	// The sack, with room for 23 more.
	PublishRoom(Window.Model(), Kit(), 102);
	Inventory.SelectContainer(SackIid);
	Window.Paint();
	TestEqual(TEXT("an open side pack shows its own room"), FAcInventoryWidgetTestAccess::EmptyCells(Inventory).Num(), 23);
	// Every pack as one: the room in all of them (99 and 23).
	Window.Domain->SetOneBag(true);
	Inventory.RefreshPresentationPreferences();
	Window.Paint();
	TestEqual(TEXT("every pack as one shows the room in all of them"), FAcInventoryWidgetTestAccess::EmptyCells(Inventory).Num(), 122);
	return true;
}

// A drop on an empty slot lands at the pack's end: an owned item by an exact move (after the pack's
// last item), a loot item by an exact take at the pack's count, a worn one by an exact move out of the
// doll; several go into the open pack. Every pack as one: an item coming in goes to the first pack with
// room, and owned ones move only in the player's order (to its end). A pack is refused, with nothing
// sent; the slot shows which while the drag is over it. A faded (pending) item's fade stays with it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDropOnEmptyCellTest,
	"Mattekar.UI.Inventory.DropOnEmptyCell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDropOnEmptyCellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drop checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	PublishRoom(Window.Model(), Kit(), 102);
	PublishChest(Window.Model());
	Window.Paint();
	const TArray<UAcUiItemSlot*> Cells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
	if (!TestTrue(TEXT("the grid has empty slots"), Cells.Num() > 0))
	{
		return false;
	}
	const FVector2D OnCell = Middle(*Cells[0]);
	const auto Answer = [&Window]()
	{
		Window.Model().AppendOperationResult(AcInventoryWidgetTests::Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	};

	UDragDropOperation* Axe = Owned(Inventory, {AxeIid});
	Window.Over(Axe, OnCell);
	TestEqual(TEXT("an owned item over an empty slot: it takes it"), Cells[0]->GetDropFeedback(), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there"), Inventory.DropOnEmptyCell(Axe));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("an exact move to the main pack's end (index 2, once it has left index 0)"),
			Sent(Window.Sent[0], AC_INVENTORY_ACTION_MOVE_EXACT, AxeIid, PlayerIid, 2u));
		// While it runs the axe is faded; a rebuild that shows another item in its pooled widget drops the fade.
		const auto FirstTile = [&Inventory]() -> UAcUiItemSlot*
		{
			const TArray<TObjectPtr<UAcInventoryItemWidget>>& Items = FAcInventoryWidgetTestAccess::Items(Inventory);
			return Items.Num() > 0 && Items[0] && Items[0]->GetItemIid() != 0 ? Items[0]->GetTile() : nullptr;
		};
		TestTrue(TEXT("the moving axe is faded"), FirstTile() && FirstTile()->IsPending());
		FAcInventoryWidgetTestAccess::Search(Inventory, TEXT("Bow"));
		TestTrue(TEXT("its widget, showing the bow after a search, is not"), FirstTile() && !FirstTile()->IsPending());
		FAcInventoryWidgetTestAccess::Search(Inventory, TEXT(""));
		Window.Paint();
		TestTrue(TEXT("the axe again, still moving: faded"), FirstTile() && FirstTile()->IsPending());
		Answer();
	}
	TestEqual(TEXT("the verdict goes with the drop"), Cells[0]->GetDropFeedback(), EAcUiItemSlotDrop::None);

	UDragDropOperation* Coin = Loot(Inventory, CoinIid);
	Window.Over(Coin, OnCell);
	TestEqual(TEXT("a loot item over it: it takes it"), Cells[0]->GetDropFeedback(), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there"), Inventory.DropOnEmptyCell(Coin));
	if (TestEqual(TEXT("a second request"), Window.Sent.Num(), 2))
	{
		TestTrue(TEXT("an exact take into the main pack at its count (3)"),
			Sent(Window.Sent[1], AC_INVENTORY_ACTION_TAKE_EXACT, CoinIid, PlayerIid, 3u));
		Answer();
	}
	TestTrue(TEXT("the worn club dropped there"), Inventory.DropOnEmptyCell(Owned(Inventory, {ClubIid})));
	if (TestEqual(TEXT("a third request"), Window.Sent.Num(), 3))
	{
		TestTrue(TEXT("an exact move out of the doll to the main pack's end"),
			Sent(Window.Sent[2], AC_INVENTORY_ACTION_MOVE_EXACT, ClubIid, PlayerIid, 3u));
		Answer();
	}
	UDragDropOperation* ChestPack = Loot(Inventory, ChestPackIid);
	Window.Over(ChestPack, OnCell);
	TestEqual(TEXT("a pack over it: refused"), Cells[0]->GetDropFeedback(), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("its drop is taken"), Inventory.DropOnEmptyCell(ChestPack));
	TestEqual(TEXT("and sends nothing"), Window.Sent.Num(), 3);
	TestTrue(TEXT("the footer says where packs go"), Window.Footer().Contains(TEXT("pack column")));

	// Several, with the sack open: into it.
	Inventory.SelectContainer(SackIid);
	Window.Paint();
	TestTrue(TEXT("the axe and the bow dropped on the sack's grid"), Inventory.DropOnEmptyCell(Owned(Inventory, {AxeIid, BowIid})));
	TestTrue(TEXT("move into the sack"), Window.Sent.Num() == 4 && Window.Sent[3].Action == AC_INVENTORY_ACTION_MOVE_EXACT &&
		Window.Sent[3].DestinationIid == static_cast<uint32>(SackIid));
	Window.Domain->CancelBulkMove();
	Answer();

	// Every pack as one, the main pack full: an item coming in goes to the sack; an owned one only moves in My order.
	PublishRoom(Window.Model(), Kit(), 3);
	Window.Domain->SetOneBag(true);
	Inventory.RefreshPresentationPreferences();
	Window.Paint();
	TestTrue(TEXT("every pack as one, a loot item dropped on an empty slot"), Inventory.DropOnEmptyCell(Loot(Inventory, CoinIid)));
	if (TestEqual(TEXT("a request"), Window.Sent.Num(), 5))
	{
		TestTrue(TEXT("taken into the first pack with room, the sack, at its count (1)"),
			Sent(Window.Sent[4], AC_INVENTORY_ACTION_TAKE_EXACT, CoinIid, SackIid, 1u));
		Answer();
	}
	TestTrue(TEXT("the worn club too"), Inventory.DropOnEmptyCell(Owned(Inventory, {ClubIid})));
	if (TestEqual(TEXT("another request"), Window.Sent.Num(), 6))
	{
		TestTrue(TEXT("to the sack's end"), Sent(Window.Sent[5], AC_INVENTORY_ACTION_MOVE_EXACT, ClubIid, SackIid, 1u));
		Answer();
	}
	TestTrue(TEXT("an owned axe dropped there"), Inventory.DropOnEmptyCell(Owned(Inventory, {AxeIid})));
	TestEqual(TEXT("sends nothing"), Window.Sent.Num(), 6);
	TestTrue(TEXT("and ends the player's own order"), Window.ManualOrder().Num() > 0 && Window.ManualOrder().Last() == AxeIid);
	// Several owned items: to the end of My order, keeping their order there, and the slot shows so.
	UDragDropOperation* Pair = Owned(Inventory, {AxeIid, BowIid});
	Window.Paint();
	const TArray<UAcUiItemSlot*> OneBagCells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
	if (TestTrue(TEXT("the one-bag grid has empty slots"), OneBagCells.Num() > 0))
	{
		Window.Over(Pair, Middle(*OneBagCells[0]));
		TestEqual(TEXT("several owned items over an empty slot: it takes them"), OneBagCells[0]->GetDropFeedback(),
			EAcUiItemSlotDrop::Accept);
	}
	TestTrue(TEXT("the axe and the bow dropped there"), Inventory.DropOnEmptyCell(Pair));
	TestEqual(TEXT("sending nothing"), Window.Sent.Num(), 6);
	const TArray<int64> Order = Window.ManualOrder();
	TestTrue(TEXT("they end My order, the bow before the axe as they stood"), Order.Num() >= 2 &&
		Order.Last(1) == BowIid && Order.Last() == AxeIid);
	return true;
}

// An empty pack slot takes a container's pack, by an exact take into the main pack's first free pack
// slot, and shows so while it is over it; anything else it refuses, sending nothing. A pack's slot
// takes items into that pack, and refuses them when the pack is full; its drop-in mark shows where a drop goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEmptyPackSlotDropTest,
	"Mattekar.UI.Inventory.EmptyPackSlotDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEmptyPackSlotDropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drop checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	PublishRoom(Window.Model(), Kit(), 102);
	PublishChest(Window.Model());
	Window.Paint();
	const TArray<UAcUiItemSlot*> EmptyPacks = FAcInventoryWidgetTestAccess::EmptyPackSlots(Inventory);
	const TArray<UAcUiItemSlot*> Packs = FAcInventoryWidgetTestAccess::PackSlots(Inventory);
	if (!TestTrue(TEXT("six empty pack slots beside the sack"), EmptyPacks.Num() == 6 && Packs.Num() == 2))
	{
		return false;
	}
	UDragDropOperation* ChestPack = Loot(Inventory, ChestPackIid);
	Window.Over(ChestPack, Middle(*EmptyPacks[0]));
	TestEqual(TEXT("a container's pack over an empty pack slot: it takes it"), EmptyPacks[0]->GetDropFeedback(),
		EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there"), FAcInventoryWidgetTestAccess::DropOnEmptyPackSlot(Inventory, *EmptyPacks[0], ChestPack));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("an exact take into the main pack's first free pack slot (1, the sack has 0)"),
			Sent(Window.Sent[0], AC_INVENTORY_ACTION_TAKE_EXACT, ChestPackIid, PlayerIid, 1u));
		Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	UDragDropOperation* Axe = Owned(Inventory, {AxeIid});
	Window.Over(Axe, Middle(*EmptyPacks[0]));
	TestEqual(TEXT("an item over it: refused"), EmptyPacks[0]->GetDropFeedback(), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("its drop is taken"), FAcInventoryWidgetTestAccess::DropOnEmptyPackSlot(Inventory, *EmptyPacks[0], Axe));
	TestEqual(TEXT("sends nothing"), Window.Sent.Num(), 1);
	TestTrue(TEXT("and says why"), Window.Footer().Contains(TEXT("pack slot")));

	// A pack's slot: into it while it has room (its drop-in mark says so; the drag has no caption, ADR 0017 s9).
	Window.Over(Axe, Middle(*Packs[1]));
	TestEqual(TEXT("the axe over the sack: into it"), Packs[1]->GetDropFeedback(), EAcUiItemSlotDrop::Into);
	TestEqual(TEXT("its drop is the sack's"), FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *Packs[1], Axe), true);
	TestTrue(TEXT("a move into the sack"), Window.Sent.Num() == 2 && Window.Sent[1].Action == AC_INVENTORY_ACTION_MOVE_EXACT &&
		Window.Sent[1].DestinationIid == static_cast<uint32>(SackIid));
	Window.Domain->CancelBulkMove();
	Window.Model().AppendOperationResult(Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	Window.Over(Owned(Inventory, {AxeIid}), Middle(*Packs[0]));
	TestEqual(TEXT("over the main pack it is in already: nothing shows"), Packs[0]->GetDropFeedback(), EAcUiItemSlotDrop::None);
	TArray<FAcUiInventoryItem> FullSack = Kit();
	FullSack.Last(1).ItemCapacity = 1;
	PublishRoom(Window.Model(), FullSack, 102);
	Window.Paint();
	Window.Over(Owned(Inventory, {AxeIid}), Middle(*FAcInventoryWidgetTestAccess::PackSlots(Inventory)[1]));
	TestEqual(TEXT("a full sack refuses it"), FAcInventoryWidgetTestAccess::PackSlots(Inventory)[1]->GetDropFeedback(),
		EAcUiItemSlotDrop::Reject);
	return true;
}

// #2416: a rebuild of the grid (another icon size, another pack) moves its pooled slots and keeps their Slate
// widgets: no slot is taken out of the grid and built again. The slots a smaller pack does not show wait in
// the grid, collapsed, on the pitch's cell (so no row or column collapses), and show again on the same widgets.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryGridKeepsSlotWidgetsTest,
	"Mattekar.UI.Inventory.GridKeepsSlotWidgets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryGridKeepsSlotWidgetsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out grid checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	PublishRoom(Window.Model(), Kit(), 102);
	Window.Paint();
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Pool = FAcInventoryWidgetTestAccess::ItemPool(Inventory);
	const UUniformGridPanel* Grid = Find<UUniformGridPanel>(Inventory, TEXT("InventoryItemGrid"));
	const TArray<UAcUiItemSlot*> Cells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
	if (!TestTrue(TEXT("the main pack's three items and an empty slot show"), Grid != nullptr && Pool.Num() >= 3 &&
		FAcInventoryWidgetTestAccess::Items(Inventory).Num() == 3 && Cells.Num() > 0))
	{
		return false;
	}
	TArray<TWeakPtr<SWidget>> Built;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Built.Add(Pool[Index]->GetCachedWidget());
	}
	const TWeakPtr<SWidget> CellBuilt = Cells[0]->GetCachedWidget();
	const auto Kept = [&Pool, &Built]()
	{
		for (int32 Index = 0; Index < Built.Num(); ++Index)
		{
			if (!Built[Index].IsValid() || Built[Index].Pin() != Pool[Index]->GetCachedWidget())
			{
				return false;
			}
		}
		return true;
	};
	TestTrue(TEXT("each shown slot has its Slate widgets"), Kept() && CellBuilt.IsValid());

	const uint64 Rebuilds = FAcInventoryWidgetTestAccess::RebuildCount(Inventory);
	FAcInventoryWidgetTestAccess::ChooseIconSize(Inventory, 2);
	Window.Paint();
	TestTrue(TEXT("a new icon size rebuilds the grid"), FAcInventoryWidgetTestAccess::RebuildCount(Inventory) > Rebuilds);
	TestEqual(TEXT("its slots take the size"), Pool[0]->GetTile()->GetTileSize(), AcInventoryWidgetParts::IconSteps[2]);
	TestTrue(TEXT("on the Slate widgets they had"), Kept());
	TestTrue(TEXT("as the empty slots do"), CellBuilt.IsValid() && CellBuilt.Pin() == Cells[0]->GetCachedWidget());

	Inventory.SelectContainer(SackIid);
	Window.Paint();
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Shown = FAcInventoryWidgetTestAccess::Items(Inventory);
	TestTrue(TEXT("the sack shows its scroll"), Shown.Num() == 1 && Shown[0]->GetItemIid() == ScrollIid);
	const int32 Columns = FAcInventoryWidgetTestAccess::GridColumns(Inventory);
	for (int32 Index = 1; Index < 3; ++Index)
	{
		const UUniformGridSlot* Parked = Cast<UUniformGridSlot>(Pool[Index]->Slot);
		TestTrue(FString::Printf(TEXT("slot %d, not shown, waits in the grid, collapsed, on the pitch's cell"), Index),
			Parked != nullptr && Parked->Parent == Grid && Pool[Index]->GetVisibility() == ESlateVisibility::Collapsed &&
			Parked->GetRow() == 0 && Parked->GetColumn() == Columns - 1);
	}
	const TArray<UAcUiItemSlot*> SackCells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
	const UUniformGridSlot* FirstSackCell = SackCells.Num() > 0 ? Cast<UUniformGridSlot>(SackCells[0]->Slot) : nullptr;
	TestTrue(TEXT("the first empty slot follows the scroll"), FirstSackCell != nullptr &&
		FirstSackCell->GetRow() * Columns + FirstSackCell->GetColumn() == 1);

	Inventory.SelectContainer(PlayerIid);
	Window.Paint();
	TestTrue(TEXT("back in the main pack, its three items show again"), Shown.Num() == 3 &&
		Pool[1]->GetVisibility() != ESlateVisibility::Collapsed && Pool[2]->GetVisibility() != ESlateVisibility::Collapsed);
	TestTrue(TEXT("on the Slate widgets they were built with"), Kept());
	return true;
}

#if WITH_SLATE_DEBUGGING
// #2427: the open Inventory's body paints from Slate's cache. A frame in which nothing changed repaints none of its
// item slots; a slot whose state changes repaints, with the grid around it (#4010: never alone, so a slot the scroll
// box has culled stays unpainted rather than painting from the clip it last had, over a prompt or the toolbar), and a
// change from the game (a stack's count) still shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryIdlePaintsFromCacheTest,
	"Mattekar.UI.Inventory.IdlePaintsFromCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryIdlePaintsFromCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted cache checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	TArray<FAcUiInventoryItem> Items = Kit();
	Items[0].StackSize = 5;
	Items[0].MaxStackSize = 100;
	PublishRoom(Window.Model(), Items, 102);
	Window.Paint();

	// One window across frames, as the game viewport is (the fixture's paint builds a new window each time).
	const FIntPoint Size(1920, 1080);
	const TSharedRef<SVirtualWindow> Host = SNew(SVirtualWindow).Size(FVector2D(Size));
	Host->SetContent(Window.Viewport.Layer);
	const TUniquePtr<FHittestGrid> HitTestGrid = MakeUnique<FHittestGrid>();
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true);
	ON_SCOPE_EXIT
	{
		FlushRenderingCommands();
		Target->ReleaseResource();
		BeginCleanup(Renderer);
		Host->SetContent(SNullWidget::NullWidget);
	};
	TMap<const SWidget*, FString> Tiles;
	for (const TObjectPtr<UAcInventoryItemWidget>& Item : FAcInventoryWidgetTestAccess::Items(Inventory))
	{
		if (Item && Item->GetTile())
		{
			Tiles.Add(Item->GetTile()->GetCachedWidget().Get(), Item->GetName());
		}
	}
	for (UAcUiItemSlot* Cell : FAcInventoryWidgetTestAccess::EmptyCells(Inventory))
	{
		Tiles.Add(Cell->GetCachedWidget().Get(), Cell->GetName());
	}
	if (!TestTrue(TEXT("the main pack's items and its empty slots show"), Tiles.Num() > 3))
	{
		return false;
	}
	TArray<FString> Painted;
	int32 Widgets = 0;
	// #4010: the bottom of the clip ClipWatch paints inside, each time it paints.
	const SWidget* ClipWatch = nullptr;
	TArray<float> ClipBottoms;
	const FDelegateHandle Watch = FSlateDebugging::BeginWidgetPaint.AddLambda(
		[&Tiles, &Painted, &Widgets, &ClipWatch, &ClipBottoms](const SWidget* Widget, const FPaintArgs&, const FGeometry&,
			const FSlateRect&, const FSlateWindowElementList& Elements, int32)
		{
			++Widgets;
			if (const FString* Name = Tiles.Find(Widget))
			{
				Painted.Add(*Name);
			}
			if (Widget == ClipWatch)
			{
				const TOptional<FSlateClippingState> Clip = Elements.GetClippingState();
				ClipBottoms.Add(Clip.IsSet() && Clip->ScissorRect.IsSet()
					? Clip->ScissorRect->GetBoundingBox().Bottom : TNumericLimits<float>::Max());
			}
		});
	ON_SCOPE_EXIT { FSlateDebugging::BeginWidgetPaint.Remove(Watch); };
	const auto PaintFrames = [&](int32 Frames)
	{
		Painted.Reset();
		Widgets = 0;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Renderer->DrawWindow(Target, *HitTestGrid, Host, 1.0f, FVector2D(Size), 0.016f);
		}
		FlushRenderingCommands();
	};
	// The window's first frames lay it out and fill the cache.
	PaintFrames(3);
	PaintFrames(3);
	TestTrue(TEXT("idle frames still paint the viewport"), Widgets > 0);
	TestEqual(FString::Printf(TEXT("idle frames repaint no item slot (%s)"), *FString::Join(Painted, TEXT(", "))),
		Painted.Num(), 0);

	UAcInventoryItemWidget* Axe = Window.Slot(AxeIid);
	UAcInventoryItemWidget* Bow = Window.Slot(BowIid);
	if (!TestTrue(TEXT("the axe and the bow show"), Axe && Bow && Axe->GetTile() && Bow->GetTile()))
	{
		return false;
	}
	Bow->SetSelected(true);
	PaintFrames(2);
	TestTrue(TEXT("a slot selected repaints"), Painted.Contains(Bow->GetName()));
	TestTrue(TEXT("through its grid (its neighbour with it)"), Painted.Contains(Axe->GetName()));
	Bow->SetSelected(false);
	PaintFrames(2);

	// #4010: the empty cell lowest in the grid's view, pushed out of it when a prompt opens under the grid (the settle
	// paints the body uncached, which leaves it out). Changed then, it paints within the grid's view: repainted alone it
	// painted with the clip it had before, over the prompt.
	UScrollBox* Scroll = FAcInventoryWidgetTestAccess::ItemScroll(Inventory);
	UAcUiConfirmation* Prompt = FAcInventoryWidgetTestAccess::Prompt(Inventory);
	if (!TestNotNull(TEXT("the grid's scroll box"), Scroll) || !TestNotNull(TEXT("the prompt"), Prompt))
	{
		return false;
	}
	const FSlateRect ViewBefore = Scroll->GetCachedGeometry().GetLayoutBoundingRect();
	UAcUiItemSlot* Low = nullptr;
	FSlateRect LowRect;
	for (UAcUiItemSlot* Cell : FAcInventoryWidgetTestAccess::EmptyCells(Inventory))
	{
		const FSlateRect Rect = Cell->GetCachedGeometry().GetLayoutBoundingRect();
		if (Rect.Top < ViewBefore.Bottom && Rect.Bottom > ViewBefore.Top && (!Low || Rect.Top > LowRect.Top))
		{
			Low = Cell;
			LowRect = Rect;
		}
	}
	if (!TestNotNull(TEXT("an empty cell in the grid's view"), Low))
	{
		return false;
	}
	ON_SCOPE_EXIT { Prompt->Dismiss(); };
	Prompt->AskText(FText::FromString(TEXT("Inscribe the cap:")), FText::FromString(TEXT("Inscribe")), TEXT("Mine"));
	PaintFrames(4);
	PaintFrames(3);
	const FSlateRect ViewAfter = Scroll->GetCachedGeometry().GetLayoutBoundingRect();
	if (!TestTrue(FString::Printf(TEXT("the prompt takes the cell out of the grid's view (cell top %.0f, view bottom %.0f)"),
		LowRect.Top, ViewAfter.Bottom), LowRect.Top >= ViewAfter.Bottom))
	{
		return false;
	}
	ClipWatch = Low->GetCachedWidget().Get();
	ClipBottoms.Reset();
	Low->SetDropFeedback(EAcUiItemSlotDrop::Reject);
	PaintFrames(2);
	ClipWatch = nullptr;
	TestTrue(TEXT("the change repaints it, with the grid"), ClipBottoms.Num() > 0);
	for (const float ClipBottom : ClipBottoms)
	{
		TestTrue(FString::Printf(TEXT("changed out of view, it paints only inside the grid's view (clip bottom %.0f, view %.0f)"),
			ClipBottom, ViewAfter.Bottom), ClipBottom <= ViewAfter.Bottom + 0.5f);
	}
	Low->SetDropFeedback(EAcUiItemSlotDrop::None);
	Prompt->Dismiss();
	PaintFrames(4);

	Items[0].StackSize = 12;
	PublishRoom(Window.Model(), Items, 102);
	PaintFrames(2);
	TestTrue(TEXT("a stack's new count from the game repaints its slot"), Painted.Contains(Axe->GetName()));
	TestEqual(TEXT("which shows it"), Axe->GetTile()->GetCountText().ToString(), FString(TEXT("12")));
	// The change's settle pass paints the body uncached, and the paint after it caches it again.
	PaintFrames(4);
	PaintFrames(3);
	TestEqual(FString::Printf(TEXT("then it is idle again (%s)"), *FString::Join(Painted, TEXT(", "))), Painted.Num(), 0);
	return true;
}
#endif // WITH_SLATE_DEBUGGING

#endif // WITH_DEV_AUTOMATION_TESTS
