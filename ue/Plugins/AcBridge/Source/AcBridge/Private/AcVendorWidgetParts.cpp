#include "AcVendorWidgetParts.h"

#include "AcUiTextCheck.h"
#include "ac_bridge_protocol.h"

#include "Components/TextBlock.h"
#include "Types/ISlateMetaData.h"

#define LOCTEXT_NAMESPACE "MattekarVendor"

namespace AcVendorWidgetParts
{
	static FAcUiListColumn Column(float FixedWidth, EAcUiCellKind Kind, EHorizontalAlignment Align, bool bEllipsis)
	{
		FAcUiListColumn Result;
		Result.FixedWidth = FixedWidth;
		Result.Kind = Kind;
		Result.Align = Align;
		Result.bEllipsis = bEllipsis;
		return Result;
	}

	TArray<FAcUiListColumn> ListColumns()
	{
		return {
			Column(32.0f, EAcUiCellKind::Item, HAlign_Left, false),
			Column(0.0f, EAcUiCellKind::Text, HAlign_Left, true),
			Column(84.0f, EAcUiCellKind::Currency, HAlign_Right, false),
		};
	}

	TArray<FAcUiListColumn> TradeColumns()
	{
		return {
			Column(32.0f, EAcUiCellKind::Item, HAlign_Left, false),
			Column(0.0f, EAcUiCellKind::Text, HAlign_Left, true),
			Column(112.0f, EAcUiCellKind::Number, HAlign_Right, false),
			Column(84.0f, EAcUiCellKind::Currency, HAlign_Right, false),
			Column(36.0f, EAcUiCellKind::Number, HAlign_Center, false),
		};
	}

	/** One of retail's vendor categories: its key, its label and the ItemType bits it takes. */
	struct FVendorCategory
	{
		FName Key;
		FText Label;
		uint32 Mask = 0;
	};

	/** Retail's categories, its labels and masks, in its order (gmVendorUI, ListContainsType). */
	static TArray<FVendorCategory> RetailCategories()
	{
		return {
			{TEXT("Armor"), LOCTEXT("CategoryArmor", "Armor"), 0x2u},
			{TEXT("BooksPaper"), LOCTEXT("CategoryBooksPaper", "Books, Paper"), 0x2000u},
			{TEXT("Clothing"), LOCTEXT("CategoryClothing", "Clothing"), 0x4u},
			{TEXT("Containers"), LOCTEXT("CategoryContainers", "Containers"), 0x200u},
			{TEXT("Food"), LOCTEXT("CategoryFood", "Food"), 0x20u},
			{TEXT("Gems"), LOCTEXT("CategoryGems", "Gems"), 0x800u},
			{TEXT("Jewelry"), LOCTEXT("CategoryJewelry", "Jewelry"), 0x8u},
			{TEXT("KeysTools"), LOCTEXT("CategoryKeysTools", "Keys, Tools"), 0x20004000u},
			{TEXT("Miscellaneous"), LOCTEXT("CategoryMiscellaneous", "Miscellaneous"), 0x490u},
			{TEXT("Services"), LOCTEXT("CategoryServices", "Services"), 0x100000u},
			{TEXT("SpellComponents"), LOCTEXT("CategorySpellComponents", "Spell Components"), 0x1000u},
			{TEXT("TradeNotes"), LOCTEXT("CategoryTradeNotes", "Trade Notes"), 0x40000u},
			{TEXT("Weapons"), LOCTEXT("CategoryWeapons", "Weapons"), 0x101u},
			{TEXT("ManaStones"), LOCTEXT("CategoryManaStones", "Mana Stones"), 0x80000u},
			{TEXT("MagicItems"), LOCTEXT("CategoryMagicItems", "Magic Items"), 0x8000u},
			{TEXT("AlchemicalItems"), LOCTEXT("CategoryAlchemicalItems", "Alchemical Items"), 0x4800000u},
			{TEXT("CookingItems"), LOCTEXT("CategoryCookingItems", "Cooking Items"), 0x400000u},
			{TEXT("FletchingItems"), LOCTEXT("CategoryFletchingItems", "Fletching Items"), 0x9000000u},
		};
	}

