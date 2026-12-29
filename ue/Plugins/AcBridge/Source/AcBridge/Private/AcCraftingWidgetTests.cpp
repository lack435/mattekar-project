#include "AcCraftingWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCraftingDomain.h"
#include "AcExternalContainerWidget.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcGamepadWindow.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryItemWidget.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailSalvagePage.h"
#include "AcTargetedUseDomain.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiTextCheck.h"
#include "AcInventoryPackDragOperation.h"
#include "AcSettingsModel.h"
#include "AcStagedItemDragOperation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"
#include "Kit/SAcUiItemSlot.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/WrapBox.h"
#include "Containers/Ticker.h"
#include "Misc/App.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Types/PaintArgs.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"
#include "AcCraftingWidgetTestFixture.h"

// One close, however it is asked for: the frame's close control, Escape and the window hook (ac_ui, the
// window manager) each close the session through UAcCraftingDomain::CloseForPlayer and let the staged
// items go. With nothing open the hook declines. A salvage in flight never holds the close: the window
// closes and the salvage stays tracked for its result.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingCloseAgreesTest,
	"Mattekar.UI.Crafting.CloseAgreesAcrossFrameEscapeAndTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingCloseAgreesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no session the close hook declines"), Window.WindowManager->RunWindowHook(
		TEXT("CraftingSalvage"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));

	Window.OpenSession();
	const UAcUiWindowFrame* Frame = Window.Window->GetWindowFrame();
	TestTrue(TEXT("a session opens the window on the kit's frame, titled Salvage"), Window.Window->IsEffectivelyShown() &&
		Frame != nullptr && Frame->GetTitle().ToString() == TEXT("Salvage"));
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Window.ClickClose();
	TestTrue(TEXT("the frame's close closes it and lets the staged items go"), !Window.Window->IsEffectivelyShown() &&
		!Window.Domain->GetModel()->IsSessionOpen() && Window.Staged().IsEmpty());

	Window.OpenSession();
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	TestEqual(TEXT("Escape closes it"), Window.PressEscape(), FString(TEXT("CraftingSalvage (close)")));
	TestTrue(TEXT("the same way"), !Window.Window->IsEffectivelyShown() && Window.Staged().IsEmpty());

	Window.OpenSession();
	TestTrue(TEXT("the window hook closes it"), Window.WindowManager->RunWindowHook(TEXT("CraftingSalvage"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain's close"), Outcome.Via, FString(TEXT("UAcCraftingDomain::CloseForPlayer")));
	TestFalse(TEXT("closed"), Window.Window->IsEffectivelyShown());

	Window.OpenSession();
	FAcUiModelTestAccess::SetCraftingPending(*Window.Domain);
	TestTrue(TEXT("a salvage in flight shows its state in the window"),
		Window.Find<UWidget>(TEXT("CraftingPending")) != nullptr && Window.Find<UWidget>(TEXT("CraftingPending"))->IsVisible());
	Window.ClickClose();
	TestTrue(TEXT("a salvage in flight never holds the close"), !Window.Window->IsEffectivelyShown());
	TestTrue(TEXT("and stays tracked for its result"), Window.Domain->IsOperationPending());
	return true;
}

// Salvage asks first (ADR 0040's destructive confirmation) in place of Clear and Salvage, naming what goes;
// the first Escape answers it no (Keep): the items stay staged and nothing is sent. The next Escape closes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageConfirmEscapeFirstTest,
	"Mattekar.UI.Crafting.SalvageConfirmEscapeFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageConfirmEscapeFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	const UAcUiButton* Submit = Window.Find<UAcUiButton>(TEXT("CraftingSubmit"));
	TestTrue(TEXT("Salvage waits for something staged"), Submit != nullptr && !Submit->GetIsEnabled());
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	TestTrue(TEXT("then it can be pressed"), Submit != nullptr && Submit->GetIsEnabled());
	Window.Click(TEXT("CraftingSubmit"));
	UAcUiConfirmation* Prompt = FAcCraftingWidgetTestAccess::Prompt(*Window.Window);
	if (!TestTrue(TEXT("Salvage asks first"), Prompt != nullptr && Prompt->IsPending()))
	{
		return false;
	}
	TestEqual(TEXT("naming what goes and what a full pack costs"), Prompt->GetQuestion().ToString(),
		FString(TEXT("Salvage the Dagger? It is destroyed. If your pack is full, some salvage may be lost.")));
	TestEqual(TEXT("with a Confirmation claim"), Prompt->GetClaim(), EAcUiClaim::Confirmation);
	TestTrue(TEXT("the question has the footer to itself"), Window.Footer().IsEmpty());

	const FString First = Window.PressEscape();
	TestTrue(FString::Printf(TEXT("the first Escape answers the question (%s)"), *First), !Prompt->IsPending() &&
		Window.Window->IsEffectivelyShown());
	TestTrue(TEXT("the item stays staged and nothing was sent"), Window.Staged() == TArray<int64>({DaggerIid}) &&
		!Window.Domain->IsOperationPending());
	TestEqual(TEXT("the next Escape closes the window"), Window.PressEscape(), FString(TEXT("CraftingSalvage (close)")));
	TestFalse(TEXT("closed"), Window.Window->IsEffectivelyShown());

	// A question about items no longer staged goes without an answer.
	Window.OpenSession();
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Window.Domain->SetItemStaged(SwordIid, true, Note);
	Window.Click(TEXT("CraftingSubmit"));
	TestTrue(TEXT("two items: the question counts them"), Prompt->IsPending() &&
		Prompt->GetQuestion().ToString().StartsWith(TEXT("Salvage 2 items? They are destroyed.")));
	Window.Domain->SetItemStaged(SwordIid, false, Note);
	TestFalse(TEXT("the staging moved on: the question goes"), Prompt->IsPending());
	TestTrue(TEXT("and the item left stays staged"), Window.Staged() == TArray<int64>({DaggerIid}));
	return true;
}

// #2087: removing a staged item through its own Slate input must leave the pooled tile repaintable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingStagedDoubleClickRepaintsTest,
	"Mattekar.UI.Crafting.StagedDoubleClickRepaints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingStagedDoubleClickRepaintsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the staged double-click paint check is skipped"));
		return true;
	}
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	UAcCraftingWidget& Crafting = *Window.Window;
	TestTrue(TEXT("stage two items"), Crafting.DropOwnedItemsForTooling({DaggerIid, SwordIid}));
	AcUiPointerTests::FUiPointerTestWindow Painted(Window.Viewport.Layer, FIntPoint(1920, 1080));
	Painted.Paint();
	Painted.Paint();
	const TArray<UAcInventoryItemWidget*> Before = FAcCraftingWidgetTestAccess::Staged(Crafting);
	if (!TestEqual(TEXT("both items have tiles"), Before.Num(), 2))
	{
		return false;
	}
	UAcUiItemSlot* Tile = Before[0]->GetTile();
	if (!TestNotNull(TEXT("first staged tile"), Tile))
	{
		return false;
	}
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	{
		// Release every reference to the routed Slate tree before the deferred rebuild ticks.
		AcUiPointer::FPlan Plan;
		Plan.Target = Tile->GetCachedWidget();
		Plan.Captor = Plan.Target;
		Plan.Count = 2;
		if (!TestTrue(TEXT("the tile has a Slate widget"), Plan.Target.IsValid()))
		{
			return false;
		}
		Plan.Points.Add(AcUiPointerTests::UiPointerTestCentre(*Plan.Target));
		const AcUiPointer::FDelivery Delivery =
			AcUiPointer::Inject(Plan, Painted.PathAt(Plan.Points[0]), Painted.Locate());
		TestTrue(TEXT("Slate routes the double-click to the staged tile"), Delivery.bDoubleClickHandled);
		TestTrue(TEXT("the model removes the item immediately"), Window.Staged() == TArray<int64>({SwordIid}));
		TestEqual(TEXT("the grid waits until input routing has finished"),
			FAcCraftingWidgetTestAccess::Staged(Crafting).Num(), 2);
	}
	FTSTicker::GetCoreTicker().Tick(0.0f);
	Painted.Paint();
	const TArray<UAcInventoryItemWidget*> After = FAcCraftingWidgetTestAccess::Staged(Crafting);
	if (!TestEqual(TEXT("the next tick leaves one tile"), After.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the first pooled widget now shows the remaining item"),
		After[0] == Before[0] && After[0]->GetItemIid() == SwordIid);

	// Read actual Slate draw output after a setter, not the UObject's copy of the count.
	const auto CheckPaintedCount = [this, &Painted](UAcUiItemSlot& ItemSlot, int32 Count)
	{
		ItemSlot.SetCount(Count);
		const TSharedPtr<SAcUiItemSlot> Slate = StaticCastSharedPtr<SAcUiItemSlot>(ItemSlot.GetCachedWidget());
		if (!TestTrue(TEXT("the reused tile has a Slate widget"), Slate.IsValid()))
		{
			return;
		}
		const FPaintArgs Args(nullptr, *Painted.Grid, FVector2D::ZeroVector, 0.0, 0.0f);
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(48.0, 48.0), FSlateLayoutTransform(1.0f));
		FSlateWindowElementList Elements(Painted.Window);
		Slate->OnPaint(Args, Geometry, FSlateRect(0.0f, 0.0f, 48.0f, 48.0f), Elements, 0, FWidgetStyle(), true);
		const FSlateDrawElementArray<FSlateTextElement>& TextElements =
			Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>();
		bool bPaintedCount = false;
		for (const FSlateTextElement& Element : TextElements)
		{
			bPaintedCount |= FString(Element.GetText()) == FString::FromInt(Count);
		}
		TestTrue(TEXT("the reused tile paints its new count"), bPaintedCount);
	};
	CheckPaintedCount(*After[0]->GetTile(), 37);
	TestTrue(TEXT("stage the removed item again"), Crafting.DropOwnedItemsForTooling({DaggerIid}));
	Painted.Paint();
	const TArray<UAcInventoryItemWidget*> Restaged = FAcCraftingWidgetTestAccess::Staged(Crafting);
	if (TestEqual(TEXT("both items show again"), Restaged.Num(), 2))
	{
		TestEqual(TEXT("the removed item returns at the end"), Restaged[1]->GetItemIid(), DaggerIid);
		CheckPaintedCount(*Restaged[1]->GetTile(), 42);
	}
	TestFalse(TEXT("the pointer sequence and deferred rebuild leave OS state unchanged"),
		AcUiPointer::CompareOsPointerState(OsBefore, AcUiPointer::ReadOsPointerState()).Any());
	return true;
}

