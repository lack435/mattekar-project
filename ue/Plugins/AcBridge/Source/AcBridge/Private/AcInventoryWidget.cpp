#include "AcInventoryWidget.h"
#include "AcUiZBands.h"
#include "AcHudVisibility.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcWorldDrop.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcExternalContainerWidget.h"
#include "AcInventoryItemWidget.h"
#include "AcLegacyViewDomain.h"
#include "AcShellGamepad.h"
#include "AcStagedItemDragOperation.h"
#include "AcWorldObjectDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "MattekarSettingsSubsystem.h"

#include "AcBridgeLog.h"
#include "AcInventoryDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/WrapBox.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiSection.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace
{
	bool IsInventoryTransferAction(int32 Action)
	{
		switch (Action)
		{
		case AC_INVENTORY_ACTION_EQUIP_EXACT:
		case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
		case AC_INVENTORY_ACTION_STOW:
		case AC_INVENTORY_ACTION_MOVE_EXACT:
		case AC_INVENTORY_ACTION_MERGE:
		case AC_INVENTORY_ACTION_SPLIT:
		case AC_INVENTORY_ACTION_SPLIT_FROM_WORLD:
		case AC_INVENTORY_ACTION_TAKE_PREFERRED:
		case AC_INVENTORY_ACTION_TAKE_EXACT:
		case AC_INVENTORY_ACTION_GIVE:
		case AC_INVENTORY_ACTION_DROP:
		case AC_INVENTORY_ACTION_STORE_EXACT:
		case AC_INVENTORY_ACTION_PLACE_HOOK_EXACT:
		case AC_INVENTORY_ACTION_EQUIP_SLOT:
			return true;
		default:
			return false;
		}
	}

	void PlayInventoryCue(UAcInventoryWidget& Widget, EAcInterfaceSoundCue Cue)
	{
		if (UWorld* World = Widget.GetWorld())
		{
			if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcAudioDomain* Audio = Bridge->GetDomain<UAcAudioDomain>())
				{
					Audio->PlayInterfaceSound(Cue);
				}
			}
		}
	}
}

TSharedRef<SWidget> UAcInventoryWorldDropTarget::RebuildWidget()
{
	if (WidgetTree != nullptr)
	{
		// The full-viewport drop surface is input only. Its box has no Slate paint of its own.
		USizeBox* Surface = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("InventoryWorldDropSurface"));
		Surface->SetVisibility(ESlateVisibility::Visible);
		WidgetTree->RootWidget = Surface;
	}
	const TSharedRef<SWidget> DropSurface = Super::RebuildWidget();
	// The outer box receives UWidget::SetVisibility updates from drag start/finish. The inner
	// gate retains its bound ShowHUD attribute independently of those ordinary state changes.
	return SNew(SBox)
		[
			SNew(SBox)
			.Visibility(TAttribute<EVisibility>::Create(
				TAttribute<EVisibility>::FGetter::CreateUObject(
					this, &UAcInventoryWorldDropTarget::GetShowHudVisibility)))
			[
				DropSurface
			]
		];
}

EVisibility UAcInventoryWorldDropTarget::GetShowHudVisibility() const
{
	UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLegacyViewDomain* View = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
	return View && View->IsRetailUiHosted() ? EVisibility::SelfHitTestInvisible : AcHudVisibility::ForWorld(World);
}

bool UAcInventoryWorldDropTarget::NativeOnDrop(const FGeometry& InGeometry,
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	(void)InGeometry;
	(void)InDragDropEvent;
	return Owner != nullptr && Owner->DropInventoryOperationToWorld(
		InOperation, InDragDropEvent.GetScreenSpacePosition());
}

bool UAcInventoryWidget::IsPointerOverMultiItemDropTarget(
	const FVector2D& ScreenPosition) const
{
	// The topmost window under the pointer takes the drop, so it decides: one that keeps a whole
	// selection says so for itself (the Inventory, the loot window storing it, the Vendor selling it,
	// Crafting staging it). Over any other window, or over none (the world), one item is dropped.
	const UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (!WindowManager)
	{
		return TakesDroppedSelectionAt(ScreenPosition);
	}
	const TArray<UAcHudPanel*> BottomFirst = WindowManager->GetStack();
	for (int32 Index = BottomFirst.Num() - 1; Index >= 0; --Index)
	{
		const UAcHudPanel* Panel = BottomFirst[Index];
		if (Panel && Panel->IsPointerOverShownFrame(ScreenPosition))
		{
			return Panel->TakesDroppedSelectionAt(ScreenPosition);
		}
	}
	return false;
}

bool UAcInventoryWidget::TakesDroppedSelectionAt(const FVector2D& ScreenPosition) const
{
	return bInventoryOpen && IsPointerOverShownFrame(ScreenPosition);
}

void UAcInventoryWidget::SetInventoryDomain(UAcInventoryDomain* InDomain)
{
	Domain = InDomain;
}

void UAcInventoryWidget::HandleBulkMoveStopped(bool bCompleted)
{
	if (bCompleted)
	{
		BulkSelectedIids.Reset();
		SelectedItemIid = 0;
		SelectionAnchorIid = 0;
		bSelectionMode = false;
	}
	ApplyOperationStatus();
}

