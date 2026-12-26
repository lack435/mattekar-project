#include "AcCraftingWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcCraftingDomain.h"
#include "AcCraftingModel.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidget.h"
#include "AcInventoryDomain.h"
#include "AcGamepadWindow.h"
#include "AcShellGamepad.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcSettingsModel.h"
#include "AcStagedItemDragOperation.h"
#include "AcTargetedUseDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiInventoryModel.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarCrafting"

/** Room kept for the scroll bar, so the slots never re-wrap when the bar appears. */
static constexpr float GAcCraftingScrollBarAllowance = 14.0f;
/** The results list's tallest: past it the list scrolls and the slots keep their room. */
static constexpr float GAcCraftingHistoryMaxHeight = 96.0f;
/** The results list's shortest while it shows: a short window gives it up for the slots' one row. */
static constexpr float GAcCraftingHistoryMinHeight = 18.0f;
/** Wider than any footer: a pending question takes all the width the frame gives its actions. */
static constexpr float GAcCraftingPromptMinWidth = 4096.0f;
static const FName GAcCraftingSalvageMultipleId(TEXT("gameplay.salvage_multiple"));

UAcCraftingWidget::UAcCraftingWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("CraftingSalvage");
}

void UAcCraftingWidget::SetCraftingDomain(UAcCraftingDomain* InDomain)
{
	Domain = InDomain;
}

void UAcCraftingWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { ApplyModel(); });
	CraftingModel = Domain ? Domain->GetModel() : nullptr;
	InventoryDomain = Domain ? Domain->GetInventoryDomain() : nullptr;
	InventoryModel = Domain ? Domain->GetInventoryModel() : nullptr;
	SettingsModel = InventoryDomain ? InventoryDomain->GetSettingsModel() : nullptr;
	if (InventoryDomain != nullptr)
	{
		// The Inventory's grid asks this session which items to dim while it is open.
		InventoryDomain->SetSalvageSource(Domain);
		InventoryDomain->OnItemIconsChanged().RemoveAll(this);
		InventoryDomain->OnItemIconsChanged().AddUObject(this, &UAcCraftingWidget::HandleItemIconsChanged);
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
		InventoryDomain->OnItemIconSizeChanged().AddUObject(this, &UAcCraftingWidget::HandleItemIconSizeChanged);
	}
	UpdateObservedSalvagePolicy();
	if (CraftingModel)
	{
		CraftingModel->OnCraftingChanged.AddUniqueDynamic(this, &UAcCraftingWidget::HandleCraftingChanged);
	}
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.AddUniqueDynamic(this, &UAcCraftingWidget::HandleInventoryChanged);
	}
	if (SettingsModel)
	{
		SettingsModel->OnSettingsChanged.AddUniqueDynamic(this, &UAcCraftingWidget::HandleSettingsChanged);
	}
	ApplyTheme();
	ApplyModel();
	// The scroll bars paint through setters the palette registries cannot reach, and the slots carry
	// the art they were built with; the kit controls repaint themselves.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		ApplyTheme();
		ApplyModel();
	});
}

void UAcCraftingWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (CraftingModel)
	{
		CraftingModel->OnCraftingChanged.RemoveDynamic(this, &UAcCraftingWidget::HandleCraftingChanged);
	}
	if (InventoryModel)
	{
		InventoryModel->OnInventoryChanged.RemoveDynamic(this, &UAcCraftingWidget::HandleInventoryChanged);
	}
	if (SettingsModel)
	{
		SettingsModel->OnSettingsChanged.RemoveDynamic(this, &UAcCraftingWidget::HandleSettingsChanged);
	}
	CraftingModel = nullptr;
	InventoryModel = nullptr;
	SettingsModel = nullptr;
	// No menu outlives its window, and no dimming outlives the session's window.
	if (SettingsMenu != nullptr)
	{
		SettingsMenu->Close();
	}
	if (InventoryDomain != nullptr && InventoryDomain->GetSalvageSource() == Domain)
	{
		InventoryDomain->SetSalvageSource(nullptr);
		if (UAcInventoryWidget* Inventory = InventoryDomain->GetInventoryWidget())
		{
			Inventory->RefreshSalvageDimming();
		}
	}
	if (InventoryDomain != nullptr)
	{
		InventoryDomain->OnItemIconsChanged().RemoveAll(this);
		InventoryDomain->OnItemIconSizeChanged().RemoveAll(this);
	}
	InventoryDomain = nullptr;
	bObservedSalvagePolicyInitialized = false;
	Domain = nullptr;
	Super::NativeDestruct();
}