// Retail's salvage list (gmSalvageUI): a drop stages what it can, in the order dragged, into the slots
// after the staged items, and the footer names what could not go; a double-click takes an item back out.
// A drag shows retail's verdict by the same rule as the drop (DragItemAcceptable): Accept for an item that
// would stage; Reject for one already staged, worn, not the player's (loot), a full salvage bag, an item
// with no material, or another material while Salvage Multiple is off. The slot under the pointer holds it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingDropStagesIntoSlotsTest,
	"Mattekar.UI.Crafting.DropStagesIntoSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingDropStagesIntoSlotsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	UAcCraftingWidget& Crafting = *Window.Window;
	const auto Verdict = [&Window, &Crafting](TArray<int64> Iids)
	{
		return FAcCraftingWidgetTestAccess::Verdict(Crafting, Window.Drag(MoveTemp(Iids)));
	};
	TestTrue(TEXT("an empty list shows an empty slot to drop on"), FAcCraftingWidgetTestAccess::EmptySlots(Crafting) > 0);
	TestEqual(TEXT("a salvageable item: Accept"), Verdict({DaggerIid}), EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("a bag short of its units: Accept"), Verdict({BagIid}), EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("a full salvage bag: Reject"), Verdict({FullBagIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a worn item: Reject"), Verdict({WornIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("an item with no material: Reject"), Verdict({PlainIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a selection with anything salvageable: Accept"), Verdict({WornIid, DaggerIid}), EAcUiItemSlotDrop::Accept);
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(&Crafting);
	Loot->SourceIid = 0x80003001;
	TestEqual(TEXT("a loot item: Reject (only your own)"), FAcCraftingWidgetTestAccess::Verdict(Crafting, Loot),
		EAcUiItemSlotDrop::Reject);

	TestTrue(TEXT("a drop on the empty slot is the window's"),
		FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.Drag({DaggerIid, WornIid})));
	TestTrue(TEXT("it stages what can go"), Window.Staged() == TArray<int64>({DaggerIid}));
	TestEqual(TEXT("and the footer names what could not"), Window.Footer(),
		FString(TEXT("Added 1 item. Take that off before salvaging it.")));
	const TArray<UAcInventoryItemWidget*> Staged = FAcCraftingWidgetTestAccess::Staged(Crafting);
	TestTrue(TEXT("the staged item shows on a slot named by place"), Staged.Num() == 1 && Staged[0]->GetItemIid() == DaggerIid &&
		Staged[0]->GetFName() == FName(TEXT("CraftingStaged0")));
	TestTrue(TEXT("with empty slots after it"), FAcCraftingWidgetTestAccess::EmptySlots(Crafting) > 0);
	TestEqual(TEXT("already staged: Reject"), Verdict({DaggerIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("another material with Salvage Multiple off: Reject"), Verdict({IronIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("the same material: Accept"), Verdict({SwordIid}), EAcUiItemSlotDrop::Accept);
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.Drag({IronIid}));
	TestEqual(TEXT("a refused drop says why"), Window.Footer(), FString(TEXT("Only one material type can be salvaged at a time.")));
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Loot);
	TestEqual(TEXT("and a loot item's, in retail's words"), Window.Footer(),
		FString(TEXT("You can only salvage items that you own.")));

	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.Drag({SwordIid}));
	TestTrue(TEXT("in staging order"), Window.Staged() == TArray<int64>({DaggerIid, SwordIid}));
	TestTrue(TEXT("everything went: the footer says nothing"), Window.Footer().IsEmpty());
	UAcUiItemSlot* DaggerTile = FAcCraftingWidgetTestAccess::Staged(Crafting)[0]->GetTile();
	if (TestNotNull(TEXT("the staged item's tile"), DaggerTile))
	{
		FAcUiPayload Payload;
		Payload.Id = DaggerIid;
		DaggerTile->OnSlotDoubleClicked().Broadcast(*DaggerTile, Payload);
		TestTrue(TEXT("a double-click takes it back out"), Window.Staged() == TArray<int64>({SwordIid}));
	}
	Window.Click(TEXT("CraftingClear"));
	TestTrue(TEXT("Clear empties the list"), Window.Staged().IsEmpty());

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted verdict checks are skipped"));
		return true;
	}
	Window.Paint();
	UAcUiItemSlot* First = FAcCraftingWidgetTestAccess::EmptySlot(Crafting, 0);
	UAcUiItemSlot* Second = FAcCraftingWidgetTestAccess::EmptySlot(Crafting, 1);
	if (!TestTrue(TEXT("a painted list fills its view with empty slots"), First != nullptr && Second != nullptr))
	{
		return false;
	}
	const FVector2D OverFirst = First->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
	FAcCraftingWidgetTestAccess::DragOverAt(Crafting, Window.Drag({DaggerIid}), OverFirst);
	TestTrue(TEXT("the slot under the pointer holds the verdict, the others none"),
		First->GetDropFeedback() == EAcUiItemSlotDrop::Accept && Second->GetDropFeedback() == EAcUiItemSlotDrop::None);
	Crafting.ClearDropPreview();
	TestEqual(TEXT("leaving puts it away"), First->GetDropFeedback(), EAcUiItemSlotDrop::None);
	return true;
}

