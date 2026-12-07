#pragma once

#include "AcCore/AcInventoryEvents.h"

#include <optional>

namespace AcCore
{
	class FShadowState;

	enum class EVendorRefusal : uint8_t
	{
		None,
		Closed,
		InvalidItem,
		InvalidQuantity,
		InsufficientCurrency,
		InsufficientSpace,
		QuoteChanged
	};

	enum class EVendorSellAcceptance : uint8_t
	{
		Accepted,
		WrongType,
		Retained,
		NoValue,
		BelowMinimum,
		AboveMaximum,
		Magical
	};

	AC_CORE_API uint32_t GetVendorCurrency(const FShadowState& World, const FVendorInfo& Vendor);
	AC_CORE_API uint32_t CountOwnedVendorCurrency(const FShadowState& World, uint32_t CurrencyClass);
	AC_CORE_API uint32_t GetVendorStackCount(const FShadowState& World, uint32_t ItemId, const FPublicWeenieDesc& Item);
	AC_CORE_API EVendorSellAcceptance CheckVendorSellAcceptance(const FVendorInfo& Vendor,
		const FPublicWeenieDesc& Item, uint32_t UnitValue);
	AC_CORE_API uint32_t QuoteVendorItem(const FVendorInfo& Vendor, const FPublicWeenieDesc& Item,
		uint32_t StackCount, uint32_t Quantity, bool bPlayerSells);
	AC_CORE_API EVendorRefusal CheckVendorOrder(const FShadowState& World, const FVendorOrder& Order,
		uint32_t ExpectedTotal, bool bPlayerSells, bool bAllowEmptyOrder = false);

	enum class ETradeIntent : uint8_t
	{
		Open,
		Add,
		Accept,
		Decline,
		Reset,
		Close
	};

	enum class ETradeRefusal : uint8_t
	{
		None,
		Stale,
		Unavailable,
		NotTrading,
		AlreadyTrading,
		NotPeace,
		BadTarget,
		NotCarried,
		AlreadyAdded,
		ListFull,
		UnknownOperation,
		Overflow,
		ContainerNotEmpty,
		ServerRejected,
		ResponseTimeout,
		EmptyOffer
	};

	struct FTradeDecision
	{
		ETradeRefusal Refusal = ETradeRefusal::None;
		EInventoryActionType Type = EInventoryActionType::None;
		FInventoryActionPayload Payload;
	};

	AC_CORE_API bool IsOtherPlayer(const FShadowState& World, uint32_t TargetId);
	// The SDK sends a whole owned item at slot zero, including closed or duplicate requests.
	AC_CORE_API FTradeDecision PlanDecalTradeAdd(const FShadowState& World, uint32_t ItemId);
	AC_CORE_API FTradeDecision PlanDecalTradeOperation(const FShadowState& World, ETradeIntent Intent);
	AC_CORE_API FTradeDecision PlanTradeAction(const FShadowState& World, ETradeIntent Intent,
		uint32_t TargetId, uint32_t Generation, uint32_t MaximumItems);
	// No value means the server event did not answer the pending action.
	AC_CORE_API std::optional<ETradeRefusal> MatchTradeActionReply(const FShadowState& World,
		ETradeIntent Intent, uint32_t TargetId, uint32_t Generation, const FInventoryEvent& Event);
}
