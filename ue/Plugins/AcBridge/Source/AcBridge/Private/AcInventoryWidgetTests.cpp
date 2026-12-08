#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcTooltipWidget.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-14 the Inventory on the kit: the pack column (burden, the main pack, a slot per
// unlocked pack slot), the burden a load brings, an owned item's rich tooltip (which replaced the
// details pane), the window's Escape order and close, the grid's reflow, and nothing cut off at
// the registry minimum. The window is presented on a game viewport overlay the test owns
// (FHudLayoutTestViewport) with a domain that has no bridge, whose model the test fills as snapshots
// would; clicks broadcast the controls' own OnClicked.

namespace AcInventoryWidgetTests
{
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		for (const FAcUiEscapeStep& Step : Steps)
		{
			UObject* Consumer = nullptr;
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager.RunEscapeWindowStep(Step, Consumer))
			{
				return AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}

	bool HasLine(const FAcUiRichTooltipContent& Content, const FString& Text, const FString& Value = FString())
	{
		return Content.Lines.ContainsByPredicate([&Text, &Value](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString().Contains(Text) && (Value.IsEmpty() || Line.Value.ToString() == Value);
		});
	}
}

// The column holds the main pack and a slot per unlocked side-pack slot, filled or not (7 for a new
// character, 8 with the extra slot). Each is a bare kit item slot (P3-20b, retail's cells): a pack's
// fullness shows over its art only while it has item room and holds something (not for an empty pack,
// nor a focus, which holds no items); the open pack is ringed and never shown selected; an unlocked
// slot with no pack is an empty slot. A pack's click opens it (a focus's does nothing), and the
// one-bag setting hides them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackColumnTest,
	"Mattekar.UI.Inventory.PackColumn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackColumnTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	UAcUiInventoryModel& Model = *Domain->GetModel();
	const auto Shown = [Inventory]()
	{
		const UVerticalBox* List = Find<UVerticalBox>(*Inventory, TEXT("InventoryPackList"));
		return List != nullptr ? List->GetChildrenCount() : -1;
	};
	Publish(Model, {MakePack(PackIid, TEXT("Synthetic Pack"), 0), MakePack(SackIid, TEXT("Synthetic Sack"), 1),
		MakeItem(0x80000020, TEXT("Scroll"), SackIid, 0)}, 8);
	TestEqual(TEXT("the main pack, two packs and six open slots (8 unlocked)"), Shown(), 9);
	FAcUiInventoryItem Nested = MakeItem(0x80000021, TEXT("Nested Pouch"), SackIid, 1);
	Nested.bContainerSlot = true;
	constexpr int64 FocusIid = 0x80000012;
	FAcUiInventoryItem Focus = MakePack(FocusIid, TEXT("Foci of Strife"), 2, 0);
	Publish(Model, {MakePack(PackIid, TEXT("Synthetic Pack"), 0), MakePack(SackIid, TEXT("Synthetic Sack"), 1), Focus,
		MakeItem(0x80000020, TEXT("Scroll"), SackIid, 0), Nested}, 7);
	TestEqual(TEXT("and four open slots for a new character's seven, a container in a pack taking none"), Shown(), 8);
	const TArray<UAcUiItemSlot*> Packs = FAcInventoryWidgetTestAccess::PackSlots(*Inventory);
	if (!TestEqual(TEXT("the main pack and three side packs"), Packs.Num(), 4))
	{
		return false;
	}
	TestTrue(TEXT("the main pack is InventoryPack0"), Find<UAcUiItemSlot>(*Inventory, TEXT("InventoryPack0")) == Packs[0]);
	for (const UAcUiItemSlot* PackSlot : Packs)
	{
		TestTrue(FString::Printf(TEXT("%s shows its art in a 36 cell"), *PackSlot->GetName()), !PackSlot->IsEmpty() &&
			PackSlot->GetTileSize() == AcInventoryWidgetParts::PackSlotSize && !PackSlot->IsSelected());
	}
	TestTrue(TEXT("a pack holding something shows how full it is"), FMath::IsNearlyEqual(Packs[2]->GetFullness(), 1.0f / 24.0f));
	TestTrue(TEXT("an empty pack shows no bar"), Packs[1]->GetFullness() < 0.0f);
	TestTrue(TEXT("nor does a focus, which holds no items"), Packs[3]->GetFullness() < 0.0f);
	TestTrue(TEXT("the main pack is open, and ringed as open, not selected"), Packs[0]->IsOpen() && !Packs[0]->IsSelected());
	const TArray<UAcUiItemSlot*> EmptyPacks = FAcInventoryWidgetTestAccess::EmptyPackSlots(*Inventory);
	TestTrue(TEXT("each unlocked slot with no pack is an empty slot"), EmptyPacks.Num() == 4 &&
		!EmptyPacks.ContainsByPredicate([](const UAcUiItemSlot* EmptySlot) { return !EmptySlot->IsEmpty(); }));

	UAcUiItemSlot* Sack = Find<UAcUiItemSlot>(*Inventory, TEXT("InventoryPack2"));
	if (TestNotNull(TEXT("the second side pack is InventoryPack2"), Sack))
	{
		TestEqual(TEXT("in the main pack's order"), Sack->GetPayload().Id, SackIid);
		Sack->OnSlotClicked().Broadcast(*Sack, Sack->GetPayload());
		TestEqual(TEXT("its click opens it"), Inventory->GetSelectedContainerIid(), SackIid);
		TestTrue(TEXT("its ring moves to it"), Sack->IsOpen() && !Packs[0]->IsOpen() && !Sack->IsSelected());
		const UTextBlock* Caption = Find<UTextBlock>(*Inventory, TEXT("InventoryPackCaption"));
		TestTrue(TEXT("and the grid says which pack it shows"), Caption != nullptr &&
			Caption->GetText().ToString() == TEXT("Synthetic Sack"));
		TestEqual(TEXT("the sack's scroll is in the grid"), FAcInventoryWidgetTestAccess::Items(*Inventory).Num(), 1);
	}
	Packs[3]->OnSlotClicked().Broadcast(*Packs[3], Packs[3]->GetPayload());
	TestEqual(TEXT("a focus is not a pack to open"), Inventory->GetSelectedContainerIid(), SackIid);
	Domain->SetOneBag(true);
	Inventory->RefreshPresentationPreferences();
	const UScrollBox* PackScroll = Find<UScrollBox>(*Inventory, TEXT("InventoryPackScroll"));
	TestTrue(TEXT("every pack shown as one hides the packs"), PackScroll != nullptr && !PackScroll->IsVisible());
	TestTrue(TEXT("burden still shows"), Find<UWidget>(*Inventory, TEXT("InventoryBurden"))->IsVisible());
	return true;
}