// While the transport recovers (a staging-only session) items may still be staged but Salvage waits, and
// the footer keeps saying why through staging and clearing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingPausedSaysWhyTest,
	"Mattekar.UI.Crafting.PausedSaysWhy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingPausedSaysWhyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::SetCraftingSession(*Window.Domain->GetModel(), true);
	const FString Paused = TEXT("Salvage is paused while the game reconnects. You can still add items.");
	FString Note;
	TestTrue(TEXT("an item still stages"), Window.Domain->SetItemStaged(DaggerIid, true, Note));
	TestEqual(TEXT("the footer says why Salvage waits"), Window.Footer(), Paused);
	const UAcUiButton* Submit = Window.Find<UAcUiButton>(TEXT("CraftingSubmit"));
	TestTrue(TEXT("Salvage is off"), Submit != nullptr && !Submit->GetIsEnabled());
	Window.Click(TEXT("CraftingClear"));
	TestTrue(TEXT("Clear empties the list"), Window.Staged().IsEmpty());
	TestEqual(TEXT("and the footer still says why"), Window.Footer(), Paused);
	return true;
}

// The settings button opens the window's options (the Inventory's settings menu's pattern): Salvage Multiple,
// the game's own option, asked of its owner as Settings asks it and waiting while it applies; and the two
// dimming options, on by default, kept with the Inventory's preferences.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingOptionsMenuTest,
	"Mattekar.UI.Crafting.OptionsMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingOptionsMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	UAcUiContextMenu* Menu = FAcCraftingWidgetTestAccess::SettingsMenu(*Window.Window);
	UAcUiCheckBox* Multiple = FAcCraftingWidgetTestAccess::Option(*Window.Window, 0);
	UAcUiCheckBox* DimOther = FAcCraftingWidgetTestAccess::Option(*Window.Window, 1);
	UAcUiCheckBox* DimUnsalvageable = FAcCraftingWidgetTestAccess::Option(*Window.Window, 2);
	if (!TestTrue(TEXT("the options menu and its three checks"), Menu && Multiple && DimOther && DimUnsalvageable))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	TestEqual(TEXT("labelled in Title Case"), Multiple->GetLabel().ToString(), FString(TEXT("Salvage Multiple Materials at Once")));
	Window.Click(TEXT("CraftingSettings"));
	TestTrue(TEXT("the settings button opens it"), Menu->IsOpen());
	TestTrue(TEXT("unknown options: Salvage Multiple off and disabled"), !Multiple->IsChecked() && !Multiple->GetIsEnabled());
	TestTrue(TEXT("both dimming options on by default"), DimOther->IsChecked() && DimUnsalvageable->IsChecked());

	Window.SetSalvageMultiple(false);
	TestTrue(TEXT("the committed value shows, and it can be set"), !Multiple->IsChecked() && Multiple->GetIsEnabled());
	Multiple->SetIsChecked(true);
	Multiple->OnPayloadCheckChanged().Broadcast(*Multiple, true, Multiple->GetPayload());
	TestTrue(TEXT("a click asks the option's owner, as Settings does"), Window.Requests.Num() == 1 &&
		Window.Requests[0].Key == FName(TEXT("gameplay.salvage_multiple")) && Window.Requests[0].Value);
	Window.Settings->SetGameplayDraftValue(TEXT("gameplay.salvage_multiple"), true);
	Window.Settings->SetGameplayApplyPending(true);
	TestTrue(TEXT("while it applies: the new value, disabled"), Multiple->IsChecked() && !Multiple->GetIsEnabled());
	Window.Settings->SetGameplayApplyPending(false);
	Window.SetSalvageMultiple(true);
	TestTrue(TEXT("the owner's commit shows"), Multiple->IsChecked() && Multiple->GetIsEnabled());

	DimOther->SetIsChecked(false);
	DimOther->OnPayloadCheckChanged().Broadcast(*DimOther, false, DimOther->GetPayload());
	TestFalse(TEXT("dimming other materials is the Inventory's preference"), Window.InventoryDomain->IsSalvageDimOtherMaterials());
	DimUnsalvageable->SetIsChecked(false);
	DimUnsalvageable->OnPayloadCheckChanged().Broadcast(*DimUnsalvageable, false, DimUnsalvageable->GetPayload());
	TestFalse(TEXT("and so is dimming what can't be salvaged"), Window.InventoryDomain->IsSalvageDimUnsalvageable());
	Window.Click(TEXT("CraftingSettings"));
	TestFalse(TEXT("a second click closes it"), Menu->IsOpen());
	return true;
}

// While Salvage is open the Inventory's grid dims what the window would refuse: items that can't be salvaged
// (the drop's own predicate), and, with Salvage Multiple off and something staged, items of another material.
// Staged items and packs stay lit; each option turns its part off; closing Salvage clears it all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingDimsInventoryTest,
	"Mattekar.UI.Crafting.DimsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingDimsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// The same items, in the main pack the grid shows.
	TArray<FAcUiInventoryItem> Items = MakePackItems();
	for (FAcUiInventoryItem& Item : Items)
	{
		if (Item.ParentIid == PackIid)
		{
			Item.ParentIid = PlayerIid;
		}
	}
	Publish(*Window.InventoryDomain->GetModel(), Items);
	Window.Inventory->SetInventoryOpen(true);
	const auto Dimmed = [&Window](int64 Iid)
	{
		for (const UAcInventoryItemWidget* Widget : FAcInventoryWidgetTestAccess::Items(*Window.Inventory))
		{
			if (Widget != nullptr && Widget->GetItemIid() == Iid && Widget->GetTile() != nullptr)
			{
				return Widget->GetTile()->IsDimmed();
			}
		}
		return false;
	};
	TestFalse(TEXT("with Salvage closed nothing is dimmed"), Dimmed(PlainIid));
	Window.OpenSession();
	TestTrue(TEXT("open: an item with no material is dimmed"), Dimmed(PlainIid));
	TestTrue(TEXT("and a full salvage bag"), Dimmed(FullBagIid));
	TestFalse(TEXT("nothing staged: another material is not"), Dimmed(IronIid));
	TestFalse(TEXT("a salvageable item is not"), Dimmed(DaggerIid));
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	TestTrue(TEXT("Steel staged: the Iron item is dimmed"), Dimmed(IronIid));
	TestFalse(TEXT("another Steel item is not"), Dimmed(SwordIid));
	TestFalse(TEXT("nor the staged item"), Dimmed(DaggerIid));
	Window.SetSalvageMultiple(true);
	TestFalse(TEXT("Salvage Multiple on: another material is not"), Dimmed(IronIid));
	Window.SetSalvageMultiple(false);
	TestTrue(TEXT("off again: it is"), Dimmed(IronIid));
	Window.InventoryDomain->SetSalvageDimOtherMaterials(false);
	Window.Inventory->RefreshSalvageDimming();
	TestFalse(TEXT("dimming other materials off"), Dimmed(IronIid));
	Window.InventoryDomain->SetSalvageDimUnsalvageable(false);
	Window.Inventory->RefreshSalvageDimming();
	TestFalse(TEXT("dimming what can't be salvaged off"), Dimmed(PlainIid));
	Window.InventoryDomain->SetSalvageDimOtherMaterials(true);
	Window.InventoryDomain->SetSalvageDimUnsalvageable(true);
	Window.Inventory->RefreshSalvageDimming();
	TestTrue(TEXT("both on again"), Dimmed(IronIid) && Dimmed(PlainIid));
	Window.ClickClose();
	TestTrue(TEXT("closing Salvage clears the dimming"), !Dimmed(IronIid) && !Dimmed(PlainIid));
	// The window going away with its session still open (a teardown) clears it too.
	Window.OpenSession();
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	TestTrue(TEXT("open again: dimmed"), Dimmed(IronIid));
	Window.Window->RemoveFromParent();
	TestTrue(TEXT("the window's teardown clears the dimming"), !Dimmed(IronIid) && !Dimmed(PlainIid));
	return true;
}

