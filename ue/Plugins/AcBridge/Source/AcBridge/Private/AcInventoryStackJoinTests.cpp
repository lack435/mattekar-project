#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "Kit/AcUiItemSlot.h"
#include "ac_bridge_protocol.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcInventoryTestAccess.h"
#include "Blueprint/WidgetTree.h"

// #10294: a carried stack put in another pack joins the first stack of its kind there with room for all of it, as
// retail's AttemptAutoMerge does, by every way into the pack: its button, an empty slot, the window's ground, the
// item's menu, part of a stack, and each of several items dragged together. Otherwise it goes in as any item does.

namespace AcInventoryStackJoinTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 CarriedIid = 0x80000501;
	constexpr int64 NearlyFullIid = 0x80000502;
	constexpr int64 FitsIid = 0x80000503;
	constexpr int64 LaterIid = 0x80000504;
	constexpr int64 SecondIid = 0x80000505;
	constexpr int64 AxeIid = 0x80000506;

	FAcUiInventoryItem Arrows(int64 Iid, int64 ParentIid, int32 Ordinal, int32 Count)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, TEXT("Arrow"), ParentIid, Ordinal, Count);
		Item.Wcid = 300;
		Item.MaxStackSize = 100;
		return Item;
	}

	/** 10 arrows in From; To holds 95, 20 and 5 arrows, in that order. The sack takes SackCapacity items. */
	TArray<FAcUiInventoryItem> Quivers(int64 From, int64 To, int32 Carried = 10, int32 SackCapacity = 24)
	{
		return {MakePack(PackIid, TEXT("Synthetic Sack"), 0, SackCapacity), Arrows(CarriedIid, From, 0, Carried),
			Arrows(LaterIid, To, 2, 5), Arrows(NearlyFullIid, To, 0, 95), Arrows(FitsIid, To, 1, 20)};
	}

	UDragDropOperation* Drag(UAcInventoryWidget& Inventory, TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Inventory);
		Operation->PrimaryIid = Iids[0];
		Operation->SourceIids = MoveTemp(Iids);
		return Operation;
	}

	bool IsJoin(const FAcInventoryOperationRequest& Request, int64 Source, int64 Target, uint32 Quantity)
	{
		return Request.Action == AC_INVENTORY_ACTION_MERGE && Request.SourceIid == static_cast<uint32>(Source) &&
			Request.TargetIid == static_cast<uint32>(Target) && Request.Quantity == Quantity;
	}

	bool IsMove(const FAcInventoryOperationRequest& Request, int64 Source, int64 Destination, uint32 Ordinal)
	{
		return Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == static_cast<uint32>(Source) &&
			Request.DestinationIid == static_cast<uint32>(Destination) && Request.OrdinalOrWieldLocation == Ordinal;
	}

	/** Publish Items, run Act, and return the one request it sent (Action 0 when it was not one), settled. */
	FAcInventoryOperationRequest SentBy(FAutomationTestBase& Test, FSinkWindow& Window, const TCHAR* What,
		TArray<FAcUiInventoryItem> Items, TFunctionRef<void()> Act)
	{
		Publish(Window.Model(), MoveTemp(Items));
		// The new snapshot ends the move before this one, which a pack's button runs as a one-item bulk move.
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		const int32 Before = Window.Sent.Num();
		Act();
		if (!Test.TestEqual(FString::Printf(TEXT("%s: one request"), What), Window.Sent.Num(), Before + 1))
		{
			return {};
		}
		const FAcInventoryOperationRequest Request = Window.Sent.Last();
		Window.Domain->CancelBulkMove();
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Request, AC_INVENTORY_OPERATION_SUCCEEDED));
		return Request;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDropJoinsStackTest,
	"Mattekar.UI.Inventory.PackDropJoinsStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDropJoinsStackTest::RunTest(const FString&)
{
	using namespace AcInventoryStackJoinTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto Carried = [&Inventory]() { return Drag(Inventory, {CarriedIid}); };
	const auto OnPackButton = [&Inventory, &Carried](int32 Pack)
	{
		return [&Inventory, &Carried, Pack]()
		{
			const TArray<UAcUiItemSlot*> Packs = FAcInventoryWidgetTestAccess::PackSlots(Inventory);
			if (Packs.IsValidIndex(Pack))
			{
				FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *Packs[Pack], Carried());
			}
		};
	};

	// The first with room for all ten: past the 95, before the 5.
	TestTrue(TEXT("a side pack's button: into its first stack with room"),
		IsJoin(SentBy(*this, Window, TEXT("side pack"), Quivers(PlayerIid, PackIid), OnPackButton(1)), CarriedIid, FitsIid, 10u));
	TestTrue(TEXT("the main pack's button too"),
		IsJoin(SentBy(*this, Window, TEXT("main pack"), Quivers(PackIid, PlayerIid), OnPackButton(0)), CarriedIid, FitsIid, 10u));

	// The sack is open; the carried stack is in the main pack.
	Publish(Window.Model(), Quivers(PlayerIid, PackIid));
	Inventory.SelectContainer(PackIid);
	TestTrue(TEXT("an empty slot of the open pack"),
		IsJoin(SentBy(*this, Window, TEXT("empty slot"), Quivers(PlayerIid, PackIid),
			[&]() { Inventory.DropOnEmptyCell(Carried()); }), CarriedIid, FitsIid, 10u));
	TestTrue(TEXT("the item's Move to the Open Pack"),
		IsJoin(SentBy(*this, Window, TEXT("menu"), Quivers(PlayerIid, PackIid),
			[&]() { Inventory.ExecuteItemAction(CarriedIid, EAcInventoryItemAction::Move); }), CarriedIid, FitsIid, 10u));
	Window.Domain->SetStackSplit(CarriedIid, 4);
	TestTrue(TEXT("part of the stack: that many join the first with room for them, the 95"),
		IsJoin(SentBy(*this, Window, TEXT("split"), Quivers(PlayerIid, PackIid), OnPackButton(1)), CarriedIid, NearlyFullIid, 4u));
	Window.Domain->ClearStackSplit();

	// Room for only a part of it: it stays whole and goes in at the pack's end.
	TestTrue(TEXT("a stack that fits none whole goes in as an item does"),
		IsMove(SentBy(*this, Window, TEXT("too big"), Quivers(PlayerIid, PackIid, 96), OnPackButton(1)), CarriedIid, PackIid, 3u));
	TArray<FAcUiInventoryItem> OtherKind = Quivers(PlayerIid, PackIid);
	OtherKind[1].Wcid = 301;
	TestTrue(TEXT("another kind too"),
		IsMove(SentBy(*this, Window, TEXT("another kind"), OtherKind, OnPackButton(1)), CarriedIid, PackIid, 3u));

	// Within its own pack nothing joins by itself: a stack split there stays split, and the empty slot only moves.
	Window.Domain->SetStackSplit(FitsIid, 4);
	const FAcInventoryOperationRequest OwnSplit = SentBy(*this, Window, TEXT("split in its own pack"), Quivers(PlayerIid, PackIid),
		[&]() { Inventory.DropOnEmptyCell(Drag(Inventory, {FitsIid})); });
	TestTrue(TEXT("part of a stack in its own pack is a new stack"), OwnSplit.Action == AC_INVENTORY_ACTION_SPLIT &&
		OwnSplit.Quantity == 4u);
	Window.Domain->ClearStackSplit();
	TestTrue(TEXT("a whole one goes to the pack's end"),
		IsMove(SentBy(*this, Window, TEXT("own pack"), Quivers(PlayerIid, PackIid),
			[&]() { Inventory.DropOnEmptyCell(Drag(Inventory, {FitsIid})); }), FitsIid, PackIid, 2u));

	// A stack offered in a trade takes nothing in (retail's merge refuses it): the next with room does.
	FAcUiTrade Trade;
	Trade.bOpen = true;
	Trade.SelfItems = {Arrows(FitsIid, PackIid, 1, 20)};
	Window.Model().ReplaceTrade(MoveTemp(Trade));
	TestTrue(TEXT("a stack in a trade is passed over"),
		IsJoin(SentBy(*this, Window, TEXT("in a trade"), Quivers(PlayerIid, PackIid), OnPackButton(1)), CarriedIid, LaterIid, 10u));
	Window.Model().ReplaceTrade({});
	return true;
}