bool UAcCraftingWidget::NativeSettleMeasure()
{
	// The slots wrap at the scroll box's width and the empty slots follow its height, as this paint lays it out: a
	// resize reflows them.
	FGeometry Scroll;
	if (!SlotScroll || !SlotGrid || !FindSettleGeometry(*SlotScroll, Scroll))
	{
		return false;
	}
	bool bChanged = false;
	const int32 SlotSize = GetSlotIconSize();
	const FVector2D Size(Scroll.GetLocalSize());
	if (Size.X > 0.0)
	{
		const float Wrap = FMath::Max(static_cast<float>(SlotSize), static_cast<float>(Size.X) - GAcCraftingScrollBarAllowance);
		if (FMath::Abs(Wrap - SlotGrid->GetWrapSize()) > 0.5f)
		{
			SlotGrid->SetWrapSize(Wrap);
			bChanged = true;
		}
	}
	SlotViewHeight = static_cast<float>(Size.Y);
	// A window resized down toward one row keeps that row: the results list above the footer gives up its height
	// first (to one line, scrolling), and takes it back as the window grows. The list's new height, and so the
	// slots' view, follow from its text's height, so this pass counts the rows the view will have.
	FGeometry History;
	if (HistoryFrame && HistoryText && HistoryFrame->IsVisible() && FindSettleGeometry(*HistoryFrame, History))
	{
		const float Shown = static_cast<float>(History.GetLocalSize().Y);
		const float Cap = FMath::Clamp(Shown + SlotViewHeight - static_cast<float>(SlotSize),
			GAcCraftingHistoryMinHeight, GAcCraftingHistoryMaxHeight);
		if (FMath::Abs(Cap - HistoryFrame->GetMaxDesiredHeight()) > 0.5f)
		{
			HistoryFrame->SetMaxDesiredHeight(Cap);
			const float Lines = static_cast<float>(HistoryText->GetDesiredSize().Y);
			SlotViewHeight = FMath::Max(0.0f, SlotViewHeight + Shown - FMath::Min(Lines, Cap));
			bChanged = true;
		}
	}
	if (ViewColumns() != CountedColumns || ViewRows() != CountedRows || SlotSize != CountedSlotSize)
	{
		ApplyEmptySlots();
		bChanged = true;
	}
	return bChanged;
}

int32 UAcCraftingWidget::GetSlotIconSize() const
{
	return InventoryDomain != nullptr ? InventoryDomain->GetItemIconSize() : AcInventoryWidgetParts::DefaultIconSize;
}

void UAcCraftingWidget::HandleItemIconSizeChanged()
{
	ApplyModel();
}

int32 UAcCraftingWidget::ViewColumns() const
{
	const int32 SlotSize = GetSlotIconSize();
	return SlotGrid != nullptr
		? FMath::Max(1, FMath::FloorToInt32((SlotGrid->GetWrapSize() + 0.5f) / SlotSize)) : 1;
}

int32 UAcCraftingWidget::ViewRows() const
{
	const int32 SlotSize = GetSlotIconSize();
	return SlotScroll != nullptr
		? FMath::Max(0, FMath::FloorToInt32(SlotViewHeight / SlotSize)) : 0;
}

void UAcCraftingWidget::HandleCraftingChanged()
{
	if (!bStagingDropInProgress)
	{
		ApplyModel();
	}
}

void UAcCraftingWidget::HandleInventoryChanged()
{
	ApplyModel();
}

void UAcCraftingWidget::HandleItemIconsChanged()
{
	// The staged slots swap their art in place; nothing else here shows item art.
	for (UAcInventoryItemWidget* Widget : StagedWidgets)
	{
		if (Widget != nullptr)
		{
			Widget->RefreshIcon();
		}
	}
}

void UAcCraftingWidget::HandleSettingsChanged()
{
	UpdateObservedSalvagePolicy();
	SyncOptions();
	ApplyModel();
}

bool UAcCraftingWidget::UpdateObservedSalvagePolicy()
{
	bool bAvailable = false;
	bool bValue = false;
	if (SettingsModel != nullptr && SettingsModel->IsGameplayAvailable())
	{
		bAvailable = SettingsModel->GetGameplayCommittedValue(GAcCraftingSalvageMultipleId, bValue);
	}
	const bool bChanged = bObservedSalvagePolicyInitialized &&
		(bAvailable != bObservedSalvagePolicyAvailable || (bAvailable && bValue != bObservedSalvagePolicy));
	bObservedSalvagePolicyInitialized = true;
	bObservedSalvagePolicyAvailable = bAvailable;
	bObservedSalvagePolicy = bValue;
	return bChanged;
}

void UAcCraftingWidget::SetNote(const FText& Text, EAcUiTone Tone)
{
	Note = Text;
	NoteTone = Tone;
	NoteStatus = CraftingModel != nullptr ? CraftingModel->GetStatusMessage() : FString();
	ApplyFooter();
	ApplyHistory();
}

void UAcCraftingWidget::HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	ClearForTooling();
}

void UAcCraftingWidget::ClearForTooling()
{
	if (Domain == nullptr || CraftingModel == nullptr || Domain->IsOperationPending())
	{
		return;
	}
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	Domain->ClearStaging();
}

void UAcCraftingWidget::HandleSubmitClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	SubmitForTooling();
}

bool UAcCraftingWidget::IsConfirmationPending() const
{
	return Prompt != nullptr && Prompt->IsPending();
}

void UAcCraftingWidget::SubmitForTooling()
{
	if (Domain == nullptr || CraftingModel == nullptr || Prompt == nullptr)
	{
		return;
	}
	FText Text;
	const EAcCraftingSubmit Outcome = Domain->SubmitSalvage(false, Text);
	if (Outcome == EAcCraftingSubmit::Submitted)
	{
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
		ApplyModel();
		return;
	}
	if (Outcome != EAcCraftingSubmit::NeedsConfirmation)
	{
		SetNote(Text, EAcUiTone::Warning);
		return;
	}
	// ADR 0040's destructive confirmation, asked in place of Clear and Salvage.
	SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	AskedStaging = CraftingModel->GetStagedIids();
	Prompt->SetCancelLabel(LOCTEXT("Keep", "Keep"));
	Prompt->Ask(Text, LOCTEXT("SalvageConfirm", "Salvage"), EAcUiButtonRole::Destructive, FAcUiPayload(),
		EAcUiClaim::Confirmation);
	ApplyModel();
}

