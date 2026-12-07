#pragma once

#include "AcUiInventoryModel.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiRichTooltip.h"

class UTextBlock;
class UTexture2D;

/**
 * The Vendor window's pieces that need no widget (ADR 0046 P3-19): its columns, its words, and where a
 * currency's icon comes from. Pure over their arguments.
 */
namespace AcVendorWidgetParts
{
	/** The goods' columns: the item (how many is its slot's count, as in the pack), its name, and the price. */
	inline constexpr int32 ListItem = 0;
	inline constexpr int32 ListName = 1;
	inline constexpr int32 ListPrice = 2;
	TArray<FAcUiListColumn> ListColumns();

	/** The trade list's columns: the item, its name, how many (a stepper for a purchase), the price, remove. */
	inline constexpr int32 TradeItem = 0;
	inline constexpr int32 TradeName = 1;
	inline constexpr int32 TradeQuantity = 2;
	inline constexpr int32 TradePrice = 3;
	inline constexpr int32 TradeRemove = 4;
	TArray<FAcUiListColumn> TradeColumns();

	/** A goods row's payload key. */
	inline const FName StockKey(TEXT("Stock"));

	/**
	 * The goods' category filter (#2403): "All", then retail's vendor categories (gmVendorUI's type menu),
	 * each an ItemType mask. All is first and the default (retail had none); it also shows a type no
	 * category names (money, an unknown type).
	 */
	inline const FName AllCategoryKey(TEXT("All"));
	/** Whether Item is under the category Key: All holds everything, a category (ItemType & mask) != 0. */
	bool IsInCategory(const FAcUiVendorItem& Item, FName Key);
	/** The dropdown's choices for Items: All, then each retail category holding one of them, in retail's order. */
	TArray<FAcUiDropdownOption> PresentCategories(const TArray<FAcUiVendorItem>& Items);

	/** A vendor item as an inventory item, for its art (AcInventoryHelpers::ItemArt). */
	FAcUiInventoryItem ArtItem(const FAcUiVendorItem& Item);
	/** One of the player's items this vendor will not buy. */
	bool IsRefused(const FAcUiVendorItem& Item);
	/** Why the vendor will not buy it, in a sentence, for the tooltip, the item menu and the footer. */
	FText RefusalDetail(int64 Flags, const FAcUiVendor& Vendor);
	/**
	 * An item's trade lines, under the item tooltip's title (#2321; a goods row's, and the Inventory's own
	 * item's while a vendor is open, #2403): its price, or the vendor's offer, with
	 * PriceIcon (null draws none), then what the player should know (how many are in stock, worn, marked,
	 * refused, a whole stack).
	 */
	FAcUiRichTooltipContent TradeLines(const FAcUiVendorItem& Item, bool bSell, const FAcUiVendor& Vendor,
		UTexture2D* PriceIcon);
	/** How many a row's slot counts: none (-1) for a vendor's unlimited stock or a single item. */
	int32 SlotCount(const FAcUiVendorItem& Item);
	/** The commit's label for what is staged: "Sell", "Buy" or "Sell and buy" (the sale goes first). */
	FText CommitLabel(bool bSells, bool bBuys);
	/** An item's name, or a placeholder for a nameless one. */
	FText ItemName(const FString& Name);
	/** A currency's name for its tooltip: "Pyreals", or the vendor's other currency. */
	FText CurrencyName(const FAcUiVendor& Vendor, bool bPyreals);
	/**
	 * The icon DID of the currency Wcid from what the model holds: the player's largest stack of it,
	 * else one among the vendor's goods; 0 when neither has it.
	 */
	int64 FindCurrencyIconDid(const UAcUiInventoryModel& Model, int64 Wcid);
	/**
	 * A runtime name that ends in an ellipsis where it does not fit, clipped to its box, and known to
	 * the text check as shortened on purpose (AcUiTextCheck::ElidingTextTag) once it is built.
	 */
	void MarkEliding(UTextBlock& Text);
}
