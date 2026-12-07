#include "AcInventoryDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTargetHud.h"
#include "AcUiInventoryModel.h"
#include "AcWorldTooltipDomain.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiStepper.h"
#include "ac_bridge_protocol.h"

#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// #2290: taking part of a stack lying on the ground into a pack (SPLIT_FROM_WORLD), as retail's drag with
// a split quantity does. The target frame's Take asks how many (AcTargetHud::MakeGroundTakeOffer) and the
// Inventory domain sends it; a refusal, Mattekar's or the game's, says why through Notifications. The
// domain has no bridge: its requests go to a list and the test answers them.

namespace AcInventoryGroundSplitTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 GroundPyreals = 0x8000320D;
	constexpr int64 OwnedPyreals = 0x80000201;
	constexpr int64 ChestIid = 0x80000300;
	constexpr int64 ChestPotion = 0x80000301;

	/** The player with a side pack, a pyreal stack in the main pack, and MainPackCapacity main-pack places. */
	void PublishPacks(UAcUiInventoryModel& Model, int32 MainPackCapacity)
	{
		static uint64 Generation = 5000000;
		TArray<FAcUiInventoryItem> Items = {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(OwnedPyreals, TEXT("Pyreal"), PlayerIid, 0, 40)};
		Model.ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, ++Generation, 500, 10000, 0,
			FMath::Max(0, MainPackCapacity - 1), 6, MainPackCapacity, 7, Items.Num(), 0, Items.Num(), MoveTemp(Items));
	}

	void PublishChest(UAcUiInventoryModel& Model)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = true;
		Container.Generation = 3;
		Container.RootIid = ChestIid;
		Container.SessionGeneration = 2;
		Container.ItemCapacity = 20;
		Container.Name = TEXT("Chest");
		Model.ReplaceExternalSnapshot(Container, {MakeItem(ChestPotion, TEXT("Potion"), ChestIid, 0, 5)});
	}

	constexpr int64 ChestArrows = 0x80000302;

	/** #2320: the chest holding ArrowCount arrows (none at 0), its snapshot complete or still arriving. */
	void PublishChestArrows(UAcUiInventoryModel& Model, int32 ArrowCount, bool bComplete = true)
	{
		static uint64 Generation = 10;
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = bComplete;
		Container.Generation = ++Generation;
		Container.RootIid = ChestIid;
		Container.SessionGeneration = 2;
		Container.ItemCapacity = 20;
		Container.Name = TEXT("Chest");
		TArray<FAcUiInventoryItem> Items;
		if (ArrowCount > 0)
		{
			Items.Add(MakeItem(ChestArrows, TEXT("Arrow"), ChestIid, 0, ArrowCount));
		}
		Model.ReplaceExternalSnapshot(Container, MoveTemp(Items));
	}

	/** #2320: the packs with the owned pyreals at PyrealCount (none at 0), and Extra in the main pack. */
	void PublishPyreals(UAcUiInventoryModel& Model, int32 PyrealCount, int64 Extra = 0)
	{
		static uint64 Generation = 6000000;
		TArray<FAcUiInventoryItem> Items = {MakePack(PackIid, TEXT("Pack"), 0)};
		if (PyrealCount > 0)
		{
			Items.Add(MakeItem(OwnedPyreals, TEXT("Pyreal"), PlayerIid, 0, PyrealCount));
		}
		if (Extra != 0)
		{
			Items.Add(MakeItem(Extra, TEXT("Pyreal"), PlayerIid, 1, 25));
		}
		Model.ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, ++Generation, 500, 10000, 0,
			101, 6, 102, 7, Items.Num(), 0, Items.Num(), MoveTemp(Items));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryGroundSplitTest,
	"Mattekar.UI.Inventory.GroundSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryGroundSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGroundSplitTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPacks(Window.Model(), 102);
	PublishChest(Window.Model());

	// What the target frame offers: part of a stack of more than one, starting at half.
	const AcTargetHud::FGroundTakeOffer Offer = AcTargetHud::MakeGroundTakeOffer(25);
	TestTrue(TEXT("a stack of 25 offers 1 to 24, starting at 12"),
		Offer.bOffered && Offer.Maximum == 24 && Offer.Initial == 12);
	TestFalse(TEXT("a single item offers nothing"), AcTargetHud::MakeGroundTakeOffer(1).bOffered);
	TestFalse(TEXT("nor does an object that is not a ground stack"), AcTargetHud::MakeGroundTakeOffer(0).bOffered);
	TestTrue(TEXT("a stack of 2 offers the one"), AcTargetHud::MakeGroundTakeOffer(2).Maximum == 1 &&
		AcTargetHud::MakeGroundTakeOffer(2).Initial == 1);

	// Only an object neither the pack nor an open container holds is on the ground.
	TestTrue(TEXT("the ground stack is on the ground"), Window.Domain->IsGroundObject(GroundPyreals));
	TestFalse(TEXT("an owned stack is not"), Window.Domain->IsGroundObject(OwnedPyreals));
	TestFalse(TEXT("nor a chest's item"), Window.Domain->IsGroundObject(ChestPotion));
	TestFalse(TEXT("nor the player"), Window.Domain->IsGroundObject(PlayerIid));

	// The target frame's Take: the Inventory opens and asks how many, from 1 to 24, starting at half;
	// Take sends that many.
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Window.Inventory, TEXT("InventoryPrompt"));
	if (!TestTrue(TEXT("Take asks in the Inventory"), Window.Domain->AskTakePartOfStack(GroundPyreals, 25, TEXT("Pyreals"))) ||
		!TestTrue(TEXT("how many"), Prompt != nullptr && Prompt->IsPending() && Prompt->IsAskingQuantity()))
	{
		return false;
	}
	TestEqual(TEXT("the question names the stack"), Prompt->GetQuestion().ToString(), FString(TEXT("Take how many Pyreals?")));
	TestEqual(TEXT("starting at half"), Prompt->GetQuantity(), 12);
	TestEqual(TEXT("up to all but one"), Prompt->GetQuantityStepper()->GetMaximum(), 24);
	TestTrue(TEXT("the Inventory is open to say it"), Window.Inventory->IsInventoryOpen());
	Prompt->Confirm();
	if (!TestEqual(TEXT("Take sends one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("of the quantity shown"), Window.Sent[0].Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD &&
		Window.Sent[0].Quantity == 12u);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("an owned stack is never asked about"), Window.Domain->AskTakePartOfStack(OwnedPyreals, 40, TEXT("Pyreals")));
	Window.Sent.Reset();
	PublishPacks(Window.Model(), 102);

	// The normal path: 5 of 25 into the main pack, at its end.
	if (!TestTrue(TEXT("5 of 25 go"), Window.Domain->TakePartOfStack(GroundPyreals, 5, 25)) ||
		!TestEqual(TEXT("as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Take = Window.Sent[0];
	TestTrue(TEXT("SPLIT_FROM_WORLD of the ground stack, 5, into the main pack's end"),
		Take.Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD && Take.SourceIid == static_cast<uint32>(GroundPyreals) &&
		Take.Quantity == 5u && Take.DestinationIid == PlayerIid && Take.OrdinalOrWieldLocation == 1u &&
		Take.TargetIid == 0u && Take.Flags == 0u);
	TestTrue(TEXT("binding the inventory it saw"),
		Take.InventoryGeneration == static_cast<uint64>(Window.Model().GetGeneration()));
	TestFalse(TEXT("nothing else goes while it runs (and Notifications says the game is busy)"),
		Window.Domain->TakePartOfStack(GroundPyreals, 5, 25));
	TestEqual(TEXT("still one request"), Window.Sent.Num(), 1);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Take, AC_INVENTORY_OPERATION_SUCCEEDED));
	const FString AfterSuccess = Window.Line();

	// The game refused it: Notifications says why, unless the game showed its own line.
	PublishPacks(Window.Model(), 102);
	if (!TestTrue(TEXT("another take goes"), Window.Domain->TakePartOfStack(GroundPyreals, 3, 20)))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	TestTrue(TEXT("a refusal says so centre-screen"),
		Window.Line().StartsWith(TEXT("Couldn't take part of that stack")) && Window.Line() != AfterSuccess);
	PublishPacks(Window.Model(), 102);
	const int32 LinesBefore = Window.Notifications->GetStack().GetLines().Num();
	if (TestTrue(TEXT("a third take goes"), Window.Domain->TakePartOfStack(GroundPyreals, 3, 20)))
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Result(static_cast<int64>(Window.Sent.Last().RequestId),
			AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED,
			AC_INVENTORY_RESULT_TERMINAL | AC_INVENTORY_RESULT_GAME_SCREEN_TEXT));
		TestEqual(TEXT("the game's own line is not repeated"),
			Window.Notifications->GetStack().GetLines().Num(), LinesBefore);
	}

	// #2942: the whole stack goes too, as the same request (the bridge puts it in the pack).
	PublishPacks(Window.Model(), 102);
	if (TestTrue(TEXT("all 20 go"), Window.Domain->TakePartOfStack(GroundPyreals, 20, 20)))
	{
		TestTrue(TEXT("SPLIT_FROM_WORLD of all 20"), Window.Sent.Last().Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD &&
			Window.Sent.Last().Quantity == 20u);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	// Refused before anything is sent, with the reason: more than the stack, none, an owned stack (that is a
	// split in the pack), more than a chest's stack (taking from it is #2300's, Mattekar.UI.ExternalContainer.TakeSome).
	PublishPacks(Window.Model(), 102);
	const int32 SentBefore = Window.Sent.Num();
	TestFalse(TEXT("more than the stack is refused"), Window.Domain->TakePartOfStack(GroundPyreals, 26, 25));
	TestFalse(TEXT("nor is none"), Window.Domain->TakePartOfStack(GroundPyreals, 0, 25));
	TestFalse(TEXT("an owned stack is not taken from the ground"), Window.Domain->TakePartOfStack(OwnedPyreals, 5, 40));
	TestFalse(TEXT("nor more than a chest's stack"), Window.Domain->TakePartOfStack(ChestPotion, 6, 5));
	TestEqual(TEXT("nothing was sent"), Window.Sent.Num(), SentBefore);
	TestTrue(TEXT("and the last refusal said why"), Window.Line().StartsWith(TEXT("Couldn't take part of that stack")));

	// A full main pack: the first side pack with room, at its end.
	PublishPacks(Window.Model(), 1);
	if (TestTrue(TEXT("with the main pack full it still goes"), Window.Domain->TakePartOfStack(GroundPyreals, 2, 20)))
	{
		TestTrue(TEXT("into the side pack"), Window.Sent.Last().DestinationIid == static_cast<uint32>(PackIid) &&
			Window.Sent.Last().OrdinalOrWieldLocation == 0u);
	}
	return true;
}

