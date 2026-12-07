#pragma once

// The salvage window's test fixture, shared by the Crafting window tests and its settle test (#2475): the window's
// test access (a friend of UAcCraftingWidget), the test pack and the window open on a test window manager.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCraftingDomain.h"
#include "AcCraftingWidget.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcSettingsModel.h"
#include "AcStagedItemDragOperation.h"
#include "AcUiEscape.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"

/** What the Crafting tests read that the window keeps to itself. */
struct FAcCraftingWidgetTestAccess
{
	static EAcUiItemSlotDrop Verdict(const UAcCraftingWidget& Window, const UDragDropOperation* Operation)
	{
		return Window.DropVerdictFor(Operation);
	}
	static int32 EmptySlots(const UAcCraftingWidget& Window) { return Window.ActiveEmptySlots; }
	static UAcUiItemSlot* EmptySlot(const UAcCraftingWidget& Window, int32 Index)
	{
		return Index < Window.ActiveEmptySlots && Window.EmptySlotPool.IsValidIndex(Index) ? Window.EmptySlotPool[Index].Get() : nullptr;
	}
	static TArray<UAcInventoryItemWidget*> Staged(const UAcCraftingWidget& Window)
	{
		TArray<UAcInventoryItemWidget*> Widgets;
		for (UAcInventoryItemWidget* Widget : Window.StagedWidgets)
		{
			Widgets.Add(Widget);
		}
		return Widgets;
	}
	/** A drop on an empty slot, as the slot hands it to the window. */
	static bool DropOnEmptySlot(UAcCraftingWidget& Window, int32 Index, UDragDropOperation* Operation)
	{
		UAcUiItemSlot* Slot = EmptySlot(Window, Index);
		return Slot != nullptr && Window.HandleEmptySlotDrop(*Slot, Operation, FVector2D::ZeroVector);
	}
	static void DragOverAt(UAcCraftingWidget& Window, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		Window.NativeOnDragOver(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(ScreenPosition), Operation);
	}
	/** #2009: a drag detected on staged tile Index, as the tile's drag provider starts it (null: none). */
	static UAcStagedItemDragOperation* DragStaged(UAcCraftingWidget& Window, int32 Index)
	{
		UAcUiItemSlot* Tile = Window.StagedWidgets.IsValidIndex(Index) && Window.StagedWidgets[Index] != nullptr
			? Window.StagedWidgets[Index]->GetTile() : nullptr;
		return Tile != nullptr ? Cast<UAcStagedItemDragOperation>(Window.HandleStagedDrag(*Tile, FPointerEvent())) : nullptr;
	}
	/** A drop on the window's ground, as Slate delivers one no slot took. */
	static bool DropOnWindow(UAcCraftingWidget& Window, UDragDropOperation* Operation)
	{
		return Window.NativeOnDrop(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	static UAcUiConfirmation* Prompt(const UAcCraftingWidget& Window) { return Window.Prompt; }
	static UAcUiContextMenu* SettingsMenu(const UAcCraftingWidget& Window) { return Window.SettingsMenu; }
	/** The options menu's checks: Salvage Multiple, dim other materials, dim what can't be salvaged. */
	static UAcUiCheckBox* Option(const UAcCraftingWidget& Window, int32 Index)
	{
		return Index == 0 ? Window.SalvageMultipleCheck.Get() : Index == 1 ? Window.DimOtherCheck.Get()
			: Window.DimUnsalvageableCheck.Get();
	}
};

// ADR 0046 P3-23: the Ust's salvage window on the kit. It is presented on a game viewport overlay the test
// owns, over an Inventory domain with no bridge; the Crafting domain stages from that Inventory's model and
// its window hooks are the real ones.
namespace AcCraftingWidgetTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int32 Steel = 64;
	constexpr int32 Iron = 20;
	constexpr int64 DaggerIid = 0x80002001;
	constexpr int64 SwordIid = 0x80002002;
	constexpr int64 WornIid = 0x80002004;
	constexpr int64 FullBagIid = 0x80002005;
	constexpr int64 BagIid = 0x80002006;
	constexpr int64 IronIid = 0x80002007;
	constexpr int64 PlainIid = 0x80002008;
	/** The session's tool (FAcUiModelTestAccess::SetCraftingSession). */
	constexpr int64 UstIid = 0x80000001;

	inline FAcUiInventoryItem MakeSalvageable(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Material = Steel)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PackIid, Ordinal);
		Item.Material = Material;
		Item.MetadataFlags = AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
		return Item;
	}

	inline FAcUiInventoryItem MakeBag(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Units)
	{
		FAcUiInventoryItem Bag = MakeSalvageable(Iid, Name, Ordinal);
		Bag.MetadataFlags |= AC_INVENTORY_META_STRUCTURE;
		Bag.ItemType = 0x40000000ll; // TYPE_TINKERING_MATERIAL: a salvage bag
		Bag.Structure = Units;
		Bag.MaxStructure = 100;
		return Bag;
	}

	inline TArray<FAcUiInventoryItem> MakePackItems()
	{
		FAcUiInventoryItem Worn = MakeSalvageable(WornIid, TEXT("Worn Mace"), 3);
		Worn.bWielded = true;
		FAcUiInventoryItem Plain = MakeItem(PlainIid, TEXT("Scroll"), PackIid, 7);
		Plain.MetadataFlags = AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
		return {MakePack(PackIid, TEXT("Pack"), 0), MakeSalvageable(DaggerIid, TEXT("Dagger"), 0),
			MakeSalvageable(SwordIid, TEXT("Sword"), 1), Worn, MakeBag(FullBagIid, TEXT("Full Bag"), 4, 100),
			MakeBag(BagIid, TEXT("Bag"), 5, 99), MakeSalvageable(IronIid, TEXT("Iron Shield"), 6, Iron), Plain,
			MakeItem(UstIid, TEXT("Ust"), PackIid, 8)};
	}

	/** The Inventory (closed) and the salvage window on one window manager, the Crafting domain's hooks registered. */
	struct FCraftingWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* InventoryDomain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		UAcCraftingDomain* Domain = nullptr;
		UAcCraftingWidget* Window = nullptr;
		/** The player's gameplay options as the window reads them; its requests go to Requests. */
		UAcSettingsModel* Settings = nullptr;
		TArray<TPair<FName, bool>> Requests;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = OpenInventory(Test, Viewport, InventoryDomain, WindowManager);
			Window = CreateWidget<UAcCraftingWidget>(Viewport.World, UAcCraftingWidget::StaticClass());
			if (Inventory == nullptr || !Test.TestNotNull(TEXT("the salvage window is created"), Window))
			{
				return false;
			}
			Inventory->SetInventoryOpen(false);
			Publish(*InventoryDomain->GetModel(), MakePackItems());
			Settings = NewObject<UAcSettingsModel>(GetTransientPackage());
			FAcInventoryDomainTestAccess::ConnectSettings(*InventoryDomain, Settings, [this](FName Id, bool bValue)
			{
				Requests.Add(TPair<FName, bool>(Id, bValue));
				return true;
			});
			Domain = FAcUiModelTestAccess::MakeCraftingDomain();
			FAcUiModelTestAccess::SetCraftingInventory(*Domain, *InventoryDomain);
			Domain->RegisterWindowHooks(*WindowManager);
			Window->SetCraftingDomain(Domain);
			WindowManager->Present(Window);
			return Test.TestFalse(TEXT("the window starts closed"), Window->IsEffectivelyShown());
		}

		~FCraftingWindow()
		{
			if (WindowManager != nullptr && Window != nullptr)
			{
				WindowManager->ReleaseKeyboard(Window);
			}
			if (Window != nullptr)
			{
				Window->RemoveFromParent();
			}
			if (InventoryDomain != nullptr)
			{
				FAcInventoryDomainTestAccess::ConnectSettings(*InventoryDomain, nullptr, nullptr);
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}

		/** An open salvage session (the Ust used), as the bridge publishes one. */
		void OpenSession() const { FAcUiModelTestAccess::SetCraftingSession(*Domain->GetModel()); }

		TArray<int64> Staged() const { return Domain->GetModel()->GetStagedIids(); }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(Window->WidgetTree->FindWidget(FName(Name)));
		}

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatus().ToString() : FString();
		}

		void Click(const TCHAR* Name) const
		{
			if (UButton* Button = Find<UButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		void ClickClose() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			if (Frame != nullptr && Frame->GetCloseButton() != nullptr)
			{
				Frame->GetCloseButton()->OnClicked.Broadcast();
			}
		}

		/** Salvage Multiple as the player's options hold it (a coherent snapshot). */
		void SetSalvageMultiple(bool bOn) const
		{
			constexpr uint64 Bit = uint64{1} << AC_PLAYER_OPTION_SALVAGE_MULTIPLE;
			static uint64 Generation = 1;
			Settings->SetGameplaySnapshot(1u, 1u, PlayerIid, ++Generation, Bit, bOn ? Bit : 0u, 0u);
		}

		/** A pack dragged from the Inventory's column (PlayerIid: the main pack). */
		UAcInventoryPackDragOperation* PackDrag(int64 DraggedPackIid) const
		{
			UAcInventoryPackDragOperation* Operation = NewObject<UAcInventoryPackDragOperation>(Window);
			Operation->PackIid = DraggedPackIid;
			return Operation;
		}

		UAcInventoryDragOperation* Drag(TArray<int64> Iids) const
		{
			UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(Window);
			Operation->PrimaryIid = Iids[0];
			Operation->SourceIids = MoveTemp(Iids);
			return Operation;
		}

		void Paint()
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}

		/** One Escape through the window steps, as HandleEscape walks them: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
				{
					return AcUiEscape::DescribeStep(Step);
				}
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}
	};
}

// Review S1/S2 (30 September): a salvage's result, and whether it reached the pack. The bags' units are the game's
// structure; the window waits (five seconds) for the salvage to show in the pack before it reports.
namespace AcCraftingWidgetTests
{
	constexpr int32 Ceramic = 1;
	constexpr int64 NewBagIid = 0x80002010;
	constexpr int64 SecondNewBagIid = 0x80002011;
	constexpr int64 EmptyCeramicBagIid = 0x80002012;

	inline AcCraftingResultRow SalvageRow(uint32 Units, uint32 Material = Steel)
	{
		AcCraftingResultRow Row{};
		Row.material = Material;
		Row.units = Units;
		Row.workmanship = 0.0;
		return Row;
	}

	/** The test pack, plus Extra (salvage bags come in). */
	inline void PublishPack(const FCraftingWindow& Window, const TArray<FAcUiInventoryItem>& Extra = {})
	{
		TArray<FAcUiInventoryItem> Items = MakePackItems();
		Items.Append(Extra);
		Publish(*Window.InventoryDomain->GetModel(), MoveTemp(Items));
	}

	/**
	 * An empty bag named without a "(N)" suffix, as the live +Dw pack held two ("Ceramic Salvaged", structure 0):
	 * its units are known only from its structure.
	 */
	inline FAcUiInventoryItem EmptyCeramicBag()
	{
		FAcUiInventoryItem Bag = MakeBag(EmptyCeramicBagIid, TEXT("Ceramic Salvaged"), 9, 0);
		Bag.Material = Ceramic;
		Bag.MetadataFlags |= AC_INVENTORY_META_NAME;
		return Bag;
	}

	inline FString History(const FCraftingWindow& Window)
	{
		const UTextBlock* Text = Window.Find<UTextBlock>(TEXT("CraftingHistory"));
		const UWidget* Frame = Window.Find<UWidget>(TEXT("CraftingHistoryFrame"));
		return Text != nullptr && Frame != nullptr && Frame->GetVisibility() != ESlateVisibility::Collapsed
			? Text->GetText().ToString() : FString();
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
