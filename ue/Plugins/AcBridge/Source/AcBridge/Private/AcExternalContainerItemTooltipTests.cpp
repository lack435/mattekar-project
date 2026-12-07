#include "AcExternalContainerWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"

// #2325: a loot slot shows the Inventory's item tooltip. Before an appraisal it has the name and
// "Appraising..." (the slot's hover asks for one; its menu has no Inspect to point at); the appraisal
// (off the UI-event ring, which the domain used to drop for an item the player does not own) fills in
// its make and weapon lines and survives the next inventory snapshot; the container session's end
// drops it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExternalContainerItemTooltipTest,
	"Mattekar.UI.ExternalContainer.ItemTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExternalContainerItemTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcExternalContainerWidgetTests;
	constexpr int64 DaggerIid = 0x80000400;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto Has = [](const FAcUiRichTooltipContent& Content, const TCHAR* Text, const TCHAR* Value = TEXT(""))
	{
		return Content.Lines.ContainsByPredicate([Text, Value](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString() == Text && Line.Value.ToString() == Value;
		});
	};
	PublishInventory(Window.Model(), 10, {});
	PublishContainer(Window.Model(), 20, {MakeItem(DaggerIid, TEXT("Dagger"), RootIid, 0)});
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Grid = FAcExternalContainerWidgetTestAccess::Slots(*Window.Container);
	if (!TestTrue(TEXT("the dagger has a slot"), Grid.Num() == 1 && Grid[0]->GetItemIid() == DaggerIid))
	{
		return false;
	}
	UAcInventoryItemWidget& Dagger = *Grid[0];

	const FAcUiRichTooltipContent Bare = UAcTooltipWidget::GetRichContent(&Dagger);
	TestTrue(TEXT("the slot's tooltip is the item tooltip, titled by its name"), !Bare.Lines.IsEmpty() &&
		Bare.Lines[0].Kind == EAcUiRichTooltipLineKind::Title && Bare.Lines[0].Text.ToString() == TEXT("Dagger"));
	TestTrue(TEXT("before its appraisal it says one is coming"), Has(Bare, TEXT("Appraising...")));
	TestFalse(TEXT("and points at no Inspect (the loot menu has none)"), Bare.ToText().ToString().Contains(TEXT("Inspect")));
	TestTrue(TEXT("it says how to take it"), Bare.ToText().ToString().Contains(TEXT("Double-click to take it")));
	if (UAcUiItemSlot* Tile = Dagger.GetTile())
	{
		Tile->OnSlotHovered().Broadcast(*Tile, Tile->GetPayload());
	}

	FAcUiAppraisal Appraisal;
	Appraisal.Iid = DaggerIid;
	Appraisal.bSuccess = true;
	Appraisal.bHasValue = true;
	Appraisal.Value = 40;
	Appraisal.bHasEncumbrance = true;
	Appraisal.Encumbrance = 135;
	Appraisal.bHasWeapon = true;
	Appraisal.WeaponDamage = 4;
	Appraisal.WeaponTime = 20;
	Appraisal.DamageType = 0x003;
	FAcInventoryDomainTestAccess::Appraise(*Window.Domain, Appraisal);
	const FAcUiRichTooltipContent Rich = UAcTooltipWidget::GetRichContent(&Dagger);
	TestTrue(TEXT("its appraisal is kept although the player doesn't own it"),
		Has(Rich, TEXT("Value"), TEXT("40")) && Has(Rich, TEXT("Burden"), TEXT("135")));
	TestTrue(TEXT("its weapon lines show"), Rich.Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Damage");
	}));
	TestFalse(TEXT("and nothing is coming any more"), Has(Rich, TEXT("Appraising...")));
	if (UAcUiItemSlot* Tile = Dagger.GetTile())
	{
		Tile->OnSlotUnhovered().Broadcast(*Tile, Tile->GetPayload());
	}

	FAcUiInventoryDetail Kept;
	PublishInventory(Window.Model(), 11, {});
	TestTrue(TEXT("the next inventory snapshot keeps the container item's appraisal"),
		Window.Model().GetItemDetail(DaggerIid, Kept));
	PublishContainer(Window.Model(), 21, {MakeItem(DaggerIid, TEXT("Dagger"), RootIid, 0)});
	TestTrue(TEXT("and so does the container's next snapshot"), Window.Model().GetItemDetail(DaggerIid, Kept));

	PublishClosed(Window.Model(), 22);
	TestFalse(TEXT("the container session's end drops it"), Window.Model().GetItemDetail(DaggerIid, Kept));
	FAcUiAppraisal Late = Appraisal;
	FAcInventoryDomainTestAccess::Appraise(*Window.Domain, Late);
	TestFalse(TEXT("and an appraisal that comes after it is not kept"), Window.Model().GetItemDetail(DaggerIid, Kept));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