// A pack dropped on the window (the main pack too) stages every item in it that a drop of that item would,
// in pack order as retail's AddContainedItems does: with Salvage Multiple off, the first salvageable item's
// material; worn items are not in a pack. One footer summary says how many went and why any were left out,
// and a pack past the room a salvage has left fills it and says how many didn't fit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingDropPackStagesContentsTest,
	"Mattekar.UI.Crafting.DropPackStagesContents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingDropPackStagesContentsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	UAcCraftingWidget& Crafting = *Window.Window;
	TestEqual(TEXT("a pack with salvage in it: Accept"),
		FAcCraftingWidgetTestAccess::Verdict(Crafting, Window.PackDrag(PackIid)), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("the pack's drop is the window's"),
		FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.PackDrag(PackIid)));
	TestTrue(TEXT("its salvageable Steel, in pack order"), Window.Staged() == TArray<int64>({DaggerIid, SwordIid, BagIid}));
	TestEqual(TEXT("one summary: how many, and why the rest stayed"), Window.Footer(), FString(TEXT(
		"Added 3 items. One item is another material (Salvage Multiple is off). 3 items can't be salvaged.")));
	TestEqual(TEXT("the pack again: nothing more to add"), FAcCraftingWidgetTestAccess::Verdict(Crafting, Window.PackDrag(PackIid)),
		EAcUiItemSlotDrop::Reject);

	Window.Click(TEXT("CraftingClear"));
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.PackDrag(PlayerIid));
	TestTrue(TEXT("the main pack stages what its packs hold"), Window.Staged() == TArray<int64>({DaggerIid, SwordIid, BagIid}));

	// Salvage Multiple on: every material goes.
	Window.SetSalvageMultiple(true);
	Window.Click(TEXT("CraftingClear"));
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.PackDrag(PackIid));
	TestTrue(TEXT("Salvage Multiple on: the Iron item too"),
		Window.Staged() == TArray<int64>({DaggerIid, SwordIid, BagIid, IronIid}));

	// A pack past the room left fills the salvage and says how many didn't fit.
	TArray<FAcUiInventoryItem> Items = MakePackItems();
	Items.Add(MakePack(SackIid, TEXT("Sack"), 1, 100));
	for (int32 Index = 0; Index < 70; ++Index)
	{
		FAcUiInventoryItem Scrap = MakeSalvageable(0x80003000 + Index, TEXT("Scrap"), Index);
		Scrap.ParentIid = SackIid;
		Items.Add(Scrap);
	}
	Publish(*Window.InventoryDomain->GetModel(), Items);
	Window.Click(TEXT("CraftingClear"));
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(Crafting, 0, Window.PackDrag(SackIid));
	TestEqual(TEXT("a salvage's worth"), Window.Staged().Num(), 64);
	TestEqual(TEXT("and the rest said"), Window.Footer(),
		FString(TEXT("Added 64 items. 6 items didn't fit: a salvage holds at most 64 items.")));
	return true;
}

// Crafting's size comes from the panel registry and it resizes by its frame's grip down to the registry's
// minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingResizableAtRegistryMinimumTest,
	"Mattekar.UI.Crafting.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("CraftingSalvage"));
	if (!TestNotNull(TEXT("Crafting has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	Window.Paint();
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Window.Window->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Window.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

// Theague's report (Discord, December): the window resizes down to one row of slots under its hint, over its
// footer. At the registry minimum the slots reflow into the narrower view, and the results list gives up its height
// so the row stays whole however many earlier results are listed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingOneRowAtMinimumTest,
	"Mattekar.UI.Crafting.OneSlotRowAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingOneRowAtMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("CraftingSalvage"));
	if (!TestNotNull(TEXT("Crafting has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout checks are skipped"));
		return true;
	}
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	USizeBox* Frame = Window.Find<USizeBox>(TEXT("CraftingFrame"));
	const UWidget* Scroll = Window.Find<UWidget>(TEXT("CraftingSlotScroll"));
	if (!TestNotNull(TEXT("the window has its frame"), Frame) || !TestNotNull(TEXT("and its slot list"), Scroll))
	{
		return false;
	}
	// As the frame's grip leaves it at the minimum.
	Frame->SetWidthOverride(static_cast<float>(Descriptor->MinSize.X));
	Frame->SetHeightOverride(static_cast<float>(Descriptor->MinSize.Y));
	Window.Paint();
	const float SlotSize = static_cast<float>(Window.InventoryDomain->GetItemIconSize());
	const auto ViewHeight = [&]() { return static_cast<float>(Scroll->GetCachedGeometry().GetLocalSize().Y); };
	TestTrue(FString::Printf(TEXT("empty, the list shows one whole row (%.1f of %.1f)"), ViewHeight(), SlotSize),
		ViewHeight() >= SlotSize - 0.5f);
	TestTrue(TEXT("and an empty slot to drop on"), FAcCraftingWidgetTestAccess::EmptySlots(*Window.Window) >= 1);

	// Four results: the footer shows the newest, the list the three before it.
	TArray<FAcUiInventoryItem> Bags;
	const int64 BagIids[] = {NewBagIid, SecondNewBagIid, 0x80002020, 0x80002021};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const uint32 Units = static_cast<uint32>(2 + Index);
		FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(Units)});
		Bags.Add(MakeBag(BagIids[Index], *FString::Printf(TEXT("Steel Salvage (%u)"), Units), 9 + Index,
			static_cast<int32>(Units)));
		PublishPack(Window, Bags);
		FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	}
	TestFalse(TEXT("earlier results are listed"), History(Window).IsEmpty());
	Window.SetSalvageMultiple(true);
	TestTrue(TEXT("a pack drop stages its salvageable items"),
		FAcCraftingWidgetTestAccess::DropOnWindow(*Window.Window, Window.PackDrag(PackIid)));
	Window.Paint();
	TestTrue(FString::Printf(TEXT("with results listed the row stays whole (%.1f of %.1f)"), ViewHeight(), SlotSize),
		ViewHeight() >= SlotSize - 0.5f);
	const int32 StagedCount = FAcCraftingWidgetTestAccess::Staged(*Window.Window).Num();
	const UWrapBox* Grid = Window.Find<UWrapBox>(TEXT("CraftingSlots"));
	const UScrollBox* ScrollBox = Cast<UScrollBox>(Scroll);
	if (!TestNotNull(TEXT("the slots' grid"), Grid) || !TestNotNull(TEXT("in its scroll box"), ScrollBox))
	{
		return false;
	}
	const float ViewWidth = static_cast<float>(Scroll->GetCachedGeometry().GetLocalSize().X);
	TestTrue(FString::Printf(TEXT("the slots wrap inside the narrow list (%.1f <= %.1f)"), Grid->GetWrapSize(), ViewWidth),
		Grid->GetWrapSize() <= ViewWidth + 0.5f);
	const int32 Columns = FMath::FloorToInt32((Grid->GetWrapSize() + 0.5f) / SlotSize);
	TestTrue(FString::Printf(TEXT("more items (%d) than one row holds (%d)"), StagedCount, Columns), StagedCount > Columns);
	TestTrue(FString::Printf(TEXT("so the list scrolls to the rest (%.1f)"), ScrollBox->GetScrollOffsetOfEnd()),
		ScrollBox->GetScrollOffsetOfEnd() >= SlotSize - 0.5f);
	// Grown back, the results list takes its height back.
	Frame->SetHeightOverride(static_cast<float>(Descriptor->DefaultSize.Y));
	Window.Paint();
	const UWidget* HistoryFrame = Window.Find<UWidget>(TEXT("CraftingHistoryFrame"));
	TestTrue(TEXT("at the default height the results list shows more than its one-line floor"),
		HistoryFrame != nullptr && HistoryFrame->GetCachedGeometry().GetLocalSize().Y > 20.0);
	return true;
}