void UAcInventoryWidget::SetInventoryOpen(bool bOpen)
{
	bInventoryOpen = bOpen;
	if (bOpen)
	{
		ApplyPendingOriginalViewAppearance();
		ApplyModel();
	}
	else
	{
		// Nothing of a closed window keeps asking or stays open: its question, its menu, its
		// selection mode, its search (a filter kept hidden would greet the next opening as a pack with
		// items gone), a refusal of something tried before (#9801). A running combine or move carries on; its
		// outcome shows when it reopens.
		ClearPrompt();
		ClearRefusal();
		CloseMenus();
		SearchText.Reset();
		if (SearchField != nullptr)
		{
			SearchField->SetText(FText::GetEmpty());
		}
		BulkSelectedIids.Reset();
		SelectionAnchorIid = 0;
		bSelectionMode = false;
		RefreshSelectionPresentation();
		SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcInventoryWidget::RefreshPresentationPreferences()
{
	// The grid shows the packs (or every pack as one); a view saved while the Equipment tab was open reads
	// as the grid's, and the doll band keeps the player's own open or collapsed state.
	CurrentView = ItemsView();
	ApplyViewPreferences();
	if (DollSection != nullptr)
	{
		DollSection->SetExpanded(IsEquipmentOpen());
	}
	ApplyDollMode();
	InvalidateContent();
	ApplyModel();
}

UAcInventoryWidget::UAcInventoryWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Inventory");
}

void UAcInventoryWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (ItemScroll)
	{
		// #2475: a pack that comes to scroll, or stops, keeps the grid's width.
		GridBarRoom = KeepScrollBarRoom(*ItemScroll);
	}
	if (PackScroll)
	{
		// #2475 / #8710: the pack column starts scrolling when the window shrinks to its content; keep its bar's room.
		KeepScrollBarRoom(*PackScroll);
	}
	BoundModel = Domain ? Domain->GetModel() : nullptr;
	CurrentView = ItemsView();
	ApplyViewPreferences();
	if (DollSection != nullptr)
	{
		DollSection->SetExpanded(IsEquipmentOpen());
	}
	ApplyDollMode();
	if (BoundModel != nullptr)
	{
		BoundModel->OnInventoryChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleInventoryChanged);
		BoundModel->OnOperationResult.AddUniqueDynamic(this, &UAcInventoryWidget::HandleOperationResult);
		BoundModel->OnExternalContainerChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleExternalContainerChanged);
		BoundModel->OnVendorChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleVendorChanged);
	}
	ApplyModel();
	AcShellGamepad::FollowDevice(*this, [this]() { RebuildDoll(); });
	if (WorldDropTarget == nullptr && GetWorld() != nullptr &&
		GEngine != nullptr && GEngine->GameViewport != nullptr)
	{
		WorldDropTarget = CreateWidget<UAcInventoryWorldDropTarget>(
			GetWorld(), UAcInventoryWorldDropTarget::StaticClass());
		if (WorldDropTarget != nullptr)
		{
			WorldDropTarget->SetInventoryOwner(this);
			WorldDropTarget->AddToViewport(AcUiZBands::WorldDropTarget);
			WorldDropTarget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	// The burden meter, the pack plates and the scroll bars are painted through setters the
	// palette registries cannot reach; repaint them on a live contrast, Text Scale or theme change.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		ApplyTheme();
		// The palette changed but the inventory did not, so the content key is
		// identical. Force the rebuild or every slot keeps its old-palette colours.
		InvalidateContent();
		ApplyModel();
	});
}

void UAcInventoryWidget::NativeDestruct()
{
	// Close menus first so the invariant "no menu outlives the widget it targets" does
	// not depend on Slate's destruction timing. Bridge loss and PIE end both destroy
	// these widgets through here; Slate would very likely dismiss the popup anyway, but
	// relying on that makes the lifecycle rule implicit and unverifiable.
	CloseMenus();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	ClearPrompt();
	if (ActiveWorldDrag != nullptr)
	{
		ActiveWorldDrag->OnDrop.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
		ActiveWorldDrag->OnDragCancelled.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
		ActiveWorldDrag = nullptr;
	}
	EndDollDragFeedback();
	if (WorldDropTarget != nullptr)
	{
		WorldDropTarget->RemoveFromParent();
		WorldDropTarget = nullptr;
	}
	if (BoundModel != nullptr)
	{
		BoundModel->OnInventoryChanged.RemoveDynamic(this, &UAcInventoryWidget::HandleInventoryChanged);
		BoundModel->OnOperationResult.RemoveDynamic(this, &UAcInventoryWidget::HandleOperationResult);
		BoundModel->OnExternalContainerChanged.RemoveDynamic(this, &UAcInventoryWidget::HandleExternalContainerChanged);
		BoundModel->OnVendorChanged.RemoveDynamic(this, &UAcInventoryWidget::HandleVendorChanged);
	}
	BoundModel = nullptr;
	if (BoundSettings != nullptr)
	{
		BoundSettings->OnSettingsChanged.RemoveDynamic(this, &UAcInventoryWidget::HandleSettingsModelChanged);
		BoundSettings = nullptr;
	}
	SearchText.Reset();
	BulkSelectedIids.Reset();
	SelectionAnchorIid = 0;
	bSelectionMode = false;
	Domain = nullptr;
	Super::NativeDestruct();
}

void UAcInventoryWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	RefreshStackQuestion();
}

FVector2D UAcInventoryWidget::GetEffectiveResizeMinimumSize() const
{
	const FVector2D Base = Super::GetEffectiveResizeMinimumSize();
	if (LastMeasuredOverhead > 1.0f)
	{
		// Keep at least one grid row visible under the current chrome (and at least Base.Y so Burden + packs fit).
		const double RowMin = FMath::CeilToDouble(static_cast<double>(LastMeasuredOverhead) +
			static_cast<double>(CurrentIconSize));
		return FVector2D(Base.X, FMath::Max(Base.Y, RowMin));
	}
	const double Fallback = IsEquipmentOpen() ? FMath::Max(Base.Y, 396.0) : Base.Y;
	return FVector2D(Base.X, FMath::Max(Fallback, static_cast<double>(UnmeasuredMinFloor)));
}

bool UAcInventoryWidget::NativeSettleMeasure()
{
	// The grid takes as many columns as its width holds, as this paint lays it out: a resize reflows it (no item is
	// rebuilt). Its empty slots are the pack's free room, whatever the view holds. #8710: while the player has not
	// manually resized the window, its height fits its occupied rows up to the default height.
	if (IsRetailWindowShown())
	{
		return false;
	}
	FGeometry FrameGeometry;
	const bool bHasFrame = InventoryFrame != nullptr && FindSettleGeometry(*InventoryFrame, FrameGeometry);
	FGeometry Scroll;
	const bool bScrollVisible = ItemScroll != nullptr && ItemScroll->IsVisible() && FindSettleGeometry(*ItemScroll, Scroll);
	bool bChanged = false;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Inventory"));
	const float MaxAutoHeight = static_cast<float>(Descriptor != nullptr && Descriptor->DefaultSize.Y > 0.0
		? Descriptor->DefaultSize.Y : AcInventoryWidgetParts::FallbackSize.Y);
	const auto GrowToMeasureOverhead = [this, &FrameGeometry, MaxAutoHeight]() -> bool
	{
		// When Equipment re-expands from a short collapsed height (especially at large text scale / 64px icons),
		// chrome can exceed the 396px fallback and keep ItemScroll at 0px. Step upward by one icon row (capped at
		// MaxAutoHeight) until ItemScroll has measurable height (> 1px), never overshooting overhead + 1 row.
		// Raising UnmeasuredMinFloor also advances GetEffectiveResizeMinimumSize() so a docked host solver
		// grows the applied frame (or re-docks the guest) on the next tick instead of stalling at 396px.
		const float CurrentHeight = static_cast<float>(FrameGeometry.GetLocalSize().Y);
		const float FloorHeight = static_cast<float>(GetEffectiveResizeMinimumSize().Y);
		const float Step = static_cast<float>(FMath::Max(CurrentIconSize, 32));
		const float NextHeight = FMath::Min(MaxAutoHeight,
			FMath::Max(FloorHeight, FMath::CeilToFloat(CurrentHeight + Step)));
		if (NextHeight <= CurrentHeight + 0.5f)
		{
			return false;
		}
		if (NextHeight > UnmeasuredMinFloor + 0.5f)
		{
			UnmeasuredMinFloor = NextHeight;
		}
		if (ClampPlayerHeightToMinimum(NextHeight) || ApplyContentFittedHeight(NextHeight))
		{
			RequestLayoutSettle();
			return true;
		}
		return false;
	};
	if (bScrollVisible)
	{
		const FVector2D Size(Scroll.GetLocalSize());
		if (Size.X > 0.0)
		{
			const int32 Columns = ColumnsForWidth(static_cast<float>(Size.X));
			if (!bListStyle && Columns != GridColumns)
			{
				GridColumns = Columns;
				RelayoutGrid();
				UpdateEmptyCells();
				bChanged = true;
			}
		}
		if (bHasFrame && Size.Y > 1.0)
		{
			LastMeasuredOverhead = FMath::Max(0.0f, static_cast<float>(FrameGeometry.GetLocalSize().Y - Size.Y));
			UnmeasuredMinFloor = 0.0f;
		}
	}
	else if (bHasFrame && NoMatchState != nullptr && NoMatchState->IsVisible())
	{
		FGeometry EmptyGeometry;
		if (FindSettleGeometry(*NoMatchState, EmptyGeometry) && EmptyGeometry.GetLocalSize().Y > 1.0)
		{
			LastMeasuredOverhead = FMath::Max(0.0f,
				static_cast<float>(FrameGeometry.GetLocalSize().Y - EmptyGeometry.GetLocalSize().Y));
			UnmeasuredMinFloor = 0.0f;
		}
	}
	else
	{
		return bHasFrame && GrowToMeasureOverhead();
	}
	if (LastMeasuredOverhead > 1.0f)
	{
		float DesiredContentHeight = 0.0f;
		int32 TotalRows = 1;
		if (!bScrollVisible && NoMatchState != nullptr)
		{
			DesiredContentHeight = FMath::Max(
				static_cast<float>(CurrentIconSize) + AcInventoryWidgetParts::SlotBottomPadding,
				static_cast<float>(NoMatchState->GetDesiredSize().Y));
		}
		else
		{
			int32 OccupiedRows = 1;
			if (bListStyle)
			{
				OccupiedRows = FMath::Max(1, ItemWidgets.Num());
				TotalRows = FMath::Max(OccupiedRows, ItemWidgets.Num() + (ActiveEmptyCells > 0 ? 1 : 0));
			}
			else
			{
				int32 MaxItemRow = 0;
				for (const UAcInventoryItemWidget* Widget : ItemWidgets)
				{
					if (const UUniformGridSlot* GridSlot = Widget != nullptr ? Cast<UUniformGridSlot>(Widget->Slot) : nullptr)
					{
						MaxItemRow = FMath::Max(MaxItemRow, GridSlot->GetRow());
					}
				}
				OccupiedRows = ItemWidgets.IsEmpty() ? 1 : MaxItemRow + 1;
				// Under ACUI (32-unit dropdowns and the chain scrollbar's end caps), keep at least 3 rows in Main
				// pack so the chain scrollbar's caps and thumb never crush together; Mattekar/Classic stay at exact
				// occupied rows (#8710).
				if (AcUiTheme::Get().Refs.Size.DropdownHeight > 0.0f)
				{
					OccupiedRows = FMath::Max(OccupiedRows, 3);
				}
				int32 MaxGridRow = MaxItemRow;
				for (int32 Index = 0; Index < ActiveEmptyCells && Index < EmptyCellPool.Num(); ++Index)
				{
					if (const UUniformGridSlot* GridSlot = EmptyCellPool[Index] != nullptr
						? Cast<UUniformGridSlot>(EmptyCellPool[Index]->Slot) : nullptr)
					{
						MaxGridRow = FMath::Max(MaxGridRow, GridSlot->GetRow());
					}
				}
				TotalRows = FMath::Max(OccupiedRows, MaxGridRow + 1);
			}
			const bool bHasOverflowRows = TotalRows > OccupiedRows;
			// Exact whole rows when more empty/item rows continue below (avoids a peeking cut-off sliver);
			// full 14-unit ACUI glow clearance inside the scroll box when the last occupied row is the bottom.
			DesiredContentHeight = static_cast<float>(OccupiedRows * CurrentIconSize) +
				(bHasOverflowRows ? 0.0f : AcInventoryWidgetParts::SlotBottomPadding);
		}
		const float TargetHeight = FMath::Min(MaxAutoHeight, FMath::CeilToFloat(LastMeasuredOverhead + DesiredContentHeight));
		const bool bFittedNow = ApplyContentFittedHeight(TargetHeight);
		const bool bClampedNow = !bFittedNow && ClampPlayerHeightToEffectiveMinimum();
		if (bFittedNow || bClampedNow)
		{
			bChanged = true;
		}
		if (bScrollVisible)
		{
			if (UScrollBoxSlot* GridScrollSlot = ItemGrid != nullptr ? Cast<UScrollBoxSlot>(ItemGrid->Slot) : nullptr)
			{
				// Only pad inside ItemScroll when a grid actually scrolls; clear it in list mode and when rows fit.
				float ViewHeight = static_cast<float>(Scroll.GetLocalSize().Y);
				if (bFittedNow)
				{
					ViewHeight = FMath::Max(0.0f, TargetHeight - LastMeasuredOverhead);
				}
				else if (bClampedNow)
				{
					ViewHeight = FMath::Max(0.0f, static_cast<float>(GetEffectiveResizeMinimumSize().Y) - LastMeasuredOverhead);
				}
				const bool bGridScrolls = !bListStyle &&
					static_cast<float>(TotalRows * CurrentIconSize) > ViewHeight - 1.0f;
				const float DesiredBottomPadding = bGridScrolls ? AcInventoryWidgetParts::SlotBottomPadding : 0.0f;
				if (!FMath::IsNearlyEqual(GridScrollSlot->GetPadding().Bottom, DesiredBottomPadding, 0.1f))
				{
					GridScrollSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, DesiredBottomPadding));
					bChanged = true;
				}
			}
		}
	}
	else if (bHasFrame && GrowToMeasureOverhead())
	{
		bChanged = true;
	}
	return bChanged;
}

