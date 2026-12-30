#include "AcInventoryWidget.h"
#include "AcBridgeInput.h"
#include "AcInventoryDomain.h"
#include "AcInscriptionDomain.h"
#include "AcInventoryWidgetParts.h"
#include "AcSettingsModel.h"
#include "AcTooltipWidget.h"
#include "AcTargetedUseDomain.h"
#include "AcTextStyle.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Components/WrapBox.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

bool UAcInventoryWidget::IsItemActionEnabled(int64 Iid, EAcInventoryItemAction Action) const
{
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Item)) return false;
	const bool bActionsEnabled = BoundModel->IsComplete() && !BoundModel->IsOperationPending();
	switch (Action)
	{
	case EAcInventoryItemAction::Details:
		return BoundModel->IsComplete();
	case EAcInventoryItemAction::Use:
		return bActionsEnabled;
	case EAcInventoryItemAction::EquipStow:
		return bActionsEnabled && (Item.bWielded || Item.ValidWieldLocations != 0);
	case EAcInventoryItemAction::Move:
		// A worn item too: it leaves the doll for the end of the open pack.
		return bActionsEnabled && !Item.bContainerSlot && SelectedContainerIid != 0 &&
			(Item.bWielded || Item.ParentIid != SelectedContainerIid);
	case EAcInventoryItemAction::Split:
		return bActionsEnabled && SelectedContainerIid != 0 && Item.StackSize > 1;
	case EAcInventoryItemAction::Merge:
		if (!bActionsEnabled || SelectedContainerIid == 0 || Item.MaxStackSize <= 1) return false;
		for (const FAcUiInventoryItem& Candidate : BoundModel->GetChildren(SelectedContainerIid))
		{
			if (Candidate.Iid != Item.Iid && Candidate.Wcid == Item.Wcid &&
				Candidate.MaxStackSize > Candidate.StackSize) return true;
		}
		return false;
	case EAcInventoryItemAction::Give:
	case EAcInventoryItemAction::Drop:
		return bActionsEnabled;
	case EAcInventoryItemAction::DropQuantity:
		return bActionsEnabled && Item.StackSize > 1;
	case EAcInventoryItemAction::Favorite:
	case EAcInventoryItemAction::Protected:
		return true;
	case EAcInventoryItemAction::Inscribe:
		return BoundModel->IsComplete() && Domain != nullptr && Domain->GetInscription() != nullptr &&
			Domain->GetInscription()->GetAvailability(Iid) == EAcInscriptionAvailability::Available;
	default:
		return false;
	}
}