// Crafting conforms empty, with items staged and while Salvage asks; the walk reaches its slots, the
// settings button, the footer's actions, the prompt and the frame's close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceCraftingTest,
	"Mattekar.UI.Kit.Conformance.CraftingSalvage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceCraftingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Window, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Crafting %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: Crafting has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Window.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Window.OpenSession();
	Report(TEXT("empty"));
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Report(TEXT("an item staged"));
	Window.Click(TEXT("CraftingSubmit"));
	Report(TEXT("Salvage asking"));
	for (const TCHAR* Expected : {TEXT("CraftingSettings"), TEXT("CraftingClear"), TEXT("CraftingSubmit"),
		TEXT("CraftingPrompt/Confirm"), TEXT("CraftingSlotEmpty0"), TEXT("WindowClose"),
		TEXT("CraftingSettingsMenu/CraftingSalvageMultiple"), TEXT("CraftingSettingsMenu/CraftingDimOtherMaterials")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	// The staged item's tile, inside its pooled item widget (as the loot window's are).
	TestTrue(TEXT("the conformance walk reaches the staged item's tile"), Walked.Contains(TEXT("Slot")));
	return true;
}

// Crafting's words read clean empty, staged and asking: no developer text, ids, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingTextCheckCleanTest,
	"Mattekar.UI.Crafting.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto Check = [this, &Window](const TCHAR* When)
	{
		Window.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 3);
	};
	Window.OpenSession();
	Check(TEXT("empty"));
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	FAcCraftingWidgetTestAccess::DropOnEmptySlot(*Window.Window, 0, Window.Drag({IronIid}));
	Check(TEXT("staged, a refusal in the footer"));
	Window.Click(TEXT("CraftingSubmit"));
	Check(TEXT("Salvage asking"));
	return true;
}

