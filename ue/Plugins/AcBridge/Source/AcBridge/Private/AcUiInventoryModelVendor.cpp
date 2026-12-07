#include "AcUiInventoryModel.h"

#include "AcInventoryDomain.h"
#include "AcNativeCommerceCommands.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_vendor_pricing.h"
THIRD_PARTY_INCLUDES_END

TArray<FAcUiVendorItem> UAcUiInventoryModel::GetVendorStock() const
{
	TArray<FAcUiVendorItem> Result;
	for (const FAcUiVendorItem& Item : VendorItems)
	{
		if ((Item.Flags & AC_VENDOR_ITEM_STOCK) != 0)
		{
			Result.Add(Item);
		}
	}
	Result.StableSort([](const FAcUiVendorItem& A, const FAcUiVendorItem& B)
	{
		return A.Ordinal != B.Ordinal ? A.Ordinal < B.Ordinal : A.Iid < B.Iid;
	});
	return Result;
}

TArray<FAcUiVendorItem> UAcUiInventoryModel::GetRecentlySold() const
{
	TArray<FAcUiVendorItem> Result;
	for (const FAcUiVendorItem& Item : VendorItems)
	{
		if ((Item.Flags & AC_VENDOR_ITEM_RECENTLY_SOLD) != 0)
		{
			Result.Add(Item);
		}
	}
	Result.StableSort([](const FAcUiVendorItem& A, const FAcUiVendorItem& B)
	{
		return A.Ordinal != B.Ordinal ? A.Ordinal < B.Ordinal : A.Iid < B.Iid;
	});
	return Result;
}

