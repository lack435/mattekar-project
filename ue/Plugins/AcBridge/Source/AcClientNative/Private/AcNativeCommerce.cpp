#include "AcNativeCommerce.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcVendorTradeGameplay.h"
#include "AcCoreCommerceProjection.h"
#include "AcCoreInventoryProjection.h"
#include "Containers/Set.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

static constexpr uint32 PyrealClass = 273;
static constexpr uint32 ItemTypeContainer = 0x200;
static constexpr uint32 TradeCompleteError = 0x529;

void AcCloseNativeVendor(AcCore::FShadowState& World, FAcNativeVendorStatus& Vendor, uint32 Reason)
{
	World.CloseVendor(Vendor.Id);
	Vendor.Id = 0;
	Vendor.CloseReason = Reason;
	++Vendor.Revision;
}

void AcResolveNativeTrade(FAcNativeTradeStatus& Trade, const FAcNativeTradeCommand& Command,
	AcCore::ETradeRefusal Refusal)
{
	Trade.Request = Command.RequestSequence;
	Trade.Result = Refusal == AcCore::ETradeRefusal::None ? AC_TRADE_RESULT_SENT : AC_TRADE_RESULT_REFUSED;
	Trade.Refusal = static_cast<uint32>(Refusal);
	Trade.Pending.reset();
	Trade.bQueued = false;
	++Trade.Revision;
}

void AcRecordNativeTradeSend(AcCore::FShadowState& World, FAcNativeTradeStatus& Trade,
	const FAcNativeTradeCommand& Command, double Now, double ResponseSeconds)
{
	if (Command.Operation == AC_TRADE_OP_ACCEPT || Command.Operation == AC_TRADE_OP_DECLINE)
	{
		// Retail updates local acceptance immediately on send (ClientTradeSystem::AcceptTrade/DeclineTrade);
		// GDLE notifies only the partner and does not echo AcceptTrade/DeclineTrade back to the sender.
		World.SetLocalTradeAccepted(Command.Operation == AC_TRADE_OP_ACCEPT);
		AcResolveNativeTrade(Trade, Command, AcCore::ETradeRefusal::None);
		return;
	}
	Trade.Pending = Command;
	Trade.Deadline = Now + ResponseSeconds;
}

void AcExpireNativeTrade(const AcCore::FShadowState& World, FAcNativeTradeStatus& Trade, double Now)
{
	if (Trade.Pending && Now >= Trade.Deadline)
	{
		Trade.bRequiresClose = World.GetTrade().PartnerId != 0;
		AcResolveNativeTrade(Trade, *Trade.Pending, AcCore::ETradeRefusal::ResponseTimeout);
	}
}

static void ObserveTrade(const AcCore::FShadowState& World, FAcNativeTradeStatus& Trade,
	const AcCore::FInventoryEvent& Event)
{
	using AcCore::EInventoryEventType;
	if (Event.Type == EInventoryEventType::RegisterTrade || Event.Type == EInventoryEventType::CloseTrade)
	{
		Trade.bRequiresClose = false;
	}
	if (Trade.Pending)
	{
		const FAcNativeTradeCommand& Command = *Trade.Pending;
		const auto Intent = static_cast<AcCore::ETradeIntent>(Command.Operation - AC_TRADE_OP_OPEN);
		if (const auto Reply = AcCore::MatchTradeActionReply(World, Intent, Command.TargetId,
			Command.SessionGeneration, Event))
		{
			AcResolveNativeTrade(Trade, Command, *Reply);
			return;
		}
	}
	++Trade.Revision;
}

