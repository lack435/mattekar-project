#include "AcExternalContainerWidget.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcGamepadWindow.h"
#include "AcShellGamepad.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcWorldObjectDragOperation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiSkinFrame.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "HAL/IConsoleManager.h"
#include "Templates/Function.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarLoot"

namespace
{
	FAutoConsoleCommand GCursorCertCancelDragCmd(
		TEXT("ac.CursorCert.CancelDragDrop"),
		TEXT("Cancel the active production UMG drag for bounded certification cleanup."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UWidgetBlueprintLibrary::CancelDragDrop();
		}));

	// The registry gives the window's size; these stand in only if its row is missing.
	const FVector2D FallbackSize(760.0, 131.0);
	/** The container identity icon's fixed size (the item grid follows UAcInventoryDomain::GetItemIconSize). */
	constexpr int32 RootIconSize = 48;
	/** The slots abut, as the Inventory's do (ADR 0046 P3-20b: retail's item art was drawn to). */
	constexpr float SlotGap = 0.0f;
	/** Room kept for the scroll bar, so the grid never re-wraps when the bar appears. */
	constexpr float ScrollBarAllowance = 14.0f;
	constexpr float FullnessWidth = 4.0f;
	/** As tall as the container's icon art, which fills its slot. */
	constexpr float FullnessHeight = static_cast<float>(RootIconSize);
	/** Fullness bar sits 3 units down from the top of the identity row (3 + 48). */
	constexpr float IdentityMinHeight = FullnessHeight + 3.0f;
	/** #8710: auto-fit grows up to 3 rows of items, then scrolls. */
	constexpr int32 MaxAutoFitRows = 3;

	/** Room a container gives, or zero when it has none to count (none, or unlimited). */
	int64 CountableCapacity(int64 Capacity)
	{
		return Capacity > 0 && Capacity < static_cast<int64>(MAX_uint32) ? Capacity : 0;
	}

	bool IsWindowAction(int32 Action)
	{
		return Action == AC_INVENTORY_ACTION_TAKE_PREFERRED || Action == AC_INVENTORY_ACTION_TAKE_EXACT ||
			Action == AC_INVENTORY_ACTION_STORE_EXACT || Action == AC_INVENTORY_ACTION_PLACE_HOOK_EXACT ||
			Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL;
	}

	/** What the player tried, for a refusal: "Couldn't take that: ...". */
	FText RefusedAction(int32 Action)
	{
		switch (Action)
		{
		case AC_INVENTORY_ACTION_STORE_EXACT: return LOCTEXT("RefusedStore", "store that");
		case AC_INVENTORY_ACTION_PLACE_HOOK_EXACT: return LOCTEXT("RefusedPlace", "place that");
		case AC_INVENTORY_ACTION_CLOSE_EXTERNAL: return LOCTEXT("RefusedClose", "close the container");
		default: return LOCTEXT("RefusedTake", "take that");
		}
	}

	/** Loot All's outcome, said once when it ends. */
	FText LootOutcome(const FAcInventoryLootAllStatus& Loot, EAcUiTone& OutTone)
	{
		OutTone = EAcUiTone::Muted;
		if (Loot.State == EAcInventoryLootAllState::Completed)
		{
			return FText::Format(LOCTEXT("LootDone", "Looted {0}|plural(one=the item,other={0} items)."),
				Loot.CompletedItems);
		}
		switch (Loot.StopReason)
		{
		case EAcInventoryLootAllStop::Player:
		case EAcInventoryLootAllStop::Closing:
			return LOCTEXT("LootStopped", "Stopped looting.");
		case EAcInventoryLootAllStop::Attack:
			return LOCTEXT("LootStoppedAttack", "Looting stopped when you attacked.");
		case EAcInventoryLootAllStop::Damage:
			return LOCTEXT("LootStoppedDamage", "Looting stopped when you were hit.");
		case EAcInventoryLootAllStop::ContainerClosed:
			OutTone = EAcUiTone::Warning;
			return LOCTEXT("LootStoppedClosed", "Looting stopped: the container closed.");
		case EAcInventoryLootAllStop::Refused:
			OutTone = EAcUiTone::Warning;
			return FText::Format(LOCTEXT("LootStoppedRefused", "Looting stopped: {0}"),
				FText::FromString(AcInventoryHelpers::InventoryOperationErrorText(Loot.StopError)));
		default:
			OutTone = EAcUiTone::Warning;
			return LOCTEXT("LootStoppedUnconfirmed", "Looting stopped: the game didn't confirm a take.");
		}
	}
}

UAcExternalContainerWidget::UAcExternalContainerWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("ExternalContainer");
}

void UAcExternalContainerWidget::SetInventoryDomain(UAcInventoryDomain* InDomain)
{
	Domain = InDomain;
}

void UAcExternalContainerWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (ItemScroll != nullptr)
	{
		// #2475 / #8710: reserve scrollbar room from the first paint so switching between fitting and scrolling never shifts width.
		KeepScrollBarRoom(*ItemScroll);
	}
	BoundModel = Domain ? Domain->GetModel() : nullptr;
	if (BoundModel != nullptr)
	{
		BoundModel->OnExternalContainerChanged.AddUniqueDynamic(
			this, &UAcExternalContainerWidget::HandleExternalContainerChanged);
		BoundModel->OnOperationResult.AddUniqueDynamic(
			this, &UAcExternalContainerWidget::HandleOperationResult);
	}
	if (Domain != nullptr)
	{
		Domain->OnItemIconSizeChanged().RemoveAll(this);
		Domain->OnItemIconSizeChanged().AddUObject(this, &UAcExternalContainerWidget::HandleItemIconSizeChanged);
	}
	LastLootState = Domain != nullptr ? static_cast<uint8>(Domain->GetLootAllStatus().State) : 0;
	ApplyItems();
	AcShellGamepad::FollowDevice(*this, [this]() { ApplyItems(); });
	// The fullness bar and the scroll bar are painted through setters the palette registries
	// cannot reach, and the slots carry the palette they were built with.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		ApplyTheme();
		ApplyItems();
	});
}

void UAcExternalContainerWidget::NativeDestruct()
{
	// No menu outlives its window.
	if (ItemMenu != nullptr)
	{
		ItemMenu->Close();
	}
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (BoundModel != nullptr)
	{
		BoundModel->OnExternalContainerChanged.RemoveDynamic(
			this, &UAcExternalContainerWidget::HandleExternalContainerChanged);
		BoundModel->OnOperationResult.RemoveDynamic(
			this, &UAcExternalContainerWidget::HandleOperationResult);
	}
	if (Domain != nullptr)
	{
		Domain->OnItemIconSizeChanged().RemoveAll(this);
	}
	CancelActiveExternalDrag();
	BoundModel = nullptr;
	Domain = nullptr;
	Super::NativeDestruct();
}

