// The Vendor's words for the player (ADR 0046 section 9): the commit's question and what a refused
// step says. The domain puts them in the trade's status (vendor_status reads it) and the window shows
// them, so both say the same thing.

#include "AcInventoryHelpers.h"

#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarVendor"

namespace AcInventoryHelpersVendor
{
	bool IsMarked(const FAcUiVendorStageEntry& Entry)
	{
		return Entry.bSell && (Entry.bEquipped || Entry.bFavorite || Entry.bProtected);
	}

	FText ItemName(const FAcUiVendorStageEntry& Entry)
	{
		return Entry.Name.IsEmpty() ? LOCTEXT("UnknownItem", "this item") : FText::FromString(Entry.Name);
	}

	/**
	 * The sale's sentence, when a sale gives up something the player wears or marked, or is worth a lot. A
	 * sale of several items is named as a whole ("Sell 12 items for 3,420 pyreals?"), never by its first.
	 */
	FText SaleSentence(TConstArrayView<FAcUiVendorStageEntry> Stage, int64 HighValue)
	{
		TArray<const FAcUiVendorStageEntry*> Marked;
		const FAcUiVendorStageEntry* Valuable = nullptr;
		int32 SellCount = 0;
		int64 SellTotal = 0;
		for (const FAcUiVendorStageEntry& Entry : Stage)
		{
			if (!Entry.bSell)
			{
				continue;
			}
			++SellCount;
			SellTotal += Entry.TotalPrice;
			if (IsMarked(Entry))
			{
				Marked.Add(&Entry);
			}
			else if (Entry.TotalPrice >= HighValue && !Valuable)
			{
				Valuable = &Entry;
			}
		}
		const FText Count = FText::AsNumber(SellCount);
		if (Marked.Num() > 1)
		{
			if (SellCount > Marked.Num())
			{
				return FText::Format(LOCTEXT("SellManyIncludingMarked",
					"Sell {0} items, including {1} you're wearing or marked favorite or protected?"), Count,
					FText::AsNumber(Marked.Num()));
			}
			return FText::Format(LOCTEXT("SellMarkedMany",
				"Sell {0} items you're wearing or marked favorite or protected?"), FText::AsNumber(Marked.Num()));
		}
		if (Marked.Num() == 1)
		{
			const FAcUiVendorStageEntry& Entry = *Marked[0];
			const bool bAlone = SellCount == 1;
			if (Entry.bEquipped)
			{
				return bAlone ? FText::Format(LOCTEXT("SellEquipped", "Sell your equipped {0}?"), ItemName(Entry))
					: FText::Format(LOCTEXT("SellManyEquipped", "Sell {1} items, including your equipped {0}?"),
						ItemName(Entry), Count);
			}
			if (Entry.bProtected)
			{
				return bAlone ? FText::Format(LOCTEXT("SellProtected", "Sell {0}? It's protected."), ItemName(Entry))
					: FText::Format(LOCTEXT("SellManyProtected", "Sell {1} items, including {0}? It's protected."),
						ItemName(Entry), Count);
			}
			return bAlone ? FText::Format(LOCTEXT("SellFavorite", "Sell {0}? It's marked favorite."), ItemName(Entry))
				: FText::Format(LOCTEXT("SellManyFavorite", "Sell {1} items, including {0}? It's marked favorite."),
					ItemName(Entry), Count);
		}
		if (Valuable != nullptr)
		{
			return SellCount == 1
				? FText::Format(LOCTEXT("SellValuable", "Sell {0} for {1}|plural(one={1} pyreal,other={1} pyreals)?"),
					ItemName(*Valuable), FText::AsNumber(Valuable->TotalPrice))
				: FText::Format(LOCTEXT("SellManyValuable",
					"Sell {0} items for {1}|plural(one={1} pyreal,other={1} pyreals)?"), Count, FText::AsNumber(SellTotal));
		}
		return FText::GetEmpty();
	}