// Retail's load: the penalty starts at a full load and grows straight to the most at twice it; the
// column's number and meter follow it, and the tooltip says what it costs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryBurdenTest,
	"Mattekar.UI.Inventory.Burden",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryBurdenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	using AcInventoryWidgetParts::DescribeBurden;
	using AcInventoryWidgetParts::FBurden;
	const FBurden Half = DescribeBurden(3000, 6000);
	TestTrue(TEXT("half a load: 50%, no penalty"), Half.Percent == 50 && Half.PenaltyPercent == 0 && !Half.bEncumbered);
	const FBurden Full = DescribeBurden(6000, 6000);
	TestTrue(TEXT("exactly a full load carries no penalty"), !Full.bEncumbered && Full.PenaltyPercent == 0);
	const FBurden JustOver = DescribeBurden(6001, 6000);
	TestTrue(TEXT("a unit past it is penalised, and says so as at least 1%"), JustOver.bEncumbered &&
		JustOver.Percent == 100 && JustOver.PenaltyPercent == 1);
	const FBurden Over = DescribeBurden(8040, 6000);
	TestTrue(TEXT("134% costs 34% (not rounded to retail's 40% display)"), Over.Percent == 134 && Over.PenaltyPercent == 34);
	const FBurden Twice = DescribeBurden(12000, 6000);
	TestTrue(TEXT("twice a full load costs everything"), Twice.bHeavilyEncumbered && Twice.PenaltyPercent == 100);
	TestEqual(TEXT("no capacity reads as retail's full meter"), DescribeBurden(10, 0).Load, 3.0);

	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	Publish(*Domain->GetModel(), {}, 7, 8040, 6000);
	const UTextBlock* Percent = Find<UTextBlock>(*Inventory, TEXT("InventoryBurdenPercent"));
	TestTrue(TEXT("the column shows the load"), Percent != nullptr && Percent->GetText().ToString() == TEXT("134%"));
	const USizeBox* Bottom = Find<USizeBox>(*Inventory, TEXT("InventoryBurdenFillSize0"));
	const USizeBox* Middle = Find<USizeBox>(*Inventory, TEXT("InventoryBurdenFillSize1"));
	const USizeBox* Top = Find<USizeBox>(*Inventory, TEXT("InventoryBurdenFillSize2"));
	if (TestTrue(TEXT("the meter has three segments"), Bottom && Middle && Top))
	{
		TestEqual(TEXT("the first segment (to 100%) is full"), Bottom->GetHeightOverride(),
			AcInventoryWidgetParts::BurdenSegmentHeight);
		TestTrue(TEXT("the second a third of the way"), FMath::IsNearlyEqual(Middle->GetHeightOverride(),
			0.34f * AcInventoryWidgetParts::BurdenSegmentHeight, 0.05f));
		TestFalse(TEXT("the third empty"), Top->IsVisible());
	}
	const FString Tooltip = Inventory->BuildBurdenTooltip().ToText().ToString();
	TestTrue(TEXT("the tooltip gives the carried weight"), Tooltip.Contains(TEXT("8,040 of 6,000")));
	TestTrue(TEXT("and the penalty"), Tooltip.Contains(TEXT("reduced by 34%")));
	TestFalse(TEXT("but no jumping limit yet"), Tooltip.Contains(TEXT("can't jump")));
	Publish(*Domain->GetModel(), {}, 7, 12600, 6000);
	const FString Heavy = Inventory->BuildBurdenTooltip().ToText().ToString();
	TestTrue(TEXT("at twice a full load it says so"), Heavy.Contains(TEXT("can't jump")));
	TestTrue(TEXT("and that the defenses are gone"), Heavy.Contains(TEXT("no melee or missile defense")));
	Publish(*Domain->GetModel(), {}, 7, 6000, 6000);
	TestFalse(TEXT("exactly a full load names no penalty"),
		Inventory->BuildBurdenTooltip().ToText().ToString().Contains(TEXT("over your capacity")));
	return true;
}