void UAcInventoryWidget::SelectContainer(int64 ContainerIid)
{
	SelectedContainerIid = ContainerIid;
	SelectedItemIid = BoundModel != nullptr && ContainerIid != BoundModel->GetPlayerIid()
		? ContainerIid : 0;
	ApplyPackSelection();
	ApplyViewPreferences();
	RebuildItems();
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::SelectItem(int64 Iid)
{
	SelectedItemIid = Iid;
	RefreshSelectionPresentation();
}

bool UAcInventoryWidget::SelectItemFromInput(
	int64 Iid, bool bCtrlDown, bool bShiftDown)
{
	SelectedItemIid = Iid;
	bool bSingle = false;
	if (bShiftDown && SelectionAnchorIid != 0 && BoundModel != nullptr)
	{
		bSelectionMode = true;
		const TArray<FAcUiInventoryItem> Visible = BoundModel->GetViewItems(
			CurrentView, SelectedContainerIid, CurrentSort, CurrentFilter,
			SearchText);
		const int32 AnchorIndex = Visible.IndexOfByPredicate(
			[this](const FAcUiInventoryItem& Item)
			{
				return Item.Iid == SelectionAnchorIid;
			});
		const int32 ClickedIndex = Visible.IndexOfByPredicate(
			[Iid](const FAcUiInventoryItem& Item)
			{
				return Item.Iid == Iid;
			});
		if (AnchorIndex != INDEX_NONE && ClickedIndex != INDEX_NONE)
		{
			const int32 First = FMath::Min(AnchorIndex, ClickedIndex);
			const int32 Last = FMath::Max(AnchorIndex, ClickedIndex);
			if (!bCtrlDown)
			{
				BulkSelectedIids.Reset();
			}
			for (int32 Index = First; Index <= Last; ++Index)
			{
				BulkSelectedIids.Add(Visible[Index].Iid);
			}
		}
	}
	else if (bCtrlDown || bSelectionMode)
	{
		bSelectionMode = true;
		if (BulkSelectedIids.Contains(Iid))
		{
			BulkSelectedIids.Remove(Iid);
		}
		else
		{
			BulkSelectedIids.Add(Iid);
		}
		SelectionAnchorIid = Iid;
	}
	else
	{
		SelectionAnchorIid = Iid;
		bSingle = true;
	}
	RefreshSelectionPresentation();
	return bSingle;
}

TArray<int64> UAcInventoryWidget::GetBulkSelectionArray() const
{
	TArray<int64> Result = BulkSelectedIids.Array();
	Result.Sort();
	return Result;
}

TArray<int64> UAcInventoryWidget::PrepareOwnedItemDrag(int64 Iid)
{
	if (BulkSelectedIids.Contains(Iid))
	{
		return GetBulkSelectionArray();
	}
	// An item outside the selection moves on its own: it becomes the selected item, and neither
	// the selection nor selection mode changes (a rearranging drag leaves no selection bar behind).
	SelectedItemIid = Iid;
	SelectionAnchorIid = Iid;
	RefreshSelectionPresentation();
	return TArray<int64>{Iid};
}

bool UAcInventoryWidget::FindOwnedItem(
	int64 Iid, FAcUiInventoryItem& OutItem) const
{
	return BoundModel != nullptr && BoundModel->FindItem(Iid, OutItem);
}

void UAcInventoryWidget::PruneBulkSelection()
{
	if (BoundModel == nullptr)
	{
		BulkSelectedIids.Reset();
		SelectionAnchorIid = 0;
		return;
	}
	for (auto It = BulkSelectedIids.CreateIterator(); It; ++It)
	{
		FAcUiInventoryItem Item;
		if (!BoundModel->FindItem(*It, Item) || Item.bWielded ||
			Item.bContainerSlot)
		{
			It.RemoveCurrent();
		}
	}
	if (SelectionAnchorIid != 0)
	{
		FAcUiInventoryItem Anchor;
		if (!BoundModel->FindItem(SelectionAnchorIid, Anchor))
		{
			SelectionAnchorIid = 0;
		}
	}
}

void UAcInventoryWidget::RefreshSelectionPresentation()
{
	// The selected item's ring; in selection mode each grid item's corner mark, checked when chosen;
	// an item a request is on (a move, a use from the shortcut bar, a sale), faded until it lands (#2687). On the doll a
	// worn item is ringed in every place it covers (ADR 0017 s12) and never takes a selection mark.
	const auto IsPending = [this](int64 Iid) { return BoundModel != nullptr && BoundModel->IsItemRequestPending(Iid); };
	for (UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Widget != nullptr)
		{
			const int64 Iid = Widget->GetItemIid();
			Widget->SetSelected(Iid == SelectedItemIid);
			Widget->SetCheckMark(!bSelectionMode ? EAcUiItemSlotCheck::None
				: BulkSelectedIids.Contains(Iid) ? EAcUiItemSlotCheck::Checked : EAcUiItemSlotCheck::Hollow);
			Widget->SetPending(IsPending(Iid));
		}
	}
	for (UAcInventoryItemWidget* Widget : DollWidgets)
	{
		if (Widget != nullptr)
		{
			const int64 Iid = Widget->GetItemIid();
			Widget->SetSelected(Iid != 0 && Iid == SelectedItemIid);
			Widget->SetPending(IsPending(Iid));
		}
	}
	if (SelectionBar != nullptr)
	{
		const ESlateVisibility Wanted = bSelectionMode ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (SelectionBar->GetVisibility() != Wanted)
		{
			SelectionBar->SetVisibility(Wanted);
			RequestLayoutSettle();
		}
	}
	if (SelectionCount != nullptr)
	{
		SelectionCount->SetText(FText::Format(
			LOCTEXT("SelectionCount", "{0}|plural(one=1 item selected,other={0} items selected)"),
			BulkSelectedIids.Num()));
	}
	const bool bHasSelection = !BulkSelectedIids.IsEmpty();
	const bool bComplete = BoundModel != nullptr && BoundModel->IsComplete();
	if (SelectAllButton != nullptr)
	{
		SelectAllButton->SetIsEnabled(bSelectionMode && bComplete);
	}
	if (MoveSelectedButton != nullptr)
	{
		const FAcInventoryBulkMoveStatus Status = Domain != nullptr
			? Domain->GetBulkMoveStatus() : FAcInventoryBulkMoveStatus{};
		const bool bRunning = Status.State == EAcInventoryBulkMoveState::Running ||
			Status.State == EAcInventoryBulkMoveState::Cancelling;
		// Moving into the open pack: the pack view with a pack open, never the one-bag view.
		MoveSelectedButton->SetIsEnabled(!bRunning && bHasSelection && bComplete &&
			CurrentView == EAcInventoryView::PhysicalBags && BoundModel != nullptr && !BoundModel->IsOperationPending());
	}
	if (StoreSelectedButton != nullptr)
	{
		// Only with a container open that takes several (a hook holds one item).
		const bool bContainerOpen = Domain != nullptr && Domain->GetOpenExternalRootIid() > 0 && !Domain->IsExternalHookOpen();
		StoreSelectedButton->SetVisibility(bContainerOpen ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		const FAcInventoryBulkMoveStatus Status = Domain != nullptr ? Domain->GetBulkMoveStatus() : FAcInventoryBulkMoveStatus{};
		StoreSelectedButton->SetIsEnabled(bContainerOpen && bHasSelection && bComplete &&
			Status.State != EAcInventoryBulkMoveState::Running && Status.State != EAcInventoryBulkMoveState::Cancelling &&
			BoundModel != nullptr && !BoundModel->IsOperationPending());
	}
	if (StageSelectedButton != nullptr)
	{
		const FAcUiVendor Vendor = BoundModel != nullptr ? BoundModel->GetVendor() : FAcUiVendor{};
		const bool bVendorOpen = Vendor.bActive && Vendor.bValid && Vendor.bComplete;
		// Only with a merchant's window open (retail sells through the vendor).
		StageSelectedButton->SetVisibility(bVendorOpen ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		StageSelectedButton->SetIsEnabled(bHasSelection && bComplete && bVendorOpen && Domain != nullptr &&
			Domain->GetVendorTransactionStatus().State != EAcVendorTransactionState::Running);
	}
	if (Domain != nullptr)
	{
		Domain->RefreshStoreAction();
	}
}

bool UAcInventoryWidget::TakeExternalItemToContainer(int64 Iid, int64 ContainerIid, int32 Ordinal)
{
	if (Domain == nullptr || BoundModel == nullptr || ContainerIid <= 0)
	{
		return false;
	}
	FAcUiInventoryItem External;
	if (!BoundModel->FindExternalItem(Iid, External))
	{
		return false;
	}
	const int32 FirstFree = BoundModel->GetFirstFreeOrdinal(ContainerIid, External.bContainerSlot);
	return FirstFree >= 0 && Domain->TakeItemExact(Iid, ContainerIid, Ordinal == INDEX_NONE ? FirstFree : Ordinal);
}

bool UAcInventoryWidget::DropExternalItem(
	const UAcExternalInventoryDragOperation& Drag, int64 ContainerIid, int32 Ordinal)
{
	const FAcUiExternalContainer Source = BoundModel ? BoundModel->GetExternalContainer() : FAcUiExternalContainer{};
	const bool bSourceSessionCurrent = Source.bActive && Source.bValid && Source.bComplete &&
		Drag.SourceRootIid == Source.RootIid && Drag.SourceSessionGeneration == Source.SessionGeneration;
	bool bSubmitted = false;
	FAcUiInventoryItem Item;
	if (bSourceSessionCurrent && Domain && BoundModel->FindExternalItem(Drag.SourceIid, Item))
	{
		const int32 Quantity = Domain->GetDragQuantity(Item.Iid, Item.StackSize);
		if (IsRetailWindowShown() && !Item.bContainerSlot && Quantity > 0 && Quantity < Item.StackSize)
		{
			// A full destination can still merge; the planner checks capacity before using this place.
			const int32 Place = Ordinal == INDEX_NONE
				? FMath::Max(0, BoundModel->GetFirstFreeOrdinal(ContainerIid, false)) : Ordinal;
			bSubmitted = Domain->TakePartOfContainerStackExact(Item.Iid, Quantity, ContainerIid, Place);
		}
		else
		{
			bSubmitted = TakeExternalItemToContainer(Drag.SourceIid, ContainerIid, Ordinal);
		}
	}
	UE_LOG(LogAcInventory, Log,
		TEXT("Inventory drag: external source=0x%08X destination=0x%08X source_session_current=%s submitted=%s"),
		static_cast<uint32>(Drag.SourceIid), static_cast<uint32>(ContainerIid),
		bSourceSessionCurrent ? TEXT("true") : TEXT("false"),
		bSubmitted ? TEXT("true") : TEXT("false"));
	return bSubmitted;
}

bool UAcInventoryWidget::DropInventoryOperation(
	UDragDropOperation* Operation, int64 ContainerIid)
{
	if (const UAcExternalInventoryDragOperation* External =
		Cast<UAcExternalInventoryDragOperation>(Operation))
	{
		return DropExternalItem(*External, ContainerIid);
	}
	const UAcInventoryDragOperation* Drag =
		Cast<UAcInventoryDragOperation>(Operation);
	if (Drag == nullptr)
	{
		if (Cast<UAcStagedItemDragOperation>(Operation))
		{
			// #2009: a staged item dragged out of Salvage or Housing goes back to where it is; the Inventory
			// takes nothing from it (the drag's own window takes it out of its list).
			return false;
		}
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory drag: destination=0x%08X has no supported payload"),
			static_cast<uint32>(ContainerIid));
		return false;
	}
	int64 WornIid = 0;
	if (IsOneWornItem(Operation, WornIid))
	{
		// One worn item leaves the doll for this pack by an exact move (retail's drag from the doll to
		// a pack); the bulk planner moves only what is in the packs.
		const bool bSent = DropItemAtPackEnd(WornIid, ContainerIid);
		UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: worn source=0x%08X destination=0x%08X sent=%s"),
			static_cast<uint32>(WornIid), static_cast<uint32>(ContainerIid), bSent ? TEXT("true") : TEXT("false"));
		return true;
	}
	FAcUiInventoryItem Stack;
	if (Drag->SourceIids.Num() == 1 && BoundModel != nullptr && BoundModel->FindItem(Drag->SourceIids[0], Stack) &&
		DragSplit(Stack) > 0)
	{
		// #5403: part of one stack (the retail toolbar's split) splits off at this pack's end.
		DropItemAtPackEnd(Stack.Iid, ContainerIid);
		return true;
	}
	if (Domain == nullptr || ContainerIid <= 0 ||
		!Domain->PreviewBulkMove(Drag->SourceIids, ContainerIid))
	{
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory drag: preview rejected destination=0x%08X items=%d domain=%s"),
			static_cast<uint32>(ContainerIid), Drag->SourceIids.Num(),
			Domain != nullptr ? TEXT("ready") : TEXT("missing"));
		SetFooter(LOCTEXT("DragCantMove", "Those items can't be moved right now."), EAcUiTone::Warning);
		return true;
	}
	const FAcInventoryBulkMoveStatus Preview = Domain->GetBulkMoveStatus();
	UE_LOG(LogAcInventory, Log,
		TEXT("Inventory drag: preview destination=0x%08X selected=%d planned=%d stale=%d already=%d invalid=%d protected=%d capacity=%d"),
		static_cast<uint32>(ContainerIid), Preview.SelectedItems,
		Preview.PlannedOperations, Preview.SkippedStale,
		Preview.SkippedAlreadyThere, Preview.SkippedInvalid,
		Preview.SkippedProtected, Preview.SkippedCapacity);
	if (Preview.PlannedOperations > 0)
	{
		// Releasing the drag over a pack is the confirmation (retail's drop does not ask).
		const bool bStarted = Domain->StartBulkMove();
		UE_LOG(LogAcInventory, Log,
			TEXT("Inventory drag: bulk start destination=0x%08X started=%s"),
			static_cast<uint32>(ContainerIid),
			bStarted ? TEXT("true") : TEXT("false"));
	}
	else
	{
		Domain->CancelBulkMove();
	}
	ApplyOperationStatus();
	return true;
}