void UAcInventoryWidget::ExecuteItemAction(int64 Iid, EAcInventoryItemAction Action)
{
	SelectItem(Iid);
	if (!IsItemActionEnabled(Iid, Action)) return;
	switch (Action)
	{
	case EAcInventoryItemAction::Details: HandleDetailsClicked(); break;
	case EAcInventoryItemAction::Use: HandleUseClicked(); break;
	case EAcInventoryItemAction::EquipStow: HandleEquipStowClicked(); break;
	case EAcInventoryItemAction::Move: HandleMoveClicked(); break;
	case EAcInventoryItemAction::Split: HandleSplitClicked(); break;
	case EAcInventoryItemAction::Merge: HandleMergeClicked(); break;
	case EAcInventoryItemAction::Give:
		if (UAcBridgeInput* Pad = Domain ? Domain->GetGamepadInUse() : nullptr; Pad && Domain->GetGamepadGiveTarget() == 0)
		{
			if (UAcTargetedUseDomain* TargetedUse = Domain->GetTargetedUse();
				TargetedUse && TargetedUse->Begin(Iid, EAcTargetMode::Give))
			{
				Pad->ChooseGiveTargetWithGamepad(static_cast<uint32>(Iid));
			}
			break;
		}
		BeginTransfer(EAcInventoryTransferAction::Give, true);
		break;
	case EAcInventoryItemAction::Drop:
		BeginTransfer(EAcInventoryTransferAction::Drop, false);
		break;
	case EAcInventoryItemAction::DropQuantity:
		BeginTransfer(EAcInventoryTransferAction::Drop, true);
		break;
	case EAcInventoryItemAction::Favorite: HandleFavoriteClicked(); break;
	case EAcInventoryItemAction::Protected: HandleProtectedClicked(); break;
	case EAcInventoryItemAction::Inscribe: AskInscription(Iid); break;
	default: break;
	}
	// A request it sent fades its item until it lands.
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::GiveItemTo(int64 Iid, int64 TargetIid)
{
	SelectItem(Iid);
	if (IsItemActionEnabled(Iid, EAcInventoryItemAction::Give))
	{
		BeginTransfer(EAcInventoryTransferAction::Give, true, TargetIid);
	}
	RefreshSelectionPresentation();
}

EAcInventoryView UAcInventoryWidget::ItemsView() const
{
	return Domain != nullptr && Domain->IsOneBag() ? EAcInventoryView::OneBag : EAcInventoryView::PhysicalBags;
}

void UAcInventoryWidget::HandleSettingsButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Payload.Key == InvParts::ViewStyleKey)
	{
		bListStyle = !bListStyle;
		SaveViewPreferences();
		ApplyViewPreferences();
		RebuildItems();
	}
	else if (Payload.Key == InvParts::CompactKey)
	{
		if (SettingsMenu != nullptr) SettingsMenu->Close();
		const EAcInventoryCompactionState State = Domain != nullptr
			? Domain->GetCompactionStatus().State : EAcInventoryCompactionState::Idle;
		if (State == EAcInventoryCompactionState::Running)
		{
			Domain->CancelCompaction();
		}
		else
		{
			AskCompaction();
		}
	}
	else if (Payload.Key == InvParts::SelectModeKey)
	{
		if (SettingsMenu != nullptr) SettingsMenu->Close();
		SetSelectionMode(!bSelectionMode);
	}
}

void UAcInventoryWidget::HandleIconSizeTab(int32 Index)
{
	ToolingIconSize = 0;
	const int32 Size = InvParts::IconSteps[FMath::Clamp(Index, 0, 2)];
	CurrentIconSize = Size;
	if (Domain != nullptr)
	{
		Domain->SetItemIconSize(Size);
	}
	ApplyViewPreferences();
	RebuildItems();
}

void UAcInventoryWidget::HandleCraftChanceChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Domain == nullptr || !Domain->RequestGameplayOption(InvParts::CraftChanceOptionId, bChecked))
	{
		// The owner took nothing: the check shows the option as it is.
		SyncCraftChanceOption();
		SetFooter(LOCTEXT("OptionUnavailable", "That option can't be changed right now."), EAcUiTone::Warning);
	}
}

void UAcInventoryWidget::SyncCraftChanceOption()
{
	if (CraftChanceCheck == nullptr)
	{
		return;
	}
	UAcSettingsModel* Settings = Domain != nullptr ? Domain->GetSettingsModel() : nullptr;
	if (Settings != BoundSettings)
	{
		if (BoundSettings != nullptr)
		{
			BoundSettings->OnSettingsChanged.RemoveDynamic(this, &UAcInventoryWidget::HandleSettingsModelChanged);
		}
		BoundSettings = Settings;
		if (BoundSettings != nullptr)
		{
			BoundSettings->OnSettingsChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleSettingsModelChanged);
		}
	}
	// Only a supported option has a committed value (the model leaves the others out). While the owner
	// applies a change it takes no other: the check shows the value being applied and waits, disabled.
	bool bValue = false;
	const bool bKnown = Settings != nullptr && Settings->GetGameplayCommittedValue(InvParts::CraftChanceOptionId, bValue);
	const bool bApplying = bKnown && Settings->IsGameplayApplyPending();
	if (bApplying)
	{
		Settings->GetGameplayDraftValue(InvParts::CraftChanceOptionId, bValue);
	}
	const bool bSettable = bKnown && Settings->IsGameplayAvailable() && !bApplying;
	CraftChanceCheck->SetIsChecked(bKnown && bValue);
	CraftChanceCheck->SetIsEnabled(bSettable);
	UAcTooltipWidget::Apply(CraftChanceCheck, bSettable
		? LOCTEXT("CraftChanceTip", "Ask for the chance of success before a craft or tinker that can fail.")
		: LOCTEXT("CraftChanceUnavailable", "Available once your character's options have loaded."));
}