// An owned item's rich tooltip: what the inventory knows at once, then the appraisal's rows in player
// words (no raw ids), its spells and the enchantments on it, how it compares with what it would
// replace, and how to get more when nothing is cached. The design pass's detail is in
// AcInventoryItemTooltipTests.cpp.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryItemTooltipTest,
	"Mattekar.UI.Inventory.ItemTooltip.Basics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryItemTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	const FItemComparisons Shown(true);
	UAcUiInventoryModel& Model = *Domain->GetModel();
	constexpr int64 SwordIid = 0x80000001;
	constexpr int64 AxeIid = 0x80000002;
	FAcUiInventoryItem Sword = MakeItem(SwordIid, TEXT("Fire Axe"), PlayerIid, 0);
	Sword.bWielded = true;
	Sword.CurrentWieldLocation = 0x100000;
	FAcUiInventoryItem Axe = MakeItem(AxeIid, TEXT("Frost Atlan Axe"), PlayerIid, 1);
	Axe.ValidWieldLocations = 0x100000;
	Axe.BaseValue = 12000;
	Axe.BaseBurden = 350;
	Axe.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	Publish(Model, {Sword, Axe});

	FAcUiRichTooltipContent Bare = Inventory->BuildItemTooltip(AxeIid);
	TestTrue(TEXT("the title is the item's name"), !Bare.Lines.IsEmpty() &&
		Bare.Lines[0].Kind == EAcUiRichTooltipLineKind::Title && Bare.Lines[0].Text.ToString() == TEXT("Frost Atlan Axe"));
	TestTrue(TEXT("its value, grouped"), HasLine(Bare, TEXT("Value"), TEXT("12,000")));
	TestTrue(TEXT("and burden, before any appraisal"), HasLine(Bare, TEXT("Burden"), TEXT("350")));
	TestTrue(TEXT("with no details cached it says how to get them"), HasLine(Bare, TEXT("Inspect")));
	TestTrue(TEXT("a wielded item says where"), HasLine(Inventory->BuildItemTooltip(SwordIid), TEXT("Wielded: Weapon")));

	auto Appraise = [&Model](int64 Iid, int32 Damage)
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = Iid;
		Detail.PlayerEpoch = 1;
		Detail.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
		FAcUiAppraisal Appraisal;
		Appraisal.Iid = Iid;
		Appraisal.bSuccess = true;
		Appraisal.bHasWeapon = true;
		Appraisal.WeaponDamage = Damage;
		Appraisal.WeaponTime = 40;
		Appraisal.DamageType = 0x008;
		UAcUiInventoryModel::ApplyAppraisalToDetail(Detail, Appraisal);
		return Detail;
	};
	FAcUiInventoryDetail AxeDetail = Appraise(AxeIid, 26);
	AxeDetail.ValuePresentMask = (1 << AC_ITEM_DETAIL_VALUE_CURRENT_MANA) | (1 << AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA) |
		(1 << AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE) | (1 << AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE);
	AxeDetail.Values[AC_ITEM_DETAIL_VALUE_CURRENT_MANA] = 1200;
	AxeDetail.Values[AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA] = 2000;
	AxeDetail.Values[AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE] = 64;
	AxeDetail.Values[AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE] = 44;
	AxeDetail.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
	AxeDetail.Spells = {0x57a, static_cast<int64>(0x8000061au)};
	AxeDetail.Text = TEXT("Forged for the Atlan guard.");
	UAcUiInventoryModel::RecomputeOverallState(AxeDetail);
	Model.SetItemDetail(AxeDetail);
	FAcUiInventoryDetail SwordDetail = Appraise(SwordIid, 22);
	UAcUiInventoryModel::RecomputeOverallState(SwordDetail);
	Model.SetItemDetail(SwordDetail);

	const FAcUiRichTooltipContent Rich = Inventory->BuildItemTooltip(AxeIid);
	const FString Text = Rich.ToText().ToString();
	TestTrue(TEXT("its damage and its type"), HasLine(Rich, TEXT("Damage"), TEXT("26, cold")));
	TestTrue(TEXT("mana as left of capacity"), HasLine(Rich, TEXT("Mana"), TEXT("1,200 / 2,000")));
	TestTrue(TEXT("its own spell under Spells, the enchantment under Enchantments"),
		HasLine(Rich, TEXT("Spells")) && HasLine(Rich, TEXT("Enchantments")));
	TestTrue(TEXT("its material named"), HasLine(Rich, TEXT("Material"), TEXT("Steel")));
	TestFalse(TEXT("no material id"), Text.Contains(TEXT("64")));
	TestFalse(TEXT("no skill id"), Text.Contains(TEXT("44")));
	TestFalse(TEXT("no hex"), Text.Contains(TEXT("0x")));
	TestTrue(TEXT("the comparison names what it would replace"), HasLine(Rich, TEXT("Compared with Fire Axe")));
	const FAcUiRichTooltipLine* Delta = Rich.Lines.FindByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Value.ToString() == TEXT("+4");
	});
	TestTrue(TEXT("and shows the better damage as a gain"), Delta != nullptr && Delta->Tone == EAcUiTone::Positive);
	// #3174: the inscription is the item's own, so it ends the item's lines; the comparison, about the
	// other item, comes after it.
	const int32 Inscription = Rich.Lines.IndexOfByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Forged for the Atlan guard.");
	});
	const int32 Compared = Rich.Lines.IndexOfByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Compared with Fire Axe");
	});
	TestTrue(TEXT("the inscription comes before the comparison"), Inscription != INDEX_NONE && Inscription < Compared);
	TestTrue(TEXT("and the comparison's lines come last"), Rich.Lines.Last().Value.ToString() == TEXT("+4"));
	TestFalse(TEXT("a Known item needs no Inspect hint"), HasLine(Rich, TEXT("Inspect")));

	// The slot's tooltip is this content, built when shown.
	Inventory->SelectContainer(PlayerIid);
	bool bSlotFound = false;
	for (const TObjectPtr<UAcInventoryItemWidget>& Slot : FAcInventoryWidgetTestAccess::Items(*Inventory))
	{
		if (Slot != nullptr && Slot->GetItemIid() == AxeIid)
		{
			bSlotFound = true;
			TestTrue(TEXT("the axe's slot shows it as its tooltip"),
				UAcTooltipWidget::GetRichContent(Slot).Lines.Num() == Rich.Lines.Num());
			TestTrue(TEXT("the slot is named by its place, so tooling reaches it"),
				Slot->GetName().StartsWith(TEXT("InventoryItem")) &&
				Inventory->WidgetTree->FindWidget(Slot->GetFName()) == Slot);
		}
	}
	TestTrue(TEXT("the axe is in the grid"), bSlotFound);
	return true;
}

