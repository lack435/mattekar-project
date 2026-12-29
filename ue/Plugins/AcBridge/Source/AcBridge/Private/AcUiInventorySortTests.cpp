#include "AcUiInventoryModel.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventorySortTest, "Mattekar.Inventory.SortKeepsSameItemsTogether",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventorySortTest::RunTest(const FString& Parameters)
{
	constexpr int64 Player = 1;
	constexpr int64 Sack = 2;
	const auto MakeItem = [](int64 Iid, int64 Parent, int32 Ordinal, const TCHAR* Name, int32 Type, int32 Value, int32 Burden)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.ParentIid = Parent;
		Item.Ordinal = Ordinal;
		Item.Name = Name;
		Item.ItemType = Type;
		Item.BaseValue = Value;
		Item.BaseBurden = Burden;
		return Item;
	};
	TArray<FAcUiInventoryItem> Items;
	Items.Add(MakeItem(10, Player, 0, TEXT("Ruby"), 2, 50, 5));
	Items.Add(MakeItem(11, Player, 1, TEXT("Sword"), 1, 50, 90));
	Items.Add(MakeItem(12, Player, 2, TEXT("Agate"), 2, 50, 5));
	Items.Add(MakeItem(13, Player, 3, TEXT("ruby"), 2, 50, 5));
	Items.Add(MakeItem(14, Player, 4, TEXT("Axe"), 1, 80, 90));
	Items.Add(MakeItem(15, Sack, 0, TEXT("Agate"), 2, 50, 5));
	UAcUiInventoryModel* Model = NewObject<UAcUiInventoryModel>();
	Model->ReplaceSnapshot(true, true, 0, 1, 1, static_cast<uint32>(Player), 1, 0, 1000, 0, 100, 6, 102, 7, 6, 2, 6, MoveTemp(Items));

	const auto Order = [Model](EAcInventoryView View, EAcInventorySort Sort)
	{
		return FString::JoinBy(Model->GetViewItems(View, Player, Sort, EAcInventoryFilter::All, FString()), TEXT(" "),
			[](const FAcUiInventoryItem& Item) { return LexToString(Item.Iid); });
	};
	TestEqual(TEXT("type"), Order(EAcInventoryView::PhysicalBags, EAcInventorySort::Type), TEXT("14 11 12 10 13"));
	TestEqual(TEXT("value"), Order(EAcInventoryView::PhysicalBags, EAcInventorySort::Value), TEXT("14 12 10 13 11"));
	TestEqual(TEXT("burden"), Order(EAcInventoryView::PhysicalBags, EAcInventorySort::Burden), TEXT("14 11 12 10 13"));
	TestEqual(TEXT("name"), Order(EAcInventoryView::PhysicalBags, EAcInventorySort::Name), TEXT("12 14 10 13 11"));
	TestEqual(TEXT("pack order"), Order(EAcInventoryView::PhysicalBags, EAcInventorySort::Physical), TEXT("10 11 12 13 14"));
	TestEqual(TEXT("type over all packs"), Order(EAcInventoryView::OneBag, EAcInventorySort::Type), TEXT("14 11 12 15 10 13"));
	return true;
}

#endif