	static bool HasTypeIn(const FAcUiVendorItem& Item, uint32 Mask)
	{
		return (static_cast<uint32>(Item.ItemType) & Mask) != 0u;
	}

	bool IsInCategory(const FAcUiVendorItem& Item, FName Key)
	{
		if (Key == AllCategoryKey)
		{
			return true;
		}
		for (const FVendorCategory& Category : RetailCategories())
		{
			if (Category.Key == Key)
			{
				return HasTypeIn(Item, Category.Mask);
			}
		}
		return false;
	}

	TArray<FAcUiDropdownOption> PresentCategories(const TArray<FAcUiVendorItem>& Items)
	{
		TArray<FAcUiDropdownOption> Options;
		Options.Add({AllCategoryKey, LOCTEXT("CategoryAll", "All")});
		for (const FVendorCategory& Category : RetailCategories())
		{
			const bool bPresent = Items.ContainsByPredicate([&Category](const FAcUiVendorItem& Item)
			{
				return HasTypeIn(Item, Category.Mask);
			});
			if (bPresent)
			{
				Options.Add({Category.Key, Category.Label});
			}
		}
		return Options;
	}

	FAcUiInventoryItem ArtItem(const FAcUiVendorItem& Item)
	{
		FAcUiInventoryItem Art;
		Art.Iid = Item.Iid;
		Art.Wcid = Item.Wcid;
		Art.ItemType = Item.ItemType;
		Art.BaseIconDid = Item.BaseIconDid;
		Art.UnderlayIconDid = Item.UnderlayIconDid;
		Art.OverlayIconDid = Item.OverlayIconDid;
		Art.UiEffects = Item.UiEffects;
		return Art;
	}