// Escape in the window: an open menu first, then its own question, then selection mode, then the window
// closes through the window manager (its Close hook), as the frame's close control does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEscapeOrderTest,
	"Mattekar.UI.Inventory.EscapeOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEscapeOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	constexpr int64 PyrealIid = 0x80000030;
	Publish(*Domain->GetModel(), {MakeItem(PyrealIid, TEXT("Pyreal"), PlayerIid, 0, 40),
		MakeItem(0x80000031, TEXT("Healing Kit"), PlayerIid, 1)});
	Inventory->ExecuteItemAction(PyrealIid, EAcInventoryItemAction::DropQuantity);
	const UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Inventory, TEXT("InventoryPrompt"));
	if (!TestTrue(TEXT("dropping part of a stack asks how many"), Prompt != nullptr && Prompt->IsPending() &&
		Prompt->IsAskingQuantity()))
	{
		return false;
	}
	TestEqual(TEXT("starting at half the stack"), Prompt->GetQuantity(), 20);
	TestTrue(TEXT("its stepper runs to the whole stack"), Prompt->GetQuantityStepper()->GetMaximum() == 40);
	// P3-20d: an open menu goes before the question (menus close before any window's own step).
	TestTrue(TEXT("an item's menu opens over the question"), Inventory->OpenItemMenu(PyrealIid, FVector2D(300.0, 300.0)));
	TestEqual(TEXT("the first Escape closes the menu"), PressEscape(*WindowManager), FString(TEXT("Menus(dismissed)")));
	TestTrue(TEXT("and only that: the question still asks"), Prompt->IsPending() &&
		!FAcInventoryWidgetTestAccess::ItemMenu(*Inventory)->IsOpen());
	const FString First = PressEscape(*WindowManager);
	TestTrue(FString::Printf(TEXT("the next Escape answers the question (%s)"), *First),
		First == TEXT("Inventory (dismiss)") || First == TEXT("Inventory (confirmation)"));
	TestFalse(TEXT("and only that"), Prompt->IsPending());
	TestTrue(TEXT("the window stays open"), Inventory->IsInventoryOpen());

	Inventory->SelectItemFromInput(PyrealIid, true, false);
	TestTrue(TEXT("a Ctrl click starts selecting"), FAcInventoryWidgetTestAccess::IsSelectionMode(*Inventory));
	TestEqual(TEXT("the next Escape ends selecting"), PressEscape(*WindowManager), FString(TEXT("Inventory (dismiss)")));
	TestFalse(TEXT("selecting is over"), FAcInventoryWidgetTestAccess::IsSelectionMode(*Inventory));
	TestTrue(TEXT("the window is still open"), Inventory->IsInventoryOpen());
	TestEqual(TEXT("with nothing left of its own, Escape closes it"), PressEscape(*WindowManager),
		FString(TEXT("Inventory (close)")));
	TestFalse(TEXT("closed"), Inventory->IsInventoryOpen());
	return true;
}

// #7487: a click on one pack item selects it in game too (the target frame and its Examine follow it), as retail's
// click does; a Ctrl click that starts a bulk selection selects nothing in game.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryClickSelectsInGameTest,
	"Mattekar.UI.Inventory.ClickSelectsInGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryClickSelectsInGameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	TArray<TPair<uint32, uint32>> Commands;
	FAcInventoryDomainTestAccess::RecordObjectCommands(*Domain, Commands);
	constexpr int64 KitIid = 0x80000041;
	Publish(*Domain->GetModel(), {MakeItem(0x80000040, TEXT("Pyreal"), PlayerIid, 0, 40),
		MakeItem(KitIid, TEXT("Healing Kit"), PlayerIid, 1)});
	const TObjectPtr<UAcInventoryItemWidget>* KitWidget = FAcInventoryWidgetTestAccess::Items(*Inventory).FindByPredicate(
		[](const TObjectPtr<UAcInventoryItemWidget>& Widget) { return Widget && Widget->GetItemIid() == KitIid; });
	UAcUiItemSlot* Tile = nullptr;
	if (KitWidget != nullptr && *KitWidget != nullptr)
	{
		(*KitWidget)->ForEachKitControl([&Tile](UWidget& Control) { Tile = Tile ? Tile : Cast<UAcUiItemSlot>(&Control); });
	}
	if (!TestNotNull(TEXT("the healing kit has its tile"), Tile))
	{
		return false;
	}
	Tile->OnSlotClicked().Broadcast(*Tile, Tile->GetPayload());
	TestTrue(TEXT("a click selects the item in game"), Commands.Num() == 1 &&
		Commands[0].Key == static_cast<uint32>(AC_USE_VERB_SELECT) && Commands[0].Value == static_cast<uint32>(KitIid));
	TestFalse(TEXT("a Ctrl click starts a bulk selection, no single one"), Inventory->SelectItemFromInput(KitIid, true, false));
	TestTrue(TEXT("selecting"), FAcInventoryWidgetTestAccess::IsSelectionMode(*Inventory));
	return true;
}

