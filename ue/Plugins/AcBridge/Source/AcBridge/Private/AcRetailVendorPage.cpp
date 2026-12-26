#include "AcRetailVendorPage.h"

#include "AcBridgeInput.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiInventoryModel.h"
#include "AcWorldNameQuery.h"
#include "Components/Widget.h"
#include "ac_bridge_protocol.h"
#include "ac_vendor_pricing.h"

namespace
{
	/** One of the type menu's entries (gmVendorUI's VendorItemsUI::OpenVendor) and the item types it shows. */
	struct FAcVendorTypeEntry
	{
		const TCHAR* Name = TEXT("");
		int64 Mask = 0;
	};
}

static const FAcVendorTypeEntry GAcVendorTypeEntries[] = {
	{TEXT("Armor"), 0x2},
	{TEXT("Books, Paper"), 0x2000},
	{TEXT("Clothing"), 0x4},
	{TEXT("Containers"), 0x200},
	{TEXT("Food"), 0x20},
	{TEXT("Gems"), 0x800},
	{TEXT("Jewelry"), 0x8},
	{TEXT("Keys, Tools"), 0x20004000},
	{TEXT("Miscellaneous"), 0x490},
	{TEXT("Services"), 0x100000},
	{TEXT("Spell Components"), 0x1000},
	{TEXT("Trade Notes"), 0x40000},
	{TEXT("Weapons"), 0x101},
	{TEXT("Mana Stones"), 0x80000},
	{TEXT("Magic Items"), 0x8000},
	{TEXT("Alchemical Items"), 0x4800000},
	{TEXT("Cooking Items"), 0x400000},
	{TEXT("Fletching Items"), 0x9000000},
};

namespace
{
	struct FAcVendorTab
	{
		FAcRetailVendorPage::ETab Tab = FAcRetailVendorPage::ETab::Items;
		uint32 TabId = 0;
		uint32 PageId = 0;
	};
}

static const FAcVendorTab GAcVendorTabs[] = {
	{FAcRetailVendorPage::ETab::Items, AcVendorRetail::ItemsTab, AcVendorRetail::ItemsPage},
	{FAcRetailVendorPage::ETab::Buying, AcVendorRetail::BuyingTab, AcVendorRetail::BuyingPage},
	{FAcRetailVendorPage::ETab::Selling, AcVendorRetail::SellingTab, AcVendorRetail::SellingPage},
};

static FAcOriginalViewItemSlot MakeGoodsSlot(const FAcUiVendorItem& Item, int64 SelectedIid,
	int64 DisplayedCount, const FString& PluralName)
{
	FAcOriginalViewItemSlot Slot;
	Slot.bHasItem = true;
	Slot.Icon = static_cast<uint32>(Item.BaseIconDid);
	Slot.Underlay = static_cast<uint32>(Item.UnderlayIconDid);
	Slot.Overlay = static_cast<uint32>(Item.OverlayIconDid);
	Slot.ItemType = static_cast<uint32>(Item.ItemType);
	Slot.Effects = static_cast<uint32>(Item.UiEffects);
	Slot.bSelected = Item.Iid == SelectedIid;
	Slot.Tooltip = AcInventoryRetail::MakeItemTooltip(Item.Name, DisplayedCount, PluralName);
	return Slot;
}

void FAcRetailVendorPage::Reset()
{
	ShownVendor = 0;
	ShownVendorSession = 0;
	bMenuOpen = false;
	bCloseAsked = false;
	SlotItems.Reset();
	PurchaseQuantities.Reset();
	BuyLines.Reset();
	SellLines.Reset();
}

