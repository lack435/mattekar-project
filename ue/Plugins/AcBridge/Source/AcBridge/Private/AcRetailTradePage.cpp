#include "AcRetailTradePage.h"

#include "AcBridgeInput.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcTradeDomain.h"
#include "AcUiInventoryModel.h"
#include "ac_bridge_protocol.h"

void FAcRetailTradePage::Reset()
{
	bAccepted = false;
	SlotItems.Reset();
}

void FAcRetailTradePage::Sync(IAcOriginalViewRetailWindow& Window, const UAcUiInventoryModel& Model,
	const UAcInventoryDomain& Inventory, int64 SelectedIid)
{
	namespace Retail = AcTradeRetail;
	const FAcUiTrade& Trade = Model.GetTrade();
	bAccepted = Trade.bAccepted;
	SlotItems.Reset();
	Window.SetText(Retail::PartnerName, Trade.PartnerName);

	// Each strip in the trade's order, with "Total Items: N" (SetMyItemNumber / SetOtherItemNumber).
	const auto Fill = [&](uint32 ListId, uint32 TotalId, const TArray<FAcUiInventoryItem>& Items)
	{
		TArray<FAcOriginalViewItemSlot> Slots;
		TArray<int64> Iids;
		for (const FAcUiInventoryItem& Item : Items)
		{
			Slots.Add(AcInventoryRetail::MakeItemSlot(Item, SelectedIid, Inventory.FindStackPluralName(Item.Iid),
				&Inventory.GetItemCooldowns()));
			Iids.Add(Item.Iid);
		}
		Window.SetItemList(ListId, Slots);
		Window.SetText(TotalId, FString::Printf(TEXT("Total Items: %d"), Items.Num()));
		SlotItems.Add(ListId, MoveTemp(Iids));
	};
	Fill(Retail::SelfList, Retail::SelfTotal, Trade.SelfItems);
	Fill(Retail::PartnerList, Retail::PartnerTotal, Trade.PartnerItems);

	// The Trade button is on while you accept and ghosted while both lists are empty (UpdateTradeButtonState); the
	// partner's indicator shows their acceptance.
	Window.SetGhosted(Retail::TradeButton, Trade.SelfItems.IsEmpty() && Trade.PartnerItems.IsEmpty());
	Window.SetHighlighted(Retail::TradeButton, Trade.bAccepted);
	Window.SetState(Retail::PartnerIndicator, Trade.bPartnerAccepted ? Retail::IndicatorAccepted : Retail::IndicatorNotAccepted);
}

int64 FAcRetailTradePage::FindSlotIid(uint32 ListId, int32 Index) const
{
	const TArray<int64>* Iids = SlotItems.Find(ListId);
	return Iids && Iids->IsValidIndex(Index) ? (*Iids)[Index] : 0;
}

void FAcRetailTradePage::HandleButton(uint32 ElementId, UAcTradeDomain& Trade) const
{
	namespace Retail = AcTradeRetail;
	switch (ElementId)
	{
	case Retail::TradeButton:
		// The toggle accepts the trade as it stands, or takes the acceptance back (AcceptTheTrade / DeclineTheTrade).
		if (bAccepted)
		{
			Trade.WithdrawAcceptance();
		}
		else
		{
			Trade.Accept();
		}
		break;
	case Retail::ClearAllButton:
		Trade.Clear();
		break;
	case Retail::CloseButton:
		Trade.Close();
		break;
	default:
		break;
	}
}

void FAcRetailTradePage::HandleSlotPressed(uint32 ListId, int32 Index, UAcBridgeInput* Input) const
{
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Iid > 0 && Input)
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Iid));
	}
}

bool FAcRetailTradePage::IsOnSelfList(const IAcOriginalViewRetailWindow& Window, const FIntPoint& Pixel) const
{
	FIntRect Rect;
	return Window.FindElementRect(AcTradeRetail::SelfList, Rect) && Rect.Contains(Pixel);
}