bool UAcExternalContainerWidget::NativeSettleMeasure()
{
	// The slots wrap at the scroll box's width and the empty slots follow its height, as this paint lays it out: a
	// resize or icon-size change reflows them (none is rebuilt). #8710: while the player has not manually resized the
	// window, its height fits its occupied slot rows (1..MaxAutoFitRows) with ACUI's 14-unit bottom glow clearance.
	FGeometry FrameGeometry;
	const bool bHasFrame = Frame != nullptr && FindSettleGeometry(*Frame, FrameGeometry);
	FGeometry Scroll;
	const bool bScrollVisible = ItemScroll != nullptr && ItemScroll->IsVisible() &&
		ItemGrid != nullptr && FindSettleGeometry(*ItemScroll, Scroll);
	if (!bScrollVisible)
	{
		FGeometry EmptyGeometry;
		if (bHasFrame && EmptyState != nullptr && EmptyState->IsVisible() && FindSettleGeometry(*EmptyState, EmptyGeometry))
		{
			const float ContentHeight = static_cast<float>(EmptyGeometry.GetLocalSize().Y);
			if (ContentHeight > 1.0f)
			{
				LastMeasuredOverhead = FMath::Max(0.0f, static_cast<float>(FrameGeometry.GetLocalSize().Y) - ContentHeight);
			}
			if (LastMeasuredOverhead > 1.0f)
			{
				const float DesiredBody = FMath::Max(IdentityMinHeight, static_cast<float>(EmptyState->GetDesiredSize().Y));
				return ApplyContentFittedHeight(FMath::CeilToFloat(LastMeasuredOverhead + DesiredBody));
			}
		}
		return false;
	}
	bool bChanged = false;
	const int32 SlotSize = GetSlotIconSize();
	const FVector2D Size(Scroll.GetLocalSize());
	if (Size.X > 0.0)
	{
		const float Wrap = WrapSizeForWidth(static_cast<float>(Size.X), SlotSize);
		if (FMath::Abs(Wrap - ItemGrid->GetWrapSize()) > 0.5f)
		{
			ItemGrid->SetWrapSize(Wrap);
			bChanged = true;
		}
	}
	ItemViewHeight = static_cast<float>(Size.Y);
	if (bHasFrame && Size.Y > 1.0)
	{
		LastMeasuredOverhead = FMath::Max(0.0f, static_cast<float>(FrameGeometry.GetLocalSize().Y) - static_cast<float>(Size.Y));
	}
	if (LastMeasuredOverhead > 1.0f)
	{
		const int32 Columns = ViewColumns();
		const int32 OccupiedRows = FMath::Max(1, FMath::DivideAndRoundUp(ItemWidgets.Num(), Columns));
		const int32 FittedRows = FMath::Clamp(OccupiedRows, 1, MaxAutoFitRows);
		const bool bHasOverflowRows = OccupiedRows > FittedRows ||
			(ItemWidgets.Num() == FittedRows * Columns && FreeRoom() > 0);
		// +2 units over SlotBottomPadding covers SScrollBox's 1px internal inset so a fitted grid never draws a micro-scrollbar.
		const float RowHeight = static_cast<float>(FittedRows * SlotSize) +
			(bHasOverflowRows ? 0.0f : AcInventoryWidgetParts::SlotBottomPadding + 2.0f);
		const float DesiredBody = FMath::Max(IdentityMinHeight, RowHeight);
		if (ApplyContentFittedHeight(FMath::CeilToFloat(LastMeasuredOverhead + DesiredBody)))
		{
			ItemViewHeight = DesiredBody;
			bChanged = true;
		}
	}
	if (ViewColumns() != CountedColumns || ViewRows() != CountedRows || SlotSize != CountedSlotSize)
	{
		UpdateEmptyCells();
		bChanged = true;
	}
	if (UScrollBoxSlot* GridScrollSlot = Cast<UScrollBoxSlot>(ItemGrid->Slot))
	{
		// Only pad inside the scroll box when the slots themselves scroll; when every row already fits
		// in ItemScroll (e.g. a 1-row container shrunk to its 120 minimum), padding alone must not
		// trigger a scrollbar. Fitted heights already leave >= 14 units of unclipped ItemScroll room.
		const int32 DisplayedRows = FMath::Max(1,
			FMath::DivideAndRoundUp(ItemWidgets.Num() + ActiveEmptyCells, ViewColumns()));
		const bool bGridScrolls = static_cast<float>(DisplayedRows * SlotSize) > ItemViewHeight - 1.0f;
		const float DesiredBottomPadding = bGridScrolls ? AcInventoryWidgetParts::SlotBottomPadding : 0.0f;
		if (!FMath::IsNearlyEqual(GridScrollSlot->GetPadding().Bottom, DesiredBottomPadding, 0.1f))
		{
			GridScrollSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, DesiredBottomPadding));
			bChanged = true;
		}
	}
	return bChanged;
}

int32 UAcExternalContainerWidget::GetSlotIconSize() const
{
	return Domain != nullptr ? Domain->GetItemIconSize() : AcInventoryWidgetParts::DefaultIconSize;
}

void UAcExternalContainerWidget::HandleItemIconSizeChanged()
{
	ApplyItems();
}

int32 UAcExternalContainerWidget::ViewColumns() const
{
	const int32 SlotSize = GetSlotIconSize();
	return ItemGrid != nullptr ? FMath::Max(1, FMath::FloorToInt32((ItemGrid->GetWrapSize() + 0.5f) / SlotSize)) : 1;
}

int32 UAcExternalContainerWidget::ViewRows() const
{
	const int32 SlotSize = GetSlotIconSize();
	return ItemScroll != nullptr
		? FMath::Max(0, FMath::FloorToInt32(ItemViewHeight / SlotSize)) : 0;
}

int32 UAcExternalContainerWidget::FreeRoom() const
{
	if (BoundModel == nullptr)
	{
		return 0;
	}
	const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
	if (!Container.bActive || !Container.bComplete)
	{
		return 0;
	}
	// The container shown: the root's item room, or the pack's (#1800).
	const int64 ShownIid = GetShownContainerIid();
	FAcUiInventoryItem Shown;
	const int64 ItemRoom = ShownIid == Container.RootIid ? Container.ItemCapacity
		: BoundModel->FindExternalItem(ShownIid, Shown) ? Shown.ItemCapacity : 0;
	if (ItemRoom >= static_cast<int64>(MAX_uint32))
	{
		// Room it does not count: always one more place.
		return MAX_int32;
	}
	int32 Held = 0;
	for (const FAcUiInventoryItem& Child : BoundModel->GetExternalChildren(ShownIid))
	{
		Held += Child.bContainerSlot ? 0 : 1;
	}
	return static_cast<int32>(FMath::Max<int64>(0, ItemRoom - Held));
}

/**
 * #2426: Children (each pooled widget, and whether it shows) are Panel's children, in that order: the shown ones
 * as they were made, the rest collapsed, which a panel laid out in order (a wrap box, a vertical box) skips.
 * Pooled children stay in the panel: one taken out releases its Slate widgets and putting it back rebuilds them,
 * so emptying the panel on every rebuild reconstructed each slot's whole Slate tree. Only what follows a widget
 * a pool just made is taken out and put back, once. AddToPanel puts one widget in Panel with its slot's layout.
 */
static void ShowPooledChildren(UPanelWidget& Panel, const TArray<TPair<UWidget*, bool>>& Children,
	TFunctionRef<void(UWidget&)> AddToPanel)
{
	int32 Kept = 0;
	while (Kept < Children.Num() && Kept < Panel.GetChildrenCount() && Panel.GetChildAt(Kept) == Children[Kept].Key)
	{
		++Kept;
	}
	for (int32 Index = Panel.GetChildrenCount() - 1; Index >= Kept; --Index)
	{
		Panel.RemoveChildAt(Index);
	}
	for (int32 Index = Kept; Index < Children.Num(); ++Index)
	{
		AddToPanel(*Children[Index].Key);
	}
	for (const TPair<UWidget*, bool>& Child : Children)
	{
		const ESlateVisibility Visibility = Child.Value
			? Child.Key->GetClass()->GetDefaultObject<UWidget>()->GetVisibility() : ESlateVisibility::Collapsed;
		if (Child.Key->GetVisibility() != Visibility)
		{
			Child.Key->SetVisibility(Visibility);
		}
	}
}