void UAcCraftingWidget::HandlePromptConfirmed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload)
{
	(void)InPrompt;
	(void)Payload;
	if (bPromptSettling || Domain == nullptr)
	{
		return;
	}
	FText Text;
	if (Domain->SubmitSalvage(true, Text) == EAcCraftingSubmit::Submitted)
	{
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	else
	{
		SetNote(Text, EAcUiTone::Warning);
	}
	ApplyModel();
}

void UAcCraftingWidget::HandlePromptDismissed(UAcUiConfirmation& InPrompt, const FAcUiPayload& Payload)
{
	(void)InPrompt;
	(void)Payload;
	// Kept (Keep, Escape, the window closing): the staged items stay, nothing is sent.
	ApplyModel();
}

void UAcCraftingWidget::SettlePrompt()
{
	if (Prompt == nullptr || !Prompt->IsPending() || CraftingModel == nullptr || Domain == nullptr)
	{
		return;
	}
	if (CraftingModel->IsSessionOpen() && !Domain->IsOperationPending() &&
		CraftingModel->GetStagedIids() == AskedStaging)
	{
		return;
	}
	// The staging moved on under the question: it goes without an answer.
	TGuardValue<bool> Settling(bPromptSettling, true);
	Prompt->Dismiss();
}

void UAcCraftingWidget::HandleSettingsClicked()
{
	if (SettingsMenu == nullptr || SettingsButton == nullptr)
	{
		return;
	}
	if (SettingsMenu->IsOpen())
	{
		SettingsMenu->Close();
		return;
	}
	SyncOptions();
	// Under the button, its right edge on the button's (the title row's right end), as the Inventory's.
	SettingsMenu->OpenBelow(*SettingsButton, true);
}

void UAcCraftingWidget::HandleSalvageMultipleChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	// The game's own option, asked of its owner as Settings asks it.
	if (InventoryDomain == nullptr || !InventoryDomain->RequestGameplayOption(GAcCraftingSalvageMultipleId, bChecked))
	{
		SetNote(LOCTEXT("OptionUnavailable", "That option can't be changed right now."), EAcUiTone::Warning);
	}
	SyncOptions();
}

void UAcCraftingWidget::HandleDimOtherChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (InventoryDomain != nullptr)
	{
		InventoryDomain->SetSalvageDimOtherMaterials(bChecked);
	}
	SyncOptions();
	RefreshInventoryDimming();
}

void UAcCraftingWidget::HandleDimUnsalvageableChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (InventoryDomain != nullptr)
	{
		InventoryDomain->SetSalvageDimUnsalvageable(bChecked);
	}
	SyncOptions();
	RefreshInventoryDimming();
}

void UAcCraftingWidget::SyncOptions()
{
	if (SalvageMultipleCheck != nullptr)
	{
		// Only a supported option has a committed value; while its owner applies a change it takes no other:
		// the check shows the value on its way and waits, disabled (the Inventory's crafting-chance check).
		bool bValue = false;
		const bool bKnown = SettingsModel != nullptr &&
			SettingsModel->GetGameplayCommittedValue(GAcCraftingSalvageMultipleId, bValue);
		const bool bApplying = bKnown && SettingsModel->IsGameplayApplyPending();
		if (bApplying)
		{
			SettingsModel->GetGameplayDraftValue(GAcCraftingSalvageMultipleId, bValue);
		}
		const bool bSettable = bKnown && SettingsModel->IsGameplayAvailable() && !bApplying;
		SalvageMultipleCheck->SetIsChecked(bKnown && bValue);
		SalvageMultipleCheck->SetIsEnabled(bSettable);
		UAcTooltipWidget::Apply(SalvageMultipleCheck, bSettable
			? LOCTEXT("SalvageMultipleTip", "Salvage items of different materials together. Off, a salvage takes one material.")
			: LOCTEXT("SalvageMultipleUnavailable", "Available once your character's options have loaded."));
	}
	if (DimOtherCheck != nullptr)
	{
		DimOtherCheck->SetIsChecked(InventoryDomain == nullptr || InventoryDomain->IsSalvageDimOtherMaterials());
		DimOtherCheck->SetIsEnabled(InventoryDomain != nullptr);
		UAcTooltipWidget::Apply(DimOtherCheck, LOCTEXT("DimOtherTip",
			"While salvaging one material, dim the items in your pack of any other."));
	}
	if (DimUnsalvageableCheck != nullptr)
	{
		DimUnsalvageableCheck->SetIsChecked(InventoryDomain == nullptr || InventoryDomain->IsSalvageDimUnsalvageable());
		DimUnsalvageableCheck->SetIsEnabled(InventoryDomain != nullptr);
		UAcTooltipWidget::Apply(DimUnsalvageableCheck, LOCTEXT("DimUnsalvageableTip",
			"While salvaging, dim the items in your pack that can't be salvaged."));
	}
}

void UAcCraftingWidget::RefreshInventoryDimming() const
{
	if (UAcInventoryWidget* Inventory = InventoryDomain != nullptr ? InventoryDomain->GetInventoryWidget() : nullptr)
	{
		Inventory->RefreshSalvageDimming();
	}
}

bool UAcCraftingWidget::RemoveStagedItem(int64 Iid)
{
	if (Domain == nullptr || Iid <= 0 || CraftingModel == nullptr || !CraftingModel->GetStagedIids().Contains(Iid))
	{
		return false;
	}
	FString Reason;
	const bool bRemoved = Domain->SetItemStaged(Iid, false, Reason);
	SetNote(bRemoved ? FText::GetEmpty() : FText::FromString(Reason), EAcUiTone::Warning);
	return bRemoved;
}

