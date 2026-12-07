#include "AcExternalContainerWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"

#include "Components/VerticalBox.h"

// #2426: a rebuild of the loot window (another snapshot, fewer items) re-targets its pooled slots and keeps
// their Slate widgets: no item slot, empty slot or pack cell is taken out of its panel and built again. The
// slots a smaller container does not show wait in the grid, collapsed, and show again on the same widgets.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerKeepsSlotWidgetsTest,
	"Mattekar.UI.ExternalContainer.KeepsSlotWidgets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerKeepsSlotWidgetsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out slot checks are skipped"));
		return true;
	}
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 PackIid = 0x80000300;
	const auto Publish = [&Window, PackIid](int64 Generation, int32 Coins)
	{
		TArray<FAcUiInventoryItem> Items = ThreeCoins();
		Items.Add(MakeItem(CoinIid + 3, TEXT("Iron Coin"), RootIid, 4));
		Items.SetNum(Coins);
		Items.Add(MakePack(PackIid, TEXT("Sack"), 3, 24));
		PublishContainer(Window.Model(), Generation, MoveTemp(Items));
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	};
	const UAcExternalContainerWidget& Container = *Window.Container;
	const UWrapBox* Grid = Window.Find<UWrapBox>(TEXT("ContainerItems"));
	const UVerticalBox* Strip = Window.Find<UVerticalBox>(TEXT("ContainerPacks"));
	Publish(30, 3);
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Pool = FAcExternalContainerWidgetTestAccess::ItemPool(Container);
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Packs = FAcExternalContainerWidgetTestAccess::Packs(Container);
	const UAcUiItemSlot* Cell = FAcExternalContainerWidgetTestAccess::EmptySlot(Container, 0);
	if (!TestTrue(TEXT("the three coins, an empty slot and the sack show"), Grid != nullptr && Strip != nullptr &&
		Pool.Num() == 3 && FAcExternalContainerWidgetTestAccess::Slots(Container).Num() == 3 && Cell != nullptr &&
		Packs.Num() == 1))
	{
		return false;
	}
	TArray<TWeakPtr<SWidget>> Built;
	for (const UAcInventoryItemWidget* Widget : Pool)
	{
		Built.Add(Widget->GetCachedWidget());
	}
	const TWeakPtr<SWidget> CellBuilt = Cell->GetCachedWidget();
	const TWeakPtr<SWidget> PackBuilt = Packs[0]->GetCachedWidget();
	const auto Kept = [&]()
	{
		for (int32 Index = 0; Index < Built.Num(); ++Index)
		{
			if (!Built[Index].IsValid() || Built[Index].Pin() != Pool[Index]->GetCachedWidget())
			{
				return false;
			}
		}
		return CellBuilt.IsValid() && CellBuilt.Pin() == Cell->GetCachedWidget() &&
			PackBuilt.IsValid() && PackBuilt.Pin() == Packs[0]->GetCachedWidget();
	};
	TestTrue(TEXT("each slot has its Slate widgets"), Kept());

	Publish(31, 1);
	TestEqual(TEXT("a snapshot with one coin shows one"), FAcExternalContainerWidgetTestAccess::Slots(Container).Num(), 1);
	for (int32 Index = 1; Index < 3; ++Index)
	{
		TestTrue(FString::Printf(TEXT("slot %d, not shown, waits in the grid, collapsed"), Index),
			Pool[Index]->GetParent() == Grid && Pool[Index]->GetVisibility() == ESlateVisibility::Collapsed);
	}
	TestTrue(TEXT("the empty slots follow the coin"), FAcExternalContainerWidgetTestAccess::EmptySlot(Container, 0) == Cell &&
		Grid->GetChildIndex(Cell) > Grid->GetChildIndex(Pool[0].Get()));
	TestTrue(TEXT("on the Slate widgets every slot had, the sack's too"), Kept());

	Publish(32, 3);
	TestTrue(TEXT("three coins again show on the same slots"), FAcExternalContainerWidgetTestAccess::Slots(Container).Num() == 3 &&
		Pool[1]->GetVisibility() != ESlateVisibility::Collapsed && Pool[2]->GetVisibility() != ESlateVisibility::Collapsed);
	TestTrue(TEXT("with their Slate widgets"), Kept());

	// A fourth coin grows the pool while the empty slots are in the grid: the new slot goes before them.
	Publish(33, 4);
	const UAcUiItemSlot* FirstCell = FAcExternalContainerWidgetTestAccess::EmptySlot(Container, 0);
	TestTrue(TEXT("a fourth coin gets a new slot, before the empty slots"), Pool.Num() == 4 &&
		FAcExternalContainerWidgetTestAccess::Slots(Container).Num() == 4 && FirstCell != nullptr &&
		Grid->GetChildIndex(Pool[3].Get()) < Grid->GetChildIndex(FirstCell));
	bool bItemsKept = true;
	for (int32 Index = 0; Index < Built.Num(); ++Index)
	{
		bItemsKept &= Built[Index].IsValid() && Built[Index].Pin() == Pool[Index]->GetCachedWidget();
	}
	TestTrue(TEXT("the slots before it keep their Slate widgets"), bItemsKept);

	PublishClosed(Window.Model(), 34);
	TestTrue(TEXT("a close keeps them in their panels, collapsed"), Pool[0]->GetParent() == Grid &&
		Pool[0]->GetVisibility() == ESlateVisibility::Collapsed && Packs.IsEmpty() &&
		FAcExternalContainerWidgetTestAccess::ItemPool(Container).Num() == 4);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