void FAcRetailVendorPage::Sync(IAcOriginalViewRetailWindow& Window, const UAcUiInventoryModel& Model,
	const UAcInventoryDomain& Inventory, int64 SelectedIid)
{
	namespace Retail = AcVendorRetail;
	const FAcUiVendor Vendor = Model.GetVendor();
	ShownVendorSession = Vendor.SessionGeneration;
	if (Vendor.VendorIid != ShownVendor)
	{
		// OpenVendor: a new vendor opens on Items with the menu's first type; the same vendor's refresh (after a trade)
		// keeps the tab and the type.
		ShownVendor = Vendor.VendorIid;
		Tab = bOpenOnSelling ? ETab::Selling : ETab::Items;
		TypeIndex = 0;
		bMenuOpen = false;
		bSelectFirst = true;
		bCloseAsked = false;
	}
	bOpenOnSelling = false;
	Selected = SelectedIid;
	SlotItems.Reset();
	PurchaseQuantities.Reset();

	// UIElement_Panel::Update: the open tab's page shows and the tab takes state 0x0C; the others hide, at 0x0B.
	for (const FAcVendorTab& Entry : GAcVendorTabs)
	{
		Window.SetVisible(Entry.PageId, Entry.Tab == Tab);
		Window.SetState(Entry.TabId, Entry.Tab == Tab ? Retail::TabOpenState : Retail::TabClosedState);
	}

	const TArray<FAcUiVendorItem> Stock = Model.GetVendorStock();
	const TArray<FAcUiVendorStageEntry> Stage = Model.GetVendorStage();
	const bool bOtherCurrency = Vendor.bAlternateCurrency;
	const FString Purse = AcEnvPanelRetail::FormatAmount(Vendor.AvailableCurrency);

	// The type menu: an entry for each type some good has, in retail's order; the choice kept, within them.
	TypeNames.Reset();
	TArray<int64> Masks;
	for (const FAcVendorTypeEntry& Entry : GAcVendorTypeEntries)
	{
		if (Stock.ContainsByPredicate([&Entry](const FAcUiVendorItem& Item) { return (Item.ItemType & Entry.Mask) != 0; }))
		{
			TypeNames.Add(Entry.Name);
			Masks.Add(Entry.Mask);
		}
	}
	TypeIndex = Masks.IsEmpty() ? 0 : FMath::Clamp(TypeIndex, 0, Masks.Num() - 1);
	Window.SetText(Retail::MenuDisplay, Masks.IsEmpty() ? FString() : TypeNames[TypeIndex]);
	Window.SetState(Retail::TypeMenu, bMenuOpen ? 6u : 1u);
	Window.SetState(Retail::MenuArrow, bMenuOpen ? 6u : 1u);

	// The goods: the stock of the chosen type in the server's order, less what the buy list holds of a finite one.
	const auto StagedOf = [&Stage](int64 Iid, bool bSell)
	{
		const FAcUiVendorStageEntry* Line = Stage.FindByPredicate([Iid, bSell](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.Iid == Iid && Entry.bSell == bSell;
		});
		return Line ? Line->Quantity : 0;
	};
	TArray<FAcOriginalViewItemSlot> Goods;
	TArray<int64> GoodsIids;
	const FAcUiVendorItem* SelectedGood = nullptr;
	FString SelectedPluralName;
	for (const FAcUiVendorItem& Item : Stock)
	{
		if (Masks.IsEmpty() || (Item.ItemType & Masks[TypeIndex]) == 0)
		{
			continue;
		}
		// Unlimited stock (-1, carried unsigned) always shows; a finite one shows what the buy list leaves.
		const bool bUnlimited = Item.Quantity < 0 || Item.Quantity >= static_cast<int64>(UINT32_MAX);
		const int64 Remaining = Item.Quantity - StagedOf(Item.Iid, false);
		if (!bUnlimited && Remaining <= 0)
		{
			continue;
		}
		if (bSelectFirst)
		{
			// Paint the new list, selection and quote together. The host also sends this selection to gameplay.
			bSelectFirst = false;
			Selected = Item.Iid;
			PendingSelection = Item.Iid;
		}
		const FAcWorldStackName Stack = Inventory.FindStackName(Item.Iid);
		const int64 StackSize = FMath::Max<int64>(Stack.StackSize, 1);
		const int32 DisplayedCount = static_cast<int32>(FMath::Min<int64>(AcVendorMaxLineQuantity,
			bUnlimited ? StackSize : FMath::Min(StackSize, Remaining)));
		PurchaseQuantities.Add(Item.Iid, Inventory.GetRetailVendorPurchaseQuantity(Item, DisplayedCount));
		Goods.Add(MakeGoodsSlot(Item, Selected, DisplayedCount, Stack.PluralName));
		GoodsIids.Add(Item.Iid);
		if (Item.Iid == Selected)
		{
			SelectedGood = &Item;
			SelectedPluralName = Stack.PluralName;
		}
	}
	Window.SetItemList(Retail::GoodsList, Goods);
	SlotItems.Add(Retail::GoodsList, GoodsIids);
	if (SelectedGood)
	{
		const int64 Quantity = PurchaseQuantities.FindRef(SelectedGood->Iid);
		const uint32 Price = SelectedGood->UnitValue >= 0 && SelectedGood->UnitValue <= INT32_MAX
			? AcVendorPurchasePrice(static_cast<uint32>(SelectedGood->UnitValue),
				static_cast<uint32>(SelectedGood->ItemType), Vendor.SellPriceMultiplier, static_cast<uint32>(Quantity)) : 0u;
		Window.SetText(Retail::GoodsName,
			AcInventoryRetail::MakeItemTooltip(SelectedGood->Name, Quantity, SelectedPluralName));
		Window.SetText(Retail::GoodsCost, bOtherCurrency
			? FString::Printf(TEXT("This item costs %u %s. You have %lld %s."), Price,
				*Vendor.CurrencyName, Vendor.AvailableCurrency, *Vendor.CurrencyName)
			: FString::Printf(TEXT("%s %sp (you have %sp)"), Quantity > 1 ? TEXT("cost") : TEXT("costs"),
				*AcEnvPanelRetail::FormatAmount(Price), *Purse));
	}
	else
	{
		Window.SetText(Retail::GoodsName, FString());
		Window.SetText(Retail::GoodsCost, FString());
	}
	Window.SetGhosted(Retail::BuyButton, !SelectedGood);
	Window.SetGhosted(Retail::AddToListButton, !SelectedGood);

	// The buy and sell lists, each with its total and the purse; their buttons ghost as UpdateBuyUI / UpdateSellUI do.
	BuyQuantities.Reset();
	const auto FillList = [&](bool bSell)
	{
		TArray<FAcOriginalViewItemSlot> Slots;
		TArray<int64> Iids;
		int64 Count = 0;
		int64 Total = 0;
		for (const FAcUiVendorStageEntry& Line : Stage)
		{
			if (Line.bSell != bSell)
			{
				continue;
			}
			FAcUiInventoryItem Owned;
			FAcUiVendorItem Good;
			if (bSell && Model.FindItem(Line.Iid, Owned))
			{
				Slots.Add(AcInventoryRetail::MakeItemSlot(Owned, Selected, Inventory.FindStackPluralName(Owned.Iid),
					&Inventory.GetItemCooldowns()));
			}
			else if (!bSell && Model.FindVendorGoods(Line.Iid, Good))
			{
				const FAcWorldStackName Stack = Inventory.FindStackName(Line.Iid);
				Slots.Add(MakeGoodsSlot(Good, Selected, Stack.MaxStackSize > 1u ? Line.Quantity : 1, Stack.PluralName));
			}
			else
			{
				continue;
			}
			Iids.Add(Line.Iid);
			if (!bSell)
			{
				BuyQuantities.Add(Line.Iid, Line.Quantity);
			}
			Count += Line.Quantity;
			Total += Line.TotalPrice;
		}
		const uint32 ListId = bSell ? Retail::SellList : Retail::BuyList;
		Window.SetItemList(ListId, Slots);
		const FString Noun = Count == 1 ? TEXT("item") : TEXT("items");
		const FString Verb = bSell ? TEXT("Selling") : TEXT("Buying");
		Window.SetText(bSell ? Retail::SellTotal : Retail::BuyTotal, bOtherCurrency && !bSell
			? FString::Printf(TEXT("%s %lld %s worth %lld %s."), *Verb, Count, *Noun, Total, *Vendor.CurrencyName)
			: FString::Printf(TEXT("%s %lld %s worth %sp"), *Verb, Count, *Noun,
				*AcEnvPanelRetail::FormatAmount(Total)));
		Window.SetText(bSell ? Retail::SellPurse : Retail::BuyPurse, bOtherCurrency && !bSell
			? FString::Printf(TEXT("You have %lld %s."), Vendor.AvailableCurrency, *Vendor.CurrencyName)
			: FString::Printf(TEXT("You have %sp"), *Purse));
		const bool bNoList = Iids.IsEmpty();
		const bool bNoLine = !Iids.Contains(Selected);
		Window.SetGhosted(bSell ? Retail::SellAllButton : Retail::BuyAllButton, bNoList);
		Window.SetGhosted(bSell ? Retail::SellClearListButton : Retail::BuyClearListButton, bNoList);
		Window.SetGhosted(bSell ? Retail::SellItemButton : Retail::BuyItemButton, bNoLine);
		Window.SetGhosted(bSell ? Retail::SellClearItemButton : Retail::BuyClearItemButton, bNoLine);
		(bSell ? SellLines : BuyLines) = Iids;
		SlotItems.Add(ListId, MoveTemp(Iids));
	};
	FillList(false);
	FillList(true);
}