void UAcCraftingWidget::HandleStagedDoubleClicked(UAcUiItemSlot& Tile, const FAcUiPayload& Payload)
{
	(void)Tile;
	// Target mode keeps a double-click (its pick), as the Inventory's slots do.
	if (const UAcTargetedUseDomain* TargetedUse = InventoryDomain != nullptr ? InventoryDomain->GetTargetedUse() : nullptr;
		TargetedUse != nullptr && (TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(Payload.Id)))
	{
		return;
	}
	RemoveStagedItem(Payload.Id);
}

UDragDropOperation* UAcCraftingWidget::HandleStagedDrag(UAcUiItemSlot& Tile, const FPointerEvent& Event)
{
	(void)Event;
	FAcUiInventoryItem Item;
	if (Domain == nullptr || Domain->IsOperationPending() || InventoryModel == nullptr ||
		!InventoryModel->FindItem(Tile.GetPayload().Id, Item) || CraftingModel == nullptr ||
		!CraftingModel->GetStagedIids().Contains(Item.Iid))
	{
		return nullptr;
	}
	// #2009: retail's salvage list gives an item back when it is dragged out (gmSalvageUI's
	// ItemListBeginDrag); nothing in the pack moves.
	return UAcStagedItemDragOperation::Begin(Tile, *this, InventoryDomain, Item, GetSlotIconSize(),
		FAcStagedItemTakeBack::CreateUObject(this, &UAcCraftingWidget::HandleStagedTakeBack));
}

void UAcCraftingWidget::HandleStagedTakeBack(int64 Iid)
{
	RemoveStagedItem(Iid);
}

bool UAcCraftingWidget::HandleEmptySlotDrop(UAcUiItemSlot& Tile, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)Tile;
	(void)ScreenPosition;
	return HandleInventoryDrop(Operation);
}

bool UAcCraftingWidget::NativeOnDrop(const FGeometry& InGeometry,
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	return HandleInventoryDrop(InOperation) || Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
}

bool UAcCraftingWidget::DropOwnedItemsForTooling(const TArray<int64>& Iids)
{
	if (Iids.IsEmpty())
	{
		return false;
	}
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(this);
	Drag->PrimaryIid = Iids[0];
	Drag->SourceIids = Iids;
	return HandleInventoryDrop(Drag);
}

TOptional<FText> UAcCraftingWidget::GetDoubleClickedItemLabel() const
{
	return IsEffectivelyShown() && CraftingModel && CraftingModel->IsSessionOpen()
		? LOCTEXT("GamepadSalvage", "Add to Salvage") : TOptional<FText>();
}

void UAcCraftingWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	Out.OpensOn = TEXT("Inventory");
	if (SlotScroll)
	{
		Out.Panes = {{SlotScroll->GetCachedWidget()}};
	}
	if (SubmitButton && SubmitButton->GetIsEnabled())
	{
		// It asks before anything is destroyed.
		Out.MainLabel = SubmitButton->GetLabel();
		Out.Main = [this]() { SubmitForTooling(); };
	}
	Out.ItemPress = [](const UAcUiItemSlot&) { return FAcGamepadWindow::FItemPress{LOCTEXT("GamepadTakeOut", "Take Out")}; };
}

bool UAcCraftingWidget::TakeDoubleClickedItem(int64 Iid)
{
	if (Iid <= 0 || !IsEffectivelyShown() || CraftingModel == nullptr || !CraftingModel->IsSessionOpen())
	{
		return false;
	}
	// Review S1 (a Mattekar extension): as a drop of the one item; a refusal stays in this footer.
	DropOwnedItemsForTooling(TArray<int64>{Iid});
	return true;
}

bool UAcCraftingWidget::HandleInventoryDrop(UDragDropOperation* Operation)
{
	ClearDropPreview();
	if (UAcStagedItemDragOperation* Staged = Cast<UAcStagedItemDragOperation>(Operation))
	{
		// #2009: one of this list's own items, dropped back on it, stays where it is. Another window's
		// staged item is not this window's to take.
		if (!Staged->IsFrom(*this))
		{
			return false;
		}
		Staged->KeepStaged();
		return true;
	}
	if (Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr)
	{
		// Retail's own refusal (gmSalvageUI::DragItemAcceptable).
		SetNote(LOCTEXT("NotOwned", "You can only salvage items that you own."), EAcUiTone::Warning);
		return true;
	}
	TArray<int64> SourceIids;
	// A pack's drag is an owned item's drag too (#3484), so it is asked for first.
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// A pack from the Inventory's column (the main pack too): its contents stage.
		SourceIids.Add(PackDrag->PackIid);
	}
	else if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		SourceIids = Drag->SourceIids;
	}
	else
	{
		return false;
	}
	if (Domain == nullptr || CraftingModel == nullptr || !CraftingModel->IsSessionOpen())
	{
		return true;
	}
	// Staged in the order dragged; each item is judged against what is staged by then, and a pack's
	// contents as retail's AddContainedItems judges them (UAcCraftingDomain::SetItemStaged).
	TSet<int64> Seen;
	int32 Dragged = 0;
	int32 Refused = 0;
	FString FirstReason;
	FAcCraftingStageSkips Skips;
	bool bPack = false;
	const int32 Before = CraftingModel->GetStagedIids().Num();
	{
		TGuardValue<bool> Dropping(bStagingDropInProgress, true);
		for (const int64 Iid : SourceIids)
		{
			if (Iid <= 0 || Seen.Contains(Iid))
			{
				continue;
			}
			Seen.Add(Iid);
			++Dragged;
			FAcUiInventoryItem Item;
			bPack |= (InventoryModel != nullptr && (Iid == static_cast<int64>(InventoryModel->GetPlayerIid()) ||
				(InventoryModel->FindItem(Iid, Item) && Item.bContainerSlot)));
			FString Reason;
			if (!Domain->SetItemStaged(Iid, true, Reason, &Skips))
			{
				++Refused;
				if (FirstReason.IsEmpty())
				{
					FirstReason = Reason;
				}
			}
		}
	}
	const int32 Added = CraftingModel->GetStagedIids().Num() - Before;
	const FText LeftOut = UAcCraftingDomain::DescribeSkips(Skips);
	if (Added == 0)
	{
		// Nothing went: why (one item's or one pack's reason, loose items the first one's; a selection with a
		// pack in it, what was left out); a refusal is never silent (#2031).
		const FText Why = Dragged == 1 || !bPack || LeftOut.IsEmpty() ? FText::FromString(FirstReason) : LeftOut;
		SetNote(Why.IsEmpty() && Dragged > 0 ? LOCTEXT("DropNothingAdded", "That can't be salvaged.") : Why,
			EAcUiTone::Warning);
	}
	else if (!bPack && Refused == 0)
	{
		// Every item went: the slots show it.
		SetNote(FText::GetEmpty(), EAcUiTone::Normal);
	}
	else
	{
		// One summary: how many went, and why any were left out.
		const FText AddedText = FText::Format(LOCTEXT("DropAdded", "Added {0}|plural(one=1 item,other={0} items)."), Added);
		// A pack's counts say what it left out; loose items say the first one's own reason.
		const FText Why = bPack && !LeftOut.IsEmpty() ? LeftOut : FText::FromString(FirstReason);
		SetNote(Why.IsEmpty() ? AddedText : FText::Format(LOCTEXT("DropAddedWhy", "{0} {1}"), AddedText, Why),
			Why.IsEmpty() ? EAcUiTone::Normal : EAcUiTone::Warning);
	}
	ApplyModel();
	return true;
}