void UAcInventoryWidget::HandleSettingsModelChanged()
{
	SyncCraftChanceOption();
}

void UAcInventoryWidget::HandleOneBagChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Domain != nullptr)
	{
		Domain->SetOneBag(bChecked);
	}
	CurrentView = bChecked ? EAcInventoryView::OneBag : EAcInventoryView::PhysicalBags;
	if (Domain != nullptr) Domain->SetSelectedView(CurrentView);
	ApplyViewPreferences();
	RebuildPacks();
	RebuildItems();
}

void UAcInventoryWidget::HandleSortChanged(UAcUiDropdown& Dropdown, FName Key)
{
	(void)Dropdown;
	CurrentSort = Key == InvParts::SortManualKey ? EAcInventorySort::Manual :
		Key == InvParts::SortNameKey ? EAcInventorySort::Name :
		Key == InvParts::SortTypeKey ? EAcInventorySort::Type :
		Key == InvParts::SortValueKey ? EAcInventorySort::Value :
		Key == InvParts::SortBurdenKey ? EAcInventorySort::Burden : EAcInventorySort::Physical;
	SaveViewPreferences();
	ApplyViewPreferences();
	RebuildItems();
}

void UAcInventoryWidget::HandleFilterChanged(UAcUiDropdown& Dropdown, FName Key)
{
	(void)Dropdown;
	CurrentFilter = Key == InvParts::FilterFavoritesKey ? EAcInventoryFilter::Favorites :
		Key == InvParts::FilterProtectedKey ? EAcInventoryFilter::Protected :
		Key == InvParts::FilterUsableKey ? EAcInventoryFilter::Usable : EAcInventoryFilter::All;
	SaveViewPreferences();
	ApplyViewPreferences();
	RebuildItems();
}

void UAcInventoryWidget::HandleSearchChanged(const FText& Text)
{
	SearchText = Text.ToString();
	RebuildItems();
}

void UAcInventoryWidget::SetSelectionMode(bool bOn)
{
	bSelectionMode = bOn;
	if (!bSelectionMode)
	{
		BulkSelectedIids.Reset();
		SelectionAnchorIid = 0;
	}
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::HandleSelectionBarButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Payload.Key == InvParts::SelectAllKey && bSelectionMode && BoundModel != nullptr)
	{
		for (const FAcUiInventoryItem& Item : BoundModel->GetViewItems(
			CurrentView, SelectedContainerIid, CurrentSort, CurrentFilter, SearchText))
		{
			if (!Item.bWielded && !Item.bContainerSlot)
			{
				BulkSelectedIids.Add(Item.Iid);
				if (SelectionAnchorIid == 0)
				{
					SelectionAnchorIid = Item.Iid;
				}
			}
		}
		RefreshSelectionPresentation();
	}
	else if (Payload.Key == InvParts::MoveSelectedKey)
	{
		AskBulkMove();
	}
	else if (Payload.Key == InvParts::StoreSelectedKey)
	{
		AskBulkStore();
	}
	else if (Payload.Key == InvParts::StageSelectedKey && Domain != nullptr)
	{
		const int32 Selected = BulkSelectedIids.Num();
		FAcUiInventoryItem Only;
		UAcVendorWidget* Vendor = Domain->GetVendorWidget();
		if (Selected == 1 && Vendor && BoundModel && BoundModel->FindItem(GetBulkSelectionArray()[0], Only) &&
			Only.StackSize > 1 && Vendor->TakeDoubleClickedItem(Only.Iid))
		{
			// #1989: one stack asks how many in the Vendor, as a double-click does; its footer says what it refused.
			RefreshSelectionPresentation();
			return;
		}
		const int32 Staged = Domain->StageVendorSellSelection(GetBulkSelectionArray());
		SetFooter(Staged == Selected
			? FText::Format(LOCTEXT("StagedAll", "{0}|plural(one=Added the item,other=Added {0} items) to the sale."), Staged)
			: FText::Format(LOCTEXT("StagedSome", "Added {0} of {1} items to the sale; the merchant won't buy the rest."),
				Staged, Selected),
			Staged == Selected ? EAcUiTone::Muted : EAcUiTone::Warning);
		RefreshSelectionPresentation();
	}
	else if (Payload.Key == InvParts::SelectDoneKey)
	{
		SetSelectionMode(false);
	}
}