	/**
	 * The items a vendor refused, by name and never by id: "Arrow", "Arrow and Dart", "Arrow and 2 more".
	 * A name staged twice is said once; a line with no name counts toward "more". Empty when none has a name.
	 */
	FText RefusedNames(TConstArrayView<FAcUiVendorStageEntry> Lines)
	{
		TArray<FString, TInlineAllocator<4>> Names;
		int32 Unnamed = 0;
		for (const FAcUiVendorStageEntry& Line : Lines)
		{
			if (Line.Name.IsEmpty())
			{
				++Unnamed;
			}
			else
			{
				Names.AddUnique(Line.Name);
			}
		}
		if (Names.IsEmpty())
		{
			return FText::GetEmpty();
		}
		const int32 Total = Names.Num() + Unnamed;
		if (Total == 1)
		{
			return FText::FromString(Names[0]);
		}
		if (Total == 2 && Names.Num() == 2)
		{
			return FText::Format(LOCTEXT("TwoNames", "{0} and {1}"), FText::FromString(Names[0]),
				FText::FromString(Names[1]));
		}
		return FText::Format(LOCTEXT("NameAndMore", "{0} and {1}|plural(one=1 more,other={1} more)"),
			FText::FromString(Names[0]), Total - 1);
	}
}

namespace AcInventoryHelpers
{
	FText VendorCurrencyUnit(const FAcUiVendor& Vendor, bool bPyreals, int64 Amount)
	{
		if (bPyreals || !Vendor.bAlternateCurrency || Vendor.CurrencyName.IsEmpty())
		{
			// The unit alone, agreeing with the amount it follows (#1992).
			return FText::Format(LOCTEXT("PyrealsUnit", "{0}|plural(one=pyreal,other=pyreals)"), Amount);
		}
		return FText::FromString(Vendor.CurrencyName);
	}

	bool VendorSaleGivesUpMarked(TConstArrayView<FAcUiVendorStageEntry> Stage)
	{
		return Stage.ContainsByPredicate(&AcInventoryHelpersVendor::IsMarked);
	}

	FText VendorConfirmationQuestion(const FAcUiVendor& Vendor, TConstArrayView<FAcUiVendorStageEntry> Stage,
		int64 BuyTotal)
	{
		// The model's threshold for a high-value line (GetVendorConfirmationReasons).
		constexpr int64 HighValue = 250000;
		TArray<FText, TInlineAllocator<2>> Sentences;
		const FText Sale = AcInventoryHelpersVendor::SaleSentence(Stage, HighValue);
		if (!Sale.IsEmpty())
		{
			Sentences.Add(Sale);
		}
		const bool bBuys = Stage.ContainsByPredicate([](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell; });
		const bool bValuableBuy = Stage.ContainsByPredicate(
			[](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell && Entry.TotalPrice >= HighValue; });
		if (bBuys && Vendor.bAlternateCurrency)
		{
			Sentences.Add(FText::Format(LOCTEXT("PayAlternate", "Pay this vendor in {0} ({1})?"),
				VendorCurrencyUnit(Vendor, false, BuyTotal), FText::AsNumber(BuyTotal)));
		}
		else if (bValuableBuy)
		{
			Sentences.Add(FText::Format(LOCTEXT("SpendMuch", "Spend {0} {1} on your buy list?"),
				FText::AsNumber(BuyTotal), VendorCurrencyUnit(Vendor, false, BuyTotal)));
		}
		if (Sentences.IsEmpty())
		{
			return LOCTEXT("TradeAnyway", "Go ahead with this trade?");
		}
		return Sentences.Num() == 1 ? Sentences[0]
			: FText::Format(LOCTEXT("TwoSentences", "{0} {1}"), Sentences[0], Sentences[1]);
	}

