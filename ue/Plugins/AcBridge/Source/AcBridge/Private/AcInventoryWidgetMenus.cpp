#include "AcInventoryWidget.h"
#include "AcGamepadCrossDomain.h"
#include "AcInventoryDomain.h"
#include "AcInscriptionDomain.h"
#include "AcInventoryHelpers.h"
#include "AcVendorWidget.h"
#include "AcVendorWidgetParts.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"

// ADR 0046 P3-20d: the window's menus on the kit. One item menu (InventoryItemMenu) serves every grid
// and doll slot: a right-click selects the item and opens it at the pointer. Its entries go Use and
// Equip first, then moving within the packs, then giving or dropping, then the marks, and Inspect last.
// The settings menu (InventorySettingsMenu) opens under the title row's settings button.

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace AcInventoryMenu
{
	/** The item menu's payload Key: an item action (Aux: EAcInventoryItemAction), or equip in a place (Aux: its location). */
	const FName ActionKey(TEXT("action"));
	const FName EquipSlotKey(TEXT("equip_slot"));
	/** P3-20e: into the open external container (a hook: onto it). */
	const FName StoreKey(TEXT("store"));
	/** #2403: onto the open vendor's sell list. */
	const FName SellKey(TEXT("sell"));
	/** #9506: onto a button of the gamepad's shortcuts, which has no pointer to drag it there. */
	const FName ShortcutKey(TEXT("shortcut"));

	constexpr int64 LeftWrist = 0x00010000;
	constexpr int64 RightWrist = 0x00020000;
	constexpr int64 LeftRing = 0x00040000;
	constexpr int64 RightRing = 0x00080000;
	constexpr int64 MeleeWeapon = 0x00100000;
	constexpr int64 ShieldSlot = 0x00200000;

	/** A place the item menu offers beside plain Equip (ADR 0017 s12's slot chooser), with its words. */
	struct FEquipChoice
	{
		int64 Location = 0;
		FText Label;
	};

	/**
	 * The places an unworn item may be put in by choice, only where there is a real one: a bracelet's two
	 * wrists and a ring's two fingers (instead of plain Equip), and a melee weapon's shield slot (beside it).
	 */
	TArray<FEquipChoice> EquipChoices(const FAcUiInventoryItem& Item, bool& bOutKeepAutomatic)
	{
		TArray<FEquipChoice> Choices;
		bOutKeepAutomatic = true;
		if (Item.bWielded || Item.bContainerSlot)
		{
			return Choices;
		}
		const int64 Valid = Item.ValidWieldLocations;
		if ((Valid & LeftWrist) != 0 && (Valid & RightWrist) != 0)
		{
			Choices.Add({LeftWrist, LOCTEXT("EquipLeftWrist", "Equip on Left Wrist")});
			Choices.Add({RightWrist, LOCTEXT("EquipRightWrist", "Equip on Right Wrist")});
			bOutKeepAutomatic = false;
		}
		else if ((Valid & LeftRing) != 0 && (Valid & RightRing) != 0)
		{
			Choices.Add({LeftRing, LOCTEXT("EquipLeftRingAs", "Equip as Left Ring")});
			Choices.Add({RightRing, LOCTEXT("EquipRightRingAs", "Equip as Right Ring")});
			bOutKeepAutomatic = false;
		}
		else if ((Valid & MeleeWeapon) != 0 && UAcInventoryDomain::CanEquipToSlot(Item, ShieldSlot))
		{
			// Dual wield: a melee weapon also goes on the shield slot (gmPaperDollUI::AcceptDragObject).
			Choices.Add({ShieldSlot, LOCTEXT("EquipShieldSlot", "Equip on the Shield Slot")});
		}
		return Choices;
	}

	/**
	 * Why the open vendor's sell list won't take Iid now (empty: it will), past a running trade and the
	 * Inventory's own gates (loading, a change in flight). The words the Vendor's footer would say.
	 */
	FText VendorSellRefusal(const UAcInventoryDomain& Domain, const UAcUiInventoryModel& Model, int64 Iid)
	{
		const FAcUiVendor Vendor = Model.GetVendor();
		if (!Vendor.bComplete)
		{
			return LOCTEXT("ItemWhySellLoading", "The vendor's goods are still loading.");
		}
		if (Model.IsStagedForSale(Iid))
		{
			return LOCTEXT("ItemWhySellStaged", "It's already on your sell list.");
		}
		FAcUiVendorItem Offer;
		if (Model.FindVendorItem(Iid, true, Offer) && AcVendorWidgetParts::IsRefused(Offer))
		{
			return AcVendorWidgetParts::RefusalDetail(Offer.Flags, Vendor);
		}
		return Domain.CanStageVendorSellSelection({Iid}) ? FText::GetEmpty()
			: LOCTEXT("ItemWhySell", "The vendor won't buy that.");
	}
}

