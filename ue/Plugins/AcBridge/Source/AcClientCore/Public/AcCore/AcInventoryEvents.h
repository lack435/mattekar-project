#pragma once

// Engine-free. See re/wire/inventory-events.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcGameEnvelopes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	enum class EInventoryEventType : uint32_t
	{
		None = 0,
		PutInContainer = 0x0022,
		Wield = 0x0023,
		Remove = 0x0024,
		CloseContainer = 0x0052,
		VendorInfo = 0x0062,
		InventoryFailure = 0x00A0,
		ViewContents = 0x0196,
		SetStackSize = 0x0197,
		Drop = 0x019A,
		UseDone = 0x01C7,
		RegisterTrade = 0x01FD,
		OpenTrade = 0x01FE,
		CloseTrade = 0x01FF,
		AddToTrade = 0x0200,
		RemoveFromTrade = 0x0201,
		AcceptTrade = 0x0202,
		DeclineTrade = 0x0203,
		ResetTrade = 0x0205,
		TradeFailure = 0x0207,
		ClearTradeAcceptance = 0x0208,
		SalvageResult = 0x02B4,
	};

	enum class EInventoryActionType : uint32_t
	{
		None = 0,
		PutInContainer = 0x0019,
		GetAndWield = 0x001A,
		Drop = 0x001B,
		UseWithTarget = 0x0035,
		Use = 0x0036,
		MergeStacks = 0x0054,
		SplitToContainer = 0x0055,
		SplitToGround = 0x0056,
		Buy = 0x005F,
		Sell = 0x0060,
		Give = 0x00CD,
		StopViewingContents = 0x0195,
		SplitToWield = 0x019B,
		OpenTrade = 0x01F6,
		CloseTrade = 0x01F7,
		AddToTrade = 0x01F8,
		AcceptTrade = 0x01FA,
		DeclineTrade = 0x01FB,
		ResetTrade = 0x0204,
		CreateTinkeringTool = 0x027D,
	};

	struct FPutInContainer
	{
		uint32_t ItemId = 0;
		uint32_t ContainerId = 0;
		int32_t Slot = 0;
	};

	struct FPutInContainerEvent
	{
		FPutInContainer Placement;
		uint32_t ContainerProperties = 0;
	};

	struct FWieldItem
	{
		uint32_t ItemId = 0;
		uint32_t LocationMask = 0;
	};

	struct FInventoryError
	{
		uint32_t ItemId = 0;
		uint32_t ErrorCode = 0;
	};

	struct FContentProfile
	{
		uint32_t ObjectId = 0;
		uint32_t ContainerProperties = 0;
	};

	struct FContainerContents
	{
		uint32_t ContainerId = 0;
		std::vector<FContentProfile> Items;
	};

	struct FStackSizeUpdate
	{
		uint8_t Timestamp = 0;
		uint32_t WireTimestampWord = 0;
		uint32_t ItemId = 0;
		uint32_t StackSize = 0;
		uint32_t Value = 0;
	};

	struct FItemProfile
	{
		int32_t Amount = 0;
		uint32_t ItemId = 0;
		uint8_t WireDescriptionTag = 0;
		std::optional<FPublicWeenieDesc> Description;
		std::vector<uint8_t> WireLegacyDescription;
	};

	struct FVendorInfo
	{
		uint32_t VendorId = 0;
		uint32_t ItemTypes = 0;
		int32_t MinimumValue = 0;
		int32_t MaximumValue = 0;
		int32_t MagicItemPolicy = 0;
		float BuyPriceMultiplier = 0.0f;
		float SellPriceMultiplier = 0.0f;
		uint32_t CurrencyDataId = 0;
		int32_t CurrencyCount = 0;
		std::string CurrencyName;
		std::vector<FItemProfile> Items;
	};

	// The vendor ItemProfile amount occupies the signed low 24 bits of its word.
	inline constexpr int32_t MaxVendorOrderAmount = (1 << 23) - 1;

	struct FVendorOrder
	{
		uint32_t VendorId = 0;
		std::vector<FItemProfile> Items;
		std::optional<uint32_t> CurrencyDataId;
	};

	struct FTradeRegistration
	{
		uint32_t InitiatorId = 0;
		uint32_t PartnerId = 0;
		double Stamp = 0.0;
	};

	struct FTradeItem
	{
		uint32_t ItemId = 0;
		uint32_t Side = 0;
	};

	struct FTradeItemAdded
	{
		FTradeItem Item;
		uint32_t Slot = 0;
	};

	struct FTradeAddAction
	{
		uint32_t ItemId = 0;
		uint32_t Slot = 0;
	};

	struct FTradeSnapshot
	{
		uint32_t PartnerId = 0;
		double Stamp = 0.0;
		uint32_t Status = 0;
		int32_t WireInitiator = 0;
		int32_t WireAccepted = 0;
		int32_t WirePartnerAccepted = 0;
		std::vector<FContentProfile> SelfItems;
		std::vector<FContentProfile> PartnerItems;
	};

	struct FSalvagedMaterial
	{
		uint32_t Material = 0;
		double Workmanship = 0.0;
		int32_t Units = 0;
	};

	struct FSalvageResult
	{
		uint32_t SkillId = 0;
		std::vector<uint32_t> UnsalvageableItems;
		std::vector<FSalvagedMaterial> Materials;
		int32_t AugmentationBonus = 0;
	};

	struct FUseWithTarget
	{
		uint32_t ToolId = 0;
		uint32_t TargetId = 0;
	};

	struct FStackMerge
	{
		uint32_t SourceId = 0;
		uint32_t DestinationId = 0;
		int32_t Amount = 0;
	};

	struct FSplitToContainer
	{
		FPutInContainer Placement;
		int32_t Amount = 0;
	};

	struct FSplitToGround
	{
		uint32_t SourceId = 0;
		int32_t Amount = 0;
	};

	struct FSplitToWield
	{
		FWieldItem Wield;
		int32_t Amount = 0;
	};

	struct FGiveItem
	{
		uint32_t RecipientId = 0;
		uint32_t ItemId = 0;
		uint32_t Amount = 0;
	};

	struct FCreateTinkeringTool
	{
		uint32_t ToolId = 0;
		std::vector<uint32_t> Items;
	};

	// Type determines the meaning of a bare u32 payload. Monostate denotes an empty payload.
	using FInventoryEventPayload = std::variant<std::monostate, uint32_t, FPutInContainerEvent,
		FWieldItem, FInventoryError, FVendorInfo, FContainerContents, FStackSizeUpdate,
		FTradeRegistration, FTradeItemAdded, FTradeItem, FSalvageResult>;
	using FInventoryActionPayload = std::variant<std::monostate, uint32_t, FPutInContainer,
		FWieldItem, FUseWithTarget, FStackMerge, FSplitToContainer, FSplitToGround, FVendorOrder,
		FGiveItem, FSplitToWield, FTradeAddAction, FTradeSnapshot, FCreateTinkeringTool>;

	struct FInventoryEvent
	{
		FGameEventEnvelope Envelope;
		EInventoryEventType Type = EInventoryEventType::None;
		FInventoryEventPayload Payload;
	};

	struct FInventoryAction
	{
		FGameActionEnvelope Envelope;
		EInventoryActionType Type = EInventoryActionType::None;
		FInventoryActionPayload Payload;
	};

	// Remove and SetStackSize also accept a bare opcode and leave Envelope empty.
	// Wrong types and truncation clear the output.
	// Trailing bytes are ignored.
	bool DecodeInventoryEvent(const uint8_t* Message, size_t Size, FInventoryEvent& OutEvent);
	bool DecodeInventoryAction(const uint8_t* Message, size_t Size, FInventoryAction& OutAction);
	// Encode a use or item transfer. An unsupported type or mismatched payload yields no bytes.
	AC_CORE_API std::vector<uint8_t> EncodeInventoryAction(uint32_t Sequence, EInventoryActionType Type,
		const FInventoryActionPayload& Payload);
}
