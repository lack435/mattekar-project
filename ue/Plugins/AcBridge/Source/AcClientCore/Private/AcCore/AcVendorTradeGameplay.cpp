#include "AcCore/AcVendorTradeGameplay.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcShadowState.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace AcCore
{
	static constexpr uint32_t PyrealClass = 273;
	static constexpr uint32_t CoinValueQuality = 20;
	static constexpr uint32_t ContainerType = 0x200;
	static constexpr uint32_t CoinType = 0x40000;
	static constexpr uint32_t ValueLimitExemptType = 0x10000;
	static constexpr uint32_t PlayerFlag = 0x08;
	static constexpr uint32_t RetainedItem = 1u << 24;
	static constexpr uint32_t MagicalEffect = 1u;

	static const FPublicWeenieDesc* FindDescription(const FShadowState& World, uint32_t Id)
	{
		const auto Object = World.GetObjects().find(Id);
		return Object == World.GetObjects().end() ? nullptr : &Object->second.Description.Weenie;
	}

	uint32_t GetVendorStackCount(const FShadowState& World, uint32_t ItemId, const FPublicWeenieDesc& Item)
	{
		const auto Placement = World.GetItems().find(ItemId);
		const uint32_t Count = Item.StackSize ? Item.StackSize : 1;
		return Placement == World.GetItems().end() ? Count : Placement->second.StackSize.value_or(Count);
	}

	uint32_t GetVendorCurrency(const FShadowState& World, const FVendorInfo& Vendor)
	{
		const uint32_t CurrencyClass = Vendor.CurrencyDataId ? Vendor.CurrencyDataId : PyrealClass;
		const auto& Qualities = World.GetQualities();
		if (CurrencyClass == PyrealClass && Qualities)
		{
			const auto& Integers = Qualities->Properties.Integers.Entries;
			if (const auto CoinValue = Integers.find(CoinValueQuality); CoinValue != Integers.end())
			{
				// The server's pyreal balance can include funds outside the player's packs.
				return static_cast<uint32_t>(std::max<int32_t>(0, CoinValue->second));
			}
		}
		return CountOwnedVendorCurrency(World, CurrencyClass);
	}

	uint32_t CountOwnedVendorCurrency(const FShadowState& World, uint32_t CurrencyClass)
	{
		uint64_t Balance = 0;
		for (const auto& [Id, Item] : World.GetItems())
		{
			const FPublicWeenieDesc* Description = FindDescription(World, Id);
			if (Description && Description->WeenieClassId == CurrencyClass && World.IsItemOwned(Id))
			{
				Balance += GetVendorStackCount(World, Id, *Description);
			}
		}
		return static_cast<uint32_t>(std::min<uint64_t>(Balance, std::numeric_limits<uint32_t>::max()));
	}

	EVendorSellAcceptance CheckVendorSellAcceptance(const FVendorInfo& Vendor,
		const FPublicWeenieDesc& Item, uint32_t UnitValue)
	{
		if (!Vendor.MagicItemPolicy && (Item.Effects & MagicalEffect))
		{
			return EVendorSellAcceptance::Magical;
		}
		if (Item.DescriptionFlags & RetainedItem)
		{
			return EVendorSellAcceptance::Retained;
		}
		if (!(Item.ItemType & Vendor.ItemTypes))
		{
			return EVendorSellAcceptance::WrongType;
		}
		if (!UnitValue)
		{
			return EVendorSellAcceptance::NoValue;
		}
		if (Vendor.MinimumValue >= 0 && UnitValue < static_cast<uint32_t>(Vendor.MinimumValue))
		{
			return EVendorSellAcceptance::BelowMinimum;
		}
		if (Vendor.MaximumValue >= 0 && UnitValue > static_cast<uint32_t>(Vendor.MaximumValue) &&
			!(Item.ItemType & ValueLimitExemptType))
		{
			return EVendorSellAcceptance::AboveMaximum;
		}
		return EVendorSellAcceptance::Accepted;
	}

	uint32_t QuoteVendorItem(const FVendorInfo& Vendor, const FPublicWeenieDesc& Item,
		uint32_t StackCount, uint32_t Quantity, bool bPlayerSells)
	{
		if (!StackCount || !Quantity)
		{
			return 0;
		}
		const uint32_t UnitValue = Item.Value / StackCount;
		if (bPlayerSells && CheckVendorSellAcceptance(Vendor, Item, UnitValue) != EVendorSellAcceptance::Accepted)
		{
			return 0;
		}
		const float Rate = Item.ItemType == CoinType ? (bPlayerSells ? 1.0f : 1.15f) :
			(bPlayerSells ? Vendor.BuyPriceMultiplier : Vendor.SellPriceMultiplier);
		const double Value = static_cast<double>(Rate) * UnitValue * Quantity;
		const double Rounded = bPlayerSells ? std::floor(Value + 0.1) : std::ceil(Value - 0.1);
		if (!std::isfinite(Rounded) || Rounded < 0 || Rounded > std::numeric_limits<int32_t>::max())
		{
			return 0;
		}
		return std::max(1u, static_cast<uint32_t>(Rounded));
	}

	static bool HasContents(const FShadowState& World, uint32_t ItemId)
	{
		return std::any_of(World.GetItems().begin(), World.GetItems().end(), [ItemId](const auto& Entry)
			{
				return Entry.second.ParentId == ItemId;
			});
	}

	static bool CanSell(const FShadowState& World, uint32_t ItemId)
	{
		const FShadowTrade& Trade = World.GetTrade();
		return World.IsItemOwned(ItemId) && !Trade.SelfItems.count(ItemId) &&
			!Trade.PartnerItems.count(ItemId) && !HasContents(World, ItemId);
	}

	static bool HasVendorRoom(const FShadowState& World, uint64_t Items, uint64_t Packs)
	{
		const FPublicWeenieDesc* Player = FindDescription(World, World.GetPlayerId());
		if (!Player)
		{
			return false;
		}
		for (const auto& [Id, Item] : World.GetItems())
		{
			if (Item.ParentId == World.GetPlayerId() && !Item.bWielded)
			{
				const FPublicWeenieDesc* Description = FindDescription(World, Id);
				if (Item.IsPackSlot.value_or(Description && (Description->ItemType & ContainerType)))
				{
					++Packs;
				}
				else
				{
					++Items;
				}
			}
		}
		return (Player->ItemCapacity == -1 || Items <= static_cast<uint64_t>(std::max<int>(0, Player->ItemCapacity))) &&
			(Player->ContainerCapacity == -1 || Packs <= static_cast<uint64_t>(std::max<int>(0, Player->ContainerCapacity)));
	}

	EVendorRefusal CheckVendorOrder(const FShadowState& World, const FVendorOrder& Order,
		uint32_t ExpectedTotal, bool bPlayerSells, bool bAllowEmptyOrder)
	{
		const auto& Vendor = World.GetVendor();
		if (!Vendor || Vendor->VendorId != Order.VendorId || !FindDescription(World, Order.VendorId))
		{
			return EVendorRefusal::Closed;
		}
		const uint32_t Currency = Vendor->CurrencyDataId ? Vendor->CurrencyDataId : PyrealClass;
		// The stock SDK sends a present zero word for the default currency. The UI uses the class ID.
		if (!bPlayerSells && (!Order.CurrencyDataId ||
			(*Order.CurrencyDataId ? *Order.CurrencyDataId : PyrealClass) != Currency))
		{
			return EVendorRefusal::QuoteChanged;
		}
		if (Order.Items.empty())
		{
			return bAllowEmptyOrder && ExpectedTotal == 0 ? EVendorRefusal::None : EVendorRefusal::QuoteChanged;
		}
		std::set<uint32_t> Seen;
		uint64_t Total = 0;
		uint64_t ItemsNeeded = 0;
		uint64_t PacksNeeded = 0;
		for (const FItemProfile& Request : Order.Items)
		{
			if (Request.Amount <= 0 || Request.Amount > MaxVendorOrderAmount || !Seen.insert(Request.ItemId).second)
			{
				return EVendorRefusal::InvalidQuantity;
			}
			const uint32_t Quantity = static_cast<uint32_t>(Request.Amount);
			const FPublicWeenieDesc* Item = nullptr;
			uint32_t StackCount = 1;
			if (bPlayerSells)
			{
				Item = FindDescription(World, Request.ItemId);
				if (!Item || !CanSell(World, Request.ItemId))
				{
					return EVendorRefusal::InvalidItem;
				}
				StackCount = GetVendorStackCount(World, Request.ItemId, *Item);
				if (Quantity != StackCount)
				{
					return EVendorRefusal::InvalidQuantity;
				}
			}
			else
			{
				const auto Stock = std::find_if(Vendor->Items.begin(), Vendor->Items.end(), [&Request](const FItemProfile& Row)
				{
					return Row.ItemId == Request.ItemId;
				});
				if (Stock == Vendor->Items.end() || !Stock->Description)
				{
					return EVendorRefusal::InvalidItem;
				}
				if (Stock->Amount >= 0 && Request.Amount > Stock->Amount)
				{
					return EVendorRefusal::InvalidQuantity;
				}
				Item = &*Stock->Description;
				StackCount = std::max(1u, static_cast<uint32_t>(Item->StackSize));
				const uint32_t Capacity = std::max(1u, static_cast<uint32_t>(Item->MaxStackSize));
				const uint64_t Slots = (Quantity + Capacity - 1) / Capacity;
				if ((Item->ItemType & ContainerType) || Item->ItemCapacity || Item->ContainerCapacity)
				{
					PacksNeeded += Slots;
				}
				else
				{
					ItemsNeeded += Slots;
				}
			}
			const uint32_t Price = QuoteVendorItem(*Vendor, *Item, StackCount, Quantity, bPlayerSells);
			if (!Price)
			{
				return EVendorRefusal::InvalidItem;
			}
			Total += Price;
		}
		if (Total != ExpectedTotal)
		{
			return EVendorRefusal::QuoteChanged;
		}
		if (!bPlayerSells && Total > GetVendorCurrency(World, *Vendor))
		{
			return EVendorRefusal::InsufficientCurrency;
		}
		if (!bPlayerSells && !HasVendorRoom(World, ItemsNeeded, PacksNeeded))
		{
			return EVendorRefusal::InsufficientSpace;
		}
		return EVendorRefusal::None;
	}

	static std::vector<FContentProfile> OrderedTradeItems(const std::map<uint32_t, uint32_t>& Offered)
	{
		std::vector<FContentProfile> Rows(Offered.size());
		for (const auto& [Id, Slot] : Offered)
		{
			Rows[Slot] = {Id, 0};
		}
		return Rows;
	}

	bool IsOtherPlayer(const FShadowState& World, uint32_t TargetId)
	{
		const FPublicWeenieDesc* Description = FindDescription(World, TargetId);
		return Description && TargetId != World.GetPlayerId() && (Description->DescriptionFlags & PlayerFlag);
	}

	FTradeDecision PlanDecalTradeAdd(const FShadowState& World, uint32_t ItemId)
	{
		if (!World.GetPlayerId()) { return {ETradeRefusal::Unavailable}; }
		if (!FindDescription(World, ItemId)) { return {ETradeRefusal::BadTarget}; }
		if (!World.IsItemOwned(ItemId)) { return {ETradeRefusal::NotCarried}; }
		if (HasContents(World, ItemId)) { return {ETradeRefusal::ContainerNotEmpty}; }
		return {ETradeRefusal::None, EInventoryActionType::AddToTrade, FTradeAddAction{ItemId, 0}};
	}

	static FTradeSnapshot MakeAcceptedTradeSnapshot(const FShadowState& World)
	{
		const FShadowTrade& Trade = World.GetTrade();
		FTradeSnapshot Snapshot;
		Snapshot.PartnerId = Trade.PartnerId;
		Snapshot.Stamp = Trade.PartnerId ? Trade.Stamp : -1.0;
		Snapshot.Status = Trade.PartnerId ? 2 : 0;
		Snapshot.WireInitiator = Trade.PartnerId && Trade.InitiatorId == World.GetPlayerId();
		Snapshot.WireAccepted = 1;
		Snapshot.WirePartnerAccepted = Trade.bPartnerAccepted;
		Snapshot.SelfItems = OrderedTradeItems(Trade.SelfItems);
		Snapshot.PartnerItems = OrderedTradeItems(Trade.PartnerItems);
		return Snapshot;
	}

	FTradeDecision PlanDecalTradeOperation(const FShadowState& World, ETradeIntent Intent)
	{
		if (!World.GetPlayerId()) { return {ETradeRefusal::Unavailable}; }
		switch (Intent)
		{
		case ETradeIntent::Accept:
			return {ETradeRefusal::None, EInventoryActionType::AcceptTrade, MakeAcceptedTradeSnapshot(World)};
		case ETradeIntent::Decline: return {ETradeRefusal::None, EInventoryActionType::DeclineTrade};
		case ETradeIntent::Reset: return {ETradeRefusal::None, EInventoryActionType::ResetTrade};
		case ETradeIntent::Close: return {ETradeRefusal::None, EInventoryActionType::CloseTrade};
		default: return {ETradeRefusal::UnknownOperation};
		}
	}

	FTradeDecision PlanTradeAction(const FShadowState& World, ETradeIntent Intent,
		uint32_t TargetId, uint32_t Generation, uint32_t MaximumItems)
	{
		const FShadowTrade& Trade = World.GetTrade();
		if (!World.GetPlayerId())
		{
			return {ETradeRefusal::Unavailable};
		}
		if (Generation != Trade.Generation)
		{
			return {ETradeRefusal::Stale};
		}
		if (Intent == ETradeIntent::Open)
		{
			if (Trade.PartnerId) { return {ETradeRefusal::AlreadyTrading}; }
			if (GetPlayerCombatMode(World) != ECombatMode::NonCombat) { return {ETradeRefusal::NotPeace}; }
			if (!IsOtherPlayer(World, TargetId))
			{
				return {ETradeRefusal::BadTarget};
			}
			return {ETradeRefusal::None, EInventoryActionType::OpenTrade, TargetId};
		}
		if (!Trade.PartnerId)
		{
			return {ETradeRefusal::NotTrading};
		}
		switch (Intent)
		{
		case ETradeIntent::Add:
		{
			FTradeDecision Decision = PlanDecalTradeAdd(World, TargetId);
			if (Decision.Refusal != ETradeRefusal::None) { return Decision; }
			if (Trade.SelfItems.count(TargetId) || Trade.PartnerItems.count(TargetId)) { return {ETradeRefusal::AlreadyAdded}; }
			if (Trade.SelfItems.size() >= MaximumItems) { return {ETradeRefusal::ListFull}; }
			std::get<FTradeAddAction>(Decision.Payload).Slot = static_cast<uint32_t>(Trade.SelfItems.size());
			return Decision;
		}
		case ETradeIntent::Accept:
		{
			if (Trade.SelfItems.empty() && Trade.PartnerItems.empty())
			{
				return {ETradeRefusal::EmptyOffer};
			}
			if (Trade.SelfItems.size() > MaximumItems || Trade.PartnerItems.size() > MaximumItems)
			{
				return {ETradeRefusal::Overflow};
			}
			return {ETradeRefusal::None, EInventoryActionType::AcceptTrade, MakeAcceptedTradeSnapshot(World)};
		}
		case ETradeIntent::Decline: return {ETradeRefusal::None, EInventoryActionType::DeclineTrade};
		case ETradeIntent::Reset: return {ETradeRefusal::None, EInventoryActionType::ResetTrade};
		case ETradeIntent::Close: return {ETradeRefusal::None, EInventoryActionType::CloseTrade};
		default: return {ETradeRefusal::UnknownOperation};
		}
	}

	std::optional<ETradeRefusal> MatchTradeActionReply(const FShadowState& World, ETradeIntent Intent,
		uint32_t TargetId, uint32_t Generation, const FInventoryEvent& Event)
	{
		using Type = EInventoryEventType;
		const uint32_t PlayerId = World.GetPlayerId();
		if (!PlayerId || Event.Envelope.ObjectId != PlayerId ||
			Event.Type < Type::RegisterTrade || Event.Type > Type::ClearTradeAcceptance)
		{
			return std::nullopt;
		}
		const FShadowTrade& Trade = World.GetTrade();
		if (Intent == ETradeIntent::Open)
		{
			if (Event.Type == Type::RegisterTrade && Trade.Generation != Generation)
			{
				return Trade.PartnerId == TargetId && Trade.InitiatorId == PlayerId
					? ETradeRefusal::None : ETradeRefusal::Stale;
			}
			return std::nullopt;
		}
		if (Trade.Generation != Generation)
		{
			return ETradeRefusal::Stale;
		}
		if (Event.Type == Type::CloseTrade)
		{
			return Intent == ETradeIntent::Close ? ETradeRefusal::None : ETradeRefusal::Stale;
		}
		if (Intent == ETradeIntent::Add && Event.Type == Type::TradeFailure &&
			std::get<FInventoryError>(Event.Payload).ItemId == TargetId)
		{
			return ETradeRefusal::ServerRejected;
		}
		if (Intent == ETradeIntent::Add && Event.Type == Type::AddToTrade)
		{
			const FTradeItem& Added = std::get<FTradeItemAdded>(Event.Payload).Item;
			if (Added.Side == 1 && Added.ItemId == TargetId && Trade.SelfItems.count(TargetId))
			{
				return ETradeRefusal::None;
			}
		}
		if (Intent == ETradeIntent::Accept && (Event.Type == Type::ClearTradeAcceptance ||
			(Event.Type == Type::AcceptTrade && !std::get<uint32_t>(Event.Payload))))
		{
			return ETradeRefusal::ServerRejected;
		}
		if (((Intent == ETradeIntent::Accept && Event.Type == Type::AcceptTrade) ||
			(Intent == ETradeIntent::Decline && Event.Type == Type::DeclineTrade)) &&
			std::get<uint32_t>(Event.Payload) == PlayerId)
		{
			return ETradeRefusal::None;
		}
		if (Intent == ETradeIntent::Reset && Event.Type == Type::ResetTrade)
		{
			return ETradeRefusal::None;
		}
		return std::nullopt;
	}
}