TArray<FAcUiVendorItem> UAcUiInventoryModel::GetPlayerSellCandidates(
	bool bIncludeRejected, bool bIncludeProtectedOrFavorite) const
{
	TArray<FAcUiVendorItem> Result;
	for (const FAcUiVendorItem& Item : VendorItems)
	{
		if ((Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0 &&
			(bIncludeRejected || (Item.Flags & AC_VENDOR_ITEM_ACCEPTED) != 0) &&
			(bIncludeProtectedOrFavorite || (!Item.bProtected && !Item.bFavorite)))
		{
			Result.Add(Item);
		}
	}
	Result.StableSort([](const FAcUiVendorItem& A, const FAcUiVendorItem& B)
	{
		const int32 Compare = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
		return Compare != 0 ? Compare < 0 : A.Iid < B.Iid;
	});
	return Result;
}

namespace
{
	/**
	 * What a staged line is worth. A purchase is unit price x quantity; a sale is of the whole item and
	 * pays retail's own price for it (the sell candidate's total price), which is less than unit price x
	 * quantity for most stacks.
	 */
	int64 VendorStageLineTotal(const FAcUiVendorItem& Item, bool bSell, int64 Quantity, float SellMultiplier)
	{
		if (bSell)
		{
			return Item.TotalPrice > 0 ? Item.TotalPrice : Quantity * Item.UnitPrice;
		}
		if (Item.UnitValue < 0 || Item.UnitValue > INT32_MAX || Quantity <= 0 || Quantity > 5000)
		{
			return 0;
		}
		return AcVendorPurchasePrice(static_cast<uint32>(Item.UnitValue),
			static_cast<uint32>(Item.ItemType), SellMultiplier, static_cast<uint32>(Quantity));
	}
}

bool UAcUiInventoryModel::IsPartialVendorSell(int64 Iid, int64 Quantity) const
{
	const FAcUiVendorItem* Candidate = VendorItems.FindByPredicate(
		[Iid](const FAcUiVendorItem& Item)
		{
			return Item.Iid == Iid && (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0;
		});
	return Candidate != nullptr && Quantity > 0 && Quantity != Candidate->MaximumQuantity;
}

bool UAcUiInventoryModel::StageVendorItem(int64 Iid, bool bSell, int64 Quantity)
{
	if (bUsesNativeVendorStage)
	{
		return ActionOwner && ActionOwner->GetNativeVendorInput() && (bSell ? ActionOwner->StageVendorSell(Iid, Quantity) :
			ActionOwner->StageVendorBuy(Iid, Quantity));
	}
	const bool bStaged = StageVendorItemInternal(Iid, bSell, Quantity);
	if (bStaged)
	{
		OnVendorChanged.Broadcast();
	}
	return bStaged;
}

int32 UAcUiInventoryModel::StageVendorItems(
	const TArray<int64>& Iids, bool bSell)
{
	if (bUsesNativeVendorStage && bSell)
	{
		return ActionOwner && ActionOwner->GetNativeVendorInput() ? ActionOwner->StageVendorSellSelection(Iids) : 0;
	}
	TSet<int64> Unique;
	int32 Staged = 0;
	for (int64 Iid : Iids)
	{
		if (Iid > 0 && !Unique.Contains(Iid))
		{
			Unique.Add(Iid);
			if (bUsesNativeVendorStage ? StageVendorItem(Iid, bSell, 0) : StageVendorItemInternal(Iid, bSell, 0))
			{
				++Staged;
			}
		}
	}
	if (Staged > 0 && !bUsesNativeVendorStage)
	{
		OnVendorChanged.Broadcast();
	}
	return Staged;
}

const FAcUiVendorItem* UAcUiInventoryModel::FindStageableVendorItem(
	int64 Iid, bool bSell, int64 Quantity, int64& OutStagedQuantity) const
{
	OutStagedQuantity = 0;
	if (!Vendor.bActive || !Vendor.bComplete || Iid <= 0)
	{
		return nullptr;
	}
	const int64 RequiredCategory = bSell
		? AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE
		: (AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_RECENTLY_SOLD);
	const FAcUiVendorItem* Match = VendorItems.FindByPredicate(
		[Iid, bSell, RequiredCategory](const FAcUiVendorItem& Item)
		{
			const bool bCategory = bSell
				? (Item.Flags & RequiredCategory) == RequiredCategory
				: (Item.Flags & RequiredCategory) != 0;
			return Item.Iid == Iid && bCategory &&
				(!bSell || (Item.Flags & AC_VENDOR_ITEM_ACCEPTED) != 0);
		});
	if (Match == nullptr || Match->UnitPrice <= 0 || Match->MaximumQuantity <= 0)
	{
		return nullptr;
	}
	const int64 DefaultQuantity =
		Match->MaximumQuantity == static_cast<int64>(UINT32_MAX)
			? 1 : Match->MaximumQuantity;
	// A purchase line holds at most AcVendorMaxLineQuantity (retail's buy list's limit): more is capped.
	const int64 StagedQuantity = bSell ? (Quantity > 0 ? Quantity : DefaultQuantity)
		: FMath::Min(Quantity > 0 ? Quantity : DefaultQuantity, AcVendorMaxLineQuantity);
	if (StagedQuantity <= 0 || StagedQuantity > Match->MaximumQuantity ||
		(bSell && StagedQuantity != Match->MaximumQuantity) ||
		StagedQuantity > MAX_int64 / Match->UnitPrice)
	{
		return nullptr;
	}
	OutStagedQuantity = StagedQuantity;
	return Match;
}

bool UAcUiInventoryModel::CanStageVendorItem(int64 Iid, bool bSell) const
{
	int64 StagedQuantity = 0;
	return FindStageableVendorItem(Iid, bSell, 0, StagedQuantity) != nullptr;
}

static FAcUiVendorStageEntry MakeVendorStageEntry(const FAcUiVendorItem& Item, bool bSell, int64 Quantity,
	float SellMultiplier)
{
	FAcUiVendorStageEntry Entry;
	Entry.Iid = Item.Iid;
	Entry.Wcid = Item.Wcid;
	Entry.bSell = bSell;
	Entry.Quantity = Quantity;
	Entry.MaximumQuantity = Item.MaximumQuantity;
	Entry.UnitPrice = Item.UnitPrice;
	Entry.TotalPrice = VendorStageLineTotal(Item, bSell, Quantity, SellMultiplier);
	Entry.bEquipped = (Item.Flags & AC_VENDOR_ITEM_WIELDED) != 0;
	Entry.bFavorite = Item.bFavorite;
	Entry.bProtected = Item.bProtected;
	Entry.Name = Item.Name;
	return Entry;
}

bool UAcUiInventoryModel::StageVendorItemInternal(
	int64 Iid, bool bSell, int64 Quantity)
{
	int64 StagedQuantity = 0;
	const FAcUiVendorItem* Match = FindStageableVendorItem(Iid, bSell, Quantity, StagedQuantity);
	if (!Match)
	{
		return false;
	}
	FAcUiVendorStageEntry* Entry = VendorStage.FindByPredicate(
		[Iid, bSell](const FAcUiVendorStageEntry& Candidate)
		{
			return Candidate.Iid == Iid && Candidate.bSell == bSell;
		});
	if (Entry == nullptr)
	{
		Entry = &VendorStage.AddDefaulted_GetRef();
	}
	*Entry = MakeVendorStageEntry(*Match, bSell, StagedQuantity, Vendor.SellPriceMultiplier);
	return true;
}

void UAcUiInventoryModel::UpdateNativeVendorStage(const FAcNativeVendorStageView& Stage, bool bBroadcast)
{
	VendorStage.Reset();
	if (Vendor.bComplete && Vendor.bActive && Vendor.VendorIid == Stage.VendorId &&
		static_cast<uint32>(Vendor.SessionGeneration) == Stage.Generation)
	{
		const auto AddLines = [this](const TArray<FAcNativeVendorStageLine>& Lines, bool bSell)
		{
			for (const FAcNativeVendorStageLine& Line : Lines)
			{
				FAcUiVendorItem Item;
				if (FindVendorItem(Line.ItemId, bSell, Item))
				{
					VendorStage.Add(MakeVendorStageEntry(Item, bSell, Line.Quantity, Vendor.SellPriceMultiplier));
				}
			}
		};
		AddLines(Stage.SellItems, true);
		AddLines(Stage.BuyItems, false);
	}
	if (bBroadcast)
	{
		OnVendorChanged.Broadcast();
	}
}

bool UAcUiInventoryModel::AdjustVendorStage(
	int64 Iid, bool bSell, int64 Quantity)
{
	if (Quantity <= 0)
	{
		return UnstageVendorItem(Iid, bSell);
	}
	return StageVendorItem(Iid, bSell, Quantity);
}

bool UAcUiInventoryModel::UnstageVendorItem(int64 Iid, bool bSell)
{
	if (bUsesNativeVendorStage)
	{
		return ActionOwner && ActionOwner->GetNativeVendorInput() && ActionOwner->UnstageVendorItem(Iid, bSell);
	}
	const int32 Removed = VendorStage.RemoveAll(
		[Iid, bSell](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.Iid == Iid && Entry.bSell == bSell;
		});
	if (Removed != 0)
	{
		OnVendorChanged.Broadcast();
	}
	return Removed != 0;
}

bool UAcUiInventoryModel::IsStagedForSale(int64 Iid) const
{
	return Iid > 0 && VendorStage.ContainsByPredicate([Iid](const FAcUiVendorStageEntry& Entry)
	{
		return Entry.bSell && Entry.Iid == Iid;
	});
}

void UAcUiInventoryModel::ClearVendorStage()
{
	if (bUsesNativeVendorStage)
	{
		if (ActionOwner && ActionOwner->GetNativeVendorInput())
		{
			ActionOwner->ClearVendorStage();
		}
		return;
	}
	if (VendorStage.Num() == 0)
	{
		return;
	}
	VendorStage.Reset();
	OnVendorChanged.Broadcast();
}

int64 UAcUiInventoryModel::GetVendorBuyTotal() const
{
	int64 Total = 0;
	for (const FAcUiVendorStageEntry& Entry : VendorStage)
	{
		if (!Entry.bSell && Entry.TotalPrice <= MAX_int64 - Total)
		{
			Total += Entry.TotalPrice;
		}
	}
	return Total;
}

int64 UAcUiInventoryModel::GetVendorSellTotal() const
{
	int64 Total = 0;
	for (const FAcUiVendorStageEntry& Entry : VendorStage)
	{
		if (Entry.bSell && Entry.TotalPrice <= MAX_int64 - Total)
		{
			Total += Entry.TotalPrice;
		}
	}
	return Total;
}

int64 UAcUiInventoryModel::GetVendorProjectedBalance() const
{
	const int64 BuyTotal = GetVendorBuyTotal();
	// A sale always pays pyreals: at a vendor who takes another currency it adds nothing to that purse.
	const int64 SellTotal = Vendor.bAlternateCurrency ? 0 : GetVendorSellTotal();
	if (SellTotal > MAX_int64 - Vendor.AvailableCurrency)
	{
		return MAX_int64;
	}
	return Vendor.AvailableCurrency + SellTotal - BuyTotal;
}

TArray<FString> UAcUiInventoryModel::GetVendorConfirmationReasons() const
{
	TArray<FString> Reasons;
	// Paying in another currency asks first; a sale there pays pyreals as anywhere.
	if (Vendor.bAlternateCurrency && VendorStage.ContainsByPredicate(
		[](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell; }))
	{
		Reasons.Add(TEXT("alternate currency"));
	}
	for (const FAcUiVendorStageEntry& Entry : VendorStage)
	{
		if (Entry.bEquipped) Reasons.AddUnique(TEXT("equipped item"));
		if (Entry.bProtected) Reasons.AddUnique(TEXT("Protected override"));
		if (Entry.bFavorite) Reasons.AddUnique(TEXT("Favorite item"));
		if (Entry.TotalPrice >= 250000)
		{
			Reasons.AddUnique(TEXT("high-value item"));
		}
	}
	return Reasons;
}

void UAcUiInventoryModel::ReplaceVendorSnapshot(
	const FAcUiVendor& InVendor, TArray<FAcUiVendorItem>&& InItems,
	bool bAllowCorrelatedSuccessor, const FAcNativeVendorStageView* NativeStage)
{
	uint32 SuccessorSession = static_cast<uint32>(Vendor.SessionGeneration) + 1u;
	if (SuccessorSession == 0u)
	{
		SuccessorSession = 1u;
	}
	const bool bCorrelatedSuccessor = bAllowCorrelatedSuccessor &&
		Vendor.bActive && InVendor.bActive &&
		Vendor.VendorIid == InVendor.VendorIid &&
		static_cast<uint32>(InVendor.SessionGeneration) == SuccessorSession &&
		static_cast<uint32>(InVendor.ResponseGeneration) >
			static_cast<uint32>(Vendor.ResponseGeneration) &&
		InVendor.Generation > Vendor.Generation;
	const bool bSameSession = Vendor.bActive && InVendor.bActive &&
		Vendor.VendorIid == InVendor.VendorIid &&
		(Vendor.SessionGeneration == InVendor.SessionGeneration || bCorrelatedSuccessor);
	// #2321: goods that leave the list while the session goes on may be a purchase that keeps its iid
	// (an item bought back): the inventory snapshot that shows it owned comes after this one.
	const auto IsGoods = [](const FAcUiVendorItem& Item)
	{
		return (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) == 0 &&
			(Item.Flags & (AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_RECENTLY_SOLD)) != 0;
	};
	TSet<int64> PreviousGoods;
	if (bSameSession)
	{
		for (const FAcUiVendorItem& Item : VendorItems)
		{
			if (IsGoods(Item))
			{
				PreviousGoods.Add(Item.Iid);
			}
		}
	}
	Vendor = InVendor;
	VendorItems = MoveTemp(InItems);
	bUsesNativeVendorStage = NativeStage != nullptr;
	for (FAcUiVendorItem& Item : VendorItems)
	{
		const uint32 Iid = static_cast<uint32>(Item.Iid);
		Item.bFavorite = FavoriteIids.Contains(Iid);
		Item.bProtected = ProtectedIids.Contains(Iid);
	}
	// Before the sell list is checked against the new list below, which drops what is refused.
	ApplyServerSellRefusals();
	for (const FAcUiVendorItem& Item : VendorItems)
	{
		if (IsGoods(Item))
		{
			PreviousGoods.Remove(Item.Iid);
		}
	}
	if (bSameSession)
	{
		GoodsAwaitingOwnership.Append(PreviousGoods);
	}
	else
	{
		// The session ended (or another began): nothing more waits on it. A buyback whose inventory
		// snapshot has not come yet is appraised again as the player's by the background queue.
		GoodsAwaitingOwnership.Reset();
	}
	// The rest of what left the list goes now (a session's end included).
	PruneItemDetails();
	if (NativeStage)
	{
		UpdateNativeVendorStage(*NativeStage, false);
	}
	else if (!bSameSession || !Vendor.bComplete)
	{
		VendorStage.Reset();
	}
	else
	{
		for (int32 Index = VendorStage.Num() - 1; Index >= 0; --Index)
		{
			FAcUiVendorStageEntry& Entry = VendorStage[Index];
			const FAcUiVendorItem* Match = VendorItems.FindByPredicate(
				[&Entry](const FAcUiVendorItem& Item)
				{
					const bool bCategory = Entry.bSell
						? (Item.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0 &&
							(Item.Flags & AC_VENDOR_ITEM_ACCEPTED) != 0
						: (Item.Flags & (AC_VENDOR_ITEM_STOCK |
							AC_VENDOR_ITEM_RECENTLY_SOLD)) != 0;
					return Item.Iid == Entry.Iid && Item.Wcid == Entry.Wcid &&
						bCategory;
				});
			if (Match == nullptr || Match->UnitPrice <= 0 ||
				Match->MaximumQuantity <= 0)
			{
				VendorStage.RemoveAt(Index, 1, EAllowShrinking::No);
				continue;
			}
			Entry.MaximumQuantity = Match->MaximumQuantity;
			// A staged sale follows the whole stack.
			Entry.Quantity = Entry.bSell
				? Entry.MaximumQuantity : FMath::Min(Entry.Quantity, Entry.MaximumQuantity);
			Entry.UnitPrice = Match->UnitPrice;
			Entry.TotalPrice = VendorStageLineTotal(*Match, Entry.bSell, Entry.Quantity, Vendor.SellPriceMultiplier);
			Entry.bEquipped = (Match->Flags & AC_VENDOR_ITEM_WIELDED) != 0;
			Entry.bFavorite = Match->bFavorite;
			Entry.bProtected = Match->bProtected;
			Entry.Name = Match->Name;
		}
	}
	OnVendorChanged.Broadcast();
}

void UAcUiInventoryModel::ResetVendorSnapshot()
{
	ReplaceVendorSnapshot({}, {});
}