void AcObserveNativeCommerce(AcCore::FShadowState& World, FAcNativeVendorStatus& Vendor,
	FAcNativeTradeStatus& Trade, const AcCore::FInboundMessage& Message)
{
	using AcCore::EInventoryEventType;
	if (const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload))
	{
		if (Event->Type == EInventoryEventType::VendorInfo && Event->Envelope.ObjectId == World.GetPlayerId() && World.GetVendor())
		{
			const uint32 Id = World.GetVendor()->VendorId;
			if (Vendor.Id != Id)
			{
				++Vendor.Generation;
				Vendor.Response = 0;
			}
			Vendor.Id = Id;
			Vendor.CloseReason = AC_VENDOR_CLOSE_NONE;
			++Vendor.Response;
			++Vendor.Revision;
		}
		else if (Vendor.Id)
		{
			++Vendor.Revision;
		}
		if (Event->Envelope.ObjectId == World.GetPlayerId() &&
			Event->Type >= EInventoryEventType::RegisterTrade && Event->Type <= EInventoryEventType::ClearTradeAcceptance)
		{
			ObserveTrade(World, Trade, *Event);
		}
	}
	if (const auto* Event = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
		Event && Event->Type == AcCore::ECommunicationEventType::WeenieError && Event->Envelope &&
		Event->Envelope->ObjectId == World.GetPlayerId() && World.GetTrade().PartnerId)
	{
		if (const auto* Error = std::get_if<AcCore::FCommunicationError>(&Event->Payload);
			Error && Error->ErrorCode == TradeCompleteError)
		{
			++Trade.CompletionCount;
			++Trade.Revision;
		}
	}
	if (const auto* Deleted = std::get_if<AcCore::FDeleteObject>(&Message.Payload);
		Deleted && Deleted->ObjectId == Vendor.Id && !World.GetObjects().count(Vendor.Id))
	{
		AcCloseNativeVendor(World, Vendor, AC_VENDOR_CLOSE_RANGE);
	}
	// A quality update changes what a listed item is worth or how it looks as much as a new description does.
	if (std::holds_alternative<AcCore::FCreateObject>(Message.Payload) ||
		std::holds_alternative<AcCore::FQualityDelta>(Message.Payload))
	{
		if (Vendor.Id && World.IsItemOwned(Message.ObjectId))
		{
			++Vendor.Revision;
		}
		const AcCore::FShadowTrade& Offer = World.GetTrade();
		if (Offer.PartnerItems.count(Message.ObjectId) || Offer.SelfItems.count(Message.ObjectId))
		{
			++Trade.Revision;
		}
	}
}

static void CopyCommerceText(const std::string& Text, char* Out, SIZE_T Capacity)
{
	FMemory::Memcpy(Out, Text.data(), FMath::Min(Text.size(), Capacity - 1));
}

static void CopyVendorItem(uint32 Id, const AcCore::FPublicWeenieDesc& Description,
	uint32 Currency, AcVendorItem& Out)
{
	Out.iid = Id;
	Out.wcid = Description.WeenieClassId;
	Out.currency_wcid = Currency;
	Out.base_icon_did = Description.IconId;
	Out.underlay_icon_did = Description.IconUnderlayId;
	Out.overlay_icon_did = Description.IconOverlayId;
	Out.item_type = Description.ItemType;
	Out.client_flags = Description.DescriptionFlags;
	Out.ui_effects = Description.Effects;
	Out.metadata_flags = AC_INVENTORY_META_ICONS;
	const std::string Name = AcCore::FormatItemDisplayName(Description);
	if (!Name.empty())
	{
		CopyCommerceText(Name, Out.name, sizeof(Out.name));
		Out.metadata_flags |= AC_INVENTORY_META_NAME;
	}
}

static void AppendVendorStock(const AcCore::FVendorInfo& Vendor, AcVendorSnapshot& Out, TSet<uint32>& Seen)
{
	AcVendorSnapshotHeader& Header = Out.header;
	for (const AcCore::FItemProfile& Stock : Vendor.Items)
	{
		if (Header.item_count == AC_VENDOR_MAX_ITEMS)
		{
			Header.flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
			return;
		}
		if (!Stock.ItemId || !Stock.Description || Seen.Contains(Stock.ItemId))
		{
			continue;
		}
		Seen.Add(Stock.ItemId);
		const AcCore::FPublicWeenieDesc& Description = *Stock.Description;
		const uint32 Count = FMath::Max(1u, static_cast<uint32>(Description.StackSize));
		AcVendorItem& Item = Out.items[Header.item_count++];
		CopyVendorItem(Stock.ItemId, Description, Header.currency_wcid, Item);
		Item.stock_ordinal = Header.item_count - 1;
		const bool bUnlimited = AcCore::IsUnlimitedVendorStock(Stock);
		Item.quantity = bUnlimited ? MAX_uint32 : static_cast<uint32>(Stock.Amount);
		Item.maximum_quantity = Item.quantity;
		if (bUnlimited)
		{
			Item.flags = AC_VENDOR_ITEM_STOCK | AC_VENDOR_ITEM_UNLIMITED;
			++Header.stock_count;
		}
		else if (Vendor.CurrencyDataId)
		{
			Item.flags = AC_VENDOR_ITEM_STOCK;
			++Header.stock_count;
		}
		else
		{
			Item.flags = AC_VENDOR_ITEM_RECENTLY_SOLD;
			++Header.recently_sold_count;
		}
		Item.unit_value = Description.Value / Count;
		Item.unit_price = AcCore::QuoteVendorItem(Vendor, Description, Count, 1, false);
		Item.total_price = AcCore::QuoteVendorItem(Vendor, Description, Count,
			static_cast<uint32>(FMath::Max(Stock.Amount, 1)), false);
	}
}