void UAcExternalContainerWidget::ShowGridSlots()
{
	if (ItemGrid == nullptr)
	{
		return;
	}
	// The items first, then the empty slots after them.
	TArray<TPair<UWidget*, bool>> Children;
	Children.Reserve(ItemPool.Num() + EmptyCellPool.Num());
	for (int32 Index = 0; Index < ItemPool.Num(); ++Index)
	{
		Children.Emplace(ItemPool[Index], Index < ItemWidgets.Num());
	}
	for (int32 Index = 0; Index < EmptyCellPool.Num(); ++Index)
	{
		Children.Emplace(EmptyCellPool[Index], Index < ActiveEmptyCells);
	}
	ShowPooledChildren(*ItemGrid, Children, [this](UWidget& Child)
	{
		if (UWrapBoxSlot* ChildSlot = ItemGrid->AddChildToWrapBox(&Child))
		{
			ChildSlot->SetHorizontalAlignment(HAlign_Left);
			ChildSlot->SetVerticalAlignment(VAlign_Top);
		}
	});
}

void UAcExternalContainerWidget::UpdateEmptyCells()
{
	if (ItemGrid == nullptr || BoundModel == nullptr)
	{
		return;
	}
	for (int32 Index = 0; Index < ActiveEmptyCells && Index < EmptyCellPool.Num(); ++Index)
	{
		EmptyCellPool[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
	}
	const int32 SlotSize = GetSlotIconSize();
	CountedColumns = ViewColumns();
	CountedRows = ViewRows();
	CountedSlotSize = SlotSize;
	// The Inventory grid's rule (P3-20b): enough to fill the view, one more past a full one, never more
	// than the room left; a bare hook shows its one place.
	ActiveEmptyCells = AcInventoryWidgetParts::EmptyCellCount(ItemWidgets.Num(), CountedColumns, CountedRows, FreeRoom(), false);
	const bool bHook = BoundModel->GetExternalContainer().bHouseHook;
	for (int32 Index = 0; Index < ActiveEmptyCells; ++Index)
	{
		if (!EmptyCellPool.IsValidIndex(Index))
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("ContainerSlotEmpty%d"), Index));
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcExternalContainerWidget::HandleEmptyCellDrop));
			EmptyCellPool.Add(Created);
		}
		UAcUiItemSlot* Cell = EmptyCellPool[Index];
		Cell->SetTileSize(SlotSize);
		Cell->ClearArt();
		Cell->SetDropFeedback(EAcUiItemSlotDrop::None);
		UAcTooltipWidget::Apply(Cell, bHook
			? AcShellGamepad::ForDevice(LOCTEXT("EmptyHookSlot", "Drag an item here to place it on the hook."),
				LOCTEXT("EmptyHookSlotPad", "Move an item here to place it on the hook."))
			: AcShellGamepad::ForDevice(LOCTEXT("EmptySlotStore", "Drag an item here to store it."),
				LOCTEXT("EmptySlotStorePad", "Move an item here to store it.")));
	}
	ShowGridSlots();
}

bool UAcExternalContainerWidget::HandleOwnedDrop(UDragDropOperation* Operation, int64 DestinationIid)
{
	ClearDropPreview();
	if (Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr)
	{
		// A loot item dropped back on its own window: it stays where it is.
		return true;
	}
	UAcInventoryWidget* Inventory = Domain != nullptr ? Domain->GetInventoryWidget() : nullptr;
	if (Cast<UAcInventoryDragOperation>(Operation) == nullptr || Inventory == nullptr)
	{
		return false;
	}
	FText Refusal;
	if (!Inventory->DropOnExternalContainer(Operation, Refusal, DestinationIid) && !Refusal.IsEmpty())
	{
		SetFooter(Refusal, EAcUiTone::Warning);
	}
	ApplyStatus();
	return true;
}

bool UAcExternalContainerWidget::DropOwnedItemsForTooling(const TArray<int64>& Iids)
{
	if (Iids.IsEmpty())
	{
		return false;
	}
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(this);
	Drag->PrimaryIid = Iids[0];
	Drag->SourceIids = Iids;
	return HandleOwnedDrop(Drag, GetShownContainerIid());
}

TOptional<FText> UAcExternalContainerWidget::GetDoubleClickedItemLabel() const
{
	// For as long as the container is open, also while it takes nothing (Loot All is running, its list is coming).
	return IsEffectivelyShown() && BoundModel && BoundModel->GetExternalContainer().bActive
		? LOCTEXT("GamepadStore", "Store") : TOptional<FText>();
}

void UAcExternalContainerWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (!ItemScroll || !PackScroll || !LootAllButton)
	{
		return;
	}
	Out.Panes = {{PackScroll->GetCachedWidget(), Domain ? Domain->GetOpenExternalRootIid() : 0}, {ItemScroll->GetCachedWidget(), GetShownContainerIid()}};
	Out.StartPane = 1;
	if (LootAllButton->GetIsEnabled())
	{
		Out.MainLabel = LootAllButton->GetLabel();
		Out.Main = [this]() { HandleLootAllClicked(); };
	}
	Out.ItemPress = [this](const UAcUiItemSlot& Place) -> FAcGamepadWindow::FItemPress
	{
		// The container's own icon and its packs are opened; an item is taken.
		FAcUiInventoryItem Item;
		const int64 Iid = Place.GetPayload().Id;
		const bool bRoot = BoundModel && Iid == BoundModel->GetExternalContainer().RootIid;
		if (BoundModel && !bRoot && BoundModel->FindExternalItem(Iid, Item) && !Item.bContainerSlot)
		{
			return {LOCTEXT("GamepadTake", "Take")};
		}
		FAcGamepadWindow::FItemPress Press{LOCTEXT("GamepadOpen", "Open"), true};
		Press.bOnlyPress = bRoot && !IsRootPickable(BoundModel->GetExternalContainer());
		return Press;
	};
}

bool UAcExternalContainerWidget::TakeDoubleClickedItem(int64 Iid)
{
	if (Iid <= 0 || !IsEffectivelyShown() || Domain == nullptr || Domain->GetOpenExternalRootIid() <= 0)
	{
		return false;
	}
	// Review S1 (a Mattekar extension): as a drop of the one item on the container shown; a refusal stays
	// in this footer.
	DropOwnedItemsForTooling(TArray<int64>{Iid});
	return true;
}

bool UAcExternalContainerWidget::HandleEmptyCellDrop(UAcUiItemSlot& Cell, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)Cell;
	(void)ScreenPosition;
	return HandleOwnedDrop(Operation, GetShownContainerIid());
}

int64 UAcExternalContainerWidget::PackUnderPoint(const FVector2D& ScreenPosition) const
{
	for (const UAcInventoryItemWidget* Widget : PackWidgets)
	{
		const UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr;
		if (Tile != nullptr && Widget->IsVisible() && Tile->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Widget->GetItemIid();
		}
	}
	return 0;
}

bool UAcExternalContainerWidget::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// On a pack cell the drop goes into that pack (retail's container list); anywhere else, into the
	// container shown.
	const int64 Pack = PackUnderPoint(InDragDropEvent.GetScreenSpacePosition());
	return HandleOwnedDrop(InOperation, Pack > 0 ? Pack : GetShownContainerIid()) ||
		Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
}

