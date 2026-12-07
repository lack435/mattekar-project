#include "AcExternalContainerWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcWorldObjectDragOperation.h"
#include "AcWorldTooltipDomain.h"

#include "AcExternalContainerTestFixture.h"

// #3491: a pack lying on the ground, opened in the loot window, is picked up by dragging the window's own icon of it
// to a pack slot, as retail's drag of the container's icon does: the whole pack, contents and all, by a pick-up of the
// ground object into one of the player's container slots (after the last pack, or a side pack's place). Among the
// items it is refused, and so is it with every pack slot taken. A chest or a corpse (stuck) does not drag.
// #3490: an object dragged straight off the ground in the 3D view takes the same drop: an item into a pack, at its end.

namespace AcExternalContainerRootDragTests
{
	using namespace AcExternalContainerWidgetTests;

	constexpr int64 SackIid = 0x80000210;
	constexpr int64 BagIid = 0x80000211;
	constexpr int64 AxeIid = 0x80000212;
	constexpr int64 SwordIid = 0x80000213;
	constexpr int64 DaggerIid = 0x80000300; // clear of the seven packs Carried(7) numbers from SackIid

	/** The open container's root lying on the ground: a pack (ClientFlags 0) or a chest (stuck). */
	void PublishRoot(UAcUiInventoryModel& Model, int64 Generation, bool bStuck)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = true;
		Container.Generation = Generation;
		Container.RootIid = RootIid;
		Container.SessionGeneration = Session;
		Container.ItemType = 0x200;
		Container.ClientFlags = bStuck ? 0x15 : 0;
		Container.ItemCapacity = 24;
		Container.Name = bStuck ? TEXT("Chest") : TEXT("Pack");
		Model.ReplaceExternalSnapshot(Container, ThreeCoins());
	}

	/** The player's main pack with an axe and Packs side packs (container slots 0.. in order). */
	TArray<FAcUiInventoryItem> Carried(int32 Packs)
	{
		TArray<FAcUiInventoryItem> Items = {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0)};
		for (int32 Index = 0; Index < Packs; ++Index)
		{
			FAcUiInventoryItem Pack = MakeItem(SackIid + Index, TEXT("Sack"), PlayerIid, Index, true);
			Pack.ItemCapacity = 24;
			Items.Add(Pack);
		}
		return Items;
	}

	UAcUiItemSlot* PackSlotOf(const UAcInventoryWidget& Inventory, int64 PackIid)
	{
		for (UAcUiItemSlot* Candidate : FAcInventoryWidgetTestAccess::PackSlots(Inventory))
		{
			if (Candidate != nullptr && Candidate->GetPayload().Id == PackIid)
			{
				return Candidate;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerGroundPackPickUpTest,
	"Mattekar.UI.ExternalContainer.GroundPackIconPicksUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerGroundPackPickUpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerRootDragTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, Carried(2));
	PublishRoot(Window.Model(), 20, false);
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const UAcWorldObjectDragOperation* Drag = Cast<UAcWorldObjectDragOperation>(
		FAcExternalContainerWidgetTestAccess::RootDrag(*Window.Container));
	if (!TestTrue(TEXT("a pack on the ground drags from its icon, as a pack off the ground"),
		Drag != nullptr && Drag->SourceIid == RootIid && Drag->bPack))
	{
		return false;
	}
	UDragDropOperation* Operation = const_cast<UAcWorldObjectDragOperation*>(Drag);
	const auto PickedUp = [&Window](uint32 Place)
	{
		const FAcInventoryOperationRequest& Request = Window.Sent.Last();
		return Request.Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD && Request.SourceIid == static_cast<uint32>(RootIid) &&
			Request.DestinationIid == PlayerIid && Request.OrdinalOrWieldLocation == Place && Request.Quantity == 1u;
	};

	TestEqual(TEXT("an empty pack slot shows Accept"),
		FAcInventoryWidgetTestAccess::EmptyPackSlotVerdict(Inventory, Operation), EAcUiItemSlotDrop::Accept);
	const TArray<UAcUiItemSlot*> Empty = FAcInventoryWidgetTestAccess::EmptyPackSlots(Inventory);
	TestTrue(TEXT("dropped there it is picked up after the last pack"), !Empty.IsEmpty() &&
		FAcInventoryWidgetTestAccess::DropOnEmptyPackSlot(Inventory, *Empty[0], Operation) && Window.Sent.Num() == 1 && PickedUp(2u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));

	UAcUiItemSlot* BagSlot = PackSlotOf(Inventory, BagIid);
	TestEqual(TEXT("a side pack's slot shows Accept"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Operation, BagIid), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there it takes that pack's place"), BagSlot != nullptr &&
		FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *BagSlot, Operation) && Window.Sent.Num() == 2 && PickedUp(1u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));

	TestTrue(TEXT("among the items it is refused"), Inventory.DropOnEmptyCell(Operation) && Window.Sent.Num() == 2);

	// Every pack slot taken: no room for another pack.
	PublishInventory(Window.Model(), 11, Carried(7));
	UAcUiItemSlot* MainSlot = PackSlotOf(Inventory, PlayerIid);
	TestEqual(TEXT("with every pack slot taken it shows Reject"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Operation, PlayerIid), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("and dropped it is refused, sending nothing"), MainSlot != nullptr &&
		FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *MainSlot, Operation) && Window.Sent.Num() == 2);

	// A chest stays where it is.
	PublishRoot(Window.Model(), 21, true);
	TestNull(TEXT("a stuck container's icon does not drag"), FAcExternalContainerWidgetTestAccess::RootDrag(*Window.Container));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWorldItemDragTest,
	"Mattekar.UI.ExternalContainer.WorldItemDragPicksUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWorldItemDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerRootDragTests;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, Carried(1));
	UAcInventoryWidget& Inventory = *Window.Inventory;

	TestNull(TEXT("an object the player carries does not drag from the world"),
		FAcInventoryWidgetTestAccess::WorldDrag(Inventory, AxeIid, 0x1));
	UDragDropOperation* Pack = FAcInventoryWidgetTestAccess::WorldDrag(Inventory, BagIid + 5, 0x200);
	const UAcWorldObjectDragOperation* PackDrag = Cast<UAcWorldObjectDragOperation>(Pack);
	TestTrue(TEXT("a pack on the ground drags as a pack"), PackDrag != nullptr && PackDrag->bPack);
	UDragDropOperation* Sword = FAcInventoryWidgetTestAccess::WorldDrag(Inventory, SwordIid, 0x1);
	const UAcWorldObjectDragOperation* SwordDrag = Cast<UAcWorldObjectDragOperation>(Sword);
	if (!TestTrue(TEXT("a sword on the ground drags as an item"),
		SwordDrag != nullptr && SwordDrag->SourceIid == SwordIid && !SwordDrag->bPack && SwordDrag->DefaultDragVisual != nullptr))
	{
		return false;
	}

	// Into the side pack's slot: picked up whole, at the end of that pack (empty: place 0).
	UAcUiItemSlot* SackSlot = PackSlotOf(Inventory, SackIid);
	TestEqual(TEXT("a pack's slot shows Into"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Sword, SackIid), EAcUiItemSlotDrop::Into);
	TestTrue(TEXT("dropped there it is picked up into that pack"), SackSlot != nullptr &&
		FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *SackSlot, Sword) && Window.Sent.Num() == 1);
	const auto Took = [&Window](int64 Iid, uint32 Container, uint32 Place)
	{
		const FAcInventoryOperationRequest& Request = Window.Sent.Last();
		return Request.Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD && Request.SourceIid == static_cast<uint32>(Iid) &&
			Request.DestinationIid == Container && Request.OrdinalOrWieldLocation == Place && Request.Quantity == 1u;
	};
	TestTrue(TEXT("as the whole take of one off the ground"), Took(SwordIid, static_cast<uint32>(SackIid), 0u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));

	// Dropped on the player's own character: an item to the end of the main pack (after the axe), a pack after the last.
	FAcInventoryWidgetTestAccess::DropOntoSelf(Inventory, Sword);
	TestTrue(TEXT("on the character an item goes to the end of the main pack"),
		Window.Sent.Num() == 2 && Took(SwordIid, PlayerIid, 1u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	FAcInventoryWidgetTestAccess::DropOntoSelf(Inventory, Pack);
	TestTrue(TEXT("and a pack after the last pack"), Window.Sent.Num() == 3 && Took(BagIid + 5, PlayerIid, 1u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishInventory(Window.Model(), 11, Carried(7));
	FAcInventoryWidgetTestAccess::DropOntoSelf(Inventory, Pack);
	TestEqual(TEXT("with every pack slot taken a pack is refused"), Window.Sent.Num(), 3);

	// The bridge named its icon: the drag shows it.
	const UAcWorldObjectDragOperation* WithIcon = Cast<UAcWorldObjectDragOperation>(
		FAcInventoryWidgetTestAccess::WorldDrag(Inventory, DaggerIid, 0x1, 0x060015CB));
	TestTrue(TEXT("a named icon makes the picture"), WithIcon != nullptr && WithIcon->DefaultDragVisual != nullptr);
	return true;
}

// #3516: a press on the ground starts a drag only on what can leave it. A stuck object the bridge names as such (a
// portal, a chest) keeps the press for the camera's orbit, as the bridge would refuse its drop whole; a loose sword
// beside it still drags.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWorldStuckObjectTest,
	"Mattekar.UI.ExternalContainer.WorldStuckObjectKeepsCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWorldStuckObjectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerRootDragTests;
	constexpr uint32 PortalIid = 0x7A9B4011u;
	constexpr uint32 ChestIid = 0x80000401u;
	constexpr uint32 LooseSwordIid = 0x80000402u;
	FLootWindow Window;
	if (!Window.Open(*this, true))
	{
		return false;
	}
	PublishInventory(Window.Model(), 10, Carried(1));
	UAcWorldTooltipDomain* Tooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, Tooltip);
	Tooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	FAcWorldNameQuery& Query = Tooltip->GetNameQueryForTesting();
	uint32 Seq = 0u;
	const auto Name = [&Query, &Seq](uint32 Iid, const TCHAR* Named, uint32 ItemType, uint32 Bitfield)
	{
		FAcWorldNameAckState Ack;
		Ack.BridgeEpoch = 7u;
		Ack.RequestSeq = ++Seq;
		Ack.Iid = Iid;
		Ack.Result = AC_WORLD_NAME_NAMED;
		Ack.Name = Named;
		Ack.ItemType = ItemType;
		Ack.WeenieBitfield = Bitfield;
		Query.NoteRequested(Iid, Ack.RequestSeq, 1.0);
		return Query.ObserveAck(Ack, 1.1);
	};
	if (!TestTrue(TEXT("the bridge names the portal, the chest and the sword"),
		Name(PortalIid, TEXT("Holtburg Portal"), 0x10000000u, AC_WEENIE_BITFIELD_STUCK | 0x10u) &&
		Name(ChestIid, TEXT("Chest"), 0x200u, AC_WEENIE_BITFIELD_STUCK | 0x1u) &&
		Name(LooseSwordIid, TEXT("Sword"), 0x1u, 0x10u)))
	{
		return false;
	}
	FAcUiInventoryItem Object;
	TestFalse(TEXT("a press on the portal keeps the camera's orbit"),
		FAcInventoryDomainTestAccess::NamedGroundObject(*Window.Domain, PortalIid, Object));
	TestFalse(TEXT("so does a press on the chest"),
		FAcInventoryDomainTestAccess::NamedGroundObject(*Window.Domain, ChestIid, Object));
	TestTrue(TEXT("a loose sword still drags off the ground"),
		FAcInventoryDomainTestAccess::NamedGroundObject(*Window.Domain, LooseSwordIid, Object) &&
		Object.Iid == LooseSwordIid && Object.ItemType == 0x1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
