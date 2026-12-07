#pragma once

#include "AcHousingModel.h"
#include "AcInventoryHelpers.h"
#include "AcUiInventoryModel.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"

/**
 * The housing payment arithmetic the Housing domain's submit check (ValidateAction) and its staging
 * rule (retail's HousePaymentList_NeedsMore) share: which requirement an item pays, what a Trade Note
 * is worth, and what is still owed once a staging pays.
 */
namespace AcHousingPaymentRules
{
	struct FTradeNoteContribution
	{
		int64 Iid = 0;
		int64 UnitValue = 0;
		int64 Quantity = 0;
	};

	/** What one item pays: a requirement's own WCID, or (a Trade Note) pyreals at UnitValue each. */
	struct FItemPayment
	{
		int32 Wcid = 0;
		bool bTradeNote = false;
		int64 UnitValue = 0;
		int64 Quantity = 0;
	};

	inline int64 TradeNoteUnitValue(int64 StackValue, int64 StackSize)
	{
		return StackValue > 0 && StackSize > 0 && StackValue % StackSize == 0
			? StackValue / StackSize : 0;
	}

	/** Credit Notes (largest denomination first) toward Requirement without making change. */
	inline int64 CreditTradeNotes(TArray<FTradeNoteContribution>& Notes, int64 Requirement,
		TSet<int64>* OutContributingIids = nullptr)
	{
		Notes.Sort([](const FTradeNoteContribution& A, const FTradeNoteContribution& B)
		{
			return A.UnitValue != B.UnitValue ? A.UnitValue > B.UnitValue : A.Iid < B.Iid;
		});
		int64 Credited = 0;
		for (const FTradeNoteContribution& Note : Notes)
		{
			const int64 Remaining = FMath::Max<int64>(0, Requirement - Credited);
			const int64 Accepted = Note.UnitValue > 0
				? FMath::Min<int64>(Note.Quantity, Remaining / Note.UnitValue) : 0;
			if (Accepted > 0)
			{
				Credited += Accepted * Note.UnitValue;
				if (OutContributingIids)
				{
					OutContributingIids->Add(Note.Iid);
				}
			}
		}
		return Credited;
	}

	/** Which of Requirements Item pays, if any: its own WCID's row, or the pyreal row as a Trade Note. */
	inline bool ClassifyItem(const FAcUiInventoryItem& Item, TConstArrayView<FAcHousingPaymentValue> Requirements,
		FItemPayment& OutPayment)
	{
		OutPayment = FItemPayment{};
		OutPayment.Quantity = FMath::Max<int64>(1, Item.StackSize);
		for (const FAcHousingPaymentValue& Payment : Requirements)
		{
			if (Payment.Wcid == Item.Wcid)
			{
				OutPayment.Wcid = Payment.Wcid;
				return true;
			}
			if (Payment.Wcid == AcInventoryHelpers::PyrealWcid && Item.BaseValue > 0 &&
				Item.Name.Contains(TEXT("Trade Note")))
			{
				OutPayment.UnitValue = TradeNoteUnitValue(Item.BaseValue, OutPayment.Quantity);
				if (OutPayment.UnitValue <= 0)
				{
					return false;
				}
				OutPayment.Wcid = Payment.Wcid;
				OutPayment.bTradeNote = true;
				return true;
			}
		}
		return false;
	}

	/**
	 * What each requirement row (by WCID) still owes once Staged pays: the Trade Notes credited first,
	 * as the submit check credits them, then the exact items. Items not in Inventory pay nothing.
	 */
	inline TMap<int32, int64> ComputeOwed(TConstArrayView<FAcHousingPaymentValue> Requirements,
		const UAcUiInventoryModel& Inventory, TConstArrayView<int64> Staged)
	{
		TMap<int32, int64> Exact;
		TArray<FTradeNoteContribution> Notes;
		for (const int64 Iid : Staged)
		{
			FAcUiInventoryItem Item;
			FItemPayment Payment;
			if (!Inventory.FindItem(Iid, Item) || !ClassifyItem(Item, Requirements, Payment))
			{
				continue;
			}
			if (Payment.bTradeNote)
			{
				Notes.Add({Iid, Payment.UnitValue, Payment.Quantity});
			}
			else
			{
				Exact.FindOrAdd(Payment.Wcid) += Payment.Quantity;
			}
		}
		TMap<int32, int64> Owed;
		for (const FAcHousingPaymentValue& Payment : Requirements)
		{
			int64 Credit = Exact.FindRef(Payment.Wcid);
			if (Payment.Wcid == AcInventoryHelpers::PyrealWcid)
			{
				Credit += CreditTradeNotes(Notes, Payment.Remaining());
			}
			Owed.Add(Payment.Wcid, FMath::Max<int64>(0, Payment.Remaining() - Credit));
		}
		return Owed;
	}
}