// Giving a stack with nobody to give it to says so at once, rather than asking how many first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryGiveNeedsTargetTest,
	"Mattekar.UI.Inventory.GiveNeedsTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryGiveNeedsTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	constexpr int64 PyrealIid = 0x80000030;
	Publish(*Domain->GetModel(), {MakeItem(PyrealIid, TEXT("Pyreal"), PlayerIid, 0, 40)});
	Inventory->ExecuteItemAction(PyrealIid, EAcInventoryItemAction::Give);
	const UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Inventory, TEXT("InventoryPrompt"));
	TestTrue(TEXT("no quantity is asked"), Prompt != nullptr && !Prompt->IsPending());
	const UAcUiWindowFrame* Frame = Find<UAcUiWindowFrame>(*Inventory, TEXT("InventoryWindowFrame"));
	TestTrue(TEXT("the footer says to pick someone"), Frame != nullptr &&
		Frame->GetStatus().ToString().Contains(TEXT("Select someone")));
	return true;
}

// The frame's close control closes the Inventory through the window manager's close (its hook).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryCloseTest,
	"Mattekar.UI.Inventory.CloseThroughWindowManager",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	Publish(*Domain->GetModel(), {});
	UAcUiWindowFrame* Frame = Inventory->GetWindowFrame();
	if (!TestNotNull(TEXT("the Inventory adopts its window frame"), Frame))
	{
		return false;
	}
	TestEqual(TEXT("titled Inventory"), Frame->GetTitle().ToString(), FString(TEXT("Inventory")));
	TestEqual(TEXT("with no tabs (the paper doll is above the grid)"), Frame->GetTabStrip()->GetTabCount(), 0);
	TestTrue(TEXT("its settings are in the title row"), Frame->GetHeaderActions() != nullptr &&
		Frame->GetHeaderActions()->GetName() == TEXT("InventorySettings"));
	Frame->GetCloseButton()->OnClicked.Broadcast();
	TestFalse(TEXT("the close control closes it"), Inventory->IsInventoryOpen());
	return true;
}

// The grid takes as many columns as its width holds, and a new count moves the slots, in order,
// without rebuilding them. The slots abut (P3-20b), so the pitch is the icon size. Medium (48) is the
// default: eight columns at the window's default width, six at its minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryGridReflowTest,
	"Mattekar.UI.Inventory.GridReflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryGridReflowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	TestEqual(TEXT("Medium is the default icon size"), FAcInventoryWidgetTestAccess::IconSize(*Inventory), 48);
	const int32 Pitch = FAcInventoryWidgetTestAccess::IconSize(*Inventory);
	// Beside the room the scroll bar keeps, shown or not (#2475).
	const float BarRoom = FMath::Max(8.0f, FAcInventoryWidgetTestAccess::GridBarRoom(*Inventory));
	TestTrue(TEXT("the bar keeps its room"), FAcInventoryWidgetTestAccess::GridBarRoom(*Inventory) > 0.0f);
	TestEqual(TEXT("six medium slots fit six columns"),
		FAcInventoryWidgetTestAccess::ColumnsForWidth(*Inventory, 6.0f * Pitch + BarRoom), 6);
	TestEqual(TEXT("not without the bar's room"),
		FAcInventoryWidgetTestAccess::ColumnsForWidth(*Inventory, 6.0f * Pitch + BarRoom - 1.0f), 5);
	TestEqual(TEXT("a narrower grid takes fewer"), FAcInventoryWidgetTestAccess::ColumnsForWidth(*Inventory, 4.5f * Pitch), 4);
	TestEqual(TEXT("never none"), FAcInventoryWidgetTestAccess::ColumnsForWidth(*Inventory, 10.0f), 1);
	TArray<FAcUiInventoryItem> Items;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Items.Add(MakeItem(0x80000100 + Index, *FString::Printf(TEXT("Item %d"), Index), PlayerIid, Index));
	}
	Publish(*Domain->GetModel(), MoveTemp(Items));
	FAcInventoryWidgetTestAccess::SetGridColumns(*Inventory, 6);
	FAcInventoryWidgetTestAccess::SetGridColumns(*Inventory, 4);
	const UUniformGridPanel* Grid = Find<UUniformGridPanel>(*Inventory, TEXT("InventoryItemGrid"));
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Slots = FAcInventoryWidgetTestAccess::Items(*Inventory);
	if (TestTrue(TEXT("ten slots in the grid"), Grid != nullptr && Slots.Num() == 10))
	{
		const UUniformGridSlot* Seventh = Cast<UUniformGridSlot>(Slots[7]->Slot);
		TestTrue(TEXT("the eighth item is the second row's fourth at four columns"),
			Seventh != nullptr && Seventh->GetRow() == 1 && Seventh->GetColumn() == 3);
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out column counts are skipped"));
		return true;
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Inventory"));
	USizeBox* Frame = Find<USizeBox>(*Inventory, TEXT("InventoryFrame"));
	if (!TestTrue(TEXT("the registry sizes the Inventory"), Descriptor != nullptr && Frame != nullptr))
	{
		return false;
	}
	const auto ColumnsAt = [&](const FVector2D& Size, int32 IconIndex)
	{
		FAcInventoryWidgetTestAccess::ChooseIconSize(*Inventory, IconIndex);
		Frame->SetWidthOverride(static_cast<float>(Size.X));
		Frame->SetHeightOverride(static_cast<float>(Size.Y));
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
		return FAcInventoryWidgetTestAccess::GridColumns(*Inventory);
	};
	TestEqual(TEXT("eight Medium columns at the default width"), ColumnsAt(Descriptor->DefaultSize, 1), 8);
	TestEqual(TEXT("six at the minimum"), ColumnsAt(Descriptor->MinSize, 1), 6);
	for (const int32 IconIndex : {0, 2})
	{
		AddInfo(FString::Printf(TEXT("%d px icons: %d columns at %.0f wide, %d at %.0f"),
			AcInventoryWidgetParts::IconSteps[IconIndex], ColumnsAt(Descriptor->DefaultSize, IconIndex),
			Descriptor->DefaultSize.X, ColumnsAt(Descriptor->MinSize, IconIndex), Descriptor->MinSize.X));
	}
	return true;
}