EAcUiItemSlotDrop UAcCraftingWidget::DropVerdictFor(const UDragDropOperation* Operation) const
{
	if (Domain == nullptr)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (const UAcInventoryPackDragOperation* PackDrag = Cast<UAcInventoryPackDragOperation>(Operation))
	{
		// A pack shows Accept when anything in it would stage.
		return Domain->CanStage(PackDrag->PackIid) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		// A selection shows Accept when any of it would stage (the drop's footer names what didn't).
		return Domain->CanStageAny(Drag->SourceIids) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// Retail's rule: only the player's own items are salvaged.
	return Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr ? EAcUiItemSlotDrop::Reject
		: EAcUiItemSlotDrop::None;
}

bool UAcCraftingWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// The slot under the pointer, filled or empty, shows what a drop would do (retail's accept ring or
	// reject slash); the window's ground takes it the same way.
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(InOperation);
	UTexture2D* const Art = InventoryDomain != nullptr ? InventoryDomain->ResolveDropVerdictArt(Verdict) : nullptr;
	const FVector2D Point = InDragDropEvent.GetScreenSpacePosition();
	const auto Show = [Verdict, Art, &Point](UAcUiItemSlot& Tile)
	{
		const bool bUnder = Tile.IsVisible() && Tile.GetCachedGeometry().IsUnderLocation(Point);
		Tile.SetDropFeedback(bUnder ? Verdict : EAcUiItemSlotDrop::None, bUnder ? Art : nullptr);
	};
	for (int32 Index = 0; Index < ActiveEmptySlots && Index < EmptySlotPool.Num(); ++Index)
	{
		Show(*EmptySlotPool[Index]);
	}
	for (UAcInventoryItemWidget* Widget : StagedWidgets)
	{
		if (UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr)
		{
			Show(*Tile);
		}
	}
	return Verdict != EAcUiItemSlotDrop::None || Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcCraftingWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ClearDropPreview();
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcCraftingWidget::ClearDropPreview()
{
	for (UAcUiItemSlot* Tile : EmptySlotPool)
	{
		if (Tile != nullptr)
		{
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
	for (UAcInventoryItemWidget* Widget : StagedPool)
	{
		if (UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr)
		{
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
		}
	}
}

EAcUiItemSlotDrop UAcCraftingWidget::PreviewDropForTooling(const UDragDropOperation* Operation)
{
	ClearDropPreview();
	if (ActiveEmptySlots <= 0 || EmptySlotPool.IsEmpty())
	{
		return EAcUiItemSlotDrop::None;
	}
	const EAcUiItemSlotDrop Verdict = DropVerdictFor(Operation);
	EmptySlotPool[0]->SetDropFeedback(Verdict,
		InventoryDomain != nullptr ? InventoryDomain->ResolveDropVerdictArt(Verdict) : nullptr);
	return Verdict;
}

void UAcCraftingWidget::ApplyModel()
{
	// #2475: what the window shows changed; its next paint lays it out.
	RequestLayoutSettle();
	// The Inventory's dimming follows the session, the staging and the options (none once closed).
	RefreshInventoryDimming();
	if (CraftingModel == nullptr || !CraftingModel->IsValid() || !CraftingModel->IsSessionOpen())
	{
		SettlePrompt();
		if (SettingsMenu != nullptr)
		{
			SettingsMenu->Close();
		}
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path so the windows around
	// it keep the pointer outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SettlePrompt();
	const bool bPending = Domain != nullptr && Domain->IsOperationPending();
	const bool bAsking = Prompt != nullptr && Prompt->IsPending();
	const bool bStaged = !CraftingModel->GetStagedIids().IsEmpty();
	if (HintText != nullptr)
	{
		// One line: how to start; once items are staged, Salvage Multiple's rule while it constrains the
		// salvage, and how one comes back out.
		const bool bOneMaterial = !bObservedSalvagePolicyAvailable || !bObservedSalvagePolicy;
		const FText Hint = !bStaged
			? AcShellGamepad::ForDevice(LOCTEXT("HintEmpty", "Drag items from your pack here to salvage them."),
				LOCTEXT("HintEmptyPad", "Press A on items in your inventory to add them."))
			: bOneMaterial
			? AcShellGamepad::ForDevice(LOCTEXT("HintOneMaterial", "One material type per salvage. Double-click an item to take it out."),
				LOCTEXT("HintOneMaterialPad", "One material type per salvage. Press A on an item to take it out."))
			: AcShellGamepad::ForDevice(LOCTEXT("HintTakeOut", "Double-click an item to take it out."),
				LOCTEXT("HintTakeOutPad", "Press A on an item to take it out."));
		HintText->SetText(Hint);
		HintText->SetVisibility(bPending ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (SlotScroll != nullptr && PendingState != nullptr)
	{
		// While the salvage runs the list gives way to its state (the domain's word on it as the detail).
		SlotScroll->SetVisibility(bPending ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
		PendingState->SetVisibility(bPending ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		if (bPending)
		{
			const FText Title = LOCTEXT("Salvaging", "Salvaging...");
			const FString Status = CraftingModel->GetStatusMessage();
			PendingState->SetState(EAcUiStateKind::Loading, Title,
				Status == Title.ToString() ? FText::GetEmpty() : FText::FromString(Status));
		}
	}
	ApplyStaged();
	if (ClearButton != nullptr)
	{
		ClearButton->SetIsEnabled(bStaged && !bPending);
	}
	if (SubmitButton != nullptr)
	{
		SubmitButton->SetIsEnabled(bStaged && !bPending && !CraftingModel->IsStagingOnly());
	}
	if (SettingsButton != nullptr)
	{
		SettingsButton->SetIsEnabled(!bPending && !bAsking);
		UAcTooltipWidget::Apply(SettingsButton, LOCTEXT("SettingsTooltip", "Salvage Options"));
	}
	if (SettingsMenu != nullptr && SettingsMenu->IsOpen() && (bPending || bAsking))
	{
		SettingsMenu->Close();
	}
	if (FooterBox != nullptr)
	{
		if (bAsking)
		{
			FooterBox->SetMinDesiredWidth(GAcCraftingPromptMinWidth);
		}
		else
		{
			FooterBox->ClearMinDesiredWidth();
		}
	}
	ApplyFooter();
	// After the footer: the history leaves out what the footer shows.
	ApplyHistory();
}

void UAcCraftingWidget::ApplyFooter()
{
	if (WindowChrome == nullptr || CraftingModel == nullptr || Domain == nullptr)
	{
		return;
	}
	if ((Prompt != nullptr && Prompt->IsPending()) || Domain->IsOperationPending())
	{
		// The question has the footer to itself; a running salvage says so in the window's body.
		WindowChrome->SetStatus(FText::GetEmpty());
		return;
	}
	const FString Status = CraftingModel->GetStatusMessage();
	if (!Note.IsEmpty() && Status != NoteStatus)
	{
		// The domain has something newer to say (the salvage's progress or result).
		Note = FText::GetEmpty();
	}
	if (!Note.IsEmpty())
	{
		WindowChrome->SetStatus(Note, NoteTone);
		return;
	}
	WindowChrome->SetStatus(FText::FromString(Status), Domain->GetStatusTone());
}

void UAcCraftingWidget::ApplyStaged()
{
	if (!SlotGrid || !CraftingModel)
	{
		return;
	}
	// A staged tile's double-click can change the model while Slate still holds its tree (#2087).
	if (StagedRebuild.DeferWhileRoutingInput(*this, [this]() { ApplyStaged(); }))
	{
		return;
	}
	SlotGrid->ClearChildren();
	ActiveEmptySlots = 0;
	StagedWidgets.Reset();
	const bool bPending = Domain != nullptr && Domain->IsOperationPending();
	// Pooled and named by place (CraftingStaged0, ...), in staging order: tooling reaches a slot by name.
	for (const int64 Iid : CraftingModel->GetStagedIids())
	{
		FAcUiInventoryItem Item;
		if (InventoryModel == nullptr || !InventoryModel->FindItem(Iid, Item))
		{
			continue;
		}
		const int32 Index = StagedWidgets.Num();
		if (!StagedPool.IsValidIndex(Index))
		{
			StagedPool.Add(CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
				*FString::Printf(TEXT("CraftingStaged%d"), Index)));
		}
		UAcInventoryItemWidget* Widget = StagedPool[Index];
		// Read-only: the item's art and its canonical tooltip; the drop and the double-click are the window's.
		Widget->InitializeReadOnlyItem(InventoryDomain, Item, false, GetSlotIconSize());
		StagedWidgets.Add(Widget);
		if (UWrapBoxSlot* ItemSlot = SlotGrid->AddChildToWrapBox(Widget))
		{
			ItemSlot->SetHorizontalAlignment(HAlign_Left);
			ItemSlot->SetVerticalAlignment(VAlign_Top);
		}
		if (UAcUiItemSlot* Tile = Widget->GetTile())
		{
			Tile->OnSlotDoubleClicked().RemoveAll(this);
			Tile->OnSlotDoubleClicked().AddUObject(this, &UAcCraftingWidget::HandleStagedDoubleClicked);
			Tile->SetDropFeedback(EAcUiItemSlotDrop::None);
			Tile->SetPending(bPending);
		}
		// #2009: dragged out, it comes back out of the list (not while a salvage runs).
		Widget->SetReadOnlyDragProvider(bPending ? FAcUiItemSlotDragProvider()
			: FAcUiItemSlotDragProvider::CreateUObject(this, &UAcCraftingWidget::HandleStagedDrag));
	}
	ApplyEmptySlots();
}

void UAcCraftingWidget::ApplyEmptySlots()
{
	if (SlotGrid == nullptr || CraftingModel == nullptr)
	{
		return;
	}
	for (int32 Index = 0; Index < ActiveEmptySlots && Index < EmptySlotPool.Num(); ++Index)
	{
		EmptySlotPool[Index]->SetDropFeedback(EAcUiItemSlotDrop::None);
		SlotGrid->RemoveChild(EmptySlotPool[Index]);
	}
	const int32 SlotSize = GetSlotIconSize();
	CountedColumns = ViewColumns();
	CountedRows = ViewRows();
	CountedSlotSize = SlotSize;
	// The Inventory grid's rule (P3-20b): enough to fill the view, one more past a full one, never more
	// than a salvage holds.
	const int32 MaxItems = Domain ? Domain->GetMaxStagedItems() : static_cast<int32>(AC_CRAFTING_MAX_ITEMS);
	const int32 Room = FMath::Max(0, MaxItems - CraftingModel->GetStagedIids().Num());
	ActiveEmptySlots = AcInventoryWidgetParts::EmptyCellCount(StagedWidgets.Num(), CountedColumns, CountedRows, Room, false);
	for (int32 Index = 0; Index < ActiveEmptySlots; ++Index)
	{
		if (!EmptySlotPool.IsValidIndex(Index))
		{
			UAcUiItemSlot* Created = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(),
				*FString::Printf(TEXT("CraftingSlotEmpty%d"), Index));
			Created->SetDropHandler(FAcUiItemSlotDropHandler::CreateUObject(this, &UAcCraftingWidget::HandleEmptySlotDrop));
			EmptySlotPool.Add(Created);
		}
		UAcUiItemSlot* Cell = EmptySlotPool[Index];
		UAcTooltipWidget::Apply(Cell, AcShellGamepad::ForDevice(LOCTEXT("EmptySlot", "Drag an item here to salvage it."),
			LOCTEXT("EmptySlotPad", "Move an item here to salvage it.")));
		Cell->SetTileSize(SlotSize);
		Cell->ClearArt();
		Cell->SetDropFeedback(EAcUiItemSlotDrop::None);
		if (UWrapBoxSlot* CellSlot = SlotGrid->AddChildToWrapBox(Cell))
		{
			CellSlot->SetHorizontalAlignment(HAlign_Left);
			CellSlot->SetVerticalAlignment(VAlign_Top);
		}
	}
}

void UAcCraftingWidget::ApplyHistory()
{
	if (HistoryText == nullptr || HistoryFrame == nullptr || CraftingModel == nullptr)
	{
		return;
	}
	// This session's earlier results, newest first (the model keeps the last eight). A result belongs to the
	// window's footer: while the footer shows the newest one, it shows only there (review S1), and the list
	// holds the results before it. Once the footer moves on (a refusal, a new salvage, a new Ust session) the
	// newest joins the list.
	const TArray<FString> History = CraftingModel->GetResultHistory();
	const FString FooterShows = WindowChrome != nullptr ? WindowChrome->GetStatus().ToString() : FString();
	const int32 Newest = !History.IsEmpty() && History.Last() == FooterShows ? History.Num() - 2 : History.Num() - 1;
	FString Lines;
	for (int32 Index = Newest; Index >= 0; --Index)
	{
		Lines += Lines.IsEmpty() ? History[Index] : TEXT("\n") + History[Index];
	}
	HistoryText->SetText(FText::FromString(Lines));
	HistoryFrame->SetVisibility(Lines.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
}

void UAcCraftingWidget::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	// #8689: the salvage slots wear the skin's chain bar, as ACUI's item lists do.
	if (SlotScroll != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*SlotScroll, bHighContrast, EAcUiSurface::Panel, EAcUiScrollLook::Chain);
	}
	if (HistoryScroll != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*HistoryScroll, bHighContrast);
	}
	if (ClearButton != nullptr)
	{
		if (UHorizontalBoxSlot* ClearSlot = Cast<UHorizontalBoxSlot>(ClearButton->Slot))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), 0.0f));
		}
	}
}

