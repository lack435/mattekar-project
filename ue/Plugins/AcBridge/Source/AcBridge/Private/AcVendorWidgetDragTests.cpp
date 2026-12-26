#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDragOperation.h"

#include "AcVendorWidgetTestFixture.h"

// An item dropped on the vendor in the world: a closed vendor is used, and the item goes on the sell list once that
// vendor opens; another vendor opening forgets it. Nothing is ever dropped or given.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorWorldDropTest,
	"Mattekar.UI.Vendor.WorldDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorWorldDropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	constexpr int64 DaggerIid = 0x80002030;
	constexpr int64 StoneIid = 0x80002031;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<TPair<uint32, uint32>> Commands;
	FAcInventoryDomainTestAccess::RecordObjectCommands(*Window.Domain, Commands);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0),
		MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1)});
	const TArray<FAcUiVendorItem> Candidates = {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40),
		MakeSellCandidate(StoneIid, 2434, TEXT("Mana Stone"), 30, 1, 30)};
	const auto StagedIids = [&Window]()
	{
		TArray<int64> Iids;
		for (const FAcUiVendorStageEntry& Entry : Window.Model().GetVendorStage())
		{
			Iids.Add(Entry.Iid);
		}
		return Iids;
	};

	Window.Domain->SellDroppedItem(VendorIid, DaggerIid);
	TestTrue(TEXT("a closed vendor is used"), Commands.Num() == 1 && Commands[0].Key == AC_USE_VERB_USE &&
		Commands[0].Value == static_cast<uint32>(VendorIid));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("nothing is staged yet"), StagedIids().IsEmpty());
	PublishVendorSelling(*Window.Domain, 12, Candidates, 1000);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("the item is staged once the vendor opens"), StagedIids(), TArray<int64>{DaggerIid});

	Window.Domain->SellDroppedItem(VendorIid, StoneIid);
	TestTrue(TEXT("the open vendor takes a second item at once, unused"),
		Commands.Num() == 1 && StagedIids().Contains(StoneIid));

	Window.Domain->ClearVendorStage();
	FAcInventoryDomainTestAccess::SetVendorTradeRunning(*Window.Domain, true);
	Window.Domain->SellDroppedItem(VendorIid, StoneIid);
	FAcInventoryDomainTestAccess::ExpireVendorDrop(*Window.Domain);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	FAcInventoryDomainTestAccess::SetVendorTradeRunning(*Window.Domain, false);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("an item held back past its time by a running trade is forgotten"), StagedIids().IsEmpty());

	constexpr int64 OtherVendorIid = VendorIid + 1;
	Window.Domain->SellDroppedItem(OtherVendorIid, DaggerIid);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("the vendor open at the drop does not take another vendor's item"),
		Commands.Num() == 2 && StagedIids().IsEmpty());
	FAcUiVendor Third = MakeVendor(13, true, false, 1000);
	Third.VendorIid = OtherVendorIid + 1;
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, Third, MakeVendorItems(Candidates));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	FAcUiVendor Other = MakeVendor(14, true, false, 1000);
	Other.VendorIid = OtherVendorIid;
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, Other, MakeVendorItems(Candidates));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestTrue(TEXT("another vendor opening forgets the item"), StagedIids().IsEmpty());
	TestTrue(TEXT("no inventory request was sent"), Window.Sent.IsEmpty());
	return true;
}

// #1951: a drag over the Vendor shows what a drop would do, a mark centred on the trade area (retail's drop
// lands on the sell list): Accept while at least one dragged item would go on the sell list (a mixed
// selection too; the drop's footer names what the vendor refused), Reject when none would, while a trade
// runs, or for a loot item. Leaving the window or dropping on it puts the mark away; the drop stages as
// before.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorDragVerdictTest,
	"Mattekar.UI.Vendor.DragVerdict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorDragVerdictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	constexpr int64 DaggerIid = 0x80002030;
	constexpr int64 StoneIid = 0x80002031;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0),
		MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1)});
	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2434, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags &= ~static_cast<int64>(AC_VENDOR_ITEM_ACCEPTED);
	PublishVendorSelling(*Window.Domain, 12, {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40), Stone}, 1000);
	UAcVendorWidget& Vendor = *Window.Vendor;
	if (!TestTrue(TEXT("the Vendor is open"), Vendor.IsEffectivelyShown()))
	{
		return false;
	}
	TestEqual(TEXT("no mark at rest"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::None);

	const auto Drag = [&Vendor](TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Vendor);
		Operation->PrimaryIid = Iids[0];
		Operation->SourceIids = MoveTemp(Iids);
		return Operation;
	};

	UAcInventoryDragOperation* Dagger = Drag({DaggerIid});
	TestTrue(TEXT("the window takes a drag of an item the vendor buys"), FAcVendorWidgetTestAccess::DragOver(Vendor, Dagger));
	TestEqual(TEXT("and shows Accept"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::Accept);
	const UWidget* Hint = Window.Find<UWidget>(TEXT("VendorTradeState"));
	TestTrue(TEXT("the empty trade list's hint gives way to the mark"), Hint && Hint->GetRenderOpacity() == 0.0f);
	FAcVendorWidgetTestAccess::DragLeave(Vendor, Dagger);
	TestEqual(TEXT("leaving the window puts the mark away"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor),
		EAcUiItemSlotDrop::None);
	TestTrue(TEXT("and brings the hint back"), Hint && Hint->GetRenderOpacity() == 1.0f);

	FAcVendorWidgetTestAccess::DragOver(Vendor, Drag({StoneIid}));
	TestEqual(TEXT("an item the vendor won't buy shows Reject"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor),
		EAcUiItemSlotDrop::Reject);
	FAcVendorWidgetTestAccess::DragOver(Vendor, Drag({StoneIid, DaggerIid}));
	TestEqual(TEXT("a selection with anything the vendor buys shows Accept"),
		FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::Accept);

	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(&Vendor);
	Loot->SourceIid = 0x80002040;
	FAcVendorWidgetTestAccess::DragOver(Vendor, Loot);
	TestEqual(TEXT("a loot item shows Reject"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::Reject);
	TestFalse(TEXT("and its drop is not the window's"), FAcVendorWidgetTestAccess::Drop(Vendor, Loot));
	TestEqual(TEXT("a drop puts the mark away"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::None);

	FAcVendorWidgetTestAccess::DragOver(Vendor, Dagger);
	TestTrue(TEXT("dropping the item the vendor buys stages it"), FAcVendorWidgetTestAccess::Drop(Vendor, Dagger) &&
		Window.Model().GetVendorStage().Num() == 1 && Window.Model().GetVendorStage()[0].Iid == DaggerIid);
	TestEqual(TEXT("and puts the mark away"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::None);

	Window.ClickCommit();
	if (!TestEqual(TEXT("the sale runs"), Window.State(), EAcVendorTransactionState::Running))
	{
		return false;
	}
	FAcVendorWidgetTestAccess::DragOver(Vendor, Drag({DaggerIid}));
	TestEqual(TEXT("while a trade runs a drag shows Reject"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor),
		EAcUiItemSlotDrop::Reject);

	// The session's end collapses the window and its mark.
	PublishVendor(Window.Model(), 12, false);
	TestEqual(TEXT("a closed Vendor shows no mark"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::None);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