// Laid out: the window's ground, the place past the last item and one the player chose, and what a full pack's button shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryOpenPackGroundJoinsStackTest,
	"Mattekar.UI.Inventory.OpenPackGroundJoinsStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryOpenPackGroundJoinsStackTest::RunTest(const FString&)
{
	using namespace AcInventoryStackJoinTests;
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
	// The sack holds its three stacks and no more.
	Publish(Window.Model(), Quivers(PlayerIid, PackIid, 10, 3));
	Inventory.SelectContainer(PackIid);
	Window.Paint();
	const UWidget* Caption = Inventory.WidgetTree->FindWidget(TEXT("InventoryPackCaption"));
	const TArray<UAcUiItemSlot*> Packs = FAcInventoryWidgetTestAccess::PackSlots(Inventory);
	if (!TestTrue(TEXT("the caption, the packs and the stacks are laid out"), Caption != nullptr && Packs.Num() == 2 &&
		Window.Slot(FitsIid) != nullptr && Window.Slot(LaterIid) != nullptr))
	{
		return false;
	}
	const FGeometry& CaptionGeometry = Caption->GetCachedGeometry();
	const FVector2D Ground = CaptionGeometry.LocalToAbsolute(CaptionGeometry.GetLocalSize() * 0.5);
	const FVector2D PastLast = Window.At(LaterIid, 1.0, 0.5) + FVector2D(2.0, 0.0);
	const FGeometry& PackGeometry = Packs[1]->GetCachedGeometry();
	const FVector2D OnPack = PackGeometry.LocalToAbsolute(PackGeometry.GetLocalSize() * 0.5);

	Window.Over(Drag(Inventory, {CarriedIid}), OnPack);
	TestEqual(TEXT("a full pack with a stack it joins takes it"), Packs[1]->GetDropFeedback(), EAcUiItemSlotDrop::Into);
	// Laid out again first: the drop finds what is under it by the geometry of what was just published.
	const auto DropAt = [&Inventory, &Window](const FVector2D& Place)
	{
		return [&Inventory, &Window, Place]()
		{
			Window.Paint();
			FAcInventoryWidgetTestAccess::DropAt(Inventory, Drag(Inventory, {CarriedIid}), Place);
		};
	};
	TestTrue(TEXT("the window's ground"),
		IsJoin(SentBy(*this, Window, TEXT("ground"), Quivers(PlayerIid, PackIid, 10, 3), DropAt(Ground)), CarriedIid, FitsIid, 10u));
	TestTrue(TEXT("past the last item"),
		IsJoin(SentBy(*this, Window, TEXT("past the last"), Quivers(PlayerIid, PackIid, 10, 3), DropAt(PastLast)), CarriedIid, FitsIid, 10u));

	Publish(Window.Model(), Quivers(PlayerIid, PackIid, 96, 3));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Paint();
	Window.Over(Drag(Inventory, {CarriedIid}), OnPack);
	TestEqual(TEXT("a full pack refuses one that joins none"), Packs[1]->GetDropFeedback(), EAcUiItemSlotDrop::Reject);

	// On the leading half of an item of another kind the player chose the place: it goes there and joins nothing.
	TArray<FAcUiInventoryItem> WithAxe = Quivers(PlayerIid, PackIid);
	WithAxe.Add(MakeItem(AxeIid, TEXT("Axe"), PackIid, 3));
	Publish(Window.Model(), WithAxe);
	Window.Paint();
	const FVector2D OnAxe = Window.At(AxeIid, 0.25, 0.5);
	TestTrue(TEXT("before the axe"),
		IsMove(SentBy(*this, Window, TEXT("before the axe"), WithAxe, DropAt(OnAxe)), CarriedIid, PackIid, 3u));
	return true;
}