bool UAcExternalContainerWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// The slot under the pointer, filled or empty, shows what a drop would do (retail's accept ring or
	// reject slash; the window's ground takes it the same way).
	const UAcInventoryWidget* Inventory = Domain != nullptr ? Domain->GetInventoryWidget() : nullptr;
	const FVector2D Point = InDragDropEvent.GetScreenSpacePosition();
	// Over a pack cell the verdict is that pack's (retail's drop-in arrow when it takes it); elsewhere the
	// container shown's.
	const int64 Pack = PackUnderPoint(Point);
	EAcUiItemSlotDrop Feedback = Inventory != nullptr
		? Inventory->ExternalDropFeedback(InOperation, Pack > 0 ? Pack : GetShownContainerIid()) : EAcUiItemSlotDrop::None;
	if (Pack > 0 && Feedback == EAcUiItemSlotDrop::Accept)
	{
		Feedback = EAcUiItemSlotDrop::Into;
	}
	UTexture2D* const Art = Domain != nullptr ? Domain->ResolveDropVerdictArt(Feedback) : nullptr;
	for (int32 Index = 0; Index < ActiveEmptyCells && Index < EmptyCellPool.Num(); ++Index)
	{
		const bool bUnder = EmptyCellPool[Index]->GetCachedGeometry().IsUnderLocation(Point);
		EmptyCellPool[Index]->SetDropFeedback(bUnder ? Feedback : EAcUiItemSlotDrop::None, bUnder ? Art : nullptr);
	}
	for (const TArray<TObjectPtr<UAcInventoryItemWidget>>* Widgets : {&ItemWidgets, &PackWidgets})
	{
		for (UAcInventoryItemWidget* Widget : *Widgets)
		{
			if (UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr)
			{
				const bool bUnder = Widget->IsVisible() && Tile->GetCachedGeometry().IsUnderLocation(Point);
				Tile->SetDropFeedback(bUnder ? Feedback : EAcUiItemSlotDrop::None, bUnder ? Art : nullptr);
			}
		}
	}
	return Feedback != EAcUiItemSlotDrop::None || Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcExternalContainerWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearDropPreview();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcExternalContainerWidget::ClearDropPreview()
{
	for (int32 Index = 0; Index < ActiveEmptyCells && Index < EmptyCellPool.Num(); ++Index)
	{
		EmptyCellPool[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
	}
	for (const TArray<TObjectPtr<UAcInventoryItemWidget>>* Widgets : {&ItemWidgets, &PackWidgets})
	{
		for (UAcInventoryItemWidget* Widget : *Widgets)
		{
			if (UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr)
			{
				Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
			}
		}
	}
}

EAcUiItemSlotDrop UAcExternalContainerWidget::PreviewDropForTooling(const UDragDropOperation* Operation)
{
	ClearDropPreview();
	const UAcInventoryWidget* Inventory = Domain != nullptr ? Domain->GetInventoryWidget() : nullptr;
	if (Inventory == nullptr || ActiveEmptyCells <= 0 || EmptyCellPool.IsEmpty())
	{
		return EAcUiItemSlotDrop::None;
	}
	const EAcUiItemSlotDrop Feedback = Inventory->ExternalDropFeedback(Operation, GetShownContainerIid());
	EmptyCellPool[0]->SetDropFeedback(Feedback, Domain->ResolveDropVerdictArt(Feedback));
	return Feedback;
}

float UAcExternalContainerWidget::WrapSizeForWidth(float ScrollWidth, int32 SlotSize)
{
	return FMath::Max(static_cast<float>(SlotSize) + SlotGap, ScrollWidth - ScrollBarAllowance);
}

bool UAcExternalContainerWidget::DismissForEscape()
{
	// The first Escape stops a running Loot All (the Take in flight finishes) and the window stays;
	// once it is stopping, or not running, the same Escape reaches the close.
	if (Domain == nullptr || Domain->GetLootAllStatus().State != EAcInventoryLootAllState::Running)
	{
		return false;
	}
	Domain->CancelLootAll();
	ApplyStatus();
	return true;
}

void UAcExternalContainerWidget::HandleExternalContainerChanged()
{
	ApplyItems();
}

void UAcExternalContainerWidget::HandleOperationResult(const FAcUiInventoryOperationResult& Result)
{
	// Loot All reports its own outcome (the domain handles its result after this one); a single
	// Take, Store, Place or close says only when it failed, and clears an old refusal once the
	// next one goes through.
	const bool bLootActive = Domain != nullptr &&
		(Domain->GetLootAllStatus().State == EAcInventoryLootAllState::Running ||
		 Domain->GetLootAllStatus().State == EAcInventoryLootAllState::Cancelling);
	if (!bLootActive && IsWindowAction(Result.Action))
	{
		const bool bFailed = Result.State == AC_INVENTORY_OPERATION_FAILED ||
			Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
			Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
		if (bFailed)
		{
			SetFooter(FText::Format(LOCTEXT("ActionFailed", "Couldn't {0}: {1}"), RefusedAction(Result.Action),
				FText::FromString(AcInventoryHelpers::InventoryOperationErrorText(Result.Error))), EAcUiTone::Warning);
		}
		else if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED && WindowChrome != nullptr &&
			WindowChrome->GetStatusTone() == EAcUiTone::Warning)
		{
			SetFooter(FText::GetEmpty(), EAcUiTone::Normal);
		}
	}
	ApplyStatus();
}

void UAcExternalContainerWidget::RefreshItemIcons()
{
	if (RootItemWidget != nullptr)
	{
		RootItemWidget->RefreshIcon();
		if (UAcUiItemSlot* RootTile = RootItemWidget->GetTile())
		{
			UAcTooltipWidget::Apply(RootTile, IdentityTooltip);
		}
	}
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr)
		{
			Widget->RefreshIcon();
		}
	}
	// A pack cell's own look is laid over the item's (the refresh re-applies the item's).
	const int64 ShownIid = GetShownContainerIid();
	for (UAcInventoryItemWidget* Widget : PackWidgets)
	{
		FAcUiInventoryItem Pack;
		if (Widget != nullptr && BoundModel != nullptr && BoundModel->FindExternalItem(Widget->GetItemIid(), Pack))
		{
			Widget->RefreshIcon();
			DecoratePackCell(*Widget, Pack, ShownIid);
		}
	}
}

int64 UAcExternalContainerWidget::GetShownContainerIid() const
{
	if (BoundModel == nullptr)
	{
		return 0;
	}
	const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
	if (!Container.bActive)
	{
		return 0;
	}
	// A pack shown stays shown only while it is still one of the root's packs (retail's
	// OpenFirstContainer when the open container goes).
	FAcUiInventoryItem Pack;
	return ShownContainerIid > 0 && BoundModel->FindExternalItem(ShownContainerIid, Pack) && Pack.bContainerSlot &&
		Pack.ParentIid == Container.RootIid ? ShownContainerIid : Container.RootIid;
}

void UAcExternalContainerWidget::ShowContainer(int64 Iid)
{
	if (BoundModel == nullptr)
	{
		return;
	}
	const int64 Previous = GetShownContainerIid();
	// Only the root's own packs open here; anything else shows the root.
	ShownContainerIid = Iid;
	if (GetShownContainerIid() != Iid)
	{
		ShownContainerIid = 0;
	}
	if (GetShownContainerIid() != Previous)
	{
		ApplyItems();
	}
}

void UAcExternalContainerWidget::HandleRootClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload)
{
	(void)TileSlot;
	(void)Payload;
	ShowContainer(0);
}

bool UAcExternalContainerWidget::IsRootPickable(const FAcUiExternalContainer& Container)
{
	// Weenie bitfield Stuck (0x4; re/offsets/object-selection-use.md): a chest or a corpse stays where it is.
	constexpr int64 ItemTypeContainer = 0x200;
	constexpr int64 BitfieldStuck = 0x4;
	return Container.bActive && Container.bValid && Container.RootIid > 0 && !Container.bHouseHook &&
		!Container.bHouseStorage && (Container.ItemType & ItemTypeContainer) != 0 &&
		(Container.ClientFlags & BitfieldStuck) == 0;
}