// Review S1, a Mattekar extension (retail's double-click is always Use): while a context window is open, an
// item double-clicked in the Inventory goes to it as a drop of it there would. Salvage stages it and nothing
// is sent; an item Salvage refuses is claimed too (its footer says why) and never used. With a chest open as
// well, the window on top has it (an exact store into the chest), and raising Salvage flips that. A worn item
// keeps Use, and with nothing open a double-click is the client's Use again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingGamepadTest, "Mattekar.UI.Crafting.GamepadButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingGamepadTest::RunTest(const FString&)
{
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	const auto Describe = [&Window]()
	{
		FAcGamepadWindow Offer;
		Window.Window->DescribeForGamepad(Offer);
		return Offer;
	};
	TestFalse(TEXT("nothing to salvage yet"), static_cast<bool>(Describe().Main));
	TestTrue(TEXT("the dagger is added"), Window.Window->TakeDoubleClickedItem(DaggerIid));
	const FAcGamepadWindow Offer = Describe();
	if (TestTrue(TEXT("Y salvages, at a press"), Offer.Main && !Offer.bMainHeld))
	{
		Offer.Main();
		TestTrue(TEXT("for it asks first"), Window.Window->IsConfirmationPending());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingInventoryDoubleClickTest,
	"Mattekar.UI.Crafting.InventoryDoubleClickGoesToOpenWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingInventoryDoubleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	constexpr int64 ChestIid = 0x80003000;
	TArray<FAcInventoryOperationRequest> Sent;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcExternalContainerWidget* Chest = CreateWidget<UAcExternalContainerWidget>(Window.Viewport.World,
		UAcExternalContainerWidget::StaticClass());
	if (!TestNotNull(TEXT("the loot window is created"), Chest))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Connect(*Window.InventoryDomain, *Chest, Sent);
	ON_SCOPE_EXIT
	{
		FAcInventoryDomainTestAccess::Disconnect(*Window.InventoryDomain);
		Chest->RemoveFromParent();
	};
	Chest->SetInventoryDomain(Window.InventoryDomain);
	Window.WindowManager->Present(Chest);
	UAcInventoryWidget& Inventory = *Window.Inventory;
	UAcUiInventoryModel& Model = *Window.InventoryDomain->GetModel();

	Window.OpenSession();
	Inventory.UseItemFromDoubleClick(DaggerIid);
	TestTrue(TEXT("Salvage open: the double-clicked dagger is staged"), Window.Staged() == TArray<int64>({DaggerIid}));
	TestTrue(TEXT("and nothing is sent: it is not used"), Sent.IsEmpty());
	Inventory.UseItemFromDoubleClick(PlainIid);
	TestTrue(TEXT("an item Salvage refuses stays out and is not used either"),
		Window.Staged() == TArray<int64>({DaggerIid}) && Sent.IsEmpty());
	TestFalse(TEXT("Salvage's footer says why"), Window.Footer().IsEmpty());
	Inventory.UseItemFromDoubleClick(WornIid);
	if (TestEqual(TEXT("a worn item keeps Use: one request"), Sent.Num(), 1))
	{
		TestTrue(TEXT("the client's Use of the worn mace"), Sent[0].Action == AC_INVENTORY_ACTION_USE &&
			Sent[0].SourceIid == static_cast<uint32>(WornIid));
		FAcInventoryDomainTestAccess::Deliver(*Window.InventoryDomain, Answer(Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	TestTrue(TEXT("and it is not staged"), Window.Staged() == TArray<int64>({DaggerIid}));
	Sent.Reset();

	FAcUiExternalContainer Open;
	Open.bValid = true;
	Open.bActive = true;
	Open.bComplete = true;
	Open.Generation = 20;
	Open.RootIid = ChestIid;
	Open.SessionGeneration = 7;
	Open.ItemCapacity = 120;
	Open.Name = TEXT("Chest");
	Model.ReplaceExternalSnapshot(Open, {});
	TestTrue(TEXT("a chest opens as well"), Chest->IsEffectivelyShown() && Window.Window->IsEffectivelyShown());
	Window.WindowManager->Activate(TEXT("ExternalContainer"));
	Inventory.UseItemFromDoubleClick(SwordIid);
	if (TestEqual(TEXT("the chest on top has it: one request"), Sent.Num(), 1))
	{
		TestTrue(TEXT("an exact store of the sword into the chest"), Sent[0].Action == AC_INVENTORY_ACTION_STORE_EXACT &&
			Sent[0].SourceIid == static_cast<uint32>(SwordIid) && Sent[0].DestinationIid == static_cast<uint32>(ChestIid));
		FAcInventoryDomainTestAccess::Deliver(*Window.InventoryDomain, Answer(Sent[0], AC_INVENTORY_OPERATION_FAILED));
	}
	TestTrue(TEXT("and Salvage does not stage it"), Window.Staged() == TArray<int64>({DaggerIid}));
	Sent.Reset();
	Window.WindowManager->Activate(TEXT("CraftingSalvage"));
	Inventory.UseItemFromDoubleClick(SwordIid);
	TestTrue(TEXT("raising Salvage flips it: the sword is staged, nothing sent"),
		Window.Staged() == TArray<int64>({DaggerIid, SwordIid}) && Sent.IsEmpty());

	Window.ClickClose();
	FAcUiExternalContainer Closed;
	Closed.bValid = true;
	Closed.Generation = 21;
	Closed.SessionGeneration = 7;
	Model.ReplaceExternalSnapshot(Closed, {});
	TestTrue(TEXT("both close"), !Chest->IsEffectivelyShown() && !Window.Window->IsEffectivelyShown());
	Inventory.UseItemFromDoubleClick(SwordIid);
	TestTrue(TEXT("nothing open: the client's Use of the sword"), Sent.Num() == 1 &&
		Sent[0].Action == AC_INVENTORY_ACTION_USE && Sent[0].SourceIid == static_cast<uint32>(SwordIid));
	return true;
}

// #2031: an item whose material the client has not loaded yet (no material metadata) is refused, as retail's
// accept rule refuses it, and the footer says why, whether it is dropped or double-clicked in the Inventory, with
// or without something staged. Once its details arrive the same drop stages it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingDetailsLoadingSaysWhyTest,
	"Mattekar.UI.Crafting.DetailsLoadingSaysWhy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingDetailsLoadingSaysWhyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	constexpr int64 LoadingIid = 0x80002009;
	const FString Loading = TEXT("Wait a moment: that item's details are still loading.");
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = *Window.InventoryDomain->GetModel();
	TArray<FAcUiInventoryItem> Items = MakePackItems();
	Items.Add(MakeItem(LoadingIid, TEXT("Copper Baigha"), PackIid, 9));
	Publish(Model, Items);
	Window.OpenSession();
	UAcCraftingWidget& Crafting = *Window.Window;

	Crafting.DropOwnedItemsForTooling({LoadingIid});
	TestTrue(TEXT("nothing staged: an item not loaded yet is refused"), Window.Staged().IsEmpty());
	TestEqual(TEXT("and the footer says why"), Window.Footer(), Loading);
	TestEqual(TEXT("its drag shows Reject"), FAcCraftingWidgetTestAccess::Verdict(Crafting, Window.Drag({LoadingIid})),
		EAcUiItemSlotDrop::Reject);
	Crafting.DropOwnedItemsForTooling({LoadingIid, WornIid});
	TestTrue(TEXT("a selection of it and a worn item stages nothing"), Window.Staged().IsEmpty());
	TestEqual(TEXT("and says the first one's reason"), Window.Footer(), Loading);

	Crafting.DropOwnedItemsForTooling({DaggerIid});
	TestTrue(TEXT("a loaded item stages"), Window.Staged() == TArray<int64>({DaggerIid}));
	Window.Inventory->UseItemFromDoubleClick(LoadingIid);
	TestTrue(TEXT("with something staged the double-click stages nothing"), Window.Staged() == TArray<int64>({DaggerIid}));
	TestEqual(TEXT("and says it is loading, not another material"), Window.Footer(), Loading);

	Items.Last().Material = Steel;
	Items.Last().MetadataFlags = AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
	Publish(Model, Items);
	Crafting.DropOwnedItemsForTooling({LoadingIid});
	TestTrue(TEXT("once its details arrive it stages"), Window.Staged() == TArray<int64>({DaggerIid, LoadingIid}));
	TestTrue(TEXT("and the footer has nothing to say"), Window.Footer().IsEmpty());
	return true;
}

// #2009: retail's salvage list gives an item back when it is dragged out (gmSalvageUI's ItemListBeginDrag). A
// staged tile's drag is Crafting's own, never an Inventory drag: released over the Inventory (which takes nothing
// from it) or over the world it takes the item back out and sends nothing; dropped back on the window it stays;
// Escape keeps it. Its picture carries the accept verdict only while a release would take it back. While a
// salvage runs the tiles show it pending and start no drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingDragOutUnstagesTest,
	"Mattekar.UI.Crafting.DragOutUnstages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingDragOutUnstagesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcInventoryOperationRequest> Sent;
	FAcInventoryDomainTestAccess::ConnectSink(*Window.InventoryDomain, Sent);
	ON_SCOPE_EXIT
	{
		FAcInventoryDomainTestAccess::Disconnect(*Window.InventoryDomain);
	};
	Window.Inventory->SetInventoryOpen(true);
	Window.OpenSession();
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Window.Domain->SetItemStaged(SwordIid, true, Note);
	UAcCraftingWidget& Crafting = *Window.Window;
	const int32 PackBefore = Window.InventoryDomain->GetModel()->GetItems().Num();
	const FDragDropEvent Release = FAcInventoryWidgetTestAccess::DragEventAt(FVector2D(4.0, 4.0));

	UAcStagedItemDragOperation* Out = FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0);
	if (!TestNotNull(TEXT("a staged tile starts a drag of its own"), Out))
	{
		return false;
	}
	TestEqual(TEXT("of the dagger"), Out->GetIid(), DaggerIid);
	TestTrue(TEXT("with retail's picture"), Out->DefaultDragVisual != nullptr);
	// Released over the Inventory: whatever its window makes of it, Slate then finishes the drag.
	if (FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Out, FVector2D(4.0, 4.0)))
	{
		Out->Drop(Release);
	}
	else
	{
		Out->DragCancelled(Release);
	}
	TestTrue(TEXT("released over the Inventory, it comes back out of the list"), Window.Staged() == TArray<int64>({SwordIid}));
	TestTrue(TEXT("and nothing is sent: nothing moves in the pack"), Sent.IsEmpty());
	TestEqual(TEXT("the pack is as it was"), Window.InventoryDomain->GetModel()->GetItems().Num(), PackBefore);
	TestTrue(TEXT("the footer says nothing"), Window.Footer().IsEmpty());

	UAcStagedItemDragOperation* Back = FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0);
	if (TestNotNull(TEXT("the sword's drag"), Back))
	{
		TestTrue(TEXT("dropped back on the window, the window takes it"), FAcCraftingWidgetTestAccess::DropOnWindow(Crafting, Back));
		Back->Drop(Release);
		TestTrue(TEXT("and it stays staged"), Window.Staged() == TArray<int64>({SwordIid}));
		TestTrue(TEXT("with no footer"), Window.Footer().IsEmpty());
	}
	UAcStagedItemDragOperation* Cancelled = FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0);
	if (TestNotNull(TEXT("another drag"), Cancelled))
	{
		Cancelled->DragCancelled(FPointerEvent());
		TestTrue(TEXT("a cancelled drag (Escape) keeps it"), Window.Staged() == TArray<int64>({SwordIid}));
	}
	UAcStagedItemDragOperation* World = FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0);
	if (TestNotNull(TEXT("a drag out over the world"), World))
	{
		World->DragCancelled(Release);
		TestTrue(TEXT("a release nothing takes (the world) takes it back out"), Window.Staged().IsEmpty());
		TestTrue(TEXT("still nothing sent"), Sent.IsEmpty());
	}

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted verdict checks are skipped"));
	}
	else
	{
		Window.Domain->SetItemStaged(DaggerIid, true, Note);
		Window.Paint();
		UAcStagedItemDragOperation* Shown = FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0);
		const TArray<UAcInventoryItemWidget*> Tiles = FAcCraftingWidgetTestAccess::Staged(Crafting);
		if (!TestTrue(TEXT("a painted staged tile's drag"), Shown != nullptr && Tiles.Num() == 1 && Tiles[0]->GetTile() != nullptr))
		{
			return false;
		}
		TestEqual(TEXT("it starts over its own list: no verdict"), Shown->GetShownVerdict(), EAcUiItemSlotDrop::None);
		const FVector2D OverTile = Tiles[0]->GetTile()->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
		Shown->Dragged(FAcInventoryWidgetTestAccess::DragEventAt(OverTile));
		TestEqual(TEXT("over its own window: none (a release keeps it)"), Shown->GetShownVerdict(), EAcUiItemSlotDrop::None);
		Shown->Dragged(FAcInventoryWidgetTestAccess::DragEventAt(FVector2D(-50.0, -50.0)));
		TestEqual(TEXT("out of it: the accept verdict (a release takes it back)"), Shown->GetShownVerdict(), EAcUiItemSlotDrop::Accept);
		Shown->DragCancelled(FPointerEvent());
		TestTrue(TEXT("and Escape then keeps it"), Window.Staged() == TArray<int64>({DaggerIid}));
	}
	Window.Domain->ClearStaging();
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	FAcUiModelTestAccess::SetCraftingPending(*Window.Domain);
	const TArray<UAcInventoryItemWidget*> Pending = FAcCraftingWidgetTestAccess::Staged(Crafting);
	TestTrue(TEXT("while a salvage runs the tile shows it pending"), Pending.Num() == 1 && Pending[0]->GetTile() != nullptr &&
		Pending[0]->GetTile()->IsPending());
	TestNull(TEXT("and starts no drag"), FAcCraftingWidgetTestAccess::DragStaged(Crafting, 0));
	return true;
}