int64 FAcRetailVendorPage::FindSlotIid(uint32 ListId, int32 Index) const
{
	const TArray<int64>* Iids = SlotItems.Find(ListId);
	return Iids && Iids->IsValidIndex(Index) ? (*Iids)[Index] : 0;
}

bool FAcRetailVendorPage::IsSelectedIn(uint32 ListId) const
{
	const TArray<int64>* Iids = SlotItems.Find(ListId);
	return Selected > 0 && Iids && Iids->Contains(Selected);
}

void FAcRetailVendorPage::BuyNow(int64 Iid, UAcInventoryDomain& Inventory) const
{
	Inventory.BuyVendorItemNow(Iid, PurchaseQuantities.FindRef(Iid));
}

void FAcRetailVendorPage::HandleButton(uint32 ElementId, UAcInventoryDomain& Inventory)
{
	namespace Retail = AcVendorRetail;
	for (const FAcVendorTab& Entry : GAcVendorTabs)
	{
		if (ElementId == Entry.TabId)
		{
			Tab = Entry.Tab;
			CloseMenu();
			return;
		}
	}
	switch (ElementId)
	{
	case Retail::BuyButton:
		if (IsSelectedIn(Retail::GoodsList))
		{
			BuyNow(Selected, Inventory);
		}
		break;
	case Retail::AddToListButton:
		if (IsSelectedIn(Retail::GoodsList))
		{
			// AddToBuyList: a repeat adds to the line, up to the line's limit.
			const int64 Listed = BuyQuantities.FindRef(Selected);
			const int64 Quantity = PurchaseQuantities.FindRef(Selected);
			if (Quantity > 0 && Listed < AcVendorMaxLineQuantity)
			{
				Inventory.StageVendorBuy(Selected, FMath::Min(AcVendorMaxLineQuantity, Listed + Quantity));
			}
		}
		break;
	case Retail::BuyItemButton:
		if (IsSelectedIn(Retail::BuyList))
		{
			Inventory.CommitVendorLines(EAcVendorCommitSides::BuyOnly, Selected);
		}
		break;
	case Retail::BuyAllButton:
		Inventory.CommitVendorLines(EAcVendorCommitSides::BuyOnly);
		break;
	case Retail::BuyClearItemButton:
		if (IsSelectedIn(Retail::BuyList))
		{
			Inventory.UnstageVendorItem(Selected, false);
		}
		break;
	case Retail::BuyClearListButton:
		Inventory.ClearVendorSide(false, BuyLines);
		break;
	case Retail::SellItemButton:
		if (IsSelectedIn(Retail::SellList))
		{
			Inventory.CommitVendorLines(EAcVendorCommitSides::SellOnly, Selected);
		}
		break;
	case Retail::SellAllButton:
		Inventory.CommitVendorLines(EAcVendorCommitSides::SellOnly);
		break;
	case Retail::SellClearItemButton:
		if (IsSelectedIn(Retail::SellList))
		{
			Inventory.UnstageVendorItem(Selected, true);
		}
		break;
	case Retail::SellClearListButton:
		Inventory.ClearVendorSide(true, SellLines);
		break;
	case Retail::CloseButton:
		// With both lists empty the page closes; otherwise it asks first (HandleButtonClicks).
		if (BuyLines.IsEmpty() && SellLines.IsEmpty())
		{
			Inventory.RequestVendorClose();
		}
		else
		{
			bCloseAsked = true;
		}
		break;
	default:
		break;
	}
}