UDragDropOperation* UAcExternalContainerWidget::HandleRootDrag(UAcUiItemSlot& TileSlot, const FPointerEvent& Event)
{
	(void)TileSlot;
	(void)Event;
	const FAcUiExternalContainer Container = BoundModel != nullptr ? BoundModel->GetExternalContainer() : FAcUiExternalContainer{};
	FAcUiInventoryItem Root;
	if (!IsRootPickable(Container) || !BoundModel->FindExternalItem(Container.RootIid, Root))
	{
		return nullptr;
	}
	UAcWorldObjectDragOperation* Operation = NewObject<UAcWorldObjectDragOperation>(this);
	Operation->SourceIid = Container.RootIid;
	Operation->bPack = true;
	AcInventoryHelpers::LeaseDragCursor(GetWorld(), *Operation, TEXT("world_object_drag"));
	// Retail's picture up-left of the pointer, at the size of the icon it came from.
	const AcInventoryHelpers::FDragPicture Picture = AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Root, 1), 1, [this](int64 Did, bool bRequired)
		{
			return Domain != nullptr && Did > 0 && Did <= 0xFFFFFFFFll ? Domain->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, RootIconSize);
	AcInventoryHelpers::AttachDragPicture(*Operation, Picture);
	if (Domain != nullptr)
	{
		if (Picture.Front != nullptr)
		{
			Operation->ShowArt(*Domain, Root, *Picture.Front);
		}
		Domain->PrewarmDropVerdictArt();
		// #3490: released over the world it may land on the player, who picks it up.
		if (UAcInventoryWidget* Inventory = Domain->GetInventoryWidget())
		{
			Inventory->TrackWorldDrag(Operation);
		}
	}
	AcInventoryHelpers::PlayPickupCue(GetWorld());
	return Operation;
}

void UAcExternalContainerWidget::RefreshLootAllStatus()
{
	ApplyStatus();
}

void UAcExternalContainerWidget::RefreshStoreAvailability()
{
	ApplyStatus();
}

bool UAcExternalContainerWidget::TakePreferred(int64 Iid)
{
	const bool bSent = Domain != nullptr && Domain->TakeItemPreferred(Iid);
	ApplyStatus();
	return bSent;
}

bool UAcExternalContainerWidget::TakeExactToSelectedBag(int64 Iid)
{
	const bool bSent = Domain != nullptr && Domain->TakeItemExactToSelectedContainer(Iid);
	ApplyStatus();
	return bSent;
}

bool UAcExternalContainerWidget::OpenItemMenu(int64 Iid, const FVector2D& ScreenPosition)
{
	FAcUiInventoryItem Item;
	if (ItemMenu == nullptr || BoundModel == nullptr || !BoundModel->FindExternalItem(Iid, Item))
	{
		return false;
	}
	const bool bExact = Domain != nullptr && Domain->CanTakeItemExactToSelectedContainer();
	TArray<FAcUiMenuItem> Entries;
	FAcUiMenuItem& Take = Entries.AddDefaulted_GetRef();
	Take.Label = LOCTEXT("MenuTake", "Take");
	Take.Payload.Key = TEXT("take");
	Take.Payload.Id = Iid;
	FAcUiMenuItem& TakeExact = Entries.AddDefaulted_GetRef();
	TakeExact.Label = LOCTEXT("MenuTakeToPack", "Take to the Open Pack");
	TakeExact.Payload.Key = TEXT("take_exact");
	TakeExact.Payload.Id = Iid;
	TakeExact.bEnabled = bExact;
	TakeExact.DisabledReason = LOCTEXT("MenuTakeToPackWhy", "Open a pack in your Inventory first.");
	if (Domain && Domain->IsExternalStack(Iid))
	{
		// #2300: part of the stack, asked in the Inventory as the target frame's Take Some asks for a ground
		// stack (retail's drag out of the loot window with a split quantity).
		FAcUiMenuItem& TakeSome = Entries.AddDefaulted_GetRef();
		TakeSome.Label = LOCTEXT("MenuTakeSome", "Take Some...");
		TakeSome.Payload.Key = TEXT("take_some");
		TakeSome.Payload.Id = Iid;
	}
	// #7127: Inspect last, as on the Inventory's item menu.
	FAcUiMenuItem& Inspect = Entries.AddDefaulted_GetRef();
	Inspect.Label = AcInventoryHelpers::InspectLabel();
	Inspect.Payload.Key = TEXT("inspect");
	Inspect.Payload.Id = Iid;
	ItemMenuIid = Iid;
	ItemMenu->SetItems(Entries);
	ItemMenu->OpenAt(ScreenPosition);
	return ItemMenu->IsOpen();
}

void UAcExternalContainerWidget::HandleItemMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	ItemMenuIid = 0;
	if (Payload.Key == FName(TEXT("take")))
	{
		TakePreferred(Payload.Id);
	}
	else if (Payload.Key == FName(TEXT("take_exact")))
	{
		TakeExactToSelectedBag(Payload.Id);
	}
	else if (Payload.Key == FName(TEXT("take_some")))
	{
		AskTakeSome(Payload.Id);
	}
	else if (Payload.Key == FName(TEXT("inspect")) && Domain != nullptr)
	{
		Domain->ExamineItem(Payload.Id);
	}
}

bool UAcExternalContainerWidget::AskTakeSome(int64 Iid)
{
	FAcUiInventoryItem Item;
	return Domain && BoundModel && BoundModel->FindExternalItem(Iid, Item) &&
		Domain->AskTakePartOfStack(Iid, Item.StackSize, Item.Name);
}

void UAcExternalContainerWidget::CloseStaleItemMenu()
{
	FAcUiInventoryItem Item;
	if (ItemMenu != nullptr && ItemMenu->IsOpen() &&
		(BoundModel == nullptr || !BoundModel->GetExternalContainer().bActive ||
		 !BoundModel->FindExternalItem(ItemMenuIid, Item)))
	{
		ItemMenu->Close();
	}
}

void UAcExternalContainerWidget::TrackExternalDrag(UAcExternalInventoryDragOperation* Operation)
{
	CancelActiveExternalDrag();
	ActiveDragOperation = Operation;
	if (ActiveDragOperation == nullptr)
	{
		return;
	}
	if (BoundModel != nullptr)
	{
		const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
		ActiveDragOperation->SourceRootIid = Container.RootIid;
		ActiveDragOperation->SourceSessionGeneration = Container.SessionGeneration;
	}
	ActiveDragOperation->OnDrop.AddUniqueDynamic(
		this, &UAcExternalContainerWidget::HandleExternalDragFinished);
	ActiveDragOperation->OnDragCancelled.AddUniqueDynamic(
		this, &UAcExternalContainerWidget::HandleExternalDragFinished);
}

void UAcExternalContainerWidget::HandleExternalDragFinished(UDragDropOperation* Operation)
{
	if (Operation != ActiveDragOperation)
	{
		return;
	}
	ActiveDragOperation->OnDrop.RemoveDynamic(
		this, &UAcExternalContainerWidget::HandleExternalDragFinished);
	ActiveDragOperation->OnDragCancelled.RemoveDynamic(
		this, &UAcExternalContainerWidget::HandleExternalDragFinished);
	ActiveDragOperation = nullptr;
}

void UAcExternalContainerWidget::CancelActiveExternalDrag()
{
	UAcExternalInventoryDragOperation* Pending = ActiveDragOperation;
	if (Pending == nullptr)
	{
		return;
	}
	if (UWidgetBlueprintLibrary::GetDragDroppingContent() == Pending)
	{
		UWidgetBlueprintLibrary::CancelDragDrop();
	}
	if (ActiveDragOperation == Pending)
	{
		HandleExternalDragFinished(Pending);
	}
}

void UAcExternalContainerWidget::HandleLootAllClicked()
{
	if (Domain == nullptr)
	{
		return;
	}
	if (Domain->GetLootAllStatus().State == EAcInventoryLootAllState::Running)
	{
		Domain->CancelLootAll();
	}
	else
	{
		Domain->StartLootAll();
	}
	ApplyStatus();
}

void UAcExternalContainerWidget::SetFooter(const FText& Text, EAcUiTone Tone)
{
	if (WindowChrome != nullptr)
	{
		const bool bWasEmpty = WindowChrome->GetStatus().IsEmpty();
		WindowChrome->SetStatus(Text, Tone);
		if (bWasEmpty != Text.IsEmpty())
		{
			RequestLayoutSettle();
		}
	}
}

