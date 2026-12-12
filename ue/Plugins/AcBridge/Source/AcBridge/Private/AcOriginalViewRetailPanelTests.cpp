// Original View retail panel layouts: toolbar, environment panel (trade, vendor), combat panel,
// spellbook, tooltips, item cooldowns, examination and indicators.
#include "AcOriginalViewRetailArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCombatPanelRetailLayout.h"
#include "AcCore/AcUiPanel.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcExaminationRetailLayout.h"
#include "AcIndicatorsRetailLayout.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewRetailWindow.h"
#include "AcOriginalViewWindowPlacement.h"
#include "AcRetailUiDomain.h"
#include "AcSpellbookRetailLayout.h"
#include "AcToolbarRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Toolbar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the toolbar is not checked"));
		return true;
	}
	// The floating toolbar (re/wire/ui-toolbar.md): its 18 shortcut lists in slot order, two rows of nine inside the
	// 5-pixel frame, and its frame's bars (its top and sides drag it, its bottom resizes it).
	const TSharedPtr<IAcOriginalViewRetailWindow> Toolbar =
		Retail->CreateRetailWindow(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey);
	if (!TestTrue(TEXT("The toolbar builds"), Toolbar.IsValid()))
	{
		return false;
	}
	FIntRect Rect;
	for (int32 Slot = 0; Slot < 9; ++Slot)
	{
		TestTrue(FString::Printf(TEXT("Shortcut %d stands in row 1"), Slot),
			Toolbar->FindElementRect(AcToolbarRetail::ShortcutLists[Slot], Rect) &&
			Rect.Min == FIntPoint(5 + 6 + 32 * Slot, 5 + 58));
	}
	// The second row shows once the window is resized taller (at 100 the frame's bottom covers it).
	Toolbar->ResizeRoot(FIntPoint(310, 132));
	TestTrue(TEXT("Resized taller, shortcut 10 stands in row 2"),
		Toolbar->FindElementRect(AcToolbarRetail::ShortcutLists[9], Rect) && Rect.Min == FIntPoint(5 + 6, 5 + 90));
	int32 DragBars = 0;
	int32 BottomBars = 0;
	for (const FAcRetailWindowBar& Bar : Toolbar->GetWindowBars())
	{
		DragBars += Bar.Edge == 0u ? 1 : 0;
		BottomBars += Bar.Edge == 6u ? 1 : 0;
	}
	TestTrue(TEXT("The toolbar drags by five bars and resizes by its three bottom ones"), DragBars == 5 && BottomBars == 3);
	const FAcRetailWindowLimits Limits = Toolbar->GetWindowLimits();
	TestTrue(TEXT("Its height runs from 100 to 132"), Limits.MinHeight == 100 && Limits.MaxHeight == 132);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailEnvPanelTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanel.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailEnvPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the environment panel is not checked"));
		return true;
	}
	// The floating environment panel (re/wire/ui-env-panel.md) with its loot page: the page's lists in its 5-pixel
	// frame, the item list a strip that scrolls across by its scrollbar, and the frame's bars.
	const TSharedPtr<IAcOriginalViewRetailWindow> Panel =
		Retail->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
	if (!TestTrue(TEXT("The environment panel builds"), Panel.IsValid()))
	{
		return false;
	}
	Panel->SetVisible(AcEnvPanelRetail::RootKey, true);
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::ExternalContainerPage);
	}
	FIntRect Top;
	FIntRect Items;
	TestTrue(TEXT("The container's own slot stands at the page's top left"),
		Panel->FindElementRect(AcEnvPanelRetail::TopContainerList, Top) && Top.Min == FIntPoint(5 + 5, 5 + 5));
	if (!TestTrue(TEXT("The item list stands under it"), Panel->FindElementRect(AcEnvPanelRetail::ItemList, Items) &&
		Items.Min.Y > Top.Max.Y))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(30);
	Panel->SetItemList(AcEnvPanelRetail::ItemList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	const FIntPoint First = Items.Min + FIntPoint(1, 1);
	TestTrue(TEXT("Its first slot is where the list starts"),
		Panel->FindItemSlotAt(First, ListId, Index) && ListId == AcEnvPanelRetail::ItemList && Index == 0);
	// Thirty 32-pixel slots overflow the strip: its scrollbar's far arrow steps it a slot across.
	FIntRect Bar;
	if (TestTrue(TEXT("The strip's scrollbar shows"), Panel->FindElementRect(AcEnvPanelRetail::ItemListScrollbar, Bar) &&
		Bar.Width() > 0))
	{
		Panel->MovePointer(FIntPoint(Bar.Max.X - 2, Bar.Min.Y + Bar.Height() / 2));
		Panel->PressPointer(0.0);
		Panel->ReleasePointer();
		TestTrue(TEXT("Stepped across, the slot at the list's start is the second"),
			Panel->FindItemSlotAt(First, ListId, Index) && Index == 1);
	}
	int32 DragBars = 0;
	int32 ResizeBars = 0;
	for (const FAcRetailWindowBar& WindowBar : Panel->GetWindowBars())
	{
		DragBars += WindowBar.Edge == 0u ? 1 : 0;
		ResizeBars += WindowBar.Edge != 0u ? 1 : 0;
	}
	TestTrue(TEXT("The panel drags by its top and bottom and resizes by its six side bars"), DragBars == 2 && ResizeBars == 6);
	const FAcRetailWindowLimits Limits = Panel->GetWindowLimits();
	TestTrue(TEXT("Its width runs from 410 to 1000 at a fixed height of 120"), Limits.MinWidth == 410 &&
		Limits.MaxWidth == 1000 && Limits.MinHeight == 120 && Limits.MaxHeight == 120);

	// An empty strip that counts its own places fills its view; resized wider, it fills the wider view.
	const TSharedPtr<IAcOriginalViewRetailWindow> Chest =
		Retail->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
	Chest->SetVisible(AcEnvPanelRetail::RootKey, true);
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Chest->SetVisible(Page, Page == AcEnvPanelRetail::ExternalContainerPage);
	}
	Chest->SetItemList(AcEnvPanelRetail::ItemList, {});
	FIntRect Strip;
	if (TestTrue(TEXT("The empty strip stands"), Chest->FindElementRect(AcEnvPanelRetail::ItemList, Strip)))
	{
		const FIntPoint LastPlace(Strip.Max.X - 20, Strip.Min.Y + 1);
		TestTrue(TEXT("Its view is filled with places"), Chest->FindItemSlotAt(LastPlace, ListId, Index) && Index > 0);
		Chest->ResizeRoot(FIntPoint(800, 120));
		FIntRect Wider;
		TestTrue(TEXT("Resized wider, the strip widens and its new width is filled with places too"),
			Chest->FindElementRect(AcEnvPanelRetail::ItemList, Wider) && Wider.Width() > Strip.Width() &&
			Chest->FindItemSlotAt(FIntPoint(Wider.Max.X - 20, Wider.Min.Y + 1), ListId, Index) && Index > 0);
	}

	// The vendor page (re/wire/ui-vendor.md): its tabs, its goods strip under the type menu, and the type menu's pop-up
	// (its own layout) listing entries 18 pixels apart that are found where they draw.
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::VendorPage);
	}
	FIntRect Tab;
	FIntRect Menu;
	FIntRect Goods;
	TestTrue(TEXT("The vendor's tabs stand along its top, the type menu under them and the goods under the menu"),
		Panel->FindElementRect(AcVendorRetail::ItemsTab, Tab) && Panel->FindElementRect(AcVendorRetail::TypeMenu, Menu) &&
		Panel->FindElementRect(AcVendorRetail::GoodsList, Goods) && Menu.Min.Y >= Tab.Max.Y && Goods.Min.Y >= Menu.Max.Y);
	const TSharedPtr<IAcOriginalViewRetailWindow> Popup =
		Retail->CreateRetailWindow(AcVendorRetail::MenuLayout, AcVendorRetail::MenuPopupKey);
	if (TestTrue(TEXT("The type menu's pop-up builds"), Popup.IsValid()))
	{
		Popup->SetTextList(AcVendorRetail::MenuPopupList, AcVendorRetail::MenuLayout, AcVendorRetail::MenuPopupEntryKey,
			{TEXT("Armor"), TEXT("Food"), TEXT("Gems")}, 1);
		TestTrue(TEXT("Its second entry is found 18 pixels down"),
			Popup->FindItemSlotAt(FIntPoint(5, 18 + 5), ListId, Index) && ListId == AcVendorRetail::MenuPopupList && Index == 1);
	}

	// The trade page (re/wire/ui-trade.md): the partner's strip on the left half, yours on the right, each finding its
	// slots where they draw.
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::SecureTradePage);
	}
	FIntRect Partner;
	FIntRect Self;
	if (TestTrue(TEXT("The trade page's partner strip stands left of yours"),
		Panel->FindElementRect(AcTradeRetail::PartnerList, Partner) && Panel->FindElementRect(AcTradeRetail::SelfList, Self) &&
		Partner.Max.X <= Self.Min.X))
	{
		Panel->SetItemList(AcTradeRetail::SelfList, {FAcOriginalViewItemSlot()});
		TestTrue(TEXT("Your strip's first slot is where it starts"),
			Panel->FindItemSlotAt(Self.Min + FIntPoint(1, 1), ListId, Index) && ListId == AcTradeRetail::SelfList && Index == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarUseTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarUseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcToolbarRetail::IsUseGhosted;
	constexpr uint32 Creature = 0x10u;
	TestFalse(TEXT("A vendor with remote use is enabled"), IsUseGhosted(Creature, 0x20u, 0u));
	TestTrue(TEXT("An inert creature is ghosted"), IsUseGhosted(Creature, 1u, 0u));
	TestTrue(TEXT("The cannot-use bit wins even with target and remote bits"), IsUseGhosted(Creature, 0x00040021u, 0u));
	TestFalse(TEXT("The wire default has its cannot-use bit clear"), IsUseGhosted(Creature, 0u, 0u));
	TestFalse(TEXT("A nonzero combat use enables the button"), IsUseGhosted(0u, 1u, 3u));
	TestFalse(TEXT("Armour can be equipped"), IsUseGhosted(0x2u, 1u, 0u));
	TestFalse(TEXT("Clothing can be equipped"), IsUseGhosted(0x4u, 1u, 0u));
	TestFalse(TEXT("Jewellery can be equipped"), IsUseGhosted(0x8u, 1u, 0u));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarSplitTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcToolbarRetail::SplitFromSlider;
	TestEqual(TEXT("The far left splits off 1"), SplitFromSlider(0.0f, 20), 1);
	TestEqual(TEXT("The far right carries the whole stack"), SplitFromSlider(1.0f, 20), 20);
	TestEqual(TEXT("Halfway is one more than half"), SplitFromSlider(0.5f, 20), 11);
	TestEqual(TEXT("A share below one is still 1"), SplitFromSlider(0.04f, 20), 1);
	TestEqual(TEXT("A position past the track is clamped"), SplitFromSlider(1.5f, 20), 20);
	TestEqual(TEXT("A large stack does not overflow"), SplitFromSlider(1.0f, 50000), 50000);
	// The entry box's text, read as wcstoul reads it, within [1, stack].
	using AcToolbarRetail::SplitFromText;
	TestEqual(TEXT("Typed digits are the split"), SplitFromText(TEXT("7"), 20), 7);
	TestEqual(TEXT("An empty box is 1"), SplitFromText(TEXT(""), 20), 1);
	TestEqual(TEXT("0 is 1"), SplitFromText(TEXT("000"), 20), 1);
	TestEqual(TEXT("Above the stack is the stack"), SplitFromText(TEXT("250"), 20), 20);
	TestEqual(TEXT("Only the leading digits count"), SplitFromText(TEXT("12x9"), 20), 12);
	TestEqual(TEXT("Past 32 bits it saturates, then clamps"), SplitFromText(TEXT("99999999999999999999"), 50000), 50000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailCombatPanelTest,
	"Mattekar.UI.OriginalView.RetailUiHost.CombatPanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailCombatPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the combat panel is not checked"));
		return true;
	}
	namespace Combat = AcCombatPanelRetail;
	// The floating combat panel (re/wire/ui-combat-panel.md) on its spellcasting page: the tabs along its top, the open
	// tab's favorites in the first bank's list, and the Cast button right of the list.
	const TSharedPtr<IAcOriginalViewRetailWindow> Panel = Retail->CreateRetailWindow(Combat::LayoutId, Combat::RootKey);
	if (!TestTrue(TEXT("The combat panel builds"), Panel.IsValid()))
	{
		return false;
	}
	Panel->SetVisible(Combat::RootKey, true);
	Panel->SetVisible(Combat::CombatPage, false);
	Panel->SetVisible(Combat::SpellPage, true);
	for (int32 Bank = 0; Bank < UE_ARRAY_COUNT(Combat::Banks); ++Bank)
	{
		Panel->SetVisible(Combat::Banks[Bank], Bank == 0);
	}
	FIntRect FirstTab;
	FIntRect SecondTab;
	FIntRect List;
	FIntRect Cast;
	TestTrue(TEXT("Tab I stands at the page's top left, tab II beside it"),
		Panel->FindElementRect(Combat::Tabs[0], FirstTab) && Panel->FindElementRect(Combat::Tabs[1], SecondTab) &&
		FirstTab.Min == FIntPoint(5, 5) && SecondTab.Min.X == FirstTab.Max.X);
	if (!TestTrue(TEXT("The spell list stands under the tabs, the Cast button right of it"),
		Panel->FindElementRect(Combat::SpellList, List) && Panel->FindElementRect(Combat::CastButton, Cast) &&
		List.Min.Y >= FirstTab.Max.Y && Cast.Min.X >= List.Max.X))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(3);
	Panel->SetItemList(Combat::SpellList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	TestTrue(TEXT("The second favorite is found a slot along the list"),
		Panel->FindItemSlotAt(List.Min + FIntPoint(32 + 1, 1), ListId, Index) && ListId == Combat::SpellList && Index == 1);
	Slots.SetNum(40);
	Panel->SetItemList(Combat::SpellList, Slots);
	const FIntPoint ListRight(List.Max.X - 2, List.Min.Y + 1);
	TestTrue(TEXT("The last favorite starts outside the scroll view"),
		Panel->FindItemSlotAt(ListRight, ListId, Index) && Index < Slots.Num() - 1);
	Panel->RevealItemListRow(Combat::SpellList, Slots.Num() - 1);
	TestTrue(TEXT("Revealing the last favorite scrolls the horizontal list"),
		Panel->FindItemSlotAt(ListRight, ListId, Index) && ListId == Combat::SpellList && Index == Slots.Num() - 1);
	Panel->MovePointer(Cast.Min + FIntPoint(2, 2));
	TestEqual(TEXT("The Cast button takes a press"), Panel->PressPointer(0.0), Combat::CastButton);
	Panel->ReleasePointer();

	// The combat page: its attack buttons take a press (the attack builds while one is held) and its slider stands.
	Panel->SetVisible(Combat::SpellPage, false);
	Panel->SetVisible(Combat::CombatPage, true);
	FIntRect High;
	FIntRect Slider;
	if (TestTrue(TEXT("The attack buttons and the power slider stand"), Panel->FindElementRect(Combat::HighAttack, High) &&
		Panel->FindElementRect(Combat::PowerSlider, Slider) && Slider.Width() > 0 && High.Min.X >= Slider.Max.X))
	{
		Panel->MovePointer(High.Min + FIntPoint(2, 2));
		TestEqual(TEXT("High takes a press"), Panel->PressPointer(0.0), Combat::HighAttack);
		Panel->ReleasePointer();
	}
	for (const uint32 Checkbox : {Combat::RepeatAttacks, Combat::AutoTarget, Combat::KeepTargetInView})
	{
		FIntRect Box;
		if (TestTrue(TEXT("Each installed checkbox has its own box"), Panel->FindElementRect(Checkbox, Box)))
		{
			Panel->MovePointer(Box.Min + FIntPoint(2, 2));
			TestEqual(TEXT("Click reaches the correct checkbox despite its repeated dot template"),
				Panel->PressPointer(0.0), Checkbox);
			TestEqual(TEXT("A release over that checkbox clicks it"), Panel->ReleasePointer(), Checkbox);
		}
	}
	FIntRect RepeatAttacks;
	if (Panel->FindElementRect(Combat::RepeatAttacks, RepeatAttacks))
	{
		const FString Help = Retail->FormatRetailText(Combat::OptionStringTable, "ID_PlayerOption_AutoRepeatAttack_Help", {});
		Panel->SetElementTooltip(Combat::RepeatAttacks, Help);
		Panel->MovePointer(RepeatAttacks.Min + FIntPoint(2, 2));
		FAcRetailTooltip Tooltip;
		TestTrue(TEXT("The checkbox publishes its installed help in the authored template"), !Help.IsEmpty() &&
			Panel->FindPointerTooltip(Tooltip) && Tooltip.OwnerElementId == Combat::RepeatAttacks &&
			Tooltip.Text == Help && Tooltip.TemplateElementId == 0x10000397u);
	}
	const FAcRetailWindowLimits Limits = Panel->GetWindowLimits();
	TestTrue(TEXT("Its width runs from 410 and its height from 70 to 90"), Limits.MinWidth == 410 &&
		Limits.MinHeight == 70 && Limits.MaxHeight == 90);

	// The power bar: its meter inside its 5-pixel frame.
	const TSharedPtr<IAcOriginalViewRetailWindow> PowerBar =
		Retail->CreateRetailWindow(Combat::PowerBarLayoutId, Combat::PowerBarRootKey);
	if (!TestTrue(TEXT("The power bar builds"), PowerBar.IsValid()))
	{
		return false;
	}
	PowerBar->SetVisible(Combat::PowerBarRootKey, true);
	FIntRect Meter;
	TestTrue(TEXT("The power bar's meter stands inside its frame"),
		PowerBar->FindElementRect(Combat::PowerBarMeter, Meter) && Meter.Min == FIntPoint(5, 5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailSpellbookTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Spellbook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailSpellbookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the spellbook is not checked"));
		return true;
	}
	namespace Spellbook = AcSpellbookRetail;
	// The spellbook page (re/wire/ui-spellbook.md): its two tabs over the page, the spell list of 32-pixel rows under
	// them, the filter check boxes under the list, and the Delete button.
	const TSharedPtr<IAcOriginalViewRetailWindow> Page = Retail->CreateRetailWindow(Spellbook::LayoutId, Spellbook::RootKey);
	if (!TestTrue(TEXT("The spellbook page builds"), Page.IsValid()))
	{
		return false;
	}
	Page->SetVisible(Spellbook::RootKey, true);
	Page->SetVisible(Spellbook::SpellbookPage, true);
	Page->SetVisible(Spellbook::ComponentsPage, false);
	FIntRect Tab;
	FIntRect List;
	FIntRect Delete;
	FIntRect Creature;
	TestTrue(TEXT("The Spellbook tab stands at the top left"), Page->FindElementRect(Spellbook::SpellbookTab, Tab) &&
		Tab.Min == FIntPoint(0, 0));
	if (!TestTrue(TEXT("The list stands under the tabs, the filters and Delete under the list"),
		Page->FindElementRect(Spellbook::SpellList, List) && Page->FindElementRect(Spellbook::DeleteButton, Delete) &&
		Page->FindElementRect(Spellbook::Filters[0].ElementId, Creature) && List.Min.Y >= Tab.Max.Y &&
		Creature.Min.Y >= List.Max.Y && Delete.Min.Y >= List.Max.Y))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(3);
	Slots[1].Name = TEXT("Heal Self I");
	Page->SetItemList(Spellbook::SpellList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	TestTrue(TEXT("The second spell's row is one row down"),
		Page->FindItemSlotAt(List.Min + FIntPoint(100, 32 + 4), ListId, Index) && ListId == Spellbook::SpellList && Index == 1);
	Page->MovePointer(Delete.Min + FIntPoint(4, 4));
	TestEqual(TEXT("Delete takes a press"), Page->PressPointer(0.0), Spellbook::DeleteButton);
	Page->ReleasePointer();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarDisplacementTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarDisplacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarDisplacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// GetFirstEmptyShortcutToTheRightOf (re/wire/ui-toolbar.md, "Shortcuts"): right of the drop slot first, then from
	// slot 0 up to and including it.
	TArray<bool> Empty;
	Empty.Init(false, 18);
	const auto Find = [&Empty](int32 Slot)
	{
		return AcToolbarRetail::FindFirstEmptyToTheRight(Slot, Empty.Num(), [&Empty](int32 Index) { return Empty[Index]; });
	};
	TestEqual(TEXT("A full bar has no room"), Find(4), static_cast<int32>(INDEX_NONE));
	Empty[2] = true;
	Empty[9] = true;
	TestEqual(TEXT("The first empty slot right of the drop"), Find(4), 9);
	TestEqual(TEXT("Past the last slot it wraps to the start"), Find(12), 2);
	Empty[9] = false;
	Empty[2] = false;
	Empty[4] = true;
	TestEqual(TEXT("The wrap reaches the drop slot itself"), Find(4), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailTooltipsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Tooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailTooltipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the toolbar's tooltips are not checked"));
		return true;
	}
	// #5403 (re/wire/ui-tooltips.md): a shortcut holding a stack shows "N <plural>", a single item its name, each in the
	// template its slot names; the template builds from the same art and fits the text.
	const TSharedPtr<IAcOriginalViewRetailWindow> Toolbar =
		Retail->CreateRetailWindow(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey);
	if (!TestTrue(TEXT("The toolbar builds"), Toolbar.IsValid()))
	{
		return false;
	}
	FAcUiInventoryItem Pyreals;
	Pyreals.Iid = 0x80000401;
	Pyreals.Name = TEXT("Pyreal");
	Pyreals.StackSize = 5;
	FAcUiInventoryItem Axe;
	Axe.Iid = 0x80000402;
	Axe.Name = TEXT("Axe");
	Axe.StackSize = 1;
	FAcOriginalViewItemSlot Stack = AcInventoryRetail::MakeItemSlot(Pyreals, 0, TEXT("Pyreals"));
	Stack.ShortcutNumber = 0;
	FAcOriginalViewItemSlot Single = AcInventoryRetail::MakeItemSlot(Axe, 0);
	Single.ShortcutNumber = 1;
	Toolbar->SetItemList(AcToolbarRetail::ShortcutLists[0], {Stack});
	Toolbar->SetItemList(AcToolbarRetail::ShortcutLists[1], {Single});
	const auto TooltipOver = [&Toolbar](uint32 ElementId, FAcRetailTooltip& OutTooltip)
	{
		FIntRect Rect;
		if (!Toolbar->FindElementRect(ElementId, Rect))
		{
			return false;
		}
		Toolbar->MovePointer(Rect.Min + FIntPoint(4, 4));
		return Toolbar->FindPointerTooltip(OutTooltip);
	};
	FAcRetailTooltip Tooltip;
	if (TestTrue(TEXT("The first shortcut has a tooltip"), TooltipOver(AcToolbarRetail::ShortcutLists[0], Tooltip)))
	{
		TestEqual(TEXT("A stack shows its count and plural"), Tooltip.Text, FString(TEXT("5 Pyreals")));
		const TSharedPtr<IAcOriginalViewRetailWindow> Template =
			Toolbar->CreateTooltipWindow(Tooltip.TemplateLayoutId, Tooltip.TemplateElementId);
		TestTrue(FString::Printf(TEXT("Its template (0x%08X in 0x%08X) builds and fits the text"), Tooltip.TemplateElementId,
			Tooltip.TemplateLayoutId), Template.IsValid() && Template->SetTooltipText(0u, Tooltip.Text) &&
			Template->GetBrush().ImageSize.X > 0.0);
	}
	TestTrue(TEXT("The second shortcut shows its item's name"),
		TooltipOver(AcToolbarRetail::ShortcutLists[1], Tooltip) && Tooltip.Text == TEXT("Axe"));
	// A layout's own tooltip text (StringInfo 0x49, a string-table row): the Inventory's Slots toggle names itself, in the
	// tooltip template it names (another root of the tooltip layout, whose text element its root names by 0x4A).
	const TSharedPtr<IAcOriginalViewRetailWindow> Inventory =
		Retail->CreateRetailWindow(AcInventoryRetail::LayoutId, AcInventoryRetail::RootKey);
	FIntRect Slots;
	if (TestTrue(TEXT("The Inventory builds with its Slots toggle"), Inventory.IsValid() &&
		Inventory->FindElementRect(AcInventoryRetail::SlotsButton, Slots)))
	{
		Inventory->MovePointer(Slots.Min + FIntPoint(2, 2));
		const bool bFound = Inventory->FindPointerTooltip(Tooltip);
		AddInfo(FString::Printf(TEXT("The Slots toggle's tooltip: \"%s\" template 0x%08X in 0x%08X"), *Tooltip.Text,
			Tooltip.TemplateElementId, Tooltip.TemplateLayoutId));
		TestTrue(TEXT("The Slots toggle shows its layout's text"), bFound && !Tooltip.Text.IsEmpty() &&
			Tooltip.OwnerElementId == AcInventoryRetail::SlotsButton && Tooltip.TemplateLayoutId == AcCore::UiTooltipLayoutId);
		const TSharedPtr<IAcOriginalViewRetailWindow> Template = bFound
			? Inventory->CreateTooltipWindow(Tooltip.TemplateLayoutId, Tooltip.TemplateElementId) : nullptr;
		TestTrue(TEXT("in its template, which fits the text"), Template.IsValid() &&
			Template->SetTooltipText(0u, Tooltip.Text) && Template->GetBrush().ImageSize.X > 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailItemCooldownsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ItemCooldowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailItemCooldownsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #5403 (re/wire/ui-item-cooldowns.md): the stage is truncated remaining / duration x 10 + 1 while the item's group runs.
	FAcItemCooldownsState Cooldowns;
	Cooldowns.bValid = true;
	Cooldowns.Cooldowns.Add({3u, 10.0f, 4.5f});
	Cooldowns.Cooldowns.Add({4u, 10.0f, 10.0f});
	Cooldowns.Cooldowns.Add({5u, 10.0f, 0.2f});
	TestEqual(TEXT("Not running: none"), AcInventoryRetail::GetCooldownStage(Cooldowns, 7), 0);
	TestEqual(TEXT("No group: none"), AcInventoryRetail::GetCooldownStage(Cooldowns, 0), 0);
	TestEqual(TEXT("45% left: the 50% overlay"), AcInventoryRetail::GetCooldownStage(Cooldowns, 3), 5);
	TestEqual(TEXT("Just started: past the 100% overlay's stage"), AcInventoryRetail::GetCooldownStage(Cooldowns, 4), 11);
	TestEqual(TEXT("2% left: the 10% overlay"), AcInventoryRetail::GetCooldownStage(Cooldowns, 5), 1);

	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the slots' cooldown overlays are not checked"));
		return true;
	}
	// The real slot templates carry the overlays (0x1000054F to 0x10000558) and the structure bar they need: a cooling
	// item shows its stage's overlay in a toolbar shortcut and the Inventory's grid; an item not cooling shows none.
	constexpr uint32 FirstOverlay = 0x1000054F;
	const auto ShownOverlay = [](IAcOriginalViewRetailWindow& Window)
	{
		int32 Shown = 0;
		for (uint32 Index = 0; Index < 10; ++Index)
		{
			FIntRect Rect;
			if (Window.FindElementRect(FirstOverlay + Index, Rect))
			{
				Shown = Shown == 0 ? static_cast<int32>(Index) + 1 : -1;
			}
		}
		return Shown;
	};
	FAcUiInventoryItem Kit;
	Kit.Iid = 0x80000403;
	Kit.Name = TEXT("Handy Healing Kit");
	Kit.StackSize = 1;
	Kit.ItemType = 0x80;
	Kit.CooldownId = 3;
	FAcUiInventoryItem Axe;
	Axe.Iid = 0x80000402;
	Axe.Name = TEXT("Axe");
	Axe.ItemType = 0x1;
	for (const TTuple<uint32, uint32, uint32>& Window : {
		MakeTuple(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey, AcToolbarRetail::ShortcutLists[0]),
		MakeTuple(AcInventoryRetail::LayoutId, AcInventoryRetail::RootKey, AcInventoryRetail::GridList)})
	{
		const TSharedPtr<IAcOriginalViewRetailWindow> Built = Retail->CreateRetailWindow(Window.Get<0>(), Window.Get<1>());
		if (!TestTrue(FString::Printf(TEXT("Window 0x%08X builds"), Window.Get<0>()), Built.IsValid()))
		{
			continue;
		}
		Built->SetItemList(Window.Get<2>(), {AcInventoryRetail::MakeItemSlot(Axe, 0, FString(), &Cooldowns)});
		TestEqual(FString::Printf(TEXT("0x%08X: an item not cooling shows no overlay"), Window.Get<0>()),
			ShownOverlay(*Built), 0);
		Built->SetItemList(Window.Get<2>(), {AcInventoryRetail::MakeItemSlot(Kit, 0, FString(), &Cooldowns)});
		TestEqual(FString::Printf(TEXT("0x%08X: a cooling item shows its stage's overlay"), Window.Get<0>()),
			ShownOverlay(*Built), 5);
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailExaminationTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ExaminationWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailExaminationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the examination window is not checked"));
		return true;
	}
	namespace Exam = AcExaminationRetail;
	// The gameplay layout places the floating examination window (re/wire/ui-examination.md), hidden until an examine.
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(800, 600));
	const FAcOriginalViewWindowPlacement* Placed = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::Examination; });
	TestTrue(TEXT("The gameplay layout places the examination window, window id 7, hidden"), Placed &&
		Placed->Box == FIntRect(180, 128, 490, 528) && Placed->WindowId == 0x07u && !Placed->bShown);

	const TSharedPtr<IAcOriginalViewRetailWindow> Window = Retail->CreateRetailWindow(Exam::LayoutId, Exam::RootKey);
	if (!TestTrue(TEXT("The examination window builds"), Window.IsValid()))
	{
		return false;
	}
	Window->SetVisible(Exam::RootKey, true);
	Window->SetVisible(Exam::ItemPage, true);
	Window->SetVisible(Exam::CreaturePage, false);
	Window->SetVisible(Exam::SpellPage, false);
	FIntRect Name;
	FIntRect Page;
	FIntRect Text;
	FIntRect Inscription;
	FIntRect Signature;
	FIntRect Paper;
	FIntRect Close;
	TestTrue(TEXT("The name stands over the item page"), Window->FindElementRect(Exam::DisplayedName, Name) &&
		Window->FindElementRect(Exam::ItemPage, Page) && Name.Max.Y <= Page.Min.Y);
	TestTrue(TEXT("The item page holds its text, then the inscription and its signature on the paper"),
		Window->FindElementRect(Exam::ItemText, Text) && Window->FindElementRect(Exam::InscriptionText, Inscription) &&
		Window->FindElementRect(Exam::InscriptionSignature, Signature) &&
		Window->FindElementRect(Exam::InscriptionPaper, Paper) && Text.Min.Y >= Page.Min.Y && Text.Max.Y <= Paper.Min.Y &&
		Inscription.Min.Y >= Paper.Min.Y && Signature.Min.Y >= Inscription.Max.Y);
	if (TestTrue(TEXT("The close button stands in the title row"), Window->FindElementRect(Exam::CloseButton, Close) &&
		Close.Min.Y < Page.Min.Y))
	{
		Window->MovePointer(Close.Min + FIntPoint(2, 2));
		TestEqual(TEXT("The close button takes a press"), Window->PressPointer(0.0), Exam::CloseButton);
		Window->ReleasePointer();
	}
	// The text takes the examine lines as a document.
	Window->SetText(Exam::DisplayedName, TEXT("Long Sword"));
	Window->SetTextDocument(Exam::ItemText, {TEXT("Value: 1,234"), TEXT("Burden: 250"), FString(), TEXT("Skill: Sword")});
	Window->ScrollLogToOffset(Exam::ItemText, 0);
	const FAcRetailWindowLimits Limits = Window->GetWindowLimits();
	TestTrue(TEXT("It is at least 310 x 400"), Limits.MinWidth == 310 && Limits.MinHeight == 400);

	// The creature page (BasicCreatureExamineUI) in the item page's place, with the creature's header.
	Window->SetVisible(Exam::ItemPage, false);
	Window->SetVisible(Exam::CreaturePage, true);
	Window->SetVisible(Exam::CreatureHeader, true);
	Window->SetVisible(Exam::CharacterHeader, false);
	FIntRect CreaturePage;
	FIntRect Level;
	FIntRect CreatureType;
	FIntRect Attributes;
	FIntRect MiscInfo;
	FIntRect Allegiance;
	FIntRect CharacterHeader;
	TestTrue(TEXT("The creature page takes the item page's place"), !Window->FindElementRect(Exam::ItemPage, Page) &&
		Window->FindElementRect(Exam::CreaturePage, CreaturePage) && CreaturePage.Min.Y >= Name.Max.Y);
	TestTrue(TEXT("It holds the level, the creature's type, the attributes over the misc list, and the allegiance"),
		Window->FindElementRect(Exam::LevelValue, Level) && Window->FindElementRect(Exam::CreatureType, CreatureType) &&
		Window->FindElementRect(Exam::AttributeList, Attributes) && Window->FindElementRect(Exam::MiscInfoList, MiscInfo) &&
		Window->FindElementRect(Exam::AllegianceText, Allegiance) && Attributes.Min.Y >= CreatureType.Max.Y &&
		MiscInfo.Min.Y >= Allegiance.Max.Y);
	TestFalse(TEXT("The character's header is hidden"), Window->FindElementRect(Exam::CharacterHeader, CharacterHeader));
	// The two lists take their rows from the window's own templates: a label and a value each.
	const auto Row = [](uint32 TemplateKey, const TCHAR* Label, const TCHAR* Value)
	{
		FAcRetailListRow Made;
		Made.TemplateKey = TemplateKey;
		Made.Fields.Add({Exam::RowLabel, FString(Label), {}, {}});
		Made.Fields.Add({Exam::RowValue, FString(Value), {}, {}});
		return Made;
	};
	Window->SetLayoutList(Exam::AttributeList, Exam::LayoutId, {Row(Exam::AttributeRow, TEXT("Strength"), TEXT("70")),
		Row(Exam::AttributeRow, TEXT("Health"), TEXT("21/42 (50 %)"))}, INDEX_NONE);
	Window->SetLayoutList(Exam::MiscInfoList, Exam::LayoutId, {Row(Exam::MiscInfoRow, TEXT(""), TEXT("")),
		Row(Exam::MiscInfoRow, TEXT("Head/Chest/Groin"), TEXT("AL: 0/100/100"))}, INDEX_NONE);
	FIntRect Label;
	FIntRect Value;
	TestTrue(TEXT("An attribute row has its label and value side by side"),
		Window->FindListRowFieldRect(Exam::AttributeList, 1, Exam::RowLabel, Label) &&
		Window->FindListRowFieldRect(Exam::AttributeList, 1, Exam::RowValue, Value) && Label.Min.Y == Value.Min.Y &&
		Label.Min.Y > Attributes.Min.Y);
	TestTrue(TEXT("A misc row has its label left of its value"),
		Window->FindListRowFieldRect(Exam::MiscInfoList, 1, Exam::RowLabel, Label) &&
		Window->FindListRowFieldRect(Exam::MiscInfoList, 1, Exam::RowValue, Value) && Label.Max.X <= Value.Min.X);

	// The character page: the same field with the character's header (heritage, profession, PK status).
	Window->SetVisible(Exam::CreatureHeader, false);
	Window->SetVisible(Exam::CharacterHeader, true);
	FIntRect Heritage;
	FIntRect Profession;
	FIntRect PlayerKiller;
	TestTrue(TEXT("The character's header gives heritage, profession and PK status, one under another"),
		Window->FindElementRect(Exam::HeritageText, Heritage) && Window->FindElementRect(Exam::ProfessionText, Profession) &&
		Window->FindElementRect(Exam::PlayerKillerText, PlayerKiller) && Heritage.Max.Y <= Profession.Min.Y &&
		Profession.Max.Y <= PlayerKiller.Min.Y);
	TestFalse(TEXT("The creature's header is hidden"), Window->FindElementRect(Exam::CreatureType, CreatureType));

	// The spell page (SpellExamineUI): the school and the icon over the mana, duration and range, then the text, and the
	// formula's icons in a one-row list, moved and widened to hold them; a row's overlay shows only where it is ghosted.
	Window->SetVisible(Exam::CreaturePage, false);
	Window->SetVisible(Exam::SpellPage, true);
	FIntRect School;
	FIntRect SpellIcon;
	FIntRect Mana;
	FIntRect Duration;
	FIntRect Range;
	FIntRect SpellText;
	TestTrue(TEXT("The spell page holds the school and the icon over the mana, duration and range, then the text"),
		Window->FindElementRect(Exam::SchoolText, School) && Window->FindElementRect(Exam::SpellIcon, SpellIcon) &&
		Window->FindElementRect(Exam::ManaText, Mana) && Window->FindElementRect(Exam::DurationText, Duration) &&
		Window->FindElementRect(Exam::RangeText, Range) && Window->FindElementRect(Exam::SpellText, SpellText) &&
		School.Max.Y <= Mana.Min.Y && SpellIcon.Max.Y <= Mana.Min.Y && Mana.Min.Y == Duration.Min.Y &&
		Mana.Max.Y <= Range.Min.Y && Range.Max.Y <= SpellText.Min.Y);
	Window->MoveElementTo(Exam::FormulaList, FIntPoint(Exam::FormulaListX - Exam::FormulaIconSize, Exam::FormulaListY));
	Window->ResizeElement(Exam::FormulaList, FIntPoint(3 * Exam::FormulaIconSize, Exam::FormulaIconSize));
	TArray<FAcRetailListRow> Formula;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRetailListRow& Made = Formula.AddDefaulted_GetRef();
		Made.TemplateKey = Exam::FormulaRow;
		FAcRetailListField& Ghost = Made.Fields.AddDefaulted_GetRef();
		Ghost.ElementId = Exam::FormulaGhost;
		Ghost.bVisible = Index == 1;
	}
	Window->SetLayoutList(Exam::FormulaList, Exam::LayoutId, Formula, INDEX_NONE);
	FIntRect List;
	if (TestTrue(TEXT("The formula list is three icons wide, under the text"), Window->FindElementRect(Exam::FormulaList, List) &&
		List.Width() == 3 * Exam::FormulaIconSize && List.Min.Y >= SpellText.Max.Y))
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FIntRect Icon;
			FIntRect Ghost;
			TestTrue(FString::Printf(TEXT("Formula icon %d stands in its own place, an icon wide"), Index),
				Window->FindListRowFieldRect(Exam::FormulaList, Index, Exam::FormulaRow, Icon) &&
				Icon.Min.X == List.Min.X + Index * Exam::FormulaIconSize && Icon.Width() == Exam::FormulaIconSize &&
				Icon.Height() == Exam::FormulaIconSize);
			TestEqual(FString::Printf(TEXT("Formula icon %d's overlay shows only where it is ghosted"), Index),
				Window->FindListRowFieldRect(Exam::FormulaList, Index, Exam::FormulaGhost, Ghost), Index == 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailIndicatorsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.IndicatorsWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailIndicatorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the indicators window is not checked"));
		return true;
	}
	namespace Indicators = AcIndicatorsRetail;
	// The gameplay layout places the floating indicators (re/wire/ui-indicators.md): window id 12, shown, 150 x 30.
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(800, 600));
	const FAcOriginalViewWindowPlacement* Placed = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::Indicators; });
	TestTrue(TEXT("The gameplay layout places the indicators, window id 12, shown"), Placed &&
		Placed->Box == FIntRect(0, 0, 150, 30) && Placed->WindowId == 0x0Cu && Placed->bShown);

	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Retail->CreateRetailWindow(Indicators::LayoutId, Indicators::RootKey);
	if (!TestTrue(TEXT("The indicators window builds"), Window.IsValid()))
	{
		return false;
	}
	Window->SetVisible(Indicators::RootKey, true);
	// The six indicators and the logoff button stand in a row, 20 x 20 each, from x 5.
	const uint32 Row[] = {Indicators::LinkStatus, Indicators::PositiveEffects, Indicators::NegativeEffects,
		Indicators::Vitae, Indicators::Burden, Indicators::MiniGame, Indicators::LogoffButton};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Row); ++Index)
	{
		FIntRect Rect;
		const int32 Left = 5 + 20 * Index;
		TestTrue(FString::Printf(TEXT("Element 0x%08X stands at (%d, 5), 20 x 20"), Row[Index], Left),
			Window->FindElementRect(Row[Index], Rect) && Rect == FIntRect(Left, 5, Left + 20, 25));
	}
	Window->SetState(Indicators::Burden, Indicators::EncumberedState);
	Window->SetState(Indicators::LinkStatus, Indicators::LinkFailingState);
	TestTrue(TEXT("The window draws with its indicators set"), Window->GetBrush().ImageSize.X > 0.0);
	for (const uint32 Button : Row)
	{
		FIntRect Rect;
		if (Window->FindElementRect(Button, Rect))
		{
			Window->SetGhosted(Button, false);
			Window->MovePointer(Rect.Min + FIntPoint(2, 2));
			TestEqual(TEXT("Each enabled small-bar button takes a press"), Window->PressPointer(0.0), Button);
			TestEqual(TEXT("and clicks on release"), Window->ReleasePointer(), Button);
			Window->SetGhosted(Button, true);
			Window->MovePointer(Rect.Min + FIntPoint(2, 2));
			Window->PressPointer(1.0);
			TestEqual(TEXT("A ghosted small-bar button sends no click"), Window->ReleasePointer(), 0u);
		}
	}
	TestFalse(TEXT("Unlocked, it has its drag bars"), Window->GetWindowBars().IsEmpty());
	// The logoff button's question is the client string table's EndCharacterSession confirmation.
	TestTrue(TEXT("The logoff question asks to leave the game world"),
		Retail->FormatRetailText(Indicators::ClientStringTable, Indicators::LogoffQuestionRow, {})
			.StartsWith(TEXT("This will exit your character from the game world.")));
	return true;
}

#endif