void FAcRetailVendorPage::HandlePress(const IAcOriginalViewRetailWindow& Window, const FIntPoint& Pixel)
{
	FIntRect Rect;
	// The menu toggles its pop-up; a press anywhere else closes it (the pop-up's deactivation).
	const bool bOnMenu = Tab == ETab::Items && Window.FindElementRect(AcVendorRetail::TypeMenu, Rect) && Rect.Contains(Pixel);
	bMenuOpen = bOnMenu && !bMenuOpen && !TypeNames.IsEmpty();
}

void FAcRetailVendorPage::ChooseType(int32 Index)
{
	if (TypeNames.IsValidIndex(Index))
	{
		TypeIndex = Index;
		bSelectFirst = true;
	}
	bMenuOpen = false;
}

void FAcRetailVendorPage::ShowSellingForDrag()
{
	Tab = ETab::Selling;
	bMenuOpen = false;
}

void FAcRetailVendorPage::OpenOnSelling()
{
	ShowSellingForDrag();
	bOpenOnSelling = true;
}

void FAcRetailVendorPage::AnswerClose(bool bLeave, UAcInventoryDomain& Inventory)
{
	bCloseAsked = false;
	if (bLeave)
	{
		Inventory.RequestVendorClose();
	}
}

int64 FAcRetailVendorPage::TakePendingSelection()
{
	const int64 Iid = PendingSelection;
	PendingSelection = 0;
	return Iid;
}

