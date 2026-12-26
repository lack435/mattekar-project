#include "AcInventoryDomain.h"

#include "AcBookCodePage.h"
#include "AcCore/AcComponentRestock.h"
#include "AcNativeCommerceCommands.h"
#include "AcNotificationsDomain.h"
#include "Containers/StringConv.h"

#include <algorithm>

void UAcInventoryDomain::QueueComponentRestock(TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe> Request)
{
	if (Request)
	{
		ComponentRestocks.Add(MoveTemp(Request));
	}
}

void UAcInventoryDomain::ApplyComponentRestocks()
{
	TArray<TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>> Requests = MoveTemp(ComponentRestocks);
	ComponentRestocks.Reset();
	for (const TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>& Request : Requests)
	{
		const FAcUiVendor View = Model->GetVendor();
		if (!Model->IsValid() || Model->GetPlayerIid() != Request->PlayerId || !View.bActive || !View.bComplete ||
			View.VendorIid != Request->VendorId || View.SessionGeneration != static_cast<int32>(Request->VendorGeneration) ||
			Vendor.Status.State == EAcVendorTransactionState::Running)
		{
			if (Notifications)
			{
				Notifications->Post(NSLOCTEXT("MattekarInventory", "RestockSessionChanged", "The vendor is no longer ready. Open it again to fill components."));
			}
			continue;
		}
		std::map<uint32_t, uint64_t> Owned;
		for (const FAcUiInventoryItem& Item : Model->GetItems())
		{
			if (Item.Wcid > 0 && Item.Wcid <= MAX_uint32)
			{
				Owned[static_cast<uint32>(Item.Wcid)] += FMath::Max(Item.StackSize, 1);
			}
		}
		std::vector<AcCore::FComponentRestockStock> Stock;
		for (const FAcUiVendorItem& Item : Model->GetVendorItems())
		{
			if ((Item.Flags & (AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_RECENTLY_SOLD)) &&
				Item.MaximumQuantity > 0 && Item.UnitValue >= 0 && Item.UnitValue <= MAX_uint32 &&
				Model->CanStageVendorItem(Item.Iid, false))
			{
				Stock.push_back({static_cast<uint32>(Item.Iid), static_cast<uint32>(Item.Wcid),
					static_cast<uint32>(FMath::Min(Item.MaximumQuantity, AcVendorMaxLineQuantity)),
					static_cast<uint32>(Item.UnitValue), static_cast<uint32>(Item.ItemType)});
			}
		}
		std::vector<AcCore::FComponentRestockLine> Existing;
		const TArray<FAcUiVendorStageEntry> Previous = Model->GetVendorStage();
		for (const FAcUiVendorStageEntry& Line : Previous)
		{
			if (!Line.bSell)
			{
				Existing.push_back({static_cast<uint32>(Line.Iid), static_cast<uint32>(Line.Quantity)});
			}
		}
		const AcCore::FComponentRestockPlan Plan = AcCore::PlanComponentRestock(
			*Request, Owned, Stock, MoveTemp(Existing), View.SellPriceMultiplier);
		if (GetNativeVendorInput())
		{
			// The plan used a single stage revision. An SDK edit during planning wins over the stale plan.
			FAcNativeVendorStageEdit Edit;
			Edit.Kind = EAcNativeVendorStageEdit::ReplaceBuy;
			for (const AcCore::FComponentRestockLine& Line : Plan.Lines)
			{
				Edit.BuyLines.Add({Line.ItemId, Line.Quantity});
			}
			if (!SendNativeVendorStageEdit(Edit))
			{
				continue;
			}
			if (!Plan.Lines.empty())
			{
				Vendor.Status = {};
			}
		}
		else
		{
			// Replace only the buy side; the normal staging API still validates each line and quote.
			for (const FAcUiVendorStageEntry& Line : Previous)
			{
				if (!Line.bSell)
				{
					Model->UnstageVendorItem(Line.Iid, false);
				}
			}
			for (const AcCore::FComponentRestockLine& Line : Plan.Lines)
			{
				StageVendorBuy(Line.ItemId, Line.Quantity);
			}
		}
		if (Notifications && Plan.bPriceReached)
		{
			Notifications->Post(NSLOCTEXT("MattekarInventory", "RestockPriceReached", "Buying aborted; max price reached."));
		}
		if (Notifications && !Plan.MissingClasses.empty())
		{
			TArray<FString> Names;
			for (uint32 WeenieClass : Plan.MissingClasses)
			{
				const auto Target = std::find_if(Request->Targets.begin(), Request->Targets.end(),
					[WeenieClass](const AcCore::FComponentRestockTarget& Row) { return Row.WeenieClass == WeenieClass; });
				Names.Add(Target != Request->Targets.end() && !Target->Name.empty()
					? AcBookCodePage::Decode(Target->Name) : FString::Printf(TEXT("Component %u"), WeenieClass));
			}
			Notifications->Post(FText::Format(NSLOCTEXT("MattekarInventory", "RestockMissing", "The vendor cannot supply all desired components: {0}."),
				FText::FromString(FString::Join(Names, TEXT(", ")))));
		}
	}
}