// Using an Ust again while Salvage is open starts a new salvage, and retail empties its list then
// (gmSalvageUI::OpenSalvagePanel): the staged items go and the footer says why, until something is staged again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingNewSessionSaysWhyTest,
	"Mattekar.UI.Crafting.NewSessionEmptiesAndSaysWhy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingNewSessionSaysWhyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	TestTrue(TEXT("a first session says nothing"), Window.Window->IsEffectivelyShown() && Window.Footer().IsEmpty());
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 8u);
	TestTrue(TEXT("a new one with nothing staged says nothing either"), Window.Footer().IsEmpty());
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 9u);
	TestTrue(TEXT("the Ust used again empties the list, as retail's does"), Window.Staged().IsEmpty());
	TestEqual(TEXT("and the footer says why"), Window.Footer(),
		FString(TEXT("Using an Ust again emptied the list.")));
	Window.Domain->SetItemStaged(SwordIid, true, Note);
	TestTrue(TEXT("staging again puts the note away"), Window.Staged() == TArray<int64>({SwordIid}) && Window.Footer().IsEmpty());
	return true;
}

// Review S1: a result shows once, in the window's footer (the footer carries its own window's result). The line
// above the footer lists the earlier results, newest first; once the footer moves on (here a new Ust session),
// the newest joins them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingResultShowsOnceTest,
	"Mattekar.UI.Crafting.SalvageResultShowsOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingResultShowsOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(3)});
	PublishPack(Window, {MakeBag(NewBagIid, TEXT("Steel Salvage (3)"), 9, 3)});
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	const FString First = TEXT("Salvaged the item: 3 Steel.");
	TestEqual(TEXT("the salvage that arrived says so in the footer"), Window.Footer(), First);
	TestEqual(TEXT("and nowhere else"), History(Window), FString());

	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(2)});
	PublishPack(Window, {MakeBag(NewBagIid, TEXT("Steel Salvage (3)"), 9, 3),
		MakeBag(SecondNewBagIid, TEXT("Steel Salvage (2)"), 10, 2)});
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	const FString Second = TEXT("Salvaged the item: 2 Steel.");
	TestEqual(TEXT("the next result takes the footer"), Window.Footer(), Second);
	TestEqual(TEXT("and the earlier one is listed above it"), History(Window), First);

	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 8u);
	TestTrue(TEXT("a new session clears the footer"), Window.Footer().IsEmpty());
	TestEqual(TEXT("and the list then holds both, newest first"), History(Window), Second + TEXT("\n") + First);
	return true;
}

// Review S2: the game's bag counts for the salvage reaching the pack, whenever its details arrive within the wait,
// and a pack holding a bag named without a unit count (the live cause) doesn't hide it. A new bag seen before its
// details keeps the window waiting instead of reporting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageArrivalLateDetailsTest,
	"Mattekar.UI.Crafting.SalvageArrivesWhenBagDetailsComeLate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageArrivalLateDetailsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	PublishPack(Window, {EmptyCeramicBag()});
	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(1)});
	FAcUiInventoryItem Early = MakeItem(NewBagIid, TEXT(""), PackIid, 11);
	Early.ItemType = 0x40000000ll;
	PublishPack(Window, {EmptyCeramicBag(), Early});
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	TestTrue(TEXT("a bag with no details yet keeps the window waiting"), Window.Domain->IsOperationPending());

	PublishPack(Window, {EmptyCeramicBag(), MakeBag(NewBagIid, TEXT("Steel Salvage (1)"), 11, 1)});
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	TestFalse(TEXT("its details settle it"), Window.Domain->IsOperationPending());
	TestEqual(TEXT("as arrived, without a warning"), Window.Footer(), FString(TEXT("Salvaged the item: 1 Steel.")));
	TestEqual(TEXT("in the normal tone"), Window.Domain->GetStatusTone(), EAcUiTone::Normal);
	return true;
}

// Review S2: salvage the game added to a bag already in the pack (its units grew) arrived.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageMergedBagTest,
	"Mattekar.UI.Crafting.SalvageIntoAnExistingBagArrives",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageMergedBagTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(1)});
	TArray<FAcUiInventoryItem> Items = MakePackItems();
	for (FAcUiInventoryItem& Item : Items)
	{
		if (Item.Iid == BagIid)
		{
			Item.Structure = 100;
		}
	}
	Publish(*Window.InventoryDomain->GetModel(), MoveTemp(Items));
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	TestEqual(TEXT("the bag's growth is the salvage arriving"), Window.Footer(), FString(TEXT("Salvaged the item: 1 Steel.")));
	TestEqual(TEXT("with no warning"), Window.Domain->GetStatusTone(), EAcUiTone::Normal);
	return true;
}

// Review S2 keeps the real warning: salvage the pack never showed is reported once the wait runs out, as missing
// when the pack was seen in full, and as unseen when no pack came in at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageNotArrivedTest,
	"Mattekar.UI.Crafting.SalvageThatNeverArrivesWarns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageNotArrivedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(3)});
	PublishPack(Window);
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
	TestTrue(TEXT("a pack without the salvage keeps the window waiting"), Window.Domain->IsOperationPending());
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain, true);
	const FString Missing = TEXT("Salvaged the item: 3 Steel. Some salvage didn't reach your pack: 3 Steel.");
	TestEqual(TEXT("then says what didn't arrive"), Window.Footer(), Missing);
	TestEqual(TEXT("as a warning"), Window.Domain->GetStatusTone(), EAcUiTone::Warning);
	TestEqual(TEXT("once"), History(Window), FString());

	FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(2)});
	FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain, true);
	TestEqual(TEXT("with no pack seen at all it says to check the pack"), Window.Footer(),
		FString(TEXT("Salvaged the item: 2 Steel. Check your pack: the salvage wasn't seen arriving.")));
	TestEqual(TEXT("as a warning too"), Window.Domain->GetStatusTone(), EAcUiTone::Warning);
	TestEqual(TEXT("the earlier result listed above it"), History(Window), Missing);
	return true;
}