	FText VendorRefusalText(int32 State, int32 Error, bool bSellStep, bool bSaleDone,
		TConstArrayView<FAcUiVendorStageEntry> Refused)
	{
		FText Text;
		if (State == AC_INVENTORY_OPERATION_INDETERMINATE || State == AC_INVENTORY_OPERATION_TIMED_OUT ||
			Error == AC_INVENTORY_ERROR_TIMEOUT || Error == AC_INVENTORY_ERROR_RESULT_OVERRUN)
		{
			// Unknown outcome (the domain has already looked at the pack and the purse): whatever went
			// through already did.
			return bSellStep ? LOCTEXT("SaleUnknown", "Couldn't confirm the sale. Check your pack.")
				: LOCTEXT("PurchaseUnknown", "Couldn't confirm the purchase. Check your pack.");
		}
		switch (Error)
		{
		case AC_INVENTORY_ERROR_STALE_EPOCH:
		case AC_INVENTORY_ERROR_STALE_GENERATION:
		case AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE:
		case AC_INVENTORY_ERROR_SOURCE_NOT_FOUND:
			Text = LOCTEXT("TradeStale", "The vendor's goods changed first. Check your lists and try again.");
			break;
		case AC_INVENTORY_ERROR_NATIVE_NOT_READY:
		case AC_INVENTORY_ERROR_RESULT_BACKPRESSURE:
		case AC_INVENTORY_ERROR_BRIDGE_RESET:
			Text = LOCTEXT("TradeBusy", "The game is busy. Try again.");
			break;
		default:
			if (bSellStep)
			{
				// Only an answer from the game or the server is the vendor refusing these items; a request
				// refused before it reached the vendor (invalid, unsupported, an exception) names nothing.
				const bool bVendorRefused =
					Error == AC_INVENTORY_ERROR_NATIVE_REJECTED || Error == AC_INVENTORY_ERROR_SERVER_REFUSED;
				const FText Names = bVendorRefused ? AcInventoryHelpersVendor::RefusedNames(Refused) : FText::GetEmpty();
				return Names.IsEmpty()
					? LOCTEXT("SellRefused", "The vendor wouldn't take your sell list. Nothing was sold.")
					: FText::Format(LOCTEXT("SellRefusedNamed", "The vendor won't buy your {0}. Nothing was sold."),
						Names);
			}
			if (bSaleDone)
			{
				return LOCTEXT("BuyRefusedAfterSale",
					"Sold. The vendor wouldn't sell you your buy list; it's still here.");
			}
			return LOCTEXT("BuyRefused", "The vendor wouldn't sell you that. Nothing was bought.");
		}
		return bSaleDone && !bSellStep ? FText::Format(LOCTEXT("SoldThen", "Sold. {0}"), Text) : Text;
	}

	FText VendorTradeSummary(const FAcUiVendor& Vendor, TConstArrayView<FAcUiVendorStageEntry> Lines, bool bSell)
	{
		int64 Items = 0;
		int64 Amount = 0;
		for (const FAcUiVendorStageEntry& Entry : Lines)
		{
			// A sale is whole stacks (one item each); a purchase counts what it buys.
			Items += bSell ? 1 : FMath::Max<int64>(Entry.Quantity, 1);
			Amount += Entry.TotalPrice;
		}
		const FText Unit = VendorCurrencyUnit(Vendor, bSell, Amount);
		if (Items == 1 && Lines.Num() == 1 && !Lines[0].Name.IsEmpty())
		{
			return FText::Format(bSell ? LOCTEXT("SoldOne", "Sold the {0} for {1} {2}.")
				: LOCTEXT("BoughtOne", "Bought the {0} for {1} {2}."), FText::FromString(Lines[0].Name),
				FText::AsNumber(Amount), Unit);
		}
		return FText::Format(bSell ? LOCTEXT("SoldMany", "Sold {0}|plural(one=1 item,other={0} items) for {1} {2}.")
			: LOCTEXT("BoughtMany", "Bought {0}|plural(one=1 item,other={0} items) for {1} {2}."),
			FText::AsNumber(Items), FText::AsNumber(Amount), Unit);
	}

	FText VendorPartialSaleText(int32 Sold, int32 Staged, int64 Amount, TConstArrayView<FAcUiVendorStageEntry> Unsold)
	{
		const FText Names = AcInventoryHelpersVendor::RefusedNames(Unsold);
		if (Names.IsEmpty())
		{
			return FText::Format(LOCTEXT("SoldSome",
				"Sold {0} of {1} items for {2}|plural(one={2} pyreal,other={2} pyreals). The vendor didn't take the rest."),
				FText::AsNumber(Sold), FText::AsNumber(Staged), FText::AsNumber(Amount));
		}
		return FText::Format(LOCTEXT("SoldSomeNamed",
			"Sold {0} of {1} items for {2}|plural(one={2} pyreal,other={2} pyreals). The vendor won't buy: {3}."),
			FText::AsNumber(Sold), FText::AsNumber(Staged), FText::AsNumber(Amount), Names);
	}
}

#undef LOCTEXT_NAMESPACE