void UAcInventoryWidget::HandleFavoriteClicked()
{
	FAcUiInventoryItem Item;
	if (BoundModel != nullptr && BoundModel->FindItem(SelectedItemIid, Item))
	{
		BoundModel->SetFavorite(Item.Iid, !Item.bFavorite);
	}
}

void UAcInventoryWidget::HandleProtectedClicked()
{
	FAcUiInventoryItem Item;
	if (BoundModel != nullptr && BoundModel->FindItem(SelectedItemIid, Item))
	{
		BoundModel->SetProtected(Item.Iid, !Item.bProtected);
	}
}

void UAcInventoryWidget::ApplyViewPreferences()
{
	if (Domain != nullptr)
	{
		CurrentSort = Domain->GetViewSort(CurrentView);
		CurrentFilter = Domain->GetViewFilter(CurrentView);
		bListStyle = Domain->GetViewListStyle(CurrentView);
		CurrentIconSize = Domain->GetItemIconSize();
	}
	if (ToolingIconSize > 0)
	{
		// Tooling's size for this session (the gallery's icon-size rows); never saved.
		CurrentIconSize = ToolingIconSize;
	}
	if (ViewStyleButton != nullptr)
	{
		ViewStyleButton->SetLabel(bListStyle ? LOCTEXT("ShowGrid", "Show as a Grid") : LOCTEXT("ShowList", "Show as a List"));
	}
	if (IconSizeStrip != nullptr)
	{
		IconSizeStrip->SetSelectedIndex(InvParts::IconStepIndex(CurrentIconSize));
	}
	if (OneBagCheck != nullptr)
	{
		OneBagCheck->SetIsChecked(Domain != nullptr && Domain->IsOneBag());
	}
	SyncCraftChanceOption();
	ApplyMenuState();
	if (SortDropdown != nullptr)
	{
		// The physical order in the pack view; the player's own order when every pack shows as one.
		const bool bOneBagView = CurrentView == EAcInventoryView::OneBag;
		SortDropdown->SetOptions({
			bOneBagView ? FAcUiDropdownOption{InvParts::SortManualKey, LOCTEXT("SortManual", "My Order")}
				: FAcUiDropdownOption{InvParts::SortPhysicalKey, LOCTEXT("SortPhysical", "Pack Order")},
			{InvParts::SortNameKey, LOCTEXT("SortName", "Name")},
			{InvParts::SortTypeKey, LOCTEXT("SortType", "Type")},
			{InvParts::SortValueKey, LOCTEXT("SortValue", "Value")},
			{InvParts::SortBurdenKey, LOCTEXT("SortBurden", "Burden")}});
		SortDropdown->SetSelectedKey(CurrentSort == EAcInventorySort::Manual ? InvParts::SortManualKey :
			CurrentSort == EAcInventorySort::Name ? InvParts::SortNameKey :
			CurrentSort == EAcInventorySort::Type ? InvParts::SortTypeKey :
			CurrentSort == EAcInventorySort::Value ? InvParts::SortValueKey :
			CurrentSort == EAcInventorySort::Burden ? InvParts::SortBurdenKey :
			bOneBagView ? InvParts::SortManualKey : InvParts::SortPhysicalKey);
	}
	if (FilterDropdown != nullptr)
	{
		FilterDropdown->SetSelectedKey(CurrentFilter == EAcInventoryFilter::Favorites ? InvParts::FilterFavoritesKey :
			CurrentFilter == EAcInventoryFilter::Protected ? InvParts::FilterProtectedKey :
			CurrentFilter == EAcInventoryFilter::Usable ? InvParts::FilterUsableKey : InvParts::FilterAllKey);
	}
}