FText UAcInventoryWidget::ItemActionLabel(int64 Iid, EAcInventoryItemAction Action) const
{
	FAcUiInventoryItem Item;
	const bool bFound = BoundModel != nullptr && BoundModel->FindItem(Iid, Item);
	const bool bStack = bFound && Item.StackSize > 1;
	switch (Action)
	{
	case EAcInventoryItemAction::Details: return AcInventoryHelpers::InspectLabel();
	case EAcInventoryItemAction::Use: return LOCTEXT("ItemUse", "Use");
	case EAcInventoryItemAction::EquipStow: return bFound && Item.bWielded ? LOCTEXT("ItemStow", "Stow")
		: LOCTEXT("ItemEquip", "Equip");
	case EAcInventoryItemAction::Move: return LOCTEXT("ItemMove", "Move to the Open Pack");
	case EAcInventoryItemAction::Split: return LOCTEXT("ItemSplit", "Split Off Half");
	case EAcInventoryItemAction::Merge: return LOCTEXT("ItemMerge", "Combine with a Matching Stack");
	case EAcInventoryItemAction::Give:
		if (Domain && Domain->GetGamepadInUse())
		{
			// #9506: who gets it, as nothing shows the pad's player whom they targeted before the window opened.
			const int64 TargetIid = Domain->GetGamepadGiveTarget();
			const FText Name = FText::FromString(TargetIid ? Domain->FindObjectName(TargetIid) : FString());
			if (TargetIid == 0)
			{
				return LOCTEXT("ItemGiveChoose", "Give to...");
			}
			if (!Name.IsEmpty())
			{
				return FText::Format(bStack ? LOCTEXT("ItemGiveSomeTo", "Give Some to {0}...") : LOCTEXT("ItemGiveTo", "Give to {0}"), Name);
			}
		}
		return bStack ? LOCTEXT("ItemGiveSome", "Give Some to Your Target...")
		: LOCTEXT("ItemGive", "Give to Your Target");
	case EAcInventoryItemAction::Drop: return bStack ? LOCTEXT("ItemDropStack", "Drop the Stack") : LOCTEXT("ItemDrop", "Drop");
	case EAcInventoryItemAction::DropQuantity: return LOCTEXT("ItemDropSome", "Drop Some...");
	case EAcInventoryItemAction::Favorite: return bFound && Item.bFavorite ? LOCTEXT("ItemUnfavorite", "Remove from Favorites")
		: LOCTEXT("ItemFavorite", "Add to Favorites");
	case EAcInventoryItemAction::Protected: return bFound && Item.bProtected ? LOCTEXT("ItemUnprotect", "Remove Protection")
		: LOCTEXT("ItemProtect", "Protect");
	case EAcInventoryItemAction::Inscribe: return LOCTEXT("ItemInscribe", "Inscribe...");
	default: return FText::GetEmpty();
	}
}