void UAcInventoryWidget::TrackWorldDrag(UDragDropOperation* Operation)
{
	if (Operation == nullptr || WorldDropTarget == nullptr)
	{
		return;
	}
	if (ActiveWorldDrag != nullptr)
	{
		ActiveWorldDrag->OnDrop.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
		ActiveWorldDrag->OnDragCancelled.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
	}
	ActiveWorldDrag = Operation;
	Operation->OnDrop.AddUniqueDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
	Operation->OnDragCancelled.AddUniqueDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
	WorldDropTarget->SetVisibility(ESlateVisibility::Visible);
}

void UAcInventoryWidget::HandleWorldDragFinished(UDragDropOperation* Operation)
{
	if (Operation != ActiveWorldDrag)
	{
		return;
	}
	Operation->OnDrop.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
	Operation->OnDragCancelled.RemoveDynamic(this, &UAcInventoryWidget::HandleWorldDragFinished);
	ActiveWorldDrag = nullptr;
	if (WorldDropTarget != nullptr)
	{
		WorldDropTarget->SetVisibility(ESlateVisibility::Collapsed);
	}
	ClearItemDropPreviews();
}

bool UAcInventoryWidget::DropInventoryOperationToWorld(
	UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	if (const UAcWorldObjectDragOperation* WorldDrag = Cast<UAcWorldObjectDragOperation>(Operation))
	{
		return DropWorldObjectToWorld(*WorldDrag, ScreenPosition);
	}
	if (UAcExternalInventoryDragOperation* ExternalDrag = Cast<UAcExternalInventoryDragOperation>(Operation))
	{
		return ExternalDrag->HandleWorldRelease(ScreenPosition);
	}
	UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (Drag == nullptr)
	{
		return false;
	}
	// Released over a window, the drag is not a world drop, whichever widget took it: a sub-pixel gap
	// on the seam between docked windows reaches this target, and must never drop the item (ADR 0046
	// P3). Consumed without a word.
	if (UAcHudPanel::IsPointerOverHud(ScreenPosition))
	{
		return true;
	}
	if (Drag->PrimaryIid <= 0 || !Drag->SourceIids.Contains(Drag->PrimaryIid))
	{
		SetFooter(LOCTEXT("DragNotSelected", "That item is no longer selected."), EAcUiTone::Warning);
		return true;
	}

	SelectItem(Drag->PrimaryIid);
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Drag->PrimaryIid, Item))
	{
		SetFooter(LOCTEXT("DragNotOwned", "You no longer have that item."), EAcUiTone::Warning);
		return true;
	}
	uint32 TargetIid = 0u;
	AcCore::FWorldDropDecision Decision;
	const bool bPlanned = PlanWorldDrop(*Drag, ScreenPosition, TargetIid, Decision);

	// Retail treats releasing a dragged item as the confirmation. Give or drop what the
	// drag carries (the whole stack, or the retail toolbar's split, #5403) immediately; the
	// explicit menu actions retain their quantity/protection prompts for players who
	// deliberately choose those commands.
	ClearPrompt();
	if (bPlanned && Decision.Route != AcCore::EWorldDropRoute::Ground && Decision.Route != AcCore::EWorldDropRoute::Give)
	{
		ApplyWorldDrop(*Drag, TargetIid, Decision);
		return true;
	}
	if (bPlanned && Decision.Route == AcCore::EWorldDropRoute::Ground)
	{
		TargetIid = 0u;
	}
	const EAcInventoryTransferAction Action = TargetIid != 0u
		? EAcInventoryTransferAction::Give : EAcInventoryTransferAction::Drop;
	FAcUiInventoryTransferRequest Request = BoundModel->MakeTransferRequest(
		Action, Item.Iid, static_cast<int64>(TargetIid), DragQuantity(Item));
	Request.bForceProtected = true;
	Request.bConfirmed = true;
	const FAcUiInventoryTransferDecision Transfer = BoundModel->EvaluateTransfer(Request);
	if (!Transfer.bAllowed || !BoundModel->SubmitTransfer(Request))
	{
		SetFooter(FText::Format(Action == EAcInventoryTransferAction::Give
			? LOCTEXT("DragGiveFailed", "Can't give {0} right now.") : LOCTEXT("DragDropFailed", "Can't drop {0} right now."),
			FText::FromString(Item.Name)), EAcUiTone::Warning);
	}
	return true;
}