void UAcInventoryWidget::ApplyMenuState()
{
	if (CompactButton != nullptr)
	{
		const bool bRunning = Domain != nullptr &&
			Domain->GetCompactionStatus().State == EAcInventoryCompactionState::Running;
		CompactButton->SetLabel(bRunning ? LOCTEXT("StopCompacting", "Stop Combining Stacks")
			: CurrentView == EAcInventoryView::PhysicalBags ? LOCTEXT("CompactPack", "Combine Stacks in This Pack")
			: LOCTEXT("CompactAll", "Combine Stacks in Every Pack"));
		CompactButton->SetIsEnabled(bRunning || (BoundModel != nullptr && BoundModel->IsComplete() &&
			!BoundModel->IsOperationPending()));
	}
	if (SelectModeButton != nullptr)
	{
		SelectModeButton->SetLabel(bSelectionMode ? LOCTEXT("SelectModeOff", "Stop Selecting")
			: LOCTEXT("SelectMode", "Select Several Items"));
	}
}

void UAcInventoryWidget::SaveViewPreferences()
{
	if (Domain != nullptr)
	{
		Domain->SetViewPreferences(CurrentView, CurrentSort, CurrentFilter, bListStyle,
			Domain->GetViewIconSize(CurrentView));
	}
}

void UAcInventoryWidget::HandleDetailsClicked()
{
	RequestSelectedDetails();
}

void UAcInventoryWidget::RequestSelectedDetails()
{
	if (Domain != nullptr && SelectedItemIid != 0)
	{
		// ADR 0017 P9b2 invariant 11: an explicit Inspect retries the owned appraisal; the domain
		// also lets the background queue retry the occupant appraisals it gave up on.
		Domain->ExamineItem(SelectedItemIid);
	}
}

void UAcInventoryWidget::HandleUseClicked()
{
	if (Domain != nullptr) Domain->UseItem(SelectedItemIid);
}

bool UAcInventoryWidget::SendDoubleClickToOpenWindow(int64 Iid)
{
	// Review S1, a Mattekar extension (retail's double-click is always Use): while a context window is
	// open, a pack item double-clicked goes to the topmost one that takes it, as a drop of it there would
	// (Salvage, a chest, the Vendor). A worn item and a pack keep Use. The window claims even an item it
	// refuses (its footer says why), so a double-click meant for it never uses the item. Target mode comes
	// first: while it is armed (the item is its target) or its use is out, the Use path has the double-click.
	if (const UAcTargetedUseDomain* TargetedUse = Domain != nullptr ? Domain->GetTargetedUse() : nullptr;
		TargetedUse != nullptr && TargetedUse->IsBusy())
	{
		return false;
	}
	FAcUiInventoryItem Item;
	const UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (!WindowManager || !BoundModel || !BoundModel->FindItem(Iid, Item) || Item.bWielded || Item.bContainerSlot)
	{
		return false;
	}
	const TArray<UAcHudPanel*> BottomFirst = WindowManager->GetStack();
	for (int32 Index = BottomFirst.Num() - 1; Index >= 0; --Index)
	{
		UAcHudPanel* Panel = BottomFirst[Index];
		if (Panel && Panel != this && Panel->TakeDoubleClickedItem(Iid))
		{
			return true;
		}
	}
	return false;
}

