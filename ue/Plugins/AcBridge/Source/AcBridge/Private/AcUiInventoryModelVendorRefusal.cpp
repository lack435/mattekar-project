// #6726: the open vendor's refusal of an item dropped for sale, in retail's words (re/wire/ui-vendor.md "Refusals").

#include "AcUiInventoryModel.h"

#include "ac_bridge_protocol.h"

FString UAcUiInventoryModel::GetRetailSellRefusal(int64 Iid) const
{
	FAcUiVendorItem Candidate;
	if (!Vendor.bComplete || !FindVendorItem(Iid, true, Candidate) || (Candidate.Flags & AC_VENDOR_ITEM_ACCEPTED) != 0)
	{
		return FString();
	}
	const int64 Flags = Candidate.Flags;
	if ((Flags & (AC_VENDOR_ITEM_REJECTED_TYPE | AC_VENDOR_ITEM_REJECTED_RETAINED)) != 0)
	{
		return TEXT("That item cannot be sold here");
	}
	if ((Flags & AC_VENDOR_ITEM_REJECTED_NO_VALUE) != 0)
	{
		return TEXT("That item has no value and cannot be sold");
	}
	if ((Flags & AC_VENDOR_ITEM_REJECTED_BELOW_MIN) != 0)
	{
		return TEXT("That item is too cheap to sell here");
	}
	if ((Flags & AC_VENDOR_ITEM_REJECTED_ABOVE_MAX) != 0)
	{
		return TEXT("That item is too valuable to sell here");
	}
	// The server's refusals, which retail's drag check never sees: a pack with something in it gets Sell Item's words.
	if ((Flags & AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY) != 0)
	{
		return TEXT("Cannot sell container that isn't empty");
	}
	// A magic item, an unsellable one: retail's last case.
	return TEXT("You cannot sell that here");
}