void UAcExternalContainerWidget::ApplyItems()
{
	if (BoundModel == nullptr || WindowChrome == nullptr || ItemGrid == nullptr || Identity == nullptr)
	{
		CancelActiveExternalDrag();
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	// A click on a pack in the strip opens it inside Slate's routing of that click, whose path holds
	// a pooled pack cell this rebuild may take out and add back (#1928; since #2426 only after a pool grew).
	if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() { ApplyItems(); }))
	{
		return;
	}
	// #2475: the next paint lays the new contents out (the pack strip can change the item view's width).
	RequestLayoutSettle();
	const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
	// Pooled slots are re-targeted below (the same item may move): no verdict survives a rebuild; a drag
	// still over the window paints the current one on its next move.
	ClearDropPreview();
	if (Domain != nullptr)
	{
		// The drag verdicts' art builds on a worker the first time: ask before the first drag.
		Domain->PrewarmDropVerdictArt();
	}
	const bool bVisible = Container.bActive;
	if (ActiveDragOperation != nullptr &&
		(!bVisible || ActiveDragOperation->SourceRootIid != Container.RootIid ||
		 ActiveDragOperation->SourceSessionGeneration != Container.SessionGeneration))
	{
		CancelActiveExternalDrag();
	}
	SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bVisible && Container.SessionGeneration != LastSession)
	{
		// Another container: its footer starts clean, and an earlier Loot All's outcome stays said.
		LastSession = Container.SessionGeneration;
		// A new container opens on its root (retail's SetGroundObject).
		ShownContainerIid = 0;
		LastLootState = Domain != nullptr ? static_cast<uint8>(Domain->GetLootAllStatus().State) : 0;
		SetFooter(FText::GetEmpty(), EAcUiTone::Normal);
	}
	// An open item menu acts on its item only while the container still holds it.
	CloseStaleItemMenu();
	// The pooled slots stay in the grid and are re-targeted (#2426: ShowGridSlots).
	ActiveEmptyCells = 0;
	ItemWidgets.Reset();
	if (!bVisible)
	{
		ShownContainerIid = 0;
		ShowGridSlots();
		ApplyPackStrip(Container, 0);
		ApplyStatus();
		return;
	}
	// The pack shown gone (taken, or the snapshot no longer has it): back to the root.
	const int64 ShownIid = GetShownContainerIid();
	ShownContainerIid = ShownIid == Container.RootIid ? 0 : ShownIid;

	FAcUiInventoryItem RootItem;
	BoundModel->FindExternalItem(Container.RootIid, RootItem);
	RootItemWidget->InitializeReadOnlyItem(Domain, RootItem, false, RootIconSize);
	if (IsRootPickable(Container))
	{
		RootItemWidget->SetReadOnlyDragProvider(
			FAcUiItemSlotDragProvider::CreateUObject(this, &UAcExternalContainerWidget::HandleRootDrag));
	}
	if (UAcUiItemSlot* RootTile = RootItemWidget->GetTile(); RootTile != nullptr && !bRootClickBound)
	{
		// A click on the root's icon shows the root's items again (retail's top container).
		RootTile->OnSlotClicked().AddUObject(this, &UAcExternalContainerWidget::HandleRootClicked);
		bRootClickBound = true;
	}
	ApplyFullness(Container);
	ApplyPackStrip(Container, ShownIid);

	// The grid shows the container shown's items, never a pack (retail's item list).
	for (const FAcUiInventoryItem& Item : BoundModel->GetExternalChildren(ShownIid))
	{
		if (Item.bContainerSlot)
		{
			continue;
		}
		// Pooled and named by place (ContainerItem0, ...): tooling reaches a loot item's slot by name.
		const int32 Index = ItemWidgets.Num();
		if (!ItemPool.IsValidIndex(Index))
		{
			ItemPool.Add(CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
				*FString::Printf(TEXT("ContainerItem%d"), Index)));
		}
		UAcInventoryItemWidget* Widget = ItemPool[Index];
		Widget->InitializeExternalItem(Domain, this, Item, false, GetSlotIconSize());
		ItemWidgets.Add(Widget);
	}
	// Empty slots after the items where one can go (this shows the items and them); with nothing to show
	// (still opening, or nothing inside and no room), the state block instead.
	UpdateEmptyCells();
	const bool bNothing = ItemWidgets.IsEmpty() && ActiveEmptyCells == 0;
	ItemScroll->SetVisibility(bNothing ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	EmptyState->SetVisibility(bNothing ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bNothing)
	{
		EmptyState->SetState(Container.bComplete ? EAcUiStateKind::Empty : EAcUiStateKind::Loading,
			!Container.bComplete ? LOCTEXT("Opening", "Opening...")
				: Container.bHouseHook ? LOCTEXT("EmptyHook", "Nothing on this hook")
				: LOCTEXT("EmptyContainer", "Nothing inside"),
			FText::GetEmpty());
	}
	ApplyStatus();
}