// #2301: a "how many" question names its stack in the client's plural (the world-name query's NAME_APPROPRIATE
// name), as the target frame's Take Some does: "Drop how many Pyreals?". Until the query answers it reads the
// Inventory's singular and has the query ask about that stack first; the answer rewords the question in place,
// keeping the quantity the player chose. A plural already known reads at once (the loot window's Take Some).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryStackQuestionPluralTest,
	"Mattekar.UI.Inventory.StackQuestionPlural",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryStackQuestionPluralTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGroundSplitTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcWorldTooltipDomain* WorldTooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, WorldTooltip);
	FAcWorldNameQuery& Query = WorldTooltip->GetNameQueryForTesting();
	WorldTooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	PublishPacks(Window.Model(), 102);
	PublishChest(Window.Model());
	const uint32 Owned = static_cast<uint32>(OwnedPyreals);

	Window.Inventory->ExecuteItemAction(OwnedPyreals, EAcInventoryItemAction::DropQuantity);
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Window.Inventory, TEXT("InventoryPrompt"));
	if (!TestTrue(TEXT("dropping part of a stack asks how many"), Prompt && Prompt->IsPending() && Prompt->IsAskingQuantity()))
	{
		return false;
	}
	TestEqual(TEXT("before the client names it, the Inventory's name"), Prompt->GetQuestion().ToString(),
		FString(TEXT("Drop how many Pyreal?")));
	TestEqual(TEXT("and the name query asks about that stack first"), WorldTooltip->FindBackgroundNameIid(1.0), Owned);
	Prompt->GetQuantityStepper()->SetValue(7);

	FAcWorldNameAckState Ack;
	Ack.BridgeEpoch = 7u;
	Ack.RequestSeq = 1u;
	Ack.Iid = Owned;
	Ack.Result = AC_WORLD_NAME_NAMED;
	Ack.Name = TEXT("Pyreals");
	Ack.ItemType = 0x40u;
	Ack.StackSize = 40u;
	Ack.MaxStackSize = 25000u;
	Query.NoteRequested(Owned, 1u, 1.0);
	TestTrue(TEXT("the client names the stack"), Query.ObserveAck(Ack, 1.1));
	TestEqual(TEXT("then asks about it no more"), WorldTooltip->FindBackgroundNameIid(1.2), 0u);
	FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
	TestEqual(TEXT("the question now reads its plural"), Prompt->GetQuestion().ToString(), FString(TEXT("Drop how many Pyreals?")));
	TestTrue(TEXT("still asking, the quantity the player chose kept"), Prompt->IsPending() && Prompt->GetQuantity() == 7);
	Prompt->Confirm();
	if (!TestTrue(TEXT("Drop sends that many"), Window.Sent.Num() == 1 && Window.Sent[0].Quantity == 7u))
	{
		return false;
	}
	TestEqual(TEXT("answered, its stack is not asked about first any more"), WorldTooltip->FindBackgroundNameIid(1.2), 0u);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishPacks(Window.Model(), 102);
	Window.Inventory->ExecuteItemAction(OwnedPyreals, EAcInventoryItemAction::DropQuantity);
	TestTrue(TEXT("dropping part again asks again"), Prompt->IsPending());
	Query.ObserveStackSignal(11u);
	TestEqual(TEXT("asked again: a stale name is asked about first"), WorldTooltip->FindBackgroundNameIid(1.2), Owned);
	Prompt->Dismiss();
	TestEqual(TEXT("and dismissed, no longer"), WorldTooltip->FindBackgroundNameIid(1.2), 0u);

	// A stack the client called one ("Pyreal" for a stack of 1, a stale answer) is no plural: the
	// Inventory's name stands.
	Ack.RequestSeq = 2u;
	Ack.Iid = static_cast<uint32>(ChestPotion);
	Ack.Name = TEXT("Potion");
	Ack.StackSize = 1u;
	Query.NoteRequested(Ack.Iid, 2u, 1.3);
	TestTrue(TEXT("the client names the chest's potion"), Query.ObserveAck(Ack, 1.3));
	TestEqual(TEXT("a name for one is not a plural"), Window.Domain->FindStackPluralName(ChestPotion), FString());

	// The loot window's Take Some, the plural known before it asks: the question reads it at once.
	Ack.RequestSeq = 3u;
	Ack.Name = TEXT("Potions");
	Ack.StackSize = 5u;
	Query.NoteRequested(Ack.Iid, 3u, 1.4);
	TestTrue(TEXT("the client names it again"), Query.ObserveAck(Ack, 1.4));
	if (TestTrue(TEXT("Take Some asks"), Window.Domain->AskTakePartOfStack(ChestPotion, 5, TEXT("Potion"))))
	{
		TestEqual(TEXT("in the plural at once"), Prompt->GetQuestion().ToString(), FString(TEXT("Take how many Potions?")));
	}
	return true;
}