// Several dragged together: each joins its stack or takes a place, one request after another, and a stack that
// moved in takes the next one of its kind.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySelectionDropJoinsStacksTest,
	"Mattekar.UI.Inventory.SelectionDropJoinsStacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySelectionDropJoinsStacksTest::RunTest(const FString&)
{
	using namespace AcInventoryStackJoinTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	uint64 Generation = 5000;
	const auto PublishNext = [&Window, &Generation](TArray<FAcUiInventoryItem> Items)
	{
		Window.Model().ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, ++Generation, 500, 10000, 0,
			90, 5, 102, 7, Items.Num(), 0, Items.Num(), MoveTemp(Items));
	};
	const auto Settle = [&Window, &Generation]()
	{
		FAcUiInventoryOperationResult Done = Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED);
		Done.ObservedInventoryGeneration = static_cast<int64>(Generation);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Done);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	};
	// Room in the sack for one more: the axe takes it, both arrow stacks join the one there.
	const FAcUiInventoryItem Sack = MakePack(PackIid, TEXT("Synthetic Sack"), 0, 2);
	const FAcUiInventoryItem Axe = MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 1);
	const FAcUiInventoryItem Second = Arrows(SecondIid, PlayerIid, 2, 30);
	PublishNext({Sack, Arrows(CarriedIid, PlayerIid, 0, 10), Axe, Second, Arrows(FitsIid, PackIid, 0, 20)});
	Window.Inventory->DropInventoryOperation(Drag(*Window.Inventory, {CarriedIid, AxeIid, SecondIid}), PackIid);
	TestEqual(TEXT("all three are planned"), Window.Domain->GetBulkMoveStatus().PlannedOperations, 3);
	if (!TestEqual(TEXT("one request at a time"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the first stack joins"), IsJoin(Window.Sent[0], CarriedIid, FitsIid, 10u));
	PublishNext({Sack, Axe, Second, Arrows(FitsIid, PackIid, 0, 30)});
	Settle();
	if (!TestEqual(TEXT("then the axe"), Window.Sent.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("into the free place"), IsMove(Window.Sent[1], AxeIid, PackIid, 1u));
	FAcUiInventoryItem Moved = Axe;
	Moved.ParentIid = PackIid;
	PublishNext({Sack, Moved, Second, Arrows(FitsIid, PackIid, 0, 30)});
	Settle();
	if (!TestEqual(TEXT("then the second stack"), Window.Sent.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("which joins too, the pack now full"), IsJoin(Window.Sent[2], SecondIid, FitsIid, 30u));
	// The game's answer never comes, but the stack is gone from the snapshot: it joined.
	FAcUiInventoryOperationResult Late = Answer(Window.Sent[2], AC_INVENTORY_OPERATION_TIMED_OUT);
	Late.ObservedInventoryGeneration = static_cast<int64>(Generation + 1);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Late);
	PublishNext({Sack, Moved, Arrows(FitsIid, PackIid, 0, 60)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("a join whose answer timed out counts once the stack is gone"),
		Window.Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Completed &&
		Window.Domain->GetBulkMoveStatus().CompletedOperations == 3);

	// Two stacks of a kind the pack has none of: the first takes the last place, the second joins it there.
	PublishNext({MakePack(PackIid, TEXT("Synthetic Sack"), 0, 1), Arrows(CarriedIid, PlayerIid, 0, 10), Second});
	Window.Inventory->DropInventoryOperation(Drag(*Window.Inventory, {CarriedIid, SecondIid}), PackIid);
	TestEqual(TEXT("both fit in the one place"), Window.Domain->GetBulkMoveStatus().PlannedOperations, 2);
	if (TestEqual(TEXT("one more request"), Window.Sent.Num(), 4))
	{
		TestTrue(TEXT("the first moves in"), IsMove(Window.Sent[3], CarriedIid, PackIid, 0u));
		PublishNext({MakePack(PackIid, TEXT("Synthetic Sack"), 0, 1), Arrows(CarriedIid, PackIid, 0, 10), Second});
		Settle();
		TestTrue(TEXT("the second joins it"), Window.Sent.Num() == 5 && IsJoin(Window.Sent[4], SecondIid, CarriedIid, 30u));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