void UAcExternalContainerWidget::ApplyFullness(const FAcUiExternalContainer& Container)
{
	// Retail's fullness bar (UIElement_UIItem::UpdateCapacityDisplay): the items held directly
	// over the item room, packs and what is inside them not counted; no number, and no bar with
	// nothing held or no room to count. The tooltip names the container and counts it.
	int32 Items = 0;
	int32 Packs = 0;
	for (const FAcUiInventoryItem& Child : BoundModel->GetExternalChildren(Container.RootIid))
	{
		(Child.bContainerSlot ? Packs : Items) += 1;
	}
	const int64 ItemRoom = CountableCapacity(Container.ItemCapacity);
	const int64 PackRoom = CountableCapacity(Container.ContainerCapacity);
	FullnessRatio = ItemRoom > 0 && Items > 0
		? FMath::Clamp(static_cast<float>(Items) / static_cast<float>(ItemRoom), 0.0f, 1.0f) : 0.0f;
	FullnessBar->SetVisibility(FullnessRatio > 0.0f ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	const bool bSkinBorder = AcUiSkinFrame::IsShown();
	const float InnerHeight = bSkinBorder ? FMath::Max(0.0f, FullnessHeight - 4.0f) : FullnessHeight;
	const float FillHeight = bSkinBorder && FullnessRatio > 0.0f
		? FMath::Max(2.0f, InnerHeight * FullnessRatio) : InnerHeight * FullnessRatio;
	FullnessFill->SetHeightOverride(FillHeight);
	FullnessFillPlate->SetBrushColor(AcUiKitStyle::ToneColor(Items >= ItemRoom ? EAcUiTone::Negative : EAcUiTone::Positive,
		AcUiPresentation::IsHighContrast()));

	TArray<FText> Lines;
	Lines.Add(Container.Name.IsEmpty() ? LOCTEXT("UnnamedContainer", "Container") : FText::FromString(Container.Name));
	if (ItemRoom > 0)
	{
		Lines.Add(FText::Format(LOCTEXT("ItemCount", "{0} of {1} items"), FText::AsNumber(Items), FText::AsNumber(ItemRoom)));
	}
	if (PackRoom > 0)
	{
		Lines.Add(FText::Format(LOCTEXT("PackCount", "{0} of {1} packs"), FText::AsNumber(Packs), FText::AsNumber(PackRoom)));
	}
	IdentityTooltip = FText::Join(FText::FromString(TEXT("\n")), Lines);
	UAcTooltipWidget::Apply(Identity, IdentityTooltip);
	if (UAcUiItemSlot* RootTile = RootItemWidget != nullptr ? RootItemWidget->GetTile() : nullptr)
	{
		UAcTooltipWidget::Apply(RootTile, IdentityTooltip);
	}
}

void UAcExternalContainerWidget::DecoratePackCell(UAcInventoryItemWidget& Widget, const FAcUiInventoryItem& Pack,
	int64 ShownIid) const
{
	UAcUiItemSlot* Tile = Widget.GetTile();
	if (Tile == nullptr || BoundModel == nullptr)
	{
		return;
	}
	// The Inventory's pack cell (A1): 32 px art centred in a 36 cell, retail's fullness bar (none for a pack
	// with no item room or holding nothing; full is the negative tone), the open one ringed.
	Tile->SetArtInset(AcInventoryWidgetParts::PackArtInset);
	int32 Used = 0;
	for (const FAcUiInventoryItem& Child : BoundModel->GetExternalChildren(Pack.Iid))
	{
		Used += Child.bContainerSlot ? 0 : 1;
	}
	const int32 Capacity = Pack.ItemCapacity;
	Tile->SetFullness(Capacity > 0 && Used > 0 ? static_cast<float>(Used) / static_cast<float>(Capacity) : -1.0f,
		Used >= Capacity ? EAcUiTone::Negative : EAcUiTone::Positive);
	Tile->SetOpen(Pack.Iid == ShownIid);
	const FText Name = Pack.Name.IsEmpty() ? LOCTEXT("UnnamedPack", "Pack") : FText::FromString(Pack.Name);
	UAcTooltipWidget::Apply(Tile, Capacity > 0
		? FText::Format(LOCTEXT("PackTooltip", "{0}\n{1} of {2} items"), Name, FText::AsNumber(Used), FText::AsNumber(Capacity))
		: Name);
}

void UAcExternalContainerWidget::ApplyPackStrip(const FAcUiExternalContainer& Container, int64 ShownIid)
{
	if (PackStrip == nullptr || PackScroll == nullptr)
	{
		return;
	}
	TArray<FAcUiInventoryItem> Packs;
	if (Container.bActive && BoundModel != nullptr)
	{
		for (const FAcUiInventoryItem& Pack : BoundModel->GetExternalChildren(Container.RootIid))
		{
			if (Pack.bContainerSlot)
			{
				Packs.Add(Pack);
			}
		}
	}
	for (int32 Index = PackPool.Num(); Index < Packs.Num(); ++Index)
	{
		PackPool.Add(CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
			*FString::Printf(TEXT("ContainerPack%d"), Index)));
	}
	// The pooled cells stay in the strip and are re-targeted (#2426); a new one goes in first, so its own
	// slot exists for the decoration below.
	TArray<TPair<UWidget*, bool>> Cells;
	Cells.Reserve(PackPool.Num());
	for (int32 Index = 0; Index < PackPool.Num(); ++Index)
	{
		Cells.Emplace(PackPool[Index], Index < Packs.Num());
	}
	ShowPooledChildren(*PackStrip, Cells, [this](UWidget& Cell)
	{
		if (UVerticalBoxSlot* PackSlot = PackStrip->AddChildToVerticalBox(&Cell))
		{
			PackSlot->SetHorizontalAlignment(HAlign_Center);
			PackSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcInventoryWidgetParts::PackSlotGap));
		}
	});
	PackWidgets.Reset();
	for (int32 Index = 0; Index < Packs.Num(); ++Index)
	{
		UAcInventoryItemWidget* Widget = PackPool[Index];
		// A loot item like any other (drag, double-click take, its menu); a click shows its items.
		Widget->InitializeExternalItem(Domain, this, Packs[Index], false, AcInventoryWidgetParts::PackSlotSize);
		PackWidgets.Add(Widget);
		DecoratePackCell(*Widget, Packs[Index], ShownIid);
	}
	const bool bPacks = !PackWidgets.IsEmpty();
	PackScroll->SetVisibility(bPacks ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	// The root is ringed while it is shown, only when there are packs to tell it from.
	if (UAcUiItemSlot* RootTile = RootItemWidget != nullptr ? RootItemWidget->GetTile() : nullptr)
	{
		RootTile->SetOpen(bPacks && ShownIid == Container.RootIid);
	}
}

void UAcExternalContainerWidget::ApplyStatus()
{
	if (BoundModel == nullptr || LootAllButton == nullptr)
	{
		return;
	}
	const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
	const FAcInventoryLootAllStatus Loot = Domain != nullptr ? Domain->GetLootAllStatus() : FAcInventoryLootAllStatus{};
	const bool bRunning = Loot.State == EAcInventoryLootAllState::Running;
	const bool bStopping = Loot.State == EAcInventoryLootAllState::Cancelling;
	const bool bClosing = Domain != nullptr && Domain->IsExternalCloseDeferred();
	int32 DirectItems = 0;
	for (const FAcUiInventoryItem& Item : BoundModel->GetExternalItems())
	{
		DirectItems += Item.ParentIid == Container.RootIid ? 1 : 0;
	}

	const bool bShowsStop = bRunning || bStopping;
	if (LootAllButton->GetLabel().ToString() != (bShowsStop ? LOCTEXT("StopLoot", "Stop") : LOCTEXT("LootAll", "Loot All")).ToString())
	{
		LootAllButton->SetLabel(bShowsStop ? LOCTEXT("StopLoot", "Stop") : LOCTEXT("LootAll", "Loot All"));
		UAcTooltipWidget::Apply(LootAllButton, bShowsStop
			? LOCTEXT("StopLootTooltip", "Stop once the item in hand is taken.")
			: LOCTEXT("LootAllTooltip", "Take everything in this container."));
	}
	LootAllButton->SetIsEnabled(bRunning || (!bStopping && !bClosing && Container.bComplete &&
		!BoundModel->IsOperationPending() && DirectItems > 0));

	// #2036: the item a Take is moving out (a drag, Take, Loot all or a double-click) fades as the
	// Inventory's does, until the move lands or fails (#2687: the one pending answer every item tile reads).
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr)
		{
			Widget->SetPending(BoundModel->IsItemRequestPending(Widget->GetItemIid()));
		}
	}
	for (UAcInventoryItemWidget* Widget : PackWidgets)
	{
		if (Widget != nullptr)
		{
			Widget->SetPending(BoundModel->IsItemRequestPending(Widget->GetItemIid()));
		}
	}

	if (bRunning)
	{
		// The item in hand while a Take is out (ADR 0017 s18: progress and the current item show).
		const int32 Total = FMath::Max(Loot.TotalItems, Loot.CompletedItems);
		SetFooter(Loot.CurrentItemName.IsEmpty()
			? FText::Format(LOCTEXT("LootProgress", "Looting: {0} of {1} taken"), Loot.CompletedItems, Total)
			: FText::Format(LOCTEXT("LootTaking", "Taking {0}: {1} of {2}"), FText::FromString(Loot.CurrentItemName),
				Loot.CompletedItems + 1, Total), EAcUiTone::Muted);
	}
	else if (bStopping)
	{
		SetFooter(bClosing ? LOCTEXT("LootClosing", "Closing after this item...")
			: LOCTEXT("LootStopping", "Stopping after this item..."), EAcUiTone::Muted);
	}
	else if ((Loot.State == EAcInventoryLootAllState::Completed || Loot.State == EAcInventoryLootAllState::Cancelled ||
		Loot.State == EAcInventoryLootAllState::Failed) && static_cast<uint8>(Loot.State) != LastLootState)
	{
		EAcUiTone Tone = EAcUiTone::Muted;
		const FText Outcome = LootOutcome(Loot, Tone);
		SetFooter(Outcome, Tone);
	}
	LastLootState = static_cast<uint8>(Loot.State);
}

