#pragma once

#include "AcInventoryDragOperation.h"
#include "AcInventoryPackDragOperation.generated.h"

class UAcUiInventoryModel;

/**
 * ADR 0046 P3-23: a pack dragged from the Inventory's pack column (the main pack too: the player's iid).
 * The salvage and Housing windows stage its contents (retail's drop of a pack on the salvage list).
 *
 * #3484: a side pack's drag carries the pack as the one owned item dragged (PrimaryIid and SourceIids), so
 * the drops that take an owned item take the pack as retail does: dropped on the ground or given to the
 * creature under the pointer, stored in an open container, put on the item shortcut bar. The Vendor and
 * trade windows take what it holds (ItemsForSaleOrTrade). The main pack carries no portable item. Salvage and
 * Housing can take its contents, and a shortcut can take its player IID as a target.
 */
UCLASS()
class ACBRIDGE_API UAcInventoryPackDragOperation final : public UAcInventoryDragOperation
{
	GENERATED_BODY()
public:
	int64 PackIid = 0;

	/** A side pack: it is carried as the owned item dragged (the main pack is not). */
	bool IsSidePack() const { return PackIid > 0 && PrimaryIid == PackIid; }

	/** Staging expands the pack through the domain, including the player's main pack. */
	TConstArrayView<int64> GetStagingSourceIids() const override { return MakeArrayView(&PackIid, 1); }

	/**
	 * What a drop on the Vendor or trade window adds (gmVendorUI::AddItem, gmSecureTradeUI::AddItem): the items
	 * the pack holds, in pack order, or the pack itself when it holds none; nothing for the main pack.
	 */
	TArray<int64> ItemsForSaleOrTrade(const UAcUiInventoryModel& Model) const;
};