// #2320 (review 23): a "how many" question follows the stack it names while it is open. The player took the
// whole stack out of the chest under Take Some: the question closes, answered no, and Take never sends a move
// for it. A lower count lowers the maximum, and the value with it; a snapshot still arriving says nothing yet.
// Drop how many closes with its stack too, and so does a ground stack's Take Some once it is picked up.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryTakeSomeFollowsSourceTest,
	"Mattekar.UI.Inventory.TakeSomeFollowsSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryTakeSomeFollowsSourceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryGroundSplitTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPyreals(Window.Model(), 40);
	PublishChestArrows(Window.Model(), 25);
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Window.Inventory, TEXT("InventoryPrompt"));
	if (!TestNotNull(TEXT("the Inventory has its prompt"), Prompt) ||
		!TestTrue(TEXT("Take Some asks about the chest's arrows"), Window.Domain->AskTakePartOfStack(ChestArrows, 25, TEXT("Arrow"))))
	{
		return false;
	}
	UAcUiStepper* Stepper = Prompt->GetQuantityStepper();
	TestTrue(TEXT("1 to 24, at 12"), Stepper->GetMaximum() == 24 && Prompt->GetQuantity() == 12);

	// Fewer arrows: the maximum follows (all but one), and the value with it.
	PublishChestArrows(Window.Model(), 10);
	FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
	TestTrue(TEXT("10 left: still asking"), Prompt->IsPending());
	TestEqual(TEXT("up to 9"), Stepper->GetMaximum(), 9);
	TestEqual(TEXT("the value re-clamped to 9"), Prompt->GetQuantity(), 9);
	PublishChestArrows(Window.Model(), 0, false);
	FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
	TestTrue(TEXT("a snapshot still arriving says nothing yet"), Prompt->IsPending() && Stepper->GetMaximum() == 9);

	// The whole stack went (into the player's pack): the question closes and nothing is sent.
	PublishChestArrows(Window.Model(), 0);
	FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
	TestFalse(TEXT("the stack left the chest: the question closes"), Prompt->IsPending());
	TestFalse(TEXT("so there is no Take to press"), Prompt->Confirm());
	TestEqual(TEXT("nothing was sent"), Window.Sent.Num(), 0);
	TestFalse(TEXT("and a Take that raced it is refused before sending"),
		Window.Domain->TakePartOfContainerStack(ChestArrows, 5, 25));
	TestEqual(TEXT("still nothing"), Window.Sent.Num(), 0);

	// Down to one: there is no part to take, so the question closes too.
	PublishChestArrows(Window.Model(), 3);
	if (TestTrue(TEXT("asked again"), Window.Domain->AskTakePartOfStack(ChestArrows, 3, TEXT("Arrow"))))
	{
		PublishChestArrows(Window.Model(), 1);
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestFalse(TEXT("one left: it closes"), Prompt->IsPending());
	}

	// The Inventory's own Drop how many shares the question: the stack going closes it too.
	Window.Inventory->ExecuteItemAction(OwnedPyreals, EAcInventoryItemAction::DropQuantity);
	if (TestTrue(TEXT("Drop asks how many"), Prompt->IsPending() && Prompt->IsAskingQuantity()))
	{
		PublishPyreals(Window.Model(), 0);
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestFalse(TEXT("the stack gone: it closes"), Prompt->IsPending());
	}

	// A ground stack the world-name query counts: a lower count re-clamps, and once it is down to one a Take
	// pressed before the next tick's watch sends nothing.
	UAcWorldTooltipDomain* WorldTooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, WorldTooltip);
	FAcWorldNameQuery& Query = WorldTooltip->GetNameQueryForTesting();
	WorldTooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	const uint32 Ground = static_cast<uint32>(GroundPyreals);
	uint32 Seq = 0u;
	auto CountGround = [&Query, &Seq, Ground](uint32 StackSize)
	{
		FAcWorldNameAckState Ack;
		Ack.BridgeEpoch = 7u;
		Ack.RequestSeq = ++Seq;
		Ack.Iid = Ground;
		Ack.Result = AC_WORLD_NAME_NAMED;
		Ack.Name = StackSize > 1u ? TEXT("Pyreals") : TEXT("Pyreal");
		Ack.ItemType = 0x40u;
		Ack.StackSize = StackSize;
		Ack.MaxStackSize = 25000u;
		const double Now = 1.0 + 0.1 * Seq;
		Query.NoteRequested(Ground, Seq, Now);
		return Query.ObserveAck(Ack, Now);
	};
	if (TestTrue(TEXT("the query counts the ground stack"), CountGround(25u)) &&
		TestTrue(TEXT("the ground's Take Some asks"), Window.Domain->AskTakePartOfStack(GroundPyreals, 25, TEXT("Pyreals"))))
	{
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestTrue(TEXT("25 on the ground: up to 24"), Prompt->IsPending() && Stepper->GetMaximum() == 24);
		CountGround(10u);
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestTrue(TEXT("10 left: up to 9, the value with it"), Prompt->IsPending() && Stepper->GetMaximum() == 9 &&
			Prompt->GetQuantity() == 9);
		// An inventory change outdates the count: a Take then sends nothing and keeps asking, with the quantity.
		Stepper->SetValue(4);
		Query.ObserveStackSignal(11u);
		Query.ObserveStackSignal(12u);
		TestTrue(TEXT("Take on an outdated count"), Prompt->Confirm());
		TestEqual(TEXT("sends nothing"), Window.Sent.Num(), 0);
		TestTrue(TEXT("and asks again, keeping 4"), Prompt->IsPending() && Prompt->GetQuantity() == 4);
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestTrue(TEXT("still waiting for the count"), Prompt->IsPending());
		CountGround(1u);
		TestTrue(TEXT("Take before the watch sees one left"), Prompt->Confirm());
		TestEqual(TEXT("one left: nothing is sent"), Window.Sent.Num(), 0);
	}
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.Domain, nullptr);

	// A ground stack the player picked up meanwhile (it is in the pack now): the question closes.
	PublishPyreals(Window.Model(), 40);
	if (TestTrue(TEXT("the ground's Take Some asks"), Window.Domain->AskTakePartOfStack(GroundPyreals, 25, TEXT("Pyreals"))))
	{
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestTrue(TEXT("a ground stack nothing has counted yet stays asked"), Prompt->IsPending());
		PublishPyreals(Window.Model(), 40, GroundPyreals);
		FAcInventoryWidgetTestAccess::RefreshStackQuestion(*Window.Inventory);
		TestFalse(TEXT("picked up: it closes"), Prompt->IsPending());
	}
	TestEqual(TEXT("and nothing was ever sent"), Window.Sent.Num(), 0);
	return true;
}

#endif