FText UAcInventoryWidget::ItemActionDisabledReason(int64 Iid, EAcInventoryItemAction Action) const
{
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Item))
	{
		return FText::GetEmpty();
	}
	if (!BoundModel->IsComplete())
	{
		return LOCTEXT("ItemWhyLoading", "Your inventory is still loading.");
	}
	if (Action == EAcInventoryItemAction::Inscribe)
	{
		// Its own owner's reasons: an inscription does not wait on the Inventory's requests.
		switch (Domain != nullptr && Domain->GetInscription() != nullptr ? Domain->GetInscription()->GetAvailability(Iid)
			: EAcInscriptionAvailability::None)
		{
		case EAcInscriptionAvailability::OtherScribe: return LOCTEXT("ItemWhyInscribeOther", "Someone else inscribed it.");
		case EAcInscriptionAvailability::NotCarried: return LOCTEXT("ItemWhyInscribeCarry", "You need to carry it.");
		case EAcInscriptionAvailability::TooLong:
			return LOCTEXT("ItemWhyInscribeLong", "Its inscription is too long to change here.");
		case EAcInscriptionAvailability::Busy: return LOCTEXT("ItemWhyInscribeBusy", "Wait for your last inscription to go.");
		default: return FText::GetEmpty();
		}
	}
	if (BoundModel->IsOperationPending() && Action != EAcInventoryItemAction::Details)
	{
		return LOCTEXT("ItemWhyBusy", "Wait for your last change to finish.");
	}
	switch (Action)
	{
	case EAcInventoryItemAction::EquipStow: return LOCTEXT("ItemWhyEquip", "This item can't be worn or wielded.");
	case EAcInventoryItemAction::Move: return SelectedContainerIid == 0 ? LOCTEXT("ItemWhyMoveNoPack", "Open a pack first.")
		: LOCTEXT("ItemWhyMoveHere", "It's already in the open pack.");
	case EAcInventoryItemAction::Split: return LOCTEXT("ItemWhySplit", "Only a stack of more than one splits.");
	case EAcInventoryItemAction::Merge: return LOCTEXT("ItemWhyMerge", "No stack of its kind in the open pack has room.");
	default: return FText::GetEmpty();
	}
}