// The settings menu's icon size, picked Small, Medium then Large with the menu open, gives every slot its own cell of the
// new size, and leaves every slot's last painted place there too, the ones scrolled out of view included (the user's report
// of 2026-11-16: the slots bunched up at the bottom of the grid until a hover repainted it, then, with a late fix, for a
// frame). The body paints from Slate's cache (#2427); a panel's paint leaves out a child its scroll box culls (SPanel's
// "SlateGI - RemoveContent"), so such a slot kept the place it last painted at, its old size's, and a repaint of it alone
// drew it there. UAcInventoryItemGrid paints every slot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryIconSizeFromMenuTest,
	"Mattekar.UI.Inventory.IconSizeFromMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryIconSizeFromMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted slots are not measured"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAcInventoryWidgetTestAccess::ChooseIconSize(*Inventory, 1);
		Inventory->RemoveFromParent();
	};
	TArray<FAcUiInventoryItem> Items;
	for (int32 Index = 0; Index < 150; ++Index)
	{
		Items.Add(MakeItem(0x80000200 + Index, *FString::Printf(TEXT("Item %d"), Index), PlayerIid, Index));
	}
	Publish(*Domain->GetModel(), MoveTemp(Items), 7, 500, 10000);
	Inventory->SetEquipmentOpenForTooling(false);
	ON_SCOPE_EXIT { Inventory->SetEquipmentOpenForTooling(TOptional<bool>()); };
	const auto Paint = [&Viewport](int32 Count)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint(3);
	UAcUiContextMenu* SettingsMenu = FAcInventoryWidgetTestAccess::SettingsMenu(*Inventory);
	UAcUiTabStrip* Sizes = FAcInventoryWidgetTestAccess::IconSizeStrip(*Inventory);
	const UScrollBox* Scroll = FAcInventoryWidgetTestAccess::ItemScroll(*Inventory);
	if (!TestTrue(TEXT("the menu, its icon sizes and the grid's scroll box"), SettingsMenu && Sizes && Scroll))
	{
		return false;
	}
	FAcInventoryWidgetTestAccess::ClickSettings(*Inventory);
	ON_SCOPE_EXIT { SettingsMenu->Close(); };
	Paint(1);
	for (const int32 IconIndex : {0, 1, 2})
	{
		const int32 Icon = AcInventoryWidgetParts::IconSteps[IconIndex];
		// The player's pick in the open menu: the strip's own event, as its tab's click raises it.
		Sizes->OnTabSelected.Broadcast(IconIndex);
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Shown = FAcInventoryWidgetTestAccess::Items(*Inventory);
		if (!TestTrue(FString::Printf(TEXT("%d px: every item has its slot"), Icon), Shown.Num() == 150 && Shown[0]))
		{
			return false;
		}
		// Where each slot last painted (what a repaint of it alone draws at), scrolled out of view or not.
		const auto Painted = [](const UAcInventoryItemWidget& Widget)
		{
			const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
			return Slate.IsValid() ? Slate->GetPaintSpaceGeometry() : FGeometry();
		};
		// From the paint that shows the new size on (the settling paint, the cache's rebuild, a cached paint): a slot that
		// repaints alone on any of them draws where it last painted, so that must be its cell on each (a flash otherwise).
		int32 Columns = 0;
		int32 InView = 0;
		for (int32 Frame = 1; Frame <= 3; ++Frame)
		{
			Paint(1);
			Columns = FAcInventoryWidgetTestAccess::GridColumns(*Inventory);
			const FGeometry& View = Scroll->GetCachedGeometry();
			const float ViewBottom = static_cast<float>(View.GetAbsolutePosition().Y + View.GetAbsoluteSize().Y);
			const FGeometry First = Painted(*Shown[0]);
			const FVector2D Origin = First.GetAbsolutePosition();
			const float Pitch = static_cast<float>(First.GetAbsoluteSize().X);
			TestEqual(FString::Printf(TEXT("%d px, paint %d: the first slot is the new size"), Icon, Frame), Pitch,
				static_cast<float>(Icon) * View.Scale, 1.0f);
			InView = 0;
			int32 Misplaced = 0;
			for (int32 Index = 0; Index < Shown.Num(); ++Index)
			{
				const FVector2D Expected = Origin + FVector2D(Index % Columns, Index / Columns) * Pitch;
				InView += Expected.Y + Pitch <= ViewBottom ? 1 : 0;
				const FGeometry Geometry = Painted(*Shown[Index]);
				if (!Geometry.GetAbsolutePosition().Equals(Expected, 1.0) ||
					!FMath::IsNearlyEqual(Geometry.GetAbsoluteSize().Y, Pitch, 1.0f))
				{
					if (++Misplaced > 3)
					{
						continue;
					}
					AddError(FString::Printf(TEXT("%d px, paint %d: slot %d last painted at (%.0f, %.0f) %.0f tall, not its cell (%.0f, %.0f)"),
						Icon, Frame, Index, Geometry.GetAbsolutePosition().X, Geometry.GetAbsolutePosition().Y,
						Geometry.GetAbsoluteSize().Y, Expected.X, Expected.Y));
				}
			}
			TestEqual(FString::Printf(TEXT("%d px, paint %d: slots not at their cells"), Icon, Frame), Misplaced, 0);
		}
		AddInfo(FString::Printf(TEXT("%d px: %d columns, %d slots in view"), Icon, Columns, InView));
		TestTrue(FString::Printf(TEXT("%d px: more than a row in view"), Icon), InView > Columns);
		if (IconIndex == 2)
		{
			TestTrue(TEXT("64 px: and slots below it, which the view culls"), InView < Shown.Num());
		}
	}
	return true;
}

