#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

using FAcNativeDecalVendorTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeDecalVendorTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDecalVendorTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Merchant = 0x70001234;
	static constexpr uint32 Source = 0x80000001;
	static constexpr uint32 Split = 0x80000002;
	static constexpr uint32 Pyreals = 0x80000003;
	static constexpr uint32 Apple = 0x80000004;
	static constexpr uint32 Bread = 0x80000005;

	static bool Consume(FAcNativeSessionWorker& Worker, const std::vector<uint32>& Data, bool bObserve = false)
	{
		AcCore::FInboundMessage Message;
		if (Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Data.data()), Data.size() * sizeof(uint32),
			Message, 5.0) != AcCore::EInboundDecode::Decoded)
		{
			return false;
		}
		if (bObserve)
		{
			Worker.ObserveStackSelectionLocked(Message, 5.0);
		}
		return true;
	}

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Worker->GameplayCommands.Open();
		if (!Consume(*Worker, {0xF746, Player}) ||
			!Consume(*Worker, {0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF}) ||
			!Consume(*Worker, {0xF745, Merchant, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0}) ||
			!Consume(*Worker, {0xF745, Source, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 258, 1, 0, 42, 0x00640006}) ||
			!Consume(*Worker, {0xF7B0, Player, 1, 0x22, Source, Player, 0, 0}) ||
			!Consume(*Worker, {0xF7B0, Player, 2, 0x62, Merchant, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 0}))
		{
			return nullptr;
		}
		Worker->Vendor.Id = Merchant;
		Worker->Vendor.Generation = 7;
		return Worker;
	}

	static AcDecal::EResult Call(FAcNativeSessionWorker& Worker, AcDecal::EAction Action, uint32 Item = 0, uint32 Quantity = 0)
	{
		AcDecal::FRequest Request{};
		Request.Action = Action;
		Request.First = Item;
		Request.Quantity = Quantity;
		return Worker.HandleDecalVendorSell(Request, FPlatformTime::Seconds());
	}

	static bool TakeOrder(FAcNativeSessionWorker& Worker, FAcNativeVendorCommand& Out)
	{
		FAcNativeGameplayCommand Queued;
		if (!Worker.GameplayCommands.Dequeue(Queued))
		{
			return false;
		}
		const FAcNativeVendorCommand* Order = std::get_if<FAcNativeVendorCommand>(&Queued);
		if (!Order)
		{
			return false;
		}
		Out = *Order;
		Worker.bInventoryQueued = false;
		return true;
	}

	static bool StartSplit(FAcNativeSessionWorker& Worker)
	{
		FAcNativeGameplayCommand Queued;
		if (!Worker.GameplayCommands.Dequeue(Queued))
		{
			return false;
		}
		const FAcNativeInventoryCommand* Inventory = std::get_if<FAcNativeInventoryCommand>(&Queued);
		if (!Inventory || Inventory->Intent.ItemId != Source || Inventory->Intent.Quantity != 2 ||
			Inventory->Intent.DestinationId != Player || Inventory->Intent.Slot != 0)
		{
			return false;
		}
		Worker.PendingInventory = AcCore::PlanInventoryAction(Worker.WorldState, Inventory->Intent, 0);
		Worker.TrackStackSelectionLocked(Source, 10.0);
		return Worker.PendingInventory.Type == AcCore::EInventoryActionType::SplitToContainer;
	}

	static bool CompleteSplit(FAcNativeSessionWorker& Worker, bool bAmbiguous = false)
	{
		if (!Consume(Worker, {0xF7B0, Player, 3, 0x22, Split, Player, 0, 0}, true))
		{
			return false;
		}
		if (bAmbiguous)
		{
			Consume(Worker, {0xF7B0, Player, 4, 0x22, Split + 1, Player, 0, 0}, true);
		}
		if (!Consume(Worker, {0xF7B0, Player, 5, 0x197, 1, Source, 4, 28}, true))
		{
			return false;
		}
		Worker.FinishInventory(AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0);
		return Consume(Worker, {0xF745, Split, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 258, 1, 0, 14, 0x00640002}, true);
	}

	static void ChangeVendor(FAcNativeSessionWorker& Worker)
	{
		++Worker.Vendor.Generation;
	}
	static int32 Staged(const FAcNativeSessionWorker& Worker) { return Worker.DecalVendorStage.SellItems.Num(); }

	static bool AddPocketMoney(FAcNativeSessionWorker& Worker)
	{
		return Consume(Worker, {0xF745, Pyreals, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0,
			273, 1, 0, 100, 0x00640064}) && Consume(Worker, {0xF7B0, Player, 5, 0x22, Pyreals, Player, 0, 0});
	}

	static bool RefreshStock(FAcNativeSessionWorker& Worker, bool bIncludeBread)
	{
		std::vector<uint32> Data{0xF7B0, Player, 6, 0x62, Merchant, 1, 0, 25000, 1, 0x3F800000, 0x3F800000,
			0, 0, 0, bIncludeBread ? 2u : 1u, 0xFFFFFFFF, Apple, 0x3008, 0x784F0002, 0x0031000A, 1, 0, 7, 0x00640001};
		if (bIncludeBread)
		{
			Data.insert(Data.end(), {0xFF00000A, Bread, 0x3008, 0x78410002, 0x0031000B, 1, 0, 5, 0x00640001});
		}
		if (!Consume(Worker, Data))
		{
			return false;
		}
		Worker.PruneDecalVendorBuyLocked();
		return true;
	}

	static AcDecal::EResult Buy(FAcNativeSessionWorker& Worker, AcDecal::EAction Action, uint32 Item = 0, int32 Amount = 0)
	{
		AcDecal::FRequest Request{};
		Request.Action = Action;
		Request.First = Item;
		Request.Second = static_cast<uint32>(Amount);
		return Worker.HandleDecalVendorBuy(Request, FPlatformTime::Seconds());
	}

	static void AcceptFirstPartyOrder(FAcNativeSessionWorker& Worker, const FAcNativeVendorCommand& Order)
	{
		// Stand in for SendVendor's accepted send. FinishInventory still handles the live ACK.
		Worker.PendingStagedVendor = Order;
	}

	static void AcknowledgeFirstPartyOrder(FAcNativeSessionWorker& Worker)
	{
		Worker.FinishInventory(AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0);
	}

	static void SendQueuedVendorOrder(FAcNativeSessionWorker& Worker, const FAcNativeVendorCommand& Order)
	{
		Worker.SendVendor(Order, FPlatformTime::Seconds());
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalVendorTest,
	"Mattekar.NativeCore.Gameplay.DecalVendorSell", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalVendorTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalVendorTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestNotNull(TEXT("vendor fixture decodes"), Worker.Get()))
	{
		return false;
	}
	TestTrue(TEXT("partial Add queues ordinary split"),
		Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 2) == EResult::Succeeded && Access::StartSplit(*Worker));
	TestEqual(TEXT("source is not prematurely staged"), Access::Staged(*Worker), 0);
	TestTrue(TEXT("server split response is accepted"), Access::CompleteSplit(*Worker));
	TestEqual(TEXT("new split is staged after description"), Access::Staged(*Worker), 1);
	TestTrue(TEXT("remaining source can be staged whole"),
		Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 4) == EResult::Succeeded);
	TestTrue(TEXT("duplicate Add is idempotent"),
		Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 4) == EResult::Succeeded && Access::Staged(*Worker) == 2);
	FAcNativeVendorCommand Order{};
	TestTrue(TEXT("SellAll queues validated order"),
		Access::Call(*Worker, EAction::VendorSellAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order));
	TestTrue(TEXT("split precedes remaining source with exact quantities"), Order.bSell && Order.bAllowEmptyOrder &&
		Order.SessionGeneration == 7 && Order.Order.Items.size() == 2 && Order.Order.Items[0].ItemId == Access::Split &&
		Order.Order.Items[0].Amount == 2 && Order.Order.Items[1].ItemId == Access::Source && Order.Order.Items[1].Amount == 4);
	TestTrue(TEXT("repeat submit queues permitted empty sell"),
		Access::Call(*Worker, EAction::VendorSellAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) && Order.Order.Items.empty());
	TestTrue(TEXT("unknown and zero quantity refuse"),
		Access::Call(*Worker, EAction::VendorSellListAdd, 99, 1) == EResult::Refused &&
		Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 0) == EResult::Refused);
	Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 4);
	Access::ChangeVendor(*Worker);
	TestTrue(TEXT("new vendor generation discards old staging"),
		Access::Call(*Worker, EAction::VendorSellAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) && Order.Order.Items.empty());

	Worker = Access::MakeWorker();
	Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 2);
	Access::StartSplit(*Worker);
	Access::Call(*Worker, EAction::VendorSellListClear);
	Access::CompleteSplit(*Worker);
	TestEqual(TEXT("Clear cancels staging but not the server split"), Access::Staged(*Worker), 0);
	Worker = Access::MakeWorker();
	Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 2);
	Access::StartSplit(*Worker);
	Access::CompleteSplit(*Worker, true);
	TestEqual(TEXT("ambiguous new stacks are never staged"), Access::Staged(*Worker), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalVendorBuyTest,
	"Mattekar.NativeCore.Gameplay.DecalVendorBuy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalVendorBuyTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalVendorTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("buy fixture has current described stock and pyreals"),
		Worker && Access::AddPocketMoney(*Worker) && Access::RefreshStock(*Worker, true)))
	{
		return false;
	}
	TestTrue(TEXT("unknown, negative-new, and oversupply edits refuse"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, 258, 2) == EResult::Refused &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, -1) == EResult::Refused &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Bread, 11) == EResult::Refused);
	TestTrue(TEXT("Add accumulates signed amounts, defaults zero, and refuses a nonpositive result"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 2) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Bread, 0) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 3) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, -2) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, -3) == EResult::Refused &&
		Access::RefreshStock(*Worker, true));
	FAcNativeVendorCommand Order{};
	TestTrue(TEXT("same-merchant refresh preserves ordered lines, price, and zero currency word"),
		Access::Buy(*Worker, EAction::VendorBuyAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) &&
		!Order.bSell && Order.bAllowEmptyOrder && Order.Order.CurrencyDataId == 0u && Order.Quote == 26 &&
		Order.SessionGeneration == 7 && Order.Order.Items.size() == 2 &&
		Order.Order.Items[0].ItemId == Access::Apple && Order.Order.Items[0].Amount == 3 &&
		Order.Order.Items[1].ItemId == Access::Bread && Order.Order.Items[1].Amount == 1);
	TestTrue(TEXT("repeat BuyAll submits a valid empty buy"),
		Access::Buy(*Worker, EAction::VendorBuyAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) &&
		!Order.bSell && Order.Order.Items.empty() && Order.Order.CurrencyDataId == 0u && Order.Quote == 0);
	TestTrue(TEXT("withdrawn stock does not resurrect after later refresh"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Bread, 1) == EResult::Succeeded &&
		Access::RefreshStock(*Worker, false) && Access::RefreshStock(*Worker, true) &&
		Access::Buy(*Worker, EAction::VendorBuyAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) &&
		Order.Order.Items.empty());
	TestTrue(TEXT("Clear removes staged lines"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 1) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyListClear) == EResult::Succeeded &&
		Access::Buy(*Worker, EAction::VendorBuyAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) &&
		Order.Order.Items.empty());
	Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 1);
	Access::ChangeVendor(*Worker);
	TestTrue(TEXT("generation change discards staged buy rows"),
		Access::Buy(*Worker, EAction::VendorBuyAll) == EResult::Succeeded && Access::TakeOrder(*Worker, Order) &&
		Order.SessionGeneration == 8 && Order.Order.Items.empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSharedVendorStageTest,
	"Mattekar.NativeCore.Gameplay.SharedVendorStage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSharedVendorStageTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalVendorTestAccess;
	using AcDecal::EAction;
	using AcDecal::EResult;
	using EEdit = EAcNativeVendorStageEdit;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("shared stage fixture is available"),
		Worker && Access::AddPocketMoney(*Worker) && Access::RefreshStock(*Worker, true)))
	{
		return false;
	}
	FAcNativeVendorStageView View;
	TestTrue(TEXT("SDK buys and sells project together"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 3) == EResult::Succeeded &&
		Access::Call(*Worker, EAction::VendorSellListAdd, Access::Source, 6) == EResult::Succeeded &&
		Worker->CopyVendorStage(View) && View.BuyItems.Num() == 1 && View.BuyItems[0].Quantity == 3 &&
		View.SellItems.Num() == 1 && View.SellItems[0].ItemId == Access::Source);
	const auto Edit = [&Worker, &View](EEdit Kind, uint32 Item, uint32 Quantity, bool bSell)
	{
		FAcNativeVendorStageEdit Change;
		Change.VendorId = View.VendorId;
		Change.Generation = View.Generation;
		Change.Revision = View.Revision;
		Change.Kind = Kind;
		Change.ItemId = Item;
		Change.Quantity = Quantity;
		Change.bSell = bSell;
		Change.bReplaceSplitSource = bSell;
		return Worker->EditVendorStage(Change);
	};
	TestTrue(TEXT("UI absolute buy amount replaces the SDK delta result"),
		Edit(EEdit::Set, Access::Apple, 2, false) && Worker->CopyVendorStage(View) &&
		View.BuyItems.Num() == 1 && View.BuyItems[0].Quantity == 2);
	TestTrue(TEXT("UI-side clear leaves the other SDK list alone"),
		Edit(EEdit::ClearSell, 0, 0, true) && Worker->CopyVendorStage(View) &&
		View.SellItems.IsEmpty() && View.BuyItems.Num() == 1);
	FAcNativeVendorCommand Order;
	Order.Order.VendorId = View.VendorId;
	Order.SessionGeneration = View.Generation;
	Order.StageRevision = View.Revision;
	Order.bWholeStageSide = true;
	Order.Order.Items.emplace_back().ItemId = Access::Apple;
	Order.Order.Items.back().Amount = 2;
	TestTrue(TEXT("SDK delta invalidates a confirmed first-party order"),
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 1) == EResult::Succeeded &&
		Worker->RequestVendor(Order) == EAcNativeGameplayResult::Unavailable &&
		!Edit(EEdit::ClearBoth, 0, 0, false) && Worker->CopyVendorStage(View));
	Order.Order.Items.back().Amount = 3;
	Order.StageRevision = View.Revision;
	TestTrue(TEXT("the current version admits a first-party order"),
		Worker->RequestVendor(Order) == EAcNativeGameplayResult::Queued && Access::TakeOrder(*Worker, Order));
	Access::AcceptFirstPartyOrder(*Worker, Order);
	TestTrue(TEXT("after a same-merchant refresh the SDK can still edit the buy line"),
		Access::RefreshStock(*Worker, true) &&
		Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 1) == EResult::Succeeded);
	Access::AcknowledgeFirstPartyOrder(*Worker);
	TestTrue(TEXT("ACK preserves the line edited since the order was sent"),
		Worker->CopyVendorStage(View) && View.BuyItems.Num() == 1 && View.BuyItems[0].Quantity == 4);
	TestTrue(TEXT("UI partial sale uses the shared split correlation"),
		Edit(EEdit::Set, Access::Source, 2, true) && Access::StartSplit(*Worker));
	TestTrue(TEXT("SDK sell clear cancels the UI split's staging but not its server split"),
		Access::Call(*Worker, EAction::VendorSellListClear) == EResult::Succeeded &&
		Access::CompleteSplit(*Worker) && Worker->CopyVendorStage(View) && View.SellItems.IsEmpty());
	TestTrue(TEXT("SDK sells a whole stack added by the UI"),
		Edit(EEdit::Set, Access::Split, 2, true) && Access::Call(*Worker, EAction::VendorSellAll) == EResult::Succeeded &&
		Access::TakeOrder(*Worker, Order) && Order.Order.Items.size() == 1 &&
		Order.Order.Items[0].ItemId == Access::Split && Order.Order.Items[0].Amount == 2);
	Access::ChangeVendor(*Worker);
	TestTrue(TEXT("the new vendor acquisition gets neither side of the shared stage"),
		Worker->CopyVendorStage(View) && View.Generation == 8 && View.BuyItems.IsEmpty() && View.SellItems.IsEmpty());

	FAcNativeVendorStageEdit TemporaryBuy;
	TemporaryBuy.Kind = EEdit::AddBuy;
	TemporaryBuy.VendorId = View.VendorId;
	TemporaryBuy.Generation = View.Generation;
	TemporaryBuy.Revision = View.Revision;
	TemporaryBuy.ItemId = Access::Apple;
	TemporaryBuy.Quantity = 2;
	uint64 PurchaseRowRevision = Worker->EditVendorStage(TemporaryBuy);
	Order = {};
	Order.Order.VendorId = View.VendorId;
	Order.Order.Items.emplace_back().ItemId = Access::Apple;
	Order.Order.Items.back().Amount = 2;
	Order.SessionGeneration = View.Generation;
	Order.StageRevision = PurchaseRowRevision;
	TestTrue(TEXT("an SDK edit on another row makes the immediate buy stale"),
		PurchaseRowRevision && Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Bread, 1) == EResult::Succeeded &&
		Worker->RequestVendor(Order) == EAcNativeGameplayResult::Unavailable);
	FAcNativeVendorStageEdit Undo = TemporaryBuy;
	Undo.Kind = EEdit::RemoveBuyIfUnchanged;
	Undo.Revision = PurchaseRowRevision;
	TestTrue(TEXT("a failed Buy Now removes its row despite an unrelated SDK edit"),
		Worker->EditVendorStage(Undo) && Worker->CopyVendorStage(View) &&
		View.BuyItems.Num() == 1 && View.BuyItems[0].ItemId == Access::Bread);

	TemporaryBuy.Revision = View.Revision;
	PurchaseRowRevision = Worker->EditVendorStage(TemporaryBuy);
	Undo.Revision = PurchaseRowRevision;
	TestTrue(TEXT("cleanup keeps a row changed through the SDK after Buy Now staged it"),
		PurchaseRowRevision && Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Apple, 1) == EResult::Succeeded &&
		!Worker->EditVendorStage(Undo) && Worker->CopyVendorStage(View) &&
		View.BuyItems.Num() == 2 && View.BuyItems[1].Quantity == 3);
	TemporaryBuy.Revision = View.Revision;
	TestFalse(TEXT("Buy Now cannot overwrite an existing SDK row while staging its temporary row"),
		Worker->EditVendorStage(TemporaryBuy) != 0);

	if (TestTrue(TEXT("a fresh immediate buy queues before the SDK stage changes"),
		Edit(EEdit::ClearBuy, 0, 0, false) && Worker->CopyVendorStage(View)))
	{
		TemporaryBuy.Revision = View.Revision;
		Order.StageRevision = Worker->EditVendorStage(TemporaryBuy);
		if (TestTrue(TEXT("the worker receives the queued Buy Now and an intervening SDK edit"),
			Order.StageRevision && Worker->RequestVendor(Order) == EAcNativeGameplayResult::Queued &&
			Access::TakeOrder(*Worker, Order) &&
			Access::Buy(*Worker, EAction::VendorBuyListAdd, Access::Bread, 1) == EResult::Succeeded))
		{
			Access::SendQueuedVendorOrder(*Worker, Order);
			TestTrue(TEXT("send-time refusal rolls back the temporary row and keeps the SDK row"),
				Worker->CopyVendorStage(View) && View.BuyItems.Num() == 1 &&
				View.BuyItems[0].ItemId == Access::Bread);
		}
	}
	return true;
}

#endif