UWidget* UAcCraftingWidget::BuildOptionsMenu()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Items = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CraftingSettingsItems"));
	auto AddCheck = [&](const TCHAR* Name, const FText& Label)
	{
		UAcUiCheckBox* Check = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), FName(Name));
		Check->SetLabel(Label);
		if (UVerticalBoxSlot* ItemSlot = Items->AddChildToVerticalBox(Check))
		{
			ItemSlot->SetPadding(FMargin(0.0f, 2.0f));
		}
		return Check;
	};
	// The game's option (Settings shows it too), then the Inventory's dimming while this window is open.
	SalvageMultipleCheck = AddCheck(TEXT("CraftingSalvageMultiple"),
		LOCTEXT("SalvageMultipleLabel", "Salvage Multiple Materials at Once"));
	SalvageMultipleCheck->OnPayloadCheckChanged().AddUObject(this, &UAcCraftingWidget::HandleSalvageMultipleChanged);
	DimOtherCheck = AddCheck(TEXT("CraftingDimOtherMaterials"), LOCTEXT("DimOtherLabel", "Dim Other Materials"));
	DimOtherCheck->OnPayloadCheckChanged().AddUObject(this, &UAcCraftingWidget::HandleDimOtherChanged);
	DimUnsalvageableCheck = AddCheck(TEXT("CraftingDimUnsalvageable"),
		LOCTEXT("DimUnsalvageableLabel", "Dim Items That Can't Be Salvaged"));
	DimUnsalvageableCheck->OnPayloadCheckChanged().AddUObject(this, &UAcCraftingWidget::HandleDimUnsalvageableChanged);
	return Items;
}