void FAcRetailVendorPage::HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input)
{
	bMenuOpen = false;
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Iid > 0 && Input)
	{
		// A press selects what is in the slot (the client's own selection).
		Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Iid));
	}
}

void FAcRetailVendorPage::HandleSlotDoubleClicked(uint32 ListId, int32 Index, UAcInventoryDomain& Inventory)
{
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Iid <= 0)
	{
		return;
	}
	if (ListId == AcVendorRetail::GoodsList)
	{
		// A double-click on a good buys it at once.
		BuyNow(Iid, Inventory);
	}
	else if (ListId == AcVendorRetail::BuyList || ListId == AcVendorRetail::SellList)
	{
		// A double-click on a line takes it off its list.
		Inventory.RemoveRetailVendorLine(Iid, ListId == AcVendorRetail::SellList);
	}
}

UDragDropOperation* FAcRetailVendorPage::BeginSellDrag(UWidget& Surface, int32 Index,
	UAcInventoryDomain& Inventory) const
{
	const int64 Iid = FindSlotIid(AcVendorRetail::SellList, Index);
	const UAcUiInventoryModel* Model = Inventory.GetModel();
	FAcUiInventoryItem Item;
	if (Tab != ETab::Selling || Iid <= 0 || !Model || !Model->FindItem(Iid, Item))
	{
		return nullptr;
	}
	const FAcUiVendor Vendor = Model->GetVendor();
	if (!Vendor.bActive || Vendor.VendorIid != ShownVendor || Vendor.SessionGeneration != ShownVendorSession ||
		!Inventory.UnstageVendorItem(Iid, true))
	{
		return nullptr;
	}

	// The Selling line was already removed when stock picked up the tile. It remains owned,
	// so the rest of the gesture only carries the icon, even if it ends with Escape.
	UAcCursorLeasedDragOperation* Operation = NewObject<UAcCursorLeasedDragOperation>(&Surface);
	AcInventoryHelpers::LeaseDragCursor(Surface.GetWorld(), *Operation, TEXT("vendor_sell_drag"));
	constexpr int32 SellSlotSize = 32;
	AcInventoryHelpers::AttachDragPicture(*Operation, AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [&Inventory](int64 Did, bool bRequired)
		{
			return Did > 0 && Did <= 0xFFFFFFFFll ? Inventory.ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, SellSlotSize));
	return Operation;
}
