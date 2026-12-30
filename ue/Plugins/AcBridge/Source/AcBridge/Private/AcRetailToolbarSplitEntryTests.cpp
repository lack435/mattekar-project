#include "AcRetailToolbarDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcInventoryDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailWindowSurface.h"
#include "AcToolbarRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "AcUiSlateTestHost.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// #5403: typing a split into the hosted toolbar's entry box (re/wire/ui-toolbar.md, "The split box"), and the Inventory
// button's drop carrying the split.

// The toolbar's field as a window: the entry box and the slider where retail's layout puts them, and what the domain
// last showed in them.
class FAcSplitBoxWindow final : public IAcOriginalViewRetailWindow
{
public:
	bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override
	{
		if (ElementId == AcToolbarRetail::StackEntry)
		{
			OutRect = FIntRect(100, 70, 150, 84);
			return true;
		}
		if (ElementId == AcToolbarRetail::StackSlider)
		{
			OutRect = FIntRect(150, 70, 240, 84);
			return true;
		}
		return false;
	}
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
	void SetSliderPosition(uint32 ElementId, float Position) override { Sliders.Add(ElementId, Position); }
	void SetTextCaret(uint32 ElementId, TOptional<int32> CaretIndex) override { Carets.Add(ElementId, CaretIndex); }
	const FSlateBrush& GetBrush() override { return Brush; }

	FString Box() const { return Texts.FindRef(AcToolbarRetail::StackEntry); }
	TOptional<float> Slider() const
	{
		const float* Position = Sliders.Find(AcToolbarRetail::StackSlider);
		return Position ? TOptional<float>(*Position) : TOptional<float>();
	}

	TMap<uint32, FString> Texts;
	TMap<uint32, float> Sliders;
	TMap<uint32, TOptional<int32>> Carets;

private:
	FSlateBrush Brush;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailToolbarSplitEntryTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarSplitEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailToolbarSplitEntryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcToolbarRetail;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailToolbarDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailToolbarDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	if (!TestNotNull(TEXT("a game world has the toolbar"), Domain) || !TestNotNull(TEXT("and the inventory"), Inventory))
	{
		return false;
	}
	UAcRetailWindowSurface* Surface = Domain->EnsureSurface(*World);
	if (!TestNotNull(TEXT("the toolbar's surface is made"), Surface))
	{
		return false;
	}
	const TSharedRef<FAcSplitBoxWindow> Window = MakeShared<FAcSplitBoxWindow>();
	ON_SCOPE_EXIT
	{
		Domain->Release();
		Surface->ReleaseSlateResources(true);
	};
	FAcUiSlateTestHost Host(Surface->TakeWidget());