// At its registry minimum, at Text Scale 1 and 1.5, with the paper-doll band open, no text the
// Inventory shows is cut off (the band's title, the toolbar, the caption, the burden block, a five-digit
// stack's badge at every icon size, shortened where it would not fit), the grid keeps at least one row
// (with 32 px icons at Text Scale 1; else, under retail's full-height doll, once the band is collapsed),
// and the kit conformance walk finds nothing. At its default size the open band leaves the grid rows at
// every icon size.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryFitsAtMinimumTest,
	"Mattekar.UI.Inventory.FitsAtMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryFitsAtMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted text checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	Publish(*Domain->GetModel(), {MakePack(PackIid, TEXT("WMWMWMWMWMWMWMWMWMWMWMWMWMWMWMWM"), 0),
		MakeItem(0x80000040, TEXT("Pyreal"), PlayerIid, 0, 40), MakeItem(0x80000041, TEXT("Trade Note"), PlayerIid, 1, 25000),
		MakeItem(0x80000042, TEXT("Arrow"), PlayerIid, 2, 1234)}, 8, 13000, 6000);
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Inventory"));
	USizeBox* Frame = Find<USizeBox>(*Inventory, TEXT("InventoryFrame"));
	if (!TestTrue(TEXT("the registry sizes the Inventory"), Descriptor != nullptr && Frame != nullptr))
	{
		return false;
	}
	Frame->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
	Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	for (const int32 IconIndex : {1, 0, 2})
	{
		FAcInventoryWidgetTestAccess::ChooseIconSize(*Inventory, IconIndex);
		const int32 Icon = AcInventoryWidgetParts::IconSteps[IconIndex];
		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			for (int32 Paint = 0; Paint < 3; ++Paint)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
			TestTrue(TEXT("the paper-doll band is open"), Inventory->IsEquipmentOpen());
			TArray<FAcUiTextRun> Runs;
			bool bTruncated = false;
			if (const TSharedPtr<SWidget> Slate = Inventory->GetCachedWidget())
			{
				AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
			}
			for (const FAcUiTextRun& Run : Runs)
			{
				TestEqual(FString::Printf(TEXT("%d px icons, Text Scale %.1f: '%s' is not cut off"), Icon, Scale,
					*Run.Text), Run.OverflowPx, 0);
			}
			const int32 Rows = FAcInventoryWidgetTestAccess::VisibleGridRows(*Inventory);
			AddInfo(FString::Printf(TEXT("%d px icons, Text Scale %.1f: %d grid rows under the open band"), Icon, Scale, Rows));
			if (Scale < 1.25f && Icon == AcInventoryWidgetParts::IconSteps[0])
			{
				TestTrue(FString::Printf(TEXT("%d px icons, Text Scale %.1f: the grid keeps a row under the open band"), Icon,
					Scale), Rows >= 1);
			}
			else
			{
				// Retail's doll is 200 tall: at the minimum window, with larger icons or at Text Scale 1.5 (the
				// toolbar takes three lines), the open band can leave the grid less than a row (a player who
				// shrinks the window accepts fitment); collapsing the band gives it back.
				Inventory->SetEquipmentOpenForTooling(false);
				for (int32 Paint = 0; Paint < 3; ++Paint)
				{
					PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
				}
				const int32 CollapsedRows = FAcInventoryWidgetTestAccess::VisibleGridRows(*Inventory);
				AddInfo(FString::Printf(TEXT("%d px icons, Text Scale %.1f: %d grid rows under the collapsed band"), Icon, Scale,
					CollapsedRows));
				TestTrue(FString::Printf(TEXT("%d px icons, Text Scale %.1f: collapsing the band gives the grid a row"), Icon,
					Scale), CollapsedRows >= 1);
				Inventory->SetEquipmentOpenForTooling(TOptional<bool>());
			}
			for (const TObjectPtr<UAcInventoryItemWidget>& ItemSlot : FAcInventoryWidgetTestAccess::Items(*Inventory))
			{
				const UAcUiItemSlot* Tile = ItemSlot != nullptr && ItemSlot->GetItemIid() == 0x80000041
					? ItemSlot->GetTile() : nullptr;
				if (Tile != nullptr)
				{
					AddInfo(FString::Printf(TEXT("%d px icons, Text Scale %.1f: 25,000 reads '%s'"), Icon, Scale,
						*Tile->GetCountText().ToString()));
				}
			}
		}
	}
	AcUiPresentation::SetTextScaleOverride(1.0f);
	Frame->SetWidthOverride(static_cast<float>(Descriptor->DefaultSize.X));
	Frame->SetHeightOverride(static_cast<float>(Descriptor->DefaultSize.Y));
	for (const int32 IconIndex : {0, 1, 2})
	{
		FAcInventoryWidgetTestAccess::ChooseIconSize(*Inventory, IconIndex);
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
		TestTrue(FString::Printf(TEXT("default size, %d px icons: the grid keeps rows under the open band"),
			AcInventoryWidgetParts::IconSteps[IconIndex]), Inventory->IsEquipmentOpen() &&
			FAcInventoryWidgetTestAccess::VisibleGridRows(*Inventory) >= 2);
	}
	FAcInventoryWidgetTestAccess::ChooseIconSize(*Inventory, 1);
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Inventory, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("conformance: %s %s"), *Finding.Rule.ToString(), *Finding.Widget));
	}
	return true;
}