TArray<FAcUiMenuItem> UAcInventoryWidget::BuildItemMenuEntries(int64 Iid) const
{
	using namespace AcInventoryMenu;
	TArray<FAcUiMenuItem> Entries;
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Item))
	{
		return Entries;
	}
	bool bGroupStart = false;
	const auto AddAction = [this, Iid, &Entries, &bGroupStart](EAcInventoryItemAction Action)
	{
		FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
		Entry.Label = ItemActionLabel(Iid, Action);
		Entry.Payload.Key = ActionKey;
		Entry.Payload.Id = Iid;
		Entry.Payload.Aux = static_cast<int32>(Action);
		Entry.bEnabled = IsItemActionEnabled(Iid, Action);
		Entry.DisabledReason = Entry.bEnabled ? FText::GetEmpty() : ItemActionDisabledReason(Iid, Action);
		Entry.bSeparatorBefore = bGroupStart;
		bGroupStart = false;
	};
	// Use and wear.
	AddAction(EAcInventoryItemAction::Use);
	bool bKeepAutomatic = true;
	const TArray<FEquipChoice> Choices = EquipChoices(Item, bKeepAutomatic);
	if (bKeepAutomatic)
	{
		AddAction(EAcInventoryItemAction::EquipStow);
	}
	const bool bActionsEnabled = BoundModel->IsComplete() && !BoundModel->IsOperationPending();
	for (const FEquipChoice& Choice : Choices)
	{
		FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
		Entry.Label = Choice.Label;
		Entry.Payload.Key = EquipSlotKey;
		Entry.Payload.Id = Iid;
		Entry.Payload.Aux = static_cast<int32>(Choice.Location);
		Entry.bEnabled = bActionsEnabled;
		Entry.DisabledReason = Entry.bEnabled ? FText::GetEmpty()
			: ItemActionDisabledReason(Iid, EAcInventoryItemAction::EquipStow);
	}
	if (const UAcGamepadCrossDomain* Crosses = Domain ? Domain->GetGamepadCrosses() : nullptr;
		Crosses && Crosses->CanAskForItemButton())
	{
		FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
		Entry.Label = LOCTEXT("ItemPutOnShortcut", "Put on Shortcut");
		Entry.Payload.Key = ShortcutKey;
		Entry.Payload.Id = Iid;
	}
	// Within the packs.
	bGroupStart = true;
	AddAction(EAcInventoryItemAction::Split);
	AddAction(EAcInventoryItemAction::Merge);
	AddAction(EAcInventoryItemAction::Move);
	// Out of the packs (Drop is not destructive: the item can be picked up again). With a vendor open, the
	// item may go on its sell list first (#2403: the Inventory is where the player sells from), and with a
	// container open, into it (ADR 0017 s9's menu equivalent of a drop on the loot window).
	bGroupStart = true;
	if (Domain && BoundModel->GetVendor().bActive)
	{
		FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
		Entry.Label = LOCTEXT("ItemSell", "Sell");
		Entry.Payload.Key = SellKey;
		Entry.Payload.Id = Iid;
		// A running trade first: its requests are what keeps the Inventory busy meanwhile.
		Entry.DisabledReason = Domain->GetVendorTransactionStatus().State == EAcVendorTransactionState::Running
			? LOCTEXT("ItemWhySellTrading", "Wait for the trade to finish.")
			: !bActionsEnabled ? ItemActionDisabledReason(Iid, EAcInventoryItemAction::Drop)
			: VendorSellRefusal(*Domain, *BoundModel, Iid);
		Entry.bEnabled = Entry.DisabledReason.IsEmpty();
		Entry.bSeparatorBefore = true;
		bGroupStart = false;
	}
	if (Domain != nullptr && Domain->GetOpenExternalRootIid() > 0 && !Item.bWielded)
	{
		const bool bHook = Domain->IsExternalHookOpen();
		FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
		Entry.Label = bHook ? LOCTEXT("ItemPlaceOnHook", "Place on Hook") : LOCTEXT("ItemStore", "Store in Container");
		Entry.Payload.Key = StoreKey;
		Entry.Payload.Id = Iid;
		Entry.bEnabled = bHook ? Domain->CanPlaceItemOnHook(Iid) : Domain->CanStoreItem(Iid);
		Entry.DisabledReason = Entry.bEnabled ? FText::GetEmpty()
			: !BoundModel->IsComplete() || BoundModel->IsOperationPending() ? ItemActionDisabledReason(Iid, EAcInventoryItemAction::Drop)
			: bHook ? LOCTEXT("ItemWhyHook", "The hook holds one item, and not a pack.")
			: LOCTEXT("ItemWhyStore", "There's no room for it in the container.");
		Entry.bSeparatorBefore = bGroupStart;
		bGroupStart = false;
	}
	AddAction(EAcInventoryItemAction::Give);
	AddAction(EAcInventoryItemAction::Drop);
	if (Item.StackSize > 1)
	{
		AddAction(EAcInventoryItemAction::DropQuantity);
	}
	// The player's own marks, then the details.
	bGroupStart = true;
	AddAction(EAcInventoryItemAction::Favorite);
	AddAction(EAcInventoryItemAction::Protected);
	// #4010: only an item that takes an inscription offers one, as retail's examine panel shows its field.
	if (Domain != nullptr && Domain->GetInscription() != nullptr &&
		Domain->GetInscription()->GetAvailability(Iid) != EAcInscriptionAvailability::None)
	{
		AddAction(EAcInventoryItemAction::Inscribe);
	}
	bGroupStart = true;
	AddAction(EAcInventoryItemAction::Details);
	return Entries;
}

