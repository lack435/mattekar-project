#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerWidget.h"

#include "AcBridgeInputWriter.h"
#include "AcInventoryDomain.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidget.h"
#include "AcTooltipWidget.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/WrapBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// The loot window's test fixture (ADR 0046 P3-15), shared by its test files: the window is presented on
// a game viewport overlay the test owns with a domain that has no bridge; the test fills its model as
// snapshots would, and its requests go to a list instead of the mailbox.

struct FAcExternalContainerWidgetTestAccess
{
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& Slots(const UAcExternalContainerWidget& Container)
	{
		return Container.ItemWidgets;
	}
	static float FullnessRatio(const UAcExternalContainerWidget& Container) { return Container.FullnessRatio; }
	static UAcUiContextMenu* ItemMenu(const UAcExternalContainerWidget& Container) { return Container.ItemMenu; }
	/** A drop on the window's ground (into the container shown). */
	static bool Drop(UAcExternalContainerWidget& Container, UDragDropOperation* Operation)
	{
		return Container.HandleOwnedDrop(Operation, Container.GetShownContainerIid());
	}
	/** A drop on a pack cell (into that pack). */
	static bool DropOnPack(UAcExternalContainerWidget& Container, UDragDropOperation* Operation, int64 PackIid)
	{
		return Container.HandleOwnedDrop(Operation, PackIid);
	}
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& Packs(const UAcExternalContainerWidget& Container)
	{
		return Container.PackWidgets;
	}
	static UAcUiItemSlot* RootTile(const UAcExternalContainerWidget& Container)
	{
		return Container.RootItemWidget != nullptr ? Container.RootItemWidget->GetTile() : nullptr;
	}
	/** A drag started on the container's own icon, as the pointer starts one (null: it does not drag). */
	static UDragDropOperation* RootDrag(UAcExternalContainerWidget& Container)
	{
		UAcUiItemSlot* Tile = RootTile(Container);
		return Tile != nullptr ? Container.HandleRootDrag(*Tile, FPointerEvent()) : nullptr;
	}
	/** A drag over the window at a screen point, as Slate delivers it (over a slot too). */
	static bool DragOverAt(UAcExternalContainerWidget& Container, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		return Container.NativeOnDragOver(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(ScreenPosition), Operation);
	}
	/** Every loot item slot made so far, shown or waiting (#2426). */
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& ItemPool(const UAcExternalContainerWidget& Container)
	{
		return Container.ItemPool;
	}
	static int32 EmptySlotCount(const UAcExternalContainerWidget& Container) { return Container.ActiveEmptyCells; }
	static UAcUiItemSlot* EmptySlot(const UAcExternalContainerWidget& Container, int32 Index)
	{
		return Index < Container.ActiveEmptyCells && Container.EmptyCellPool.IsValidIndex(Index)
			? Container.EmptyCellPool[Index].Get() : nullptr;
	}
};

namespace AcExternalContainerWidgetTests
{
	constexpr uint32 PlayerIid = 0x50000001u;
	constexpr int64 RootIid = 0x80001000;
	constexpr int32 Session = 7;
	constexpr int64 CoinIid = 0x80000100;