void UAcInventoryWidget::UseItemFromDoubleClick(int64 Iid)
{
	if (SendDoubleClickToOpenWindow(Iid))
	{
		RefreshSelectionPresentation();
		return;
	}
	// Retail's double-click is the client's Use (ItemHolder::UseObject): it wields an item from a
	// pack, takes a worn one off (a wand's spell included, #2613) and uses anything else (ADR 0017 s12, s14).
	if (Domain != nullptr && (!IsItemActionEnabled(Iid, EAcInventoryItemAction::Use) || !Domain->UseItemByDoubleClick(Iid)))
	{
		// Using an item says its result centre-screen (F6b), not in the footer.
		// While another change is still running that is retail's sentence for it.
		Domain->Notify(BoundModel && BoundModel->IsOperationPending() ?
			LOCTEXT("DoubleClickBusy", "You can only move or use one item at a time.") :
			LOCTEXT("DoubleClickUseUnavailable", "That item can't be used right now."));
	}
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::HandleEquipStowClicked()
{
	if (Domain == nullptr || BoundModel == nullptr) return;
	FAcUiInventoryItem Item;
	if (BoundModel->FindItem(SelectedItemIid, Item))
	{
		if (Item.bWielded) Domain->StowItem(Item.Iid);
		else Domain->EquipItemAutomatic(Item.Iid);
	}
}

void UAcInventoryWidget::HandleMoveClicked()
{
	if (Domain == nullptr || BoundModel == nullptr || SelectedContainerIid == 0) return;
	// #10294: "Move to the Open Pack" combines as a drop on that pack does.
	FAcUiInventoryItem Item;
	if (BoundModel->FindItem(SelectedItemIid, Item))
	{
		const FItemDrop Join = PlanPackJoin(Item.Iid, SelectedContainerIid, FMath::Max(1, Item.StackSize));
		if (Join.bOneItem)
		{
			Domain->MergeItem(Join.SourceIid, Join.TargetIid, Join.Quantity);
			return;
		}
	}
	Domain->MoveItemExact(SelectedItemIid, SelectedContainerIid,
		BoundModel->GetItemSlotCount(SelectedContainerIid));
}

void UAcInventoryWidget::HandleSplitClicked()
{
	if (Domain == nullptr || BoundModel == nullptr || SelectedContainerIid == 0) return;
	FAcUiInventoryItem Item;
	if (BoundModel->FindItem(SelectedItemIid, Item) && Item.StackSize > 1)
	{
		Domain->SplitItem(Item.Iid, SelectedContainerIid,
			BoundModel->GetItemSlotCount(SelectedContainerIid), Item.StackSize / 2);
	}
}

void UAcInventoryWidget::HandleMergeClicked()
{
	if (Domain == nullptr || BoundModel == nullptr || SelectedContainerIid == 0) return;
	FAcUiInventoryItem Source;
	if (!BoundModel->FindItem(SelectedItemIid, Source)) return;
	for (const FAcUiInventoryItem& Candidate : BoundModel->GetChildren(SelectedContainerIid))
	{
		if (Candidate.Iid != Source.Iid && Candidate.Wcid == Source.Wcid &&
			Candidate.MaxStackSize > Candidate.StackSize)
		{
			const int32 Quantity = FMath::Min(FMath::Max(1, Source.StackSize),
				Candidate.MaxStackSize - FMath::Max(1, Candidate.StackSize));
			if (Quantity > 0)
			{
				Domain->MergeItem(Source.Iid, Candidate.Iid, Quantity);
				return;
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