bool UAcInventoryWidget::OpenItemMenu(int64 Iid, const FVector2D& ScreenPosition)
{
	FAcUiInventoryItem Item;
	if (ItemMenu == nullptr || BoundModel == nullptr || !BoundModel->FindItem(Iid, Item))
	{
		return false;
	}
	SelectItem(Iid);
	ItemMenuIid = Iid;
	ItemMenu->SetItems(BuildItemMenuEntries(Iid));
	ItemMenu->OpenAt(ScreenPosition);
	return ItemMenu->IsOpen();
}

void UAcInventoryWidget::HandleItemMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	ItemMenuIid = 0;
	if (Payload.Key == AcInventoryMenu::EquipSlotKey)
	{
		ExecuteEquipToSlot(Payload.Id, static_cast<int64>(static_cast<uint32>(Payload.Aux)));
	}
	else if (Payload.Key == AcInventoryMenu::SellKey)
	{
		// As a double-click while the Vendor is open: onto its sell list, its footer saying what it refused.
		UAcVendorWidget* Vendor = Domain ? Domain->GetVendorWidget() : nullptr;
		if (!Vendor || !Vendor->TakeDoubleClickedItem(Payload.Id))
		{
			SetFooter(LOCTEXT("SellUnavailable", "That item can't be sold right now."), EAcUiTone::Warning);
		}
		RefreshSelectionPresentation();
	}
	else if (Payload.Key == AcInventoryMenu::ShortcutKey)
	{
		FAcUiInventoryItem Item;
		UAcGamepadCrossDomain* Crosses = Domain ? Domain->GetGamepadCrosses() : nullptr;
		if (Crosses && BoundModel && BoundModel->FindItem(Payload.Id, Item))
		{
			Crosses->AskForItemButton(*this, Payload.Id, Item.Name);
		}
	}
	else if (Payload.Key == AcInventoryMenu::StoreKey)
	{
		// Checked again as it runs: the container may have closed or filled since the menu opened.
		const bool bSent = Domain != nullptr && (Domain->IsExternalHookOpen()
			? Domain->PlaceItemOnHook(Payload.Id) : Domain->StoreItemInExternalContainer(Payload.Id));
		if (!bSent)
		{
			SetFooter(LOCTEXT("StoreUnavailable", "That item can't go in the container right now."), EAcUiTone::Warning);
		}
		RefreshSelectionPresentation();
	}
	else if (Payload.Key == AcInventoryMenu::ActionKey)
	{
		// The action is checked again as it runs: the inventory may have moved on since the menu opened.
		ExecuteItemAction(Payload.Id, static_cast<EAcInventoryItemAction>(Payload.Aux));
	}
}

void UAcInventoryWidget::ExecuteEquipToSlot(int64 Iid, int64 Location)
{
	SelectItem(Iid);
	FAcUiInventoryItem Item;
	if (Domain == nullptr || BoundModel == nullptr || !BoundModel->FindItem(Iid, Item) || !BoundModel->IsComplete() ||
		BoundModel->IsOperationPending())
	{
		return;
	}
	if (!Domain->EquipItemToSlot(Iid, Location))
	{
		SetFooter(LOCTEXT("EquipSlotRefused", "You can't put that item there."), EAcUiTone::Warning);
	}
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::CloseStaleItemMenu()
{
	FAcUiInventoryItem Item;
	if (ItemMenu != nullptr && ItemMenu->IsOpen() &&
		(BoundModel == nullptr || !BoundModel->FindItem(ItemMenuIid, Item)))
	{
		// Its item has gone (dropped, given, taken away): nothing on the menu acts on it any more.
		ItemMenu->Close();
	}
}

void UAcInventoryWidget::CloseMenus()
{
	if (ItemMenu != nullptr)
	{
		ItemMenu->Close();
	}
	if (SettingsMenu != nullptr)
	{
		SettingsMenu->Close();
	}
	ItemMenuIid = 0;
}

void UAcInventoryWidget::HandleSettingsClicked()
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
	ApplyViewPreferences();
	// Under the button, its right edge on the button's (the title row's right end).
	SettingsMenu->OpenBelow(*SettingsButton, true);
}

#undef LOCTEXT_NAMESPACE