// The settings menu sizes to its widest row, and its icon-size choice stays one row of three at
// every UI Scale and Text Scale, taken in sequence (the strip once planned against the width it
// had before its labels grew, and "Large" wrapped onto a line of its own).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySettingsMenuOneRowTest,
	"Mattekar.UI.Inventory.SettingsMenuOneRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySettingsMenuOneRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted menu checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	Publish(*Domain->GetModel(), {});
	UAcUiContextMenu* SettingsMenu = FAcInventoryWidgetTestAccess::SettingsMenu(*Inventory);
	UAcUiTabStrip* Sizes = FAcInventoryWidgetTestAccess::IconSizeStrip(*Inventory);
	if (!TestTrue(TEXT("the menu holds the icon-size choice"), SettingsMenu != nullptr && Sizes != nullptr &&
		Sizes->GetTabCount() == 3))
	{
		return false;
	}
	// The kit menu shows it above the window, on the viewport's overlay (which the test paints).
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	FAcInventoryWidgetTestAccess::ClickSettings(*Inventory);
	ON_SCOPE_EXIT { SettingsMenu->Close(); };
	if (!TestTrue(TEXT("the settings button opens the menu"), SettingsMenu->IsOpen()))
	{
		return false;
	}
	UWidget* Menu = SettingsMenu->GetPlate();
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		for (const float UiScale : {0.75f, 1.0f, 1.333f})
		{
			for (int32 Paint = 0; Paint < 3; ++Paint)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080), nullptr, UiScale);
			}
			const FGeometry& MenuGeometry = Menu->GetCachedGeometry();
			const float MenuRight = static_cast<float>(MenuGeometry.GetAbsolutePosition().X + MenuGeometry.GetAbsoluteSize().X);
			float FirstTop = 0.0f;
			bool bOneRow = true;
			bool bInside = true;
			for (int32 Index = 0; Index < Sizes->GetTabCount(); ++Index)
			{
				const UButton* Tab = Sizes->GetTabButton(Index);
				if (!TestNotNull(TEXT("each size is built"), Tab))
				{
					return false;
				}
				const FGeometry& Geometry = Tab->GetCachedGeometry();
				const float Top = static_cast<float>(Geometry.GetAbsolutePosition().Y);
				FirstTop = Index == 0 ? Top : FirstTop;
				bOneRow = bOneRow && FMath::IsNearlyEqual(Top, FirstTop, 0.5f);
				bInside = bInside && Geometry.GetAbsolutePosition().X + Geometry.GetAbsoluteSize().X <= MenuRight + 0.5f;
			}
			const FString Case = FString::Printf(TEXT("Text Scale %.1f, UI Scale %.2f"), TextScale, UiScale);
			TestTrue(FString::Printf(TEXT("%s: Small, Medium and Large share one row"), *Case), bOneRow);
			TestTrue(FString::Printf(TEXT("%s: inside the menu"), *Case), bInside);
		}
	}
	return true;
}

// A header action (the Inventory's settings) sits in the title row but is no drag handle: a press on
// it is its own, and the drag point tooling uses stays clear of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameHeaderActionPressTest,
	"Mattekar.UI.WindowFrame.HeaderActionPressPassesThrough",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameHeaderActionPressTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out frame checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	Publish(*Domain->GetModel(), {});
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcUiWindowFrame* Frame = Inventory->GetWindowFrame();
	const UAcUiButton* Settings = Find<UAcUiButton>(*Inventory, TEXT("InventorySettings"));
	FVector2D DragPoint;
	if (!TestTrue(TEXT("the frame is laid out with its settings in the title row"),
		Frame != nullptr && Settings != nullptr && Frame->FindTitleDragPoint(DragPoint)))
	{
		return false;
	}
	const FGeometry& SettingsGeometry = Settings->GetCachedGeometry();
	const FVector2D SettingsCentre(SettingsGeometry.LocalToAbsolute(FVector2D(SettingsGeometry.GetLocalSize()) * 0.5));
	TestTrue(TEXT("the settings sit on the title bar"), Frame->GetTitleBarRect().ContainsPoint(SettingsCentre));
	TestFalse(TEXT("a press on them is no title drag"), Frame->IsTitleDragHit(SettingsCentre));
	const UAcHudPanel* Panel = Inventory;
	TestFalse(TEXT("nor a drag of the window"), Panel->IsLayoutDragHandleHit(SettingsCentre));
	TestTrue(TEXT("the drag point is on the title bar"), Frame->IsTitleDragHit(DragPoint));
	TestTrue(TEXT("left of the settings"), DragPoint.X < SettingsGeometry.GetAbsolutePosition().X);
	return true;
}

// Header actions are the panel's own widgets: the tree walk that binds interface audio and checks
// conformance visits them, and tooling finds them by their plain names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameHeaderActionsReachedTest,
	"Mattekar.UI.WindowFrame.HeaderActionsReachedByAudioAndTooling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameHeaderActionsReachedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Domain = nullptr;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcInventoryWidget* Inventory = OpenInventory(*this, Viewport, Domain, WindowManager);
	if (Inventory == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Inventory->RemoveFromParent(); };
	UAcUiButton* Settings = Find<UAcUiButton>(*Inventory, TEXT("InventorySettings"));
	TestNotNull(TEXT("the tree finds the header action by name"), Settings);
	TestTrue(TEXT("tooling resolves its plain name"), Settings != nullptr &&
		AcUiKitChrome::Resolve(*Inventory->WidgetTree, Inventory->GetWindowFrame(), TEXT("InventorySettings")) == Settings);
	bool bVisited = false;
	AcUiKitChrome::ForEachWidgetAndKitControl(*Inventory->WidgetTree, [&bVisited, Settings](UWidget& Widget)
	{
		bVisited |= &Widget == Settings;
	});
	TestTrue(TEXT("the audio and conformance walk visits it"), bVisited);
	TestFalse(TEXT("it never takes the keyboard"), Settings != nullptr && Settings->GetIsFocusable());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