static uint32 VendorSellFlags(AcCore::EVendorSellAcceptance Acceptance)
{
	using AcCore::EVendorSellAcceptance;
	switch (Acceptance)
	{
	case EVendorSellAcceptance::Accepted: return AC_VENDOR_ITEM_ACCEPTED;
	case EVendorSellAcceptance::Retained: return AC_VENDOR_ITEM_REJECTED_RETAINED;
	case EVendorSellAcceptance::NoValue: return AC_VENDOR_ITEM_REJECTED_NO_VALUE;
	case EVendorSellAcceptance::BelowMinimum: return AC_VENDOR_ITEM_REJECTED_BELOW_MIN;
	case EVendorSellAcceptance::AboveMaximum: return AC_VENDOR_ITEM_REJECTED_ABOVE_MAX;
	default: return AC_VENDOR_ITEM_REJECTED_TYPE;
	}
}

static void AppendVendorSellCandidates(const AcCore::FShadowState& World, const AcCore::FVendorInfo& Vendor,
	AcVendorSnapshot& Out, const TSet<uint32>& Seen)
{
	AcVendorSnapshotHeader& Header = Out.header;
	for (const auto& [Id, Placement] : World.GetItems())
	{
		if (Header.item_count == AC_VENDOR_MAX_ITEMS)
		{
			Header.flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
			return;
		}
		const auto Object = World.GetObjects().find(Id);
		if (Seen.Contains(Id) || Object == World.GetObjects().end() || !World.IsItemOwned(Id))
		{
			continue;
		}
		const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
		const uint32 Count = AcCore::GetVendorStackCount(World, Id, Description);
		if (!Count)
		{
			continue;
		}
		AcVendorItem& Item = Out.items[Header.item_count++];
		CopyVendorItem(Id, Description, Header.currency_wcid, Item);
		Item.stock_ordinal = Header.player_sell_candidate_count++;
		Item.quantity = Count;
		Item.maximum_quantity = Count;
		Item.unit_value = Description.Value / Count;
		Item.unit_price = AcCore::QuoteVendorItem(Vendor, Description, Count, 1, true);
		Item.total_price = AcCore::QuoteVendorItem(Vendor, Description, Count, Count, true);
		using AcCore::EVendorSellAcceptance;
		const EVendorSellAcceptance Acceptance = AcCore::CheckVendorSellAcceptance(Vendor, Description, Item.unit_value);
		Item.flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | VendorSellFlags(
			Acceptance == EVendorSellAcceptance::Accepted && !Item.total_price
				? EVendorSellAcceptance::WrongType : Acceptance);
		if (Placement.bWielded)
		{
			Item.flags |= AC_VENDOR_ITEM_WIELDED;
		}
	}
}

void AcProjectCoreVendor(const AcCore::FShadowState& World, uint32 ActiveVendor, AcVendorSnapshot& Out)
{
	FMemory::Memzero(&Out, sizeof(Out));
	AcVendorSnapshotHeader& Header = Out.header;
	Header.schema = AC_VENDOR_SNAPSHOT_SCHEMA;
	Header.byte_size = sizeof(Out);
	Header.flags = AC_VENDOR_SNAPSHOT_VALID | AC_VENDOR_SNAPSHOT_COMPLETE;
	const auto& Vendor = World.GetVendor();
	if (!Vendor || Vendor->VendorId != ActiveVendor)
	{
		return;
	}
	Header.flags |= AC_VENDOR_SNAPSHOT_ACTIVE;
	Header.vendor_iid = Vendor->VendorId;
	Header.currency_wcid = Vendor->CurrencyDataId ? Vendor->CurrencyDataId : PyrealClass;
	if (Vendor->CurrencyDataId)
	{
		Header.flags |= AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY;
	}
	Header.available_currency = AcCore::GetVendorCurrency(World, *Vendor);
	Header.accepted_item_types = Vendor->ItemTypes;
	Header.minimum_value = Vendor->MinimumValue;
	Header.maximum_value = Vendor->MaximumValue;
	// Retail never reads the profile's magic field, so no item is refused for it (#9045).
	Header.accepts_magic = 1u;
	Header.buy_price_multiplier = Vendor->BuyPriceMultiplier;
	Header.sell_price_multiplier = Vendor->SellPriceMultiplier;
	CopyCommerceText(Vendor->CurrencyDataId ? Vendor->CurrencyName : std::string("Pyreal"),
		Header.currency_name, sizeof(Header.currency_name));
	if (const auto Object = World.GetObjects().find(ActiveVendor); Object != World.GetObjects().end())
	{
		CopyCommerceText(Object->second.Description.Weenie.Name.Text, Header.vendor_name, sizeof(Header.vendor_name));
	}
	TSet<uint32> Seen;
	AppendVendorStock(*Vendor, Out, Seen);
	AppendVendorSellCandidates(World, *Vendor, Out, Seen);
	Header.declared_item_count = Header.item_count;
}