	bool IsRefused(const FAcUiVendorItem& Item)
	{
		return (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0 && (Item.Flags & AC_VENDOR_ITEM_ACCEPTED) == 0;
	}

	FText RefusalDetail(int64 Flags, const FAcUiVendor& Vendor)
	{
		if ((Flags & AC_VENDOR_ITEM_REJECTED_RETAINED) != 0)
		{
			return LOCTEXT("RetainedDetail", "A retained item can't be sold.");
		}
		if ((Flags & AC_UI_VENDOR_ITEM_REJECTED_UNSELLABLE) != 0)
		{
			return LOCTEXT("UnsellableDetail", "This item can't be sold.");
		}
		if ((Flags & AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY) != 0)
		{
			return LOCTEXT("NotEmptyDetail", "Empty it before you sell it.");
		}
		if ((Flags & AC_VENDOR_ITEM_REJECTED_NO_VALUE) != 0)
		{
			return LOCTEXT("NoValueDetail", "It's worth nothing to a vendor.");
		}
		if ((Flags & AC_VENDOR_ITEM_REJECTED_BELOW_MIN) != 0)
		{
			return Vendor.MinimumValue > 0
				? FText::Format(LOCTEXT("BelowMinDetail",
					"This vendor buys only items worth at least {0}|plural(one={0} pyreal,other={0} pyreals)."),
					FText::AsNumber(Vendor.MinimumValue))
				: LOCTEXT("BelowMinPlain", "It's worth too little to this vendor.");
		}
		if ((Flags & AC_VENDOR_ITEM_REJECTED_ABOVE_MAX) != 0)
		{
			return Vendor.MaximumValue > 0
				? FText::Format(LOCTEXT("AboveMaxDetail",
					"This vendor buys only items worth up to {0}|plural(one={0} pyreal,other={0} pyreals)."),
					FText::AsNumber(Vendor.MaximumValue))
				: LOCTEXT("AboveMaxPlain", "It's worth too much to this vendor.");
		}
		if ((Flags & AC_VENDOR_ITEM_REJECTED_MAGIC) != 0)
		{
			return LOCTEXT("MagicDetail", "This vendor doesn't buy magical items.");
		}
		return LOCTEXT("NotBoughtDetail", "This vendor doesn't buy this kind of item.");
	}

	FAcUiRichTooltipContent TradeLines(const FAcUiVendorItem& Item, bool bSell, const FAcUiVendor& Vendor,
		UTexture2D* PriceIcon)
	{
		FAcUiRichTooltipContent Lines;
		const bool bRefused = bSell && IsRefused(Item);
		if (!bRefused)
		{
			// What the vendor asks for one, in its currency; what it pays for the whole, in pyreals.
			Lines.AddRow(bSell ? LOCTEXT("RowOffer", "Vendor pays") : LOCTEXT("RowPrice", "Price"),
				FText::AsNumber(bSell ? Item.TotalPrice : Item.UnitPrice), EAcUiTone::Normal, PriceIcon);
		}
		if (!bSell && (Item.Flags & AC_VENDOR_ITEM_UNLIMITED) == 0 && Item.Quantity > 0)
		{
			Lines.AddNote(FText::Format(LOCTEXT("InStock", "{0} in stock."), FText::AsNumber(Item.Quantity)));
		}
		if (bSell && (Item.Flags & AC_VENDOR_ITEM_WIELDED) != 0)
		{
			Lines.AddNote(LOCTEXT("WornNote", "You're wearing it."));
		}
		if (Item.bFavorite)
		{
			Lines.AddNote(LOCTEXT("FavoriteNote", "Marked favorite."));
		}
		if (Item.bProtected)
		{
			Lines.AddNote(LOCTEXT("ProtectedNote", "Protected."));
		}
		if (bRefused)
		{
			Lines.AddNote(RefusalDetail(Item.Flags, Vendor), EAcUiTone::Warning);
		}
		else if (bSell && Item.Quantity > 1)
		{
			// Retail sells the whole stack; the price is for all of it.
			Lines.AddNote(LOCTEXT("WholeStackNote", "The vendor buys the whole stack."));
		}
		return Lines;
	}

	int32 SlotCount(const FAcUiVendorItem& Item)
	{
		if ((Item.Flags & AC_VENDOR_ITEM_UNLIMITED) != 0 || Item.Quantity <= 1)
		{
			return -1;
		}
		return static_cast<int32>(FMath::Min<int64>(Item.Quantity, MAX_int32));
	}

	FText CommitLabel(bool bSells, bool bBuys)
	{
		if (bSells && bBuys)
		{
			return LOCTEXT("SellAndBuy", "Sell and buy");
		}
		return bSells ? LOCTEXT("Sell", "Sell") : LOCTEXT("Buy", "Buy");
	}

	FText ItemName(const FString& Name)
	{
		return Name.IsEmpty() ? LOCTEXT("UnnamedItem", "Unnamed item") : FText::FromString(Name);
	}

	FText CurrencyName(const FAcUiVendor& Vendor, bool bPyreals)
	{
		if (bPyreals || !Vendor.bAlternateCurrency || Vendor.CurrencyName.IsEmpty())
		{
			return LOCTEXT("Pyreals", "Pyreals");
		}
		return FText::FromString(Vendor.CurrencyName);
	}

	int64 FindCurrencyIconDid(const UAcUiInventoryModel& Model, int64 Wcid)
	{
		if (Wcid <= 0)
		{
			return 0;
		}
		int64 Did = 0;
		int32 Largest = -1;
		for (const FAcUiInventoryItem& Item : Model.GetItems())
		{
			if (Item.Wcid == Wcid && Item.BaseIconDid > 0 && Item.StackSize > Largest)
			{
				Largest = Item.StackSize;
				Did = Item.BaseIconDid;
			}
		}
		if (Did != 0)
		{
			return Did;
		}
		for (const FAcUiVendorItem& Item : Model.GetVendorItems())
		{
			if (Item.Wcid == Wcid && Item.BaseIconDid > 0)
			{
				return Item.BaseIconDid;
			}
		}
		return 0;
	}

	void MarkEliding(UTextBlock& Text)
	{
		Text.SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		// Slate draws the ellipsis where the text meets a clip.
		Text.SetClipping(EWidgetClipping::ClipToBounds);
		const TSharedPtr<SWidget> Slate = Text.GetCachedWidget();
		if (!Slate.IsValid())
		{
			return;
		}
		const FName Tag(AcUiTextCheck::ElidingTextTag);
		for (const TSharedRef<FTagMetaData>& Existing : Slate->GetAllMetaData<FTagMetaData>())
		{
			if (Existing->Tag == Tag)
			{
				return;
			}
		}
		Slate->AddMetadata(MakeShared<FTagMetaData>(Tag));
	}
}

#undef LOCTEXT_NAMESPACE