TSharedRef<SWidget> UAcCraftingWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("CraftingCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("CraftingSalvage"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : FVector2D(520.0, 560.0);
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		// The size box keeps its name: the docking and drop tests find the window by it.
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("CraftingFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it (docked, it sits left of the Inventory).
			FrameSlot->SetAnchors(FAnchors(0.28f, 0.14f));
			FrameSlot->SetAlignment(FVector2D::ZeroVector);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("CraftingWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Salvage"));
		Frame->AddChild(WindowChrome);

		// The header's settings button: Salvage Multiple, in Settings (its owner).
		SettingsButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("CraftingSettings"));
		SettingsButton->SetRole(EAcUiButtonRole::Icon);
		SettingsButton->SetSkinSign(TEXT("sym_settings_xs"));
		SettingsButton->SetAccessibleLabel(LOCTEXT("SettingsLabel", "Salvage Settings"));
		SettingsButton->OnClicked.AddUniqueDynamic(this, &UAcCraftingWidget::HandleSettingsClicked);
		SettingsButton->AddChild(AcInventoryHelpers::MakeSettingsGlyph(Tree, TEXT("Crafting")));
		WindowChrome->SetHeaderActions(SettingsButton);
		// The options menu under it (the Inventory's settings menu's pattern): a zero-size anchor in the tree,
		// shown above every window while open.
		SettingsMenu = Tree.ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("CraftingSettingsMenu"));
		SettingsMenu->SetContent(BuildOptionsMenu());
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(SettingsMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}

		UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CraftingRoot"));
		WindowChrome->AddChild(Root);
		HintText = AcTextStyle::MakeText(WidgetTree, TEXT("CraftingHint"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(HintText, AcTextStyle::EAcPaletteRole::TextMuted);
		HintText->SetAutoWrapText(true);
		if (UVerticalBoxSlot* HintSlot = Root->AddChildToVerticalBox(HintText))
		{
			HintSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
		}
		// The salvage list: the staged items, then the empty slots a drag lands in.
		SlotScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("CraftingSlotScroll"));
		if (UVerticalBoxSlot* ScrollSlot = Root->AddChildToVerticalBox(SlotScroll))
		{
			ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		SlotGrid = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("CraftingSlots"));
		SlotGrid->SetExplicitWrapSize(true);
		SlotGrid->SetWrapSize(FMath::Max(static_cast<float>(AcInventoryWidgetParts::DefaultIconSize),
			static_cast<float>(DefaultSize.X) - 40.0f - GAcCraftingScrollBarAllowance));
		SlotGrid->SetInnerSlotPadding(FVector2D::ZeroVector);
		SlotScroll->AddChild(SlotGrid);
		PendingState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("CraftingPending"));
		PendingState->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* PendingSlot = Root->AddChildToVerticalBox(PendingState))
		{
			PendingSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		// This session's results, muted, newest first.
		HistoryFrame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("CraftingHistoryFrame"));
		HistoryFrame->SetMaxDesiredHeight(GAcCraftingHistoryMaxHeight);
		HistoryFrame->SetVisibility(ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* HistorySlot = Root->AddChildToVerticalBox(HistoryFrame))
		{
			HistorySlot->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		}
		HistoryScroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("CraftingHistoryScroll"));
		HistoryFrame->AddChild(HistoryScroll);
		HistoryText = AcTextStyle::MakeText(WidgetTree, TEXT("CraftingHistory"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(HistoryText, AcTextStyle::EAcPaletteRole::TextMuted);
		HistoryText->SetAutoWrapText(true);
		HistoryScroll->AddChild(HistoryText);

		// The footer's actions: Clear and Salvage, which asks in their place (a Confirmation claim while it asks).
		FooterBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("CraftingFooter"));
		Prompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("CraftingPrompt"));
		FooterBox->AddChild(Prompt);
		Prompt->OnPayloadConfirmed().AddUObject(this, &UAcCraftingWidget::HandlePromptConfirmed);
		Prompt->OnPayloadDismissed().AddUObject(this, &UAcCraftingWidget::HandlePromptDismissed);
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("CraftingFooterActions"));
		Prompt->AddChild(Actions);
		ClearButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("CraftingClear"));
		ClearButton->SetRole(EAcUiButtonRole::Secondary);
		ClearButton->SetLabel(LOCTEXT("Clear", "Clear"));
		ClearButton->OnPayloadClicked().AddUObject(this, &UAcCraftingWidget::HandleClearClicked);
		if (UHorizontalBoxSlot* ClearSlot = Actions->AddChildToHorizontalBox(ClearButton))
		{
			ClearSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), 0.0f));
			ClearSlot->SetVerticalAlignment(VAlign_Center);
		}
		SubmitButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("CraftingSubmit"));
		SubmitButton->SetRole(EAcUiButtonRole::Primary);
		SubmitButton->SetLabel(LOCTEXT("Salvage", "Salvage"));
		SubmitButton->OnPayloadClicked().AddUObject(this, &UAcCraftingWidget::HandleSubmitClicked);
		if (UHorizontalBoxSlot* SubmitSlot = Actions->AddChildToHorizontalBox(SubmitButton))
		{
			SubmitSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(FooterBox);
	}
	return Super::RebuildWidget();
}

#undef LOCTEXT_NAMESPACE