void AcProjectNativeVendor(const AcCore::FShadowState& World, const FAcNativeVendorStatus& Status,
	AcVendorSnapshot& Out)
{
	AcProjectCoreVendor(World, Status.Id, Out);
	Out.header.seq = Status.Revision;
	Out.header.generation_lo = Status.Revision;
	Out.header.session_generation = Status.Generation;
	Out.header.response_generation = Status.Response;
	Out.header.close_reason = Status.CloseReason;
}

static void CopyTradeOffer(const AcCore::FShadowState& World, const std::map<uint32_t, uint32_t>& Items,
	TArray<AcInventoryNode>& Out)
{
	Out.Reset();
	Out.SetNumZeroed(static_cast<int32>(Items.size()));
	for (const auto& [Id, Ordinal] : Items)
	{
		if (Ordinal >= static_cast<uint32>(Out.Num()))
		{
			continue;
		}
		AcInventoryNode& Node = Out[Ordinal];
		Node.iid = Id;
		if (const auto Object = World.GetObjects().find(Id); Object != World.GetObjects().end())
		{
			const AcCore::FPublicWeenieDesc& Description = Object->second.Description.Weenie;
			AcCopyCoreItemMetadata(Description, Node);
			Node.stack_size = AcCore::GetVendorStackCount(World, Id, Description);
		}
		Node.slot_kind = (Node.item_type & ItemTypeContainer) ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM;
	}
}

void AcProjectCoreTrade(const AcCore::FShadowState& World, AcTradeSession& Out,
	TArray<AcInventoryNode>& OutSelfItems, TArray<AcInventoryNode>& OutPartnerItems)
{
	FMemory::Memzero(&Out, sizeof(Out));
	OutSelfItems.Reset();
	OutPartnerItems.Reset();
	const AcCore::FShadowTrade& Trade = World.GetTrade();
	Out.schema = AC_TRADE_SCHEMA;
	Out.flags = AC_TRADE_SESSION_VALID;
	Out.session_generation = Trade.Generation;
	if (!Trade.PartnerId)
	{
		return;
	}
	Out.flags |= AC_TRADE_SESSION_OPEN;
	Out.flags |= Trade.InitiatorId == World.GetPlayerId() ? AC_TRADE_SESSION_INITIATOR : 0;
	Out.flags |= Trade.bAccepted ? AC_TRADE_SESSION_ACCEPTED : 0;
	Out.flags |= Trade.bPartnerAccepted ? AC_TRADE_SESSION_PARTNER_ACCEPTED : 0;
	Out.partner_iid = Trade.PartnerId;
	Out.self_count = static_cast<uint32>(Trade.SelfItems.size());
	Out.partner_count = static_cast<uint32>(Trade.PartnerItems.size());
	if (const auto Partner = World.GetObjects().find(Trade.PartnerId); Partner != World.GetObjects().end())
	{
		CopyCommerceText(Partner->second.Description.Weenie.Name.Text, Out.partner_name, sizeof(Out.partner_name));
	}
	CopyTradeOffer(World, Trade.SelfItems, OutSelfItems);
	CopyTradeOffer(World, Trade.PartnerItems, OutPartnerItems);
}

void AcProjectNativeTrade(const AcCore::FShadowState& World, const FAcNativeTradeStatus& Status,
	AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems, TArray<AcInventoryNode>& OutPartnerItems)
{
	AcProjectCoreTrade(World, Out, OutSelfItems, OutPartnerItems);
	Out.seq = Status.Revision;
	Out.last_request_seq = Status.Request;
	Out.last_result = Status.Result;
	Out.last_refusal = Status.Refusal;
}

const TCHAR* AcNativeVendorRefusalText(AcCore::EVendorRefusal Refusal)
{
	using AcCore::EVendorRefusal;
	switch (Refusal)
	{
	case EVendorRefusal::Closed: return TEXT("This vendor session has ended.");
	case EVendorRefusal::InvalidItem: return TEXT("That item is unavailable for this transaction.");
	case EVendorRefusal::InvalidQuantity: return TEXT("That item quantity is unavailable.");
	case EVendorRefusal::InsufficientCurrency: return TEXT("You do not have enough currency.");
	case EVendorRefusal::InsufficientSpace: return TEXT("Empty some inventory slots before buying.");
	case EVendorRefusal::QuoteChanged: return TEXT("The vendor's quote changed. Review the transaction and try again.");
	default: return nullptr;
	}
}