	// 20 arrows selected: the split starts at the whole stack.
	constexpr int64 Arrows = 0x80000201;
	constexpr int32 Stack = 20;
	Domain->Window = Window;
	Domain->ShownSelection = Arrows;
	Domain->ResetSplit(Stack);
	const FIntPoint OnBox(120, 76);
	const FIntPoint Elsewhere(20, 20);
	const auto Split = [Inventory] { return Inventory->GetDragQuantity(Arrows, Stack); };
	FSlateApplication& Slate = FSlateApplication::Get();
	const auto KeyDownHandled = [&Slate](const FKey& Key)
	{
		const uint32 User = Slate.GetUserIndexForKeyboard();
		const bool bHandled = Slate.ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), User, false, 0, 0));
		Slate.ProcessKeyUpEvent(FKeyEvent(Key, FModifierKeysState(), User, false, 0, 0));
		return bHandled;
	};

	// A press on the box gives it the keyboard; its text is selected, so the first digit replaces it.
	if (!TestTrue(TEXT("A press on the box takes it"), Domain->HandleEditPress(OnBox)) ||
		!TestTrue(TEXT("and the box has the keyboard"), Surface->HasKeyboardFocus()))
	{
		return false;
	}
	TestEqual(TEXT("Focus selects the split's own text"), Domain->SplitEditText, FString(TEXT("20")));
	TestTrue(TEXT("A movement key stays with the box (it never reaches the game)"), KeyDownHandled(EKeys::W));
	TestTrue(TEXT("and so does a shortcut digit's key"), KeyDownHandled(EKeys::Five));
	FAcUiSlateTestHost::Type(TEXT("a7x"));
	TestEqual(TEXT("A digit replaces the selected text and nothing else types"), Domain->SplitEditText, FString(TEXT("7")));
	FAcUiSlateTestHost::PressKey(EKeys::Tab);
	TestEqual(TEXT("Other keys are ignored"), Domain->SplitEditText, FString(TEXT("7")));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("Enter sets the typed split"), Split(), 7);
	TestTrue(TEXT("and moves the slider to split / stack"),
		Window->Slider().IsSet() && FMath::IsNearlyEqual(*Window->Slider(), 7.0f / 20.0f));
	TestEqual(TEXT("The box shows the split"), Window->Box(), FString(TEXT("7")));
	TestFalse(TEXT("Enter drops the box's focus"), Domain->bEditingSplit);
	TestFalse(TEXT("its caret goes"), Window->Carets.FindRef(Retail::StackEntry).IsSet());
	TestFalse(TEXT("After the edit the toolbar keeps no key"),
		Domain->EditSplitKey(FKeyEvent(EKeys::W, FModifierKeysState(), 0, false, 0, 0)));

	// Above the stack clamps to the stack; the box is rewritten.
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("250"));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("A value above the stack is the stack"), Split(), Stack);
	TestEqual(TEXT("and the box says so"), Window->Box(), FString(TEXT("20")));
	TestTrue(TEXT("with the slider at the right"), Window->Slider().IsSet() && FMath::IsNearlyEqual(*Window->Slider(), 1.0f));

	// Empty and 0 are 1.
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::PressKey(EKeys::BackSpace);
	TestTrue(TEXT("Backspace deletes the selected text"), Domain->SplitEditText.IsEmpty());
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("An empty box is 1"), Split(), 1);
	TestEqual(TEXT("and shows 1"), Window->Box(), FString(TEXT("1")));
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("15"));
	FAcUiSlateTestHost::PressKey(EKeys::BackSpace);
	TestEqual(TEXT("Backspace deletes the last digit typed"), Domain->SplitEditText, FString(TEXT("1")));
	FAcUiSlateTestHost::Type(TEXT("6"));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("Typing goes on after it"), Split(), 16);
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("0"));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("0 is 1"), Split(), 1);

	// Escape restores the split and changes nothing, through Slate and through the shell's Escape alike.
	TestTrue(TEXT("the keyboard action opens an edit without clicking the field"), Domain->BeginSplitEdit());
	TestTrue(TEXT("the keyboard action gives focus to the box"), Surface->HasKeyboardFocus());
	TestTrue(TEXT("the keyboard action selects the existing quantity"), Domain->bReplaceSplitText);
	FAcUiSlateTestHost::Type(TEXT("9"));
	const TOptional<float> SliderBefore = Window->Slider();
	FAcUiSlateTestHost::PressKey(EKeys::Escape);
	TestEqual(TEXT("Escape keeps the split"), Split(), 1);
	TestEqual(TEXT("and restores its text"), Window->Box(), FString(TEXT("1")));
	TestFalse(TEXT("and drops focus"), Domain->bEditingSplit);
	TestTrue(TEXT("and leaves the slider"), Window->Slider() == SliderBefore);
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("9"));
	TestTrue(TEXT("The shell's Escape goes to the box first"), Surface->DismissForEscape());
	TestEqual(TEXT("and keeps the split"), Split(), 1);
	TestFalse(TEXT("With no box editing the shell's Escape goes on"), Surface->DismissForEscape());

	// A press anywhere else, or the box losing focus, reads it.
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("12"));
	TestFalse(TEXT("A press elsewhere is not the box's"), Domain->HandleEditPress(Elsewhere));
	TestEqual(TEXT("and sets the typed split"), Split(), 12);
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("3"));
	Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestEqual(TEXT("Losing focus sets the typed split"), Split(), 3);
	TestFalse(TEXT("and ends the edit"), Domain->bEditingSplit);

	// A selection change drops the edit: what was typed never applies.
	Domain->HandleEditPress(OnBox);
	FAcUiSlateTestHost::Type(TEXT("4"));
	Domain->ShownSelection = 0x80000202;
	Domain->ResetSplit(0);
	TestFalse(TEXT("A new selection drops the edit"), Domain->bEditingSplit);
	TestEqual(TEXT("and the typed 4 never applies"), Inventory->GetDragQuantity(Arrows, Stack), Stack);
	TestFalse(TEXT("With no stack a press on the box does nothing"), Domain->HandleEditPress(OnBox));
	TestFalse(TEXT("With no stack the keyboard action does not focus the box"), Domain->BeginSplitEdit());
	TestFalse(TEXT("and starts no edit"), Domain->bEditingSplit);

	constexpr int64 DraughtId = 0x80000203;
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x70000001;
	FAcUiVendorItem Draught;
	Draught.Iid = DraughtId;
	Draught.ItemType = 0x80;
	Draught.Flags = AC_VENDOR_ITEM_STOCK;
	Draught.Quantity = 100;
	Inventory->GetModel()->ReplaceVendorSnapshot(Vendor, {Draught});
	Domain->ShownSelection = DraughtId;
	Domain->ResetSplit(100);
	TestTrue(TEXT("a vendor stack can be split"), Domain->BeginSplitEdit());
	TestEqual(TEXT("the selected vendor draught shows one"), Domain->SplitEditText, FString(TEXT("1")));
	FAcUiSlateTestHost::Type(TEXT("5"));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("editing the vendor split replaces its default"), Inventory->GetRetailVendorPurchaseQuantity(Draught, 100), 5);
	Domain->ShownSelection = Arrows;
	Domain->ResetSplit(Stack);
	TestEqual(TEXT("a carried stack retains the whole-stack default"), Split(), Stack);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailToolbarInventoryDropTest,
	"Mattekar.UI.RetailToolbar.InventoryButtonDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailToolbarInventoryDropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 Arrows = 0x80000201;
	constexpr int64 Gem = 0x80000202;
	constexpr int64 HeldArrows = 0x80000203;
	constexpr int64 ChestIid = 0x80000300;
	constexpr int64 ChestArrows = 0x80000301;
	UAcUiInventoryModel& Model = Window.Model();
	UAcInventoryDomain& Inventory = *Window.Domain;
	const auto PublishOwned = [&Model]
	{
		Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(Gem, TEXT("Gem"), PlayerIid, 0),
			MakeItem(Arrows, TEXT("Arrow"), PackIid, 0, 20)});
	};
	const auto Answered = [&Window, &Inventory]
	{
		FAcInventoryDomainTestAccess::Deliver(Inventory, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	};

	// The selected stack's split goes to the main pack's end; the stack stays where it is.
	PublishOwned();
	Inventory.SetStackSplit(Arrows, 5);
	if (!TestTrue(TEXT("A split stack dropped on the Inventory button goes"),
			UAcRetailToolbarDomain::PlaceInBackpack(Inventory, static_cast<uint32>(Arrows))) ||
		!TestEqual(TEXT("as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Split = Window.Sent[0];
	TestTrue(TEXT("a SPLIT of 5 into the main pack, at its end"), Split.Action == AC_INVENTORY_ACTION_SPLIT &&
		Split.SourceIid == static_cast<uint32>(Arrows) && Split.Quantity == 5u && Split.DestinationIid == PlayerIid &&
		Split.OrdinalOrWieldLocation == static_cast<uint32>(Model.GetItemSlotCount(PlayerIid)));
	Answered();

	// #10294: with arrows in the main pack, the split joins them.
	FAcUiInventoryItem Held = MakeItem(HeldArrows, TEXT("Arrow"), PlayerIid, 1, 50);
	FAcUiInventoryItem Carried = MakeItem(Arrows, TEXT("Arrow"), PackIid, 0, 20);
	Held.Wcid = Carried.Wcid = 300;
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(Gem, TEXT("Gem"), PlayerIid, 0), Held, Carried});
	TestTrue(TEXT("A split joins the main pack's stack of its kind"), UAcRetailToolbarDomain::PlaceInBackpack(Inventory,
		static_cast<uint32>(Arrows)) && Window.Sent.Last().Action == AC_INVENTORY_ACTION_MERGE &&
		Window.Sent.Last().TargetIid == static_cast<uint32>(HeldArrows) && Window.Sent.Last().Quantity == 5u);
	Answered();
	const auto SplitsOff = [&Window, &Inventory]()
	{
		const int32 Before = Window.Sent.Num();
		return UAcRetailToolbarDomain::PlaceInBackpack(Inventory, static_cast<uint32>(Arrows)) && Window.Sent.Num() == Before + 1 &&
			Window.Sent.Last().Action == AC_INVENTORY_ACTION_SPLIT && Window.Sent.Last().Quantity == 5u;
	};
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(Gem, TEXT("Gem"), PlayerIid, 0), Held, Carried});
	TestTrue(TEXT("The stack is protected"), Model.SetProtected(Arrows, true));
	TestTrue(TEXT("A protected stack's split joins none"), SplitsOff());
	Answered();
	Model.SetProtected(Arrows, false);
	FAcUiInventoryItem InMain = Carried;
	InMain.ParentIid = PlayerIid;
	InMain.Ordinal = 2;
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(Gem, TEXT("Gem"), PlayerIid, 0), Held, InMain});
	TestTrue(TEXT("A split within the main pack stays a stack of its own"), SplitsOff());
	Answered();

	// Without a split (or a split of the whole stack) the stack is stowed whole.
	PublishOwned();
	Inventory.SetStackSplit(Arrows, 20);
	TestTrue(TEXT("A split of the whole stack stows it"), UAcRetailToolbarDomain::PlaceInBackpack(Inventory,
		static_cast<uint32>(Arrows)) && Window.Sent.Last().Action == AC_INVENTORY_ACTION_STOW);
	Answered();
	PublishOwned();
	Inventory.ClearStackSplit();
	TestTrue(TEXT("A stack with no split is stowed whole"), UAcRetailToolbarDomain::PlaceInBackpack(Inventory,
		static_cast<uint32>(Arrows)) && Window.Sent.Last().Action == AC_INVENTORY_ACTION_STOW &&
		Window.Sent.Last().SourceIid == static_cast<uint32>(Arrows));
	Answered();

	// A split stack in the open container: that many are taken into the player's packs.
	PublishOwned();
	FAcUiExternalContainer Chest;
	Chest.bValid = true;
	Chest.bActive = true;
	Chest.bComplete = true;
	Chest.Generation = 3;
	Chest.RootIid = ChestIid;
	Chest.SessionGeneration = 2;
	Chest.ItemCapacity = 20;
	Chest.Name = TEXT("Chest");
	Model.ReplaceExternalSnapshot(Chest, {MakeItem(ChestArrows, TEXT("Arrow"), ChestIid, 0, 30)});
	Inventory.SetStackSplit(ChestArrows, 4);
	TestTrue(TEXT("An open container's split stack takes part of it"), UAcRetailToolbarDomain::PlaceInBackpack(Inventory,
		static_cast<uint32>(ChestArrows)) && Window.Sent.Last().Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD &&
		Window.Sent.Last().SourceIid == static_cast<uint32>(ChestArrows) && Window.Sent.Last().Quantity == 4u);
	Answered();
	PublishOwned();
	Model.ReplaceExternalSnapshot(Chest, {MakeItem(ChestArrows, TEXT("Arrow"), ChestIid, 0, 30)});
	Inventory.ClearStackSplit();
	TestTrue(TEXT("and without a split it is picked up whole into the player"), UAcRetailToolbarDomain::PlaceInBackpack(
		Inventory, static_cast<uint32>(ChestArrows)) && Window.Sent.Last().Action == AC_INVENTORY_ACTION_TAKE_EXACT &&
		Window.Sent.Last().DestinationIid == PlayerIid);
	return true;
}

#endif