void UAcExternalContainerWidget::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (ItemScroll != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*ItemScroll, bHighContrast, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	}
	if (PackScroll != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*PackScroll, bHighContrast, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	}
	const bool bSkinBorder = AcUiSkinFrame::IsShown();
	if (FullnessTrack != nullptr)
	{
		FullnessTrack->SetBrushColor(AcUiTheme::Get().Get(TEXT("control.trackFill"), bHighContrast));
		if (UOverlaySlot* TrackSlot = Cast<UOverlaySlot>(FullnessTrack->Slot))
		{
			TrackSlot->SetHorizontalAlignment(bSkinBorder ? HAlign_Fill : HAlign_Left);
			TrackSlot->SetVerticalAlignment(bSkinBorder ? VAlign_Fill : VAlign_Top);
		}
	}
	if (FullnessBar != nullptr)
	{
		// #8689: widen slightly under ACUI so the fill reads cleanly inside the 2px thin_border.
		FullnessBar->SetWidthOverride(bSkinBorder ? FullnessWidth + 2.0f : FullnessWidth);
	}
	if (FullnessFill != nullptr)
	{
		if (UOverlaySlot* FillSlot = Cast<UOverlaySlot>(FullnessFill->Slot))
		{
			FillSlot->SetPadding(bSkinBorder ? FMargin(2.0f) : FMargin(0.0f));
		}
		const float InnerHeight = bSkinBorder ? FMath::Max(0.0f, FullnessHeight - 4.0f) : FullnessHeight;
		const float FillHeight = bSkinBorder && FullnessRatio > 0.0f
			? FMath::Max(2.0f, InnerHeight * FullnessRatio) : InnerHeight * FullnessRatio;
		FullnessFill->SetHeightOverride(FillHeight);
	}
	RequestLayoutSettle();
}

UWidget* UAcExternalContainerWidget::BuildHeaderActions()
{
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("ContainerActions"));
	auto AddButton = [&](const TCHAR* Name, EAcUiButtonRole Role, const FText& Label)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		if (UHorizontalBoxSlot* ButtonSlot = Actions->AddChildToHorizontalBox(Button))
		{
			ButtonSlot->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
			ButtonSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	};
	LootAllButton = AddButton(TEXT("ContainerLootAll"), EAcUiButtonRole::Primary, LOCTEXT("LootAll", "Loot All"));
	LootAllButton->OnClicked.AddUniqueDynamic(this, &UAcExternalContainerWidget::HandleLootAllClicked);
	UAcTooltipWidget::Apply(LootAllButton, LOCTEXT("LootAllTooltip", "Take everything in this container."));
	return Actions;
}

UWidget* UAcExternalContainerWidget::BuildIdentity()
{
	// The container's icon with the fullness bar beside it. The box owns the tooltip; the icon
	// inside passes the pointer through.
	Identity = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ContainerIdentity"));
	Identity->SetVisibility(ESlateVisibility::Visible);
	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("ContainerIdentityRow"));
	Identity->AddChild(Row);
	RootItemWidget = WidgetTree->ConstructWidget<UAcInventoryItemWidget>(
		UAcInventoryItemWidget::StaticClass(), TEXT("ContainerRootItem"));
	// Its slot takes the click that shows the root's items (#1800), and carries the box's tooltip.
	RootItemWidget->SetVisibility(ESlateVisibility::Visible);
	if (UHorizontalBoxSlot* RootSlot = Row->AddChildToHorizontalBox(RootItemWidget))
	{
		RootSlot->SetVerticalAlignment(VAlign_Top);
	}
	FullnessBar = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ContainerFullness"));
	FullnessBar->SetWidthOverride(FullnessWidth);
	FullnessBar->SetHeightOverride(FullnessHeight);
	FullnessBar->SetVisibility(ESlateVisibility::Collapsed);
	if (UHorizontalBoxSlot* BarSlot = Row->AddChildToHorizontalBox(FullnessBar))
	{
		BarSlot->SetPadding(FMargin(3.0f, 3.0f, 0.0f, 0.0f));
		BarSlot->SetVerticalAlignment(VAlign_Top);
	}
	UOverlay* Bar = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("ContainerFullnessBar"));
	FullnessBar->AddChild(Bar);
	UAcUiSkinBorder* SkinTrack = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("ContainerFullnessTrack"));
	SkinTrack->SetThinBorder(true);
	FullnessTrack = SkinTrack;
	Bar->AddChildToOverlay(FullnessTrack);
	FullnessFill = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ContainerFullnessFill"));
	if (UOverlaySlot* FillSlot = Bar->AddChildToOverlay(FullnessFill))
	{
		FillSlot->SetHorizontalAlignment(HAlign_Fill);
		FillSlot->SetVerticalAlignment(VAlign_Bottom);
	}
	FullnessFillPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ContainerFullnessPlate"));
	FullnessFill->AddChild(FullnessFillPlate);
	return Identity;
}

TSharedRef<SWidget> UAcExternalContainerWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("ExternalRootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("ExternalContainer"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : FallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ContainerFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it.
			FrameSlot->SetAnchors(FAnchors(0.02f, 0.72f));
			FrameSlot->SetAlignment(FVector2D(0.0f, 0.0f));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		// The kit's frame carries the fixed title, the actions, the close (the window manager's
		// close, a server request here) and the footer; the panel adopts it and drags by its title.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("ContainerWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Container"));
		WindowChrome->SetHeaderActions(BuildHeaderActions());
		Frame->AddChild(WindowChrome);

		UHorizontalBox* Body = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("ContainerBody"));
		WindowChrome->AddChild(Body);
		if (UHorizontalBoxSlot* IdentitySlot = Body->AddChildToHorizontalBox(BuildIdentity()))
		{
			IdentitySlot->SetPadding(FMargin(0.0f, 0.0f, 10.0f, 0.0f));
			IdentitySlot->SetVerticalAlignment(VAlign_Top);
		}
		// #1800: the root's packs (retail's container list) between its icon and the grid.
		PackScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ContainerPackScroll"));
		PackScroll->SetVisibility(ESlateVisibility::Collapsed);
		PackScroll->SetScrollBarVisibility(ESlateVisibility::Collapsed);
		if (UHorizontalBoxSlot* PackSlot = Body->AddChildToHorizontalBox(PackScroll))
		{
			PackSlot->SetPadding(FMargin(0.0f, 0.0f, 10.0f, 0.0f));
			PackSlot->SetVerticalAlignment(VAlign_Fill);
		}
		PackStrip = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ContainerPacks"));
		PackScroll->AddChild(PackStrip);
		UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("ContainerItemColumn"));
		if (UHorizontalBoxSlot* ColumnSlot = Body->AddChildToHorizontalBox(Column))
		{
			ColumnSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		ItemScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ContainerScroll"));
		if (UVerticalBoxSlot* ScrollSlot = Column->AddChildToVerticalBox(ItemScroll))
		{
			ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		ItemGrid = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("ContainerItems"));
		ItemGrid->SetExplicitWrapSize(true);
		ItemGrid->SetWrapSize(WrapSizeForWidth(static_cast<float>(DefaultSize.X) - 120.0f));
		ItemGrid->SetInnerSlotPadding(FVector2D(SlotGap, SlotGap));
		ItemScroll->AddChild(ItemGrid);
		EmptyState = WidgetTree->ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(),
			TEXT("ContainerEmpty"));
		EmptyState->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* EmptySlot = Column->AddChildToVerticalBox(EmptyState))
		{
			EmptySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		// The loot items' menu (P3-20d): a zero-size anchor in the tree, shown above every window while open.
		ItemMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ContainerItemMenu"));
		ItemMenu->OnItemChosen().AddUObject(this, &UAcExternalContainerWidget::HandleItemMenuChosen);
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(ItemMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	if (!IsDesignTime() && !IsTemplate())
	{
		ApplyTheme();
	}
	return Super::RebuildWidget();
}

#undef LOCTEXT_NAMESPACE