bool UAcInventoryWidget::NativeOnDrop(const FGeometry& InGeometry,
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	(void)InGeometry;
	// The retail window took any drop on its slots; the rest of it is the window's ground.
	if (RetailWindow)
	{
		return DropOnGround(InOperation);
	}
	// On the paper doll's band (not on a place, which takes its own drop): a worn item stays worn, and a
	// piece of armour or clothing is worn; elsewhere on the window's ground it goes to the open pack.
	if (IsOverDollBand(InDragDropEvent.GetScreenSpacePosition()))
	{
		return DropOnDollBand(InOperation, InDragDropEvent.GetScreenSpacePosition());
	}
	// One item dropped on the grid goes where the pointer is (a gap, a row's end, below the last
	// row); anything else, or anywhere else in the window, moves into the open pack.
	return DropOnGrid(InOperation, InDragDropEvent.GetScreenSpacePosition()) || DropOnGround(InOperation);
}

void UAcInventoryWidget::RefreshItemIcons(const TSet<uint32>* ChangedIcons)
{
	if (OriginalViewAppearance && ChangedIcons)
	{
		return;
	}
	// ADR 0017 P9a: this used to call RebuildTabs(), so every icon that finished
	// loading tore down and recreated the whole pack strip. On a cold start with N
	// distinct container icons that is N teardowns, each destroying transient state
	// the strip owns -- active pack, an open context menu, and an in-progress drag.
	// Both packs and slots now swap the texture in place.
	if (Domain && !OriginalViewAppearance)
	{
		// A drag verdict's art still building retries here, as every icon does.
		Domain->PrewarmDropVerdictArt();
	}
	for (int32 Index = 0; Index < ActivePackCount && Index < PackSlots.Num() && Index < PackItems.Num(); ++Index)
	{
		if (PackSlots[Index] != nullptr)
		{
			PackSlots[Index]->SetArt(ResolvePackArt(PackItems[Index]));
		}
	}
	for (const TArray<TObjectPtr<UAcInventoryItemWidget>>* Shown : {&ItemWidgets, &DollWidgets})
	{
		for (UAcInventoryItemWidget* Widget : *Shown)
		{
			// A slot re-applies its whole item, so a full pack refreshed on every icon that lands crawls.
			if (Widget != nullptr && (ChangedIcons == nullptr || Widget->DrawsAnyIcon(*ChangedIcons)))
			{
				Widget->RefreshIcon();
			}
		}
	}
	// Retail's sell-state art that has just loaded replaces the kit's mark.
	ApplySellStagedMarks();
}

UTexture2D* UAcInventoryWidget::ResolveItemIcon(int64 Did, bool bRequired) const
{
	return Domain && Did > 0 && Did <= 0xFFFFFFFFll
		? Domain->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
}

void UAcInventoryWidget::HandleInventoryChanged()
{
	ApplyModel();
	CloseStaleItemMenu();
}

void UAcInventoryWidget::HandleExternalContainerChanged()
{
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::NoteItemHovered(int64 Iid, bool bHovered)
{
	if (Domain != nullptr)
	{
		Domain->NoteItemHovered(Iid, bHovered);
	}
}

void UAcInventoryWidget::PlayOperationCue(const FAcUiInventoryOperationResult& Result)
{
	if (!IsInventoryTransferAction(Result.Action))
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		PlayInventoryCue(*this, EAcInterfaceSoundCue::InventoryDrop);
	}
	else if (AcInventoryHelpers::IsGiftExamined(Result))
	{
		return;
	}
	else if (Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE)
	{
		PlayInventoryCue(*this, EAcInterfaceSoundCue::InventoryInvalidDrop);
	}
}

#undef LOCTEXT_NAMESPACE
