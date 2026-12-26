#include "AcCore/AcWorldDrop.h"

#include "AcCore/AcItemNames.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcVendorTradeGameplay.h"

namespace AcCore
{
	static constexpr uint32_t WorldDropOpenable = 1u << 0;
	static constexpr uint32_t WorldDropVendor = 1u << 9;
	static constexpr uint32_t WorldDropPackContainer = 1u << 23;
	static constexpr uint32_t WorldDropCreatureItemType = 0x10u;

	static FWorldDropDecision RefuseWorldDrop(std::string Notice = {})
	{
		return {EWorldDropRoute::Refused, std::move(Notice)};
	}

	static const FPublicWeenieDesc* FindWorldDropObject(const FShadowState& World, uint32_t Id)
	{
		const auto Found = World.GetObjects().find(Id);
		return Id == 0 || Found == World.GetObjects().end() ? nullptr : &Found->second.Description.Weenie;
	}

	static uint32_t WorldDropStackCount(const FShadowState& World, uint32_t Id, const FPublicWeenieDesc& Description)
	{
		const auto Item = World.GetItems().find(Id);
		const uint32_t Count = Item == World.GetItems().end() ? Description.StackSize
			: Item->second.StackSize.value_or(Description.StackSize);
		return Count ? Count : 1u;
	}

	static FWorldDropDecision PlanGroundDrop(bool bPlayerAirborne)
	{
		return bPlayerAirborne ? RefuseWorldDrop("You cannot do that in mid air")
			: FWorldDropDecision{EWorldDropRoute::Ground, {}};
	}

	FWorldDropDecision PlanWorldDrop(const FShadowState& World, const FWorldDropQuery& Query)
	{
		const FPublicWeenieDesc* Item = FindWorldDropObject(World, Query.ItemId);
		if (!Item || Query.ItemId == Query.TargetId)
		{
			return RefuseWorldDrop();
		}
		if (Query.TargetId && Query.TargetId == World.GetPlayerId())
		{
			return {EWorldDropRoute::OwnPack, {}};
		}
		const uint32_t Count = WorldDropStackCount(World, Query.ItemId, *Item);
		const std::string ItemName = FormatItemStackName(*Item, Count);
		if (!World.IsItemOwned(Query.ItemId))
		{
			return RefuseWorldDrop("You must first pick up the " + ItemName);
		}
		if (World.GetTrade().SelfItems.count(Query.ItemId))
		{
			return RefuseWorldDrop("You are trading the " + ItemName + ", it cannot be dropped");
		}
		const FPublicWeenieDesc* Target = FindWorldDropObject(World, Query.TargetId);
		if (!Target)
		{
			return PlanGroundDrop(Query.bPlayerAirborne);
		}
		if (Target->DescriptionFlags & WorldDropVendor)
		{
			return Query.Quantity != Count ? RefuseWorldDrop("You must split the stack before selling it.")
				: FWorldDropDecision{EWorldDropRoute::Sell, {}};
		}
		if (Query.bTradeOnPlayer && IsOtherPlayer(World, Query.TargetId))
		{
			const uint32_t Partner = World.GetTrade().PartnerId;
			return Partner && Partner != Query.TargetId ? RefuseWorldDrop("You are already trading with someone else.")
				: FWorldDropDecision{EWorldDropRoute::Trade, {}};
		}
		if (Target->ItemType == WorldDropCreatureItemType)
		{
			return {EWorldDropRoute::Give, {}};
		}
		if ((Target->DescriptionFlags & WorldDropPackContainer) || Target->ItemCapacity != 0 || Target->ContainerCapacity != 0)
		{
			const std::string TargetName =
				FormatItemStackName(*Target, WorldDropStackCount(World, Query.TargetId, *Target));
			if (!(Target->DescriptionFlags & WorldDropOpenable))
			{
				return RefuseWorldDrop("The " + TargetName + " is locked");
			}
			return Query.TargetId != Query.OpenContainerId ? RefuseWorldDrop("You must open the " + TargetName + " first")
				: FWorldDropDecision{EWorldDropRoute::Store, {}};
		}
		return PlanGroundDrop(Query.bPlayerAirborne);
	}
}