// #2010: the UI gallery's fixture salvage is refused unless AC_BRIDGE_TEST_SECTION names a Harness section (whose
// input writer sends nothing, #2110); with one, the staged salvage goes in flight unsent through SubmitSalvage's own
// bookkeeping, and its settle shows the summary in the footer, the earlier result listed above it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingFixtureSalvageTest,
	"Mattekar.UI.Crafting.FixtureSalvageNeedsHarnessSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingFixtureSalvageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	const TCHAR* const OverrideVariable = TEXT("AC_BRIDGE_TEST_SECTION");
	const FString PriorOverride = FPlatformMisc::GetEnvironmentVariable(OverrideVariable);
	ON_SCOPE_EXIT
	{
		FPlatformMisc::SetEnvironmentVar(OverrideVariable, *PriorOverride);
	};
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Window.Domain->SetItemStaged(SwordIid, true, Note);
	FText Refusal;
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT(""));
	TestFalse(TEXT("without a Harness section the fixture is refused"), Window.Domain->BeginFixtureSalvage(Refusal));
	TestFalse(TEXT("and nothing is in flight"), Window.Domain->IsOperationPending());

	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT("Local\\AC1Bridge.Harness.CraftingFixtureTest"));
	TestTrue(TEXT("with one the salvage goes in flight"), Window.Domain->BeginFixtureSalvage(Refusal));
	TestTrue(TEXT("and the window shows it running"), Window.Domain->IsOperationPending() &&
		Window.Find<UWidget>(TEXT("CraftingPending")) != nullptr && Window.Find<UWidget>(TEXT("CraftingPending"))->IsVisible());
	TestTrue(TEXT("its result settles it"), Window.Domain->SettleFixtureSalvage(12, Refusal));
	const FString First = TEXT("Salvaged 2 items: 12 Steel.");
	TestEqual(TEXT("the summary in the footer"), Window.Footer(), First);
	TestTrue(TEXT("over, and the list empties"), !Window.Domain->IsOperationPending() && Window.Staged().IsEmpty());

	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	Window.Domain->BeginFixtureSalvage(Refusal);
	Window.Domain->SettleFixtureSalvage(5, Refusal);
	TestEqual(TEXT("the next result takes the footer"), Window.Footer(), FString(TEXT("Salvaged the item: 5 Steel.")));
	TestEqual(TEXT("and the earlier one is listed above it"), History(Window), First);
	TestFalse(TEXT("with nothing in flight there is nothing to settle"), Window.Domain->SettleFixtureSalvage(5, Refusal));
	return true;
}

// The summary a salvage's result reads, and the domain's own settle putting it in the footer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageSummaryTest,
	"Mattekar.UI.Crafting.SalvageSummarySettles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageSummaryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	AcCraftingResultRow SteelRow{};
	SteelRow.material = Steel;
	SteelRow.units = 7;
	TestEqual(TEXT("a success names the items and the salvage"),
		FAcUiModelTestAccess::FormatSalvageSummary(3, 0, {SteelRow}).ToString(), FString(TEXT("Salvaged 3 items: 7 Steel.")));
	TestEqual(TEXT("and how many couldn't be salvaged"),
		FAcUiModelTestAccess::FormatSalvageSummary(0, 2, {}).ToString(),
		FString(TEXT("Nothing was salvaged. 2 items couldn't be salvaged.")));

	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	FAcUiModelTestAccess::SetCraftingPending(*Window.Domain);
	TestTrue(TEXT("a salvage in flight"), Window.Domain->IsOperationPending());
	TestTrue(TEXT("keeps items from being used on a target"), Window.Domain->HoldsTargetedUse());
	// #10227: a bag could not be applied, nor a kit used, until relog.
	FAcUiModelTestAccess::TimeOutCrafting(*Window.Domain);
	TestTrue(TEXT("one left unanswered still waits for its result, and frees the other items"),
		Window.Domain->IsOperationPending() && !Window.Domain->HoldsTargetedUse());
	FAcUiModelTestAccess::SettleCrafting(*Window.Domain, TEXT("Salvaged the item: 7 Steel."));
	TestTrue(TEXT("settled: over, its summary in the footer"), !Window.Domain->IsOperationPending() &&
		Window.Footer() == TEXT("Salvaged the item: 7 Steel."));
	return true;
}

// #7127: in the Original View's salvage page a double-click takes the item back off the list, as stock's does.
// Target mode keeps the double-click (its pick).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSalvageDoubleClickTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanel.SalvageDoubleClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSalvageDoubleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	class FListWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override {}
		void SetState(uint32 ElementId, uint32 State) override {}
		void SetVisible(uint32 ElementId, bool bVisible) override {}
		const FSlateBrush& GetBrush() override { return Brush; }

	private:
		FSlateBrush Brush;
	};
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	FListWindow List;
	FAcRetailSalvagePage Page;
	Page.Sync(List, *Window.Domain, 0);
	if (!TestEqual(TEXT("the staged dagger is the list's first slot"), Page.FindSlotIid(AcSalvageRetail::ItemList, 0), DaggerIid))
	{
		return false;
	}
	Page.HandleSlotDoubleClicked(AcSalvageRetail::ItemList, 1, *Window.Domain, nullptr);
	TestEqual(TEXT("a double-click past the list's end takes nothing back"), Window.Staged().Num(), 1);
	UAcTargetedUseDomain* TargetedUse = NewObject<UAcTargetedUseDomain>();
	TargetedUse->ConnectForTesting(*Window.InventoryDomain);
	ON_SCOPE_EXIT { TargetedUse->Cancel(); };
	if (!TestTrue(TEXT("Examine's target mode arms"), TargetedUse->BeginPick(EAcTargetMode::Examine)))
	{
		return false;
	}
	Page.HandleSlotDoubleClicked(AcSalvageRetail::ItemList, 0, *Window.Domain, TargetedUse);
	TestEqual(TEXT("target mode keeps the double-click"), Window.Staged().Num(), 1);
	TargetedUse->Cancel();
	Page.HandleSlotDoubleClicked(AcSalvageRetail::ItemList, 0, *Window.Domain, TargetedUse);
	TestTrue(TEXT("a double-click takes the item back off the list"), Window.Staged().IsEmpty());
	return true;
}

// #7752: Salvage's staged item slots and pooled empty slots follow Inventory's shared icon size live.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingIconSizeFollowsInventoryTest,
	"Mattekar.UI.Crafting.IconSizeFollowsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingIconSizeFollowsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.OpenSession();
	FString Note;
	Window.Domain->SetItemStaged(DaggerIid, true, Note);
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	const auto ExpectSize = [this, &Window](int32 Expected, const TCHAR* Label)
	{
		const TArray<UAcInventoryItemWidget*> Staged = FAcCraftingWidgetTestAccess::Staged(*Window.Window);
		TestTrue(FString::Printf(TEXT("%s: staged slot is %d px"), Label, Expected),
			Staged.Num() == 1 && Staged[0] != nullptr && Staged[0]->GetTile() != nullptr &&
			Staged[0]->GetTile()->GetTileSize() == Expected);
		const UAcUiItemSlot* Empty = FAcCraftingWidgetTestAccess::EmptySlot(*Window.Window, 0);
		TestTrue(FString::Printf(TEXT("%s: pooled empty slot is %d px"), Label, Expected),
			Empty != nullptr && Empty->GetTileSize() == Expected);
	};
	ExpectSize(48, TEXT("Medium"));
	Window.InventoryDomain->SetItemIconSize(64);
	ExpectSize(64, TEXT("Large"));
	Window.InventoryDomain->SetItemIconSize(32);
	ExpectSize(32, TEXT("Small"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
