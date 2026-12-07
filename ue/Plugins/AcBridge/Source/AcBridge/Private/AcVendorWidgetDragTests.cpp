#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDragOperation.h"

#include "AcVendorWidgetTestFixture.h"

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
