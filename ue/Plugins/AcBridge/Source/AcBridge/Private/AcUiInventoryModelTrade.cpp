// v144 (#3019): the open secure trade on the Inventory's model, beside the open container and the vendor, so the
// background appraisal and the item tooltips treat a partner's items as they treat a chest's.

#include "AcUiInventoryModel.h"

bool UAcUiInventoryModel::IsTradeItem(int64 Iid) const
{
	FAcUiInventoryItem Item;
	return FindTradeItem(Iid, Item);
}

bool UAcUiInventoryModel::FindTradeItem(int64 Iid, FAcUiInventoryItem& OutItem) const
{
	if (!Trade.bOpen || Iid <= 0)
	{
		return false;
	}
	for (const TArray<FAcUiInventoryItem>* List : {&Trade.SelfItems, &Trade.PartnerItems})
	{
		if (const FAcUiInventoryItem* Found = List->FindByPredicate(
			[Iid](const FAcUiInventoryItem& Candidate) { return Candidate.Iid == Iid; }))
		{
			OutItem = *Found;
			return true;
		}
	}
	return false;
}

void UAcUiInventoryModel::ReplaceTrade(FAcUiTrade&& InTrade)
{
	Trade = MoveTemp(InTrade);
	// A partner's item that left the trade (or the trade itself) takes its appraisal with it.
	PruneItemDetails();
	TradeChanged.Broadcast();
}