	inline FAcUiInventoryItem MakeItem(int64 Iid, const TCHAR* Name, int64 ParentIid, int32 Ordinal, bool bPack = false)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.Name = Name;
		Item.ParentIid = ParentIid;
		Item.Ordinal = Ordinal;
		Item.StackSize = 1;
		Item.MaxStackSize = 1;
		Item.bContainerSlot = bPack;
		return Item;
	}

	/** The player's inventory at Generation (complete unless said otherwise). */
	inline void PublishInventory(UAcUiInventoryModel& Model, int64 Generation, TArray<FAcUiInventoryItem> Items,
		bool bComplete = true)
	{
		const int32 Count = Items.Num();
		Model.ReplaceSnapshot(true, bComplete, 0, 1, 1, PlayerIid, Generation, 500, 10000, 0,
			90, 5, 102, 7, Count, 0, Count, MoveTemp(Items));
	}

	struct FContainerShape
	{
		bool bHouseHook = false;
		bool bComplete = true;
		int64 ItemCapacity = 120;
		int64 ContainerCapacity = 0;
		int32 SessionGeneration = Session;
	};

	/** The open container at Generation, as the bridge publishes it. */
	inline void PublishContainer(UAcUiInventoryModel& Model, int64 Generation, TArray<FAcUiInventoryItem> Items,
		const FContainerShape& Shape = FContainerShape())
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = Shape.bComplete;
		Container.bHouseHook = Shape.bHouseHook;
		Container.Generation = Generation;
		Container.RootIid = RootIid;
		Container.SessionGeneration = Shape.SessionGeneration;
		Container.ItemCapacity = Shape.ItemCapacity;
		Container.ContainerCapacity = Shape.ContainerCapacity;
		Container.Name = Shape.bHouseHook ? TEXT("Wall Hook") : TEXT("Chest");
		Model.ReplaceExternalSnapshot(Container, MoveTemp(Items));
	}

	/** The game closed the container. */
	inline void PublishClosed(UAcUiInventoryModel& Model, int64 Generation)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.Generation = Generation;
		Container.SessionGeneration = Session;
		Model.ReplaceExternalSnapshot(Container, {});
	}

	inline FAcUiInventoryOperationResult Answer(const FAcInventoryOperationRequest& Request, int32 State,
		int64 InventoryGeneration = 0, int64 ExternalGeneration = 0)
	{
		FAcUiInventoryOperationResult Result;
		Result.RequestId = static_cast<int64>(Request.RequestId);
		Result.Action = static_cast<int32>(Request.Action);
		Result.State = State;
		Result.ObservedInventoryGeneration = InventoryGeneration;
		Result.ObservedExternalGeneration = ExternalGeneration;
		return Result;
	}

	/** The Inventory (open when bInventoryOpen) and, above it, the loot window, on one domain. */
	struct FLootWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
		UAcInventoryWidget* Inventory = nullptr;
		UAcExternalContainerWidget* Container = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;

		bool Open(FAutomationTestBase& Test, bool bInventoryOpen = false)
		{
			Inventory = CreateWidget<UAcInventoryWidget>(Viewport.World, UAcInventoryWidget::StaticClass());
			Container = CreateWidget<UAcExternalContainerWidget>(Viewport.World, UAcExternalContainerWidget::StaticClass());
			if (!Test.TestTrue(TEXT("the windows are created"), Inventory != nullptr && Container != nullptr))
			{
				return false;
			}
			Domain->ConnectForTesting(*WindowManager, *Inventory);
			FAcInventoryDomainTestAccess::Connect(*Domain, *Container, Sent);
			Inventory->SetInventoryDomain(Domain);
			Container->SetInventoryDomain(Domain);
			WindowManager->Present(Inventory);
			Inventory->SetInventoryOpen(bInventoryOpen);
			WindowManager->Present(Container);
			return true;
		}

		~FLootWindow()
		{
			FAcInventoryDomainTestAccess::Disconnect(*Domain);
			if (Container != nullptr)
			{
				Container->RemoveFromParent();
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}

		UAcUiInventoryModel& Model() const { return *Domain->GetModel(); }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(Container->WidgetTree->FindWidget(FName(Name)));
		}

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Container->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatus().ToString() : FString();
		}

		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				UObject* Consumer = nullptr;
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager->RunEscapeWindowStep(Step, Consumer))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}
	};

	/** An owned drag of Iids (the first is the one under the pointer). */
	inline UAcInventoryDragOperation* OwnedDrag(UObject& Outer, TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(&Outer);
		Drag->PrimaryIid = Iids.IsEmpty() ? 0 : Iids[0];
		Drag->SourceIids = MoveTemp(Iids);
		return Drag;
	}

	/** The labels of the Inventory item menu's entries for Iid. */
	inline TArray<FString> MenuLabels(const UAcInventoryWidget& Inventory, int64 Iid)
	{
		TArray<FString> Labels;
		for (const FAcUiMenuItem& Entry : Inventory.BuildItemMenuEntries(Iid))
		{
			Labels.Add(Entry.Label.ToString());
		}
		return Labels;
	}

	/** A pack directly in the chest with room for Room items. */
	inline FAcUiInventoryItem MakePack(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Room)
	{
		FAcUiInventoryItem Pack = MakeItem(Iid, Name, RootIid, Ordinal, true);
		Pack.ItemCapacity = Room;
		return Pack;
	}

	/** Click a kit slot, as the pointer does. */
	inline void Click(UAcUiItemSlot& Tile)
	{
		Tile.OnSlotClicked().Broadcast(Tile, Tile.GetPayload());
	}

	inline TArray<FAcUiInventoryItem> ThreeCoins()
	{
		return {MakeItem(CoinIid, TEXT("Gold Coin"), RootIid, 0), MakeItem(CoinIid + 1, TEXT("Silver Coin"), RootIid, 1),
			MakeItem(CoinIid + 2, TEXT("Copper Coin"), RootIid, 2)};
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
