#include "AcCore/AcInventoryEvents.h"

#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"
#include "AcPublicWeenieDescReader.h"

#include <cstring>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <utility>

namespace AcCore::InventoryWire
{
	static bool ReadSignedWord(FByteReader& Reader, int32_t& OutValue)
	{
		uint32_t Word = 0;
		const bool bRead = Reader.ReadU32(Word);
		std::memcpy(&OutValue, &Word, sizeof(OutValue));
		return bRead;
	}

	template<typename EntryType>
	static bool ReadCountedList(FByteReader& Reader, size_t MinimumEntrySize,
		bool (*ReadEntry)(FByteReader&, EntryType&), std::vector<EntryType>& OutEntries)
	{
		int32_t WireCount = 0;
		if (!ReadSignedWord(Reader, WireCount))
		{
			return false;
		}
		if (WireCount <= 0)
		{
			return true;
		}
		const size_t Count = static_cast<size_t>(WireCount);
		if (Count > Reader.GetRemaining() / MinimumEntrySize)
		{
			return false;
		}
		for (size_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadEntry(Reader, OutEntries.emplace_back()))
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadObjectId(FByteReader& Reader, uint32_t& OutId)
	{
		return Reader.ReadU32(OutId);
	}

	static bool ReadContent(FByteReader& Reader, FContentProfile& OutContent)
	{
		return Reader.ReadU32(OutContent.ObjectId) && Reader.ReadU32(OutContent.ContainerProperties);
	}

	static bool ReadContents(FByteReader& Reader, std::vector<FContentProfile>& OutContents)
	{
		return ReadCountedList(Reader, 8u, ReadContent, OutContents);
	}

	static bool ReadPlacement(FByteReader& Reader, FPutInContainer& OutPlacement)
	{
		return Reader.ReadU32(OutPlacement.ItemId) && Reader.ReadU32(OutPlacement.ContainerId) &&
			ReadSignedWord(Reader, OutPlacement.Slot);
	}

	static bool ReadWield(FByteReader& Reader, FWieldItem& OutWield)
	{
		return Reader.ReadU32(OutWield.ItemId) && Reader.ReadU32(OutWield.LocationMask);
	}

	static bool ReadError(FByteReader& Reader, FInventoryError& OutError)
	{
		return Reader.ReadU32(OutError.ItemId) && Reader.ReadU32(OutError.ErrorCode);
	}

	static bool ReadStackSize(FByteReader& Reader, bool bOrdered, FStackSizeUpdate& OutStack)
	{
		if (bOrdered)
		{
			Reader.ReadU32(OutStack.WireTimestampWord);
			OutStack.Timestamp = static_cast<uint8_t>(OutStack.WireTimestampWord);
		}
		else
		{
			Reader.ReadU8(OutStack.Timestamp);
			OutStack.WireTimestampWord = OutStack.Timestamp;
		}
		return Reader.ReadU32(OutStack.ItemId) && Reader.ReadU32(OutStack.StackSize) &&
			Reader.ReadU32(OutStack.Value);
	}

	static bool SkipRestrictionExtent(FByteReader& Reader)
	{
		uint32_t Header = 0;
		uint32_t TableHeader = 0;
		const uint8_t* Ignored = nullptr;
		if (!Reader.ReadU32(Header) ||
			((Header >> 16u) != 0u && !Reader.ReadBytes(8u, Ignored)) ||
			!Reader.ReadU32(TableHeader))
		{
			return false;
		}

		// Only the wire extent matters in an old description, which retail discards.
		const size_t Count = TableHeader & 0x00FFFFFFu;
		return Reader.ReadBytes(Count * 8u, Ignored);
	}

	template<size_t FieldCount>
	static size_t PresentFieldBytes(uint32_t Mask, const uint8_t (&Widths)[FieldCount])
	{
		size_t Count = 0;
		for (size_t Bit = 0; Bit < FieldCount; ++Bit)
		{
			if ((Mask & (uint32_t{1} << Bit)) != 0u)
			{
				Count += Widths[Bit];
			}
		}
		return Count;
	}

	static bool ReadLegacyDescription(FByteReader& Reader, std::vector<uint8_t>& OutBytes)
	{
		constexpr uint8_t BeforeRestrictions[] = {
			// Bits 0..7, 8..15, 16..23, 24..27. Variable-width fields are read separately.
			0, 1, 1, 4, 4, 4, 0, 4,
			1, 1, 2, 2, 2, 2, 4, 4,
			4, 4, 4, 4, 1, 2, 2, 1,
			4, 4, 0, 2
		};
		constexpr size_t FixedPrefixAfterName = 12u;
		FByteReader Start = Reader;
		uint32_t Mask = 0;
		std::string IgnoredText;
		const uint8_t* Bytes = nullptr;
		const size_t StartOffset = Start.GetPosition();
		if (!Reader.ReadU32(Mask) || !ReadPackedText(Reader, IgnoredText) ||
			!Reader.ReadBytes(FixedPrefixAfterName, Bytes) ||
			((Mask & 1u) != 0u && !ReadPackedText(Reader, IgnoredText)) ||
			!Reader.ReadBytes(PresentFieldBytes(Mask, BeforeRestrictions), Bytes) ||
			((Mask & (1u << 26u)) != 0u && !SkipRestrictionExtent(Reader)))
		{
			return false;
		}

		constexpr uint8_t AfterRestrictions[] = {2, 4, 2, 4};
		const size_t MonarchBytes = (Mask & (1u << 6u)) != 0u ? 4u : 0u;
		if (!Reader.ReadBytes(PresentFieldBytes(Mask >> 28u, AfterRestrictions) + MonarchBytes, Bytes) ||
			!Reader.AlignToFour())
		{
			return false;
		}
		const size_t Size = Reader.GetPosition() - StartOffset;
		if (!Start.ReadBytes(Size, Bytes))
		{
			return false;
		}
		OutBytes.assign(Bytes, Bytes + Size);
		return true;
	}

	static bool ReadItemProfile(FByteReader& Reader, FItemProfile& OutItem)
	{
		uint32_t AmountAndTag = 0;
		if (!Reader.ReadU32(AmountAndTag) || !Reader.ReadU32(OutItem.ItemId))
		{
			return false;
		}
		const int32_t LowBits = static_cast<int32_t>(AmountAndTag & 0x00FFFFFFu);
		OutItem.Amount = (LowBits & (1 << 23)) != 0 ? LowBits - (1 << 24) : LowBits;
		OutItem.WireDescriptionTag = static_cast<uint8_t>(AmountAndTag >> 24u);
		switch (OutItem.WireDescriptionTag)
		{
		case 0xFFu:
			return ReadPublicWeenieDesc(Reader, OutItem.Description.emplace());
		case 0x01u:
			return ReadLegacyDescription(Reader, OutItem.WireLegacyDescription);
		default:
			return true;
		}
	}

	static bool ReadVendor(FByteReader& Reader, FVendorInfo& OutVendor)
	{
		return Reader.ReadU32(OutVendor.VendorId) && Reader.ReadU32(OutVendor.ItemTypes) &&
			ReadSignedWord(Reader, OutVendor.MinimumValue) && ReadSignedWord(Reader, OutVendor.MaximumValue) &&
			ReadSignedWord(Reader, OutVendor.MagicItemPolicy) && Reader.ReadF32(OutVendor.BuyPriceMultiplier) &&
			Reader.ReadF32(OutVendor.SellPriceMultiplier) && Reader.ReadU32(OutVendor.CurrencyDataId) &&
			ReadSignedWord(Reader, OutVendor.CurrencyCount) && ReadPackedText(Reader, OutVendor.CurrencyName) &&
			ReadCountedList(Reader, 8u, ReadItemProfile, OutVendor.Items);
	}

	static bool ReadTradeItem(FByteReader& Reader, FTradeItem& OutItem)
	{
		return Reader.ReadU32(OutItem.ItemId) && Reader.ReadU32(OutItem.Side);
	}

	static bool ReadSalvagedMaterial(FByteReader& Reader, FSalvagedMaterial& OutMaterial)
	{
		return Reader.ReadU32(OutMaterial.Material) && Reader.ReadF64(OutMaterial.Workmanship) &&
			ReadSignedWord(Reader, OutMaterial.Units);
	}

	static bool ReadEvent(FByteReader& Reader, FInventoryEvent& OutEvent)
	{
		switch (OutEvent.Type)
		{
		case EInventoryEventType::PutInContainer:
		{
			FPutInContainerEvent& Event = OutEvent.Payload.emplace<FPutInContainerEvent>();
			return ReadPlacement(Reader, Event.Placement) && Reader.ReadU32(Event.ContainerProperties);
		}
		case EInventoryEventType::Wield:
			return ReadWield(Reader, OutEvent.Payload.emplace<FWieldItem>());
		case EInventoryEventType::Remove:
		case EInventoryEventType::CloseContainer:
		case EInventoryEventType::Drop:
		case EInventoryEventType::UseDone:
		case EInventoryEventType::OpenTrade:
		case EInventoryEventType::CloseTrade:
		case EInventoryEventType::AcceptTrade:
		case EInventoryEventType::DeclineTrade:
		case EInventoryEventType::ResetTrade:
			return Reader.ReadU32(OutEvent.Payload.emplace<uint32_t>());
		case EInventoryEventType::VendorInfo:
			return ReadVendor(Reader, OutEvent.Payload.emplace<FVendorInfo>());
		case EInventoryEventType::InventoryFailure:
		case EInventoryEventType::TradeFailure:
			return ReadError(Reader, OutEvent.Payload.emplace<FInventoryError>());
		case EInventoryEventType::ViewContents:
		{
			FContainerContents& Contents = OutEvent.Payload.emplace<FContainerContents>();
			return Reader.ReadU32(Contents.ContainerId) && ReadContents(Reader, Contents.Items);
		}
		case EInventoryEventType::SetStackSize:
			return ReadStackSize(Reader, OutEvent.Envelope.EventType != 0, OutEvent.Payload.emplace<FStackSizeUpdate>());
		case EInventoryEventType::RegisterTrade:
		{
			FTradeRegistration& Trade = OutEvent.Payload.emplace<FTradeRegistration>();
			return Reader.ReadU32(Trade.InitiatorId) && Reader.ReadU32(Trade.PartnerId) && Reader.ReadF64(Trade.Stamp);
		}
		case EInventoryEventType::AddToTrade:
		{
			FTradeItemAdded& Trade = OutEvent.Payload.emplace<FTradeItemAdded>();
			return ReadTradeItem(Reader, Trade.Item) && Reader.ReadU32(Trade.Slot);
		}
		case EInventoryEventType::RemoveFromTrade:
			return ReadTradeItem(Reader, OutEvent.Payload.emplace<FTradeItem>());
		case EInventoryEventType::ClearTradeAcceptance:
			return true;
		case EInventoryEventType::SalvageResult:
		{
			FSalvageResult& Salvage = OutEvent.Payload.emplace<FSalvageResult>();
			return Reader.ReadU32(Salvage.SkillId) &&
				ReadCountedList(Reader, 4u, ReadObjectId, Salvage.UnsalvageableItems) &&
				ReadCountedList(Reader, 16u, ReadSalvagedMaterial, Salvage.Materials) &&
				ReadSignedWord(Reader, Salvage.AugmentationBonus);
		}
		default:
			return false;
		}
	}

	static bool ReadTradeSnapshot(FByteReader& Reader, FTradeSnapshot& OutTrade)
	{
		return Reader.ReadU32(OutTrade.PartnerId) && Reader.ReadF64(OutTrade.Stamp) &&
			Reader.ReadU32(OutTrade.Status) && ReadSignedWord(Reader, OutTrade.WireInitiator) &&
			ReadSignedWord(Reader, OutTrade.WireAccepted) && ReadSignedWord(Reader, OutTrade.WirePartnerAccepted) &&
			ReadContents(Reader, OutTrade.SelfItems) && ReadContents(Reader, OutTrade.PartnerItems);
	}

	static bool ReadAction(FByteReader& Reader, FInventoryAction& OutAction)
	{
		switch (OutAction.Type)
		{
		case EInventoryActionType::PutInContainer:
			return ReadPlacement(Reader, OutAction.Payload.emplace<FPutInContainer>());
		case EInventoryActionType::GetAndWield:
			return ReadWield(Reader, OutAction.Payload.emplace<FWieldItem>());
		case EInventoryActionType::Drop:
		case EInventoryActionType::Use:
		case EInventoryActionType::StopViewingContents:
		case EInventoryActionType::OpenTrade:
			return Reader.ReadU32(OutAction.Payload.emplace<uint32_t>());
		case EInventoryActionType::UseWithTarget:
		{
			FUseWithTarget& Use = OutAction.Payload.emplace<FUseWithTarget>();
			return Reader.ReadU32(Use.ToolId) && Reader.ReadU32(Use.TargetId);
		}
		case EInventoryActionType::MergeStacks:
		{
			FStackMerge& Merge = OutAction.Payload.emplace<FStackMerge>();
			return Reader.ReadU32(Merge.SourceId) && Reader.ReadU32(Merge.DestinationId) &&
				ReadSignedWord(Reader, Merge.Amount);
		}
		case EInventoryActionType::SplitToContainer:
		{
			FSplitToContainer& Split = OutAction.Payload.emplace<FSplitToContainer>();
			return ReadPlacement(Reader, Split.Placement) && ReadSignedWord(Reader, Split.Amount);
		}
		case EInventoryActionType::SplitToGround:
		{
			FSplitToGround& Split = OutAction.Payload.emplace<FSplitToGround>();
			return Reader.ReadU32(Split.SourceId) && ReadSignedWord(Reader, Split.Amount);
		}
		case EInventoryActionType::Buy:
		case EInventoryActionType::Sell:
		{
			FVendorOrder& Order = OutAction.Payload.emplace<FVendorOrder>();
			return Reader.ReadU32(Order.VendorId) && ReadCountedList(Reader, 8u, ReadItemProfile, Order.Items) &&
				(OutAction.Type == EInventoryActionType::Sell || Reader.ReadU32(Order.CurrencyDataId.emplace()));
		}
		case EInventoryActionType::Give:
		{
			FGiveItem& Give = OutAction.Payload.emplace<FGiveItem>();
			return Reader.ReadU32(Give.RecipientId) && Reader.ReadU32(Give.ItemId) && Reader.ReadU32(Give.Amount);
		}
		case EInventoryActionType::SplitToWield:
		{
			FSplitToWield& Split = OutAction.Payload.emplace<FSplitToWield>();
			return ReadWield(Reader, Split.Wield) && ReadSignedWord(Reader, Split.Amount);
		}
		case EInventoryActionType::CloseTrade:
		case EInventoryActionType::DeclineTrade:
		case EInventoryActionType::ResetTrade:
			return true;
		case EInventoryActionType::AddToTrade:
		{
			FTradeAddAction& Add = OutAction.Payload.emplace<FTradeAddAction>();
			return Reader.ReadU32(Add.ItemId) && Reader.ReadU32(Add.Slot);
		}
		case EInventoryActionType::AcceptTrade:
			return ReadTradeSnapshot(Reader, OutAction.Payload.emplace<FTradeSnapshot>());
		case EInventoryActionType::CreateTinkeringTool:
		{
			FCreateTinkeringTool& Tool = OutAction.Payload.emplace<FCreateTinkeringTool>();
			return Reader.ReadU32(Tool.ToolId) && ReadCountedList(Reader, 4u, ReadObjectId, Tool.Items);
		}
		default:
			return false;
		}
	}
}

namespace AcCore
{
	bool DecodeInventoryEvent(const uint8_t* Message, size_t Size, FInventoryEvent& OutEvent)
	{
		OutEvent = {};
		FInventoryEvent Event{};
		FByteReader Reader(Message, Size);
		uint32_t Opcode = 0;
		if (!Reader.ReadU32(Opcode))
		{
			return false;
		}

		const bool bOrdered = Opcode == GameEventMessageType;
		if (bOrdered && !DecodeGameEventEnvelope(Message, Size, Event.Envelope))
		{
			return false;
		}
		Event.Type = static_cast<EInventoryEventType>(bOrdered ? Event.Envelope.EventType : Opcode);
		if (!bOrdered && Event.Type != EInventoryEventType::Remove && Event.Type != EInventoryEventType::SetStackSize)
		{
			return false;
		}
		const size_t PayloadOffset = bOrdered ? 16u : 4u;
		FByteReader Payload(Message + PayloadOffset, Size - PayloadOffset);
		if (!InventoryWire::ReadEvent(Payload, Event))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}

	bool DecodeInventoryAction(const uint8_t* Message, size_t Size, FInventoryAction& OutAction)
	{
		OutAction = {};
		FInventoryAction Action{};
		if (!DecodeGameActionEnvelope(Message, Size, Action.Envelope))
		{
			return false;
		}

		constexpr size_t PayloadOffset = 12u;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		Action.Type = static_cast<EInventoryActionType>(Action.Envelope.ActionType);
		if (!InventoryWire::ReadAction(Reader, Action))
		{
			return false;
		}
		OutAction = std::move(Action);
		return true;
	}

	static void AppendInventoryWords(std::vector<uint8_t>& Out, std::initializer_list<uint32_t> Words)
	{
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Out.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
	}

	static bool WriteVendorOrder(std::vector<uint8_t>& Bytes, EInventoryActionType Type, const FVendorOrder& Order)
	{
		const bool bBuy = Type == EInventoryActionType::Buy;
		if (!Order.VendorId || Order.Items.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max()) ||
			bBuy != Order.CurrencyDataId.has_value())
		{
			return false;
		}
		AppendInventoryWords(Bytes, {Order.VendorId, static_cast<uint32_t>(Order.Items.size())});
		for (const FItemProfile& Item : Order.Items)
		{
			if (!Item.ItemId || Item.Amount <= 0 || Item.Amount > MaxVendorOrderAmount || Item.WireDescriptionTag ||
				Item.Description || !Item.WireLegacyDescription.empty())
			{
				return false;
			}
			AppendInventoryWords(Bytes, {static_cast<uint32_t>(Item.Amount), Item.ItemId});
		}
		if (bBuy)
		{
			AppendInventoryWords(Bytes, {*Order.CurrencyDataId});
		}
		return true;
	}

	static bool WriteTradeContents(std::vector<uint8_t>& Bytes, const std::vector<FContentProfile>& Items)
	{
		if (Items.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max()))
		{
			return false;
		}
		AppendInventoryWords(Bytes, {static_cast<uint32_t>(Items.size())});
		for (const FContentProfile& Item : Items)
		{
			if (!Item.ObjectId)
			{
				return false;
			}
			AppendInventoryWords(Bytes, {Item.ObjectId, Item.ContainerProperties});
		}
		return true;
	}

	static bool WriteAcceptedTrade(std::vector<uint8_t>& Bytes, const FTradeSnapshot& Trade)
	{
		if (!std::isfinite(Trade.Stamp))
		{
			return false;
		}
		uint64_t Stamp = 0;
		std::memcpy(&Stamp, &Trade.Stamp, sizeof(Stamp));
		AppendInventoryWords(Bytes, {Trade.PartnerId, static_cast<uint32_t>(Stamp), static_cast<uint32_t>(Stamp >> 32),
			Trade.Status, static_cast<uint32_t>(Trade.WireInitiator), static_cast<uint32_t>(Trade.WireAccepted),
			static_cast<uint32_t>(Trade.WirePartnerAccepted)});
		return WriteTradeContents(Bytes, Trade.SelfItems) && WriteTradeContents(Bytes, Trade.PartnerItems);
	}

	std::vector<uint8_t> EncodeInventoryAction(uint32_t Sequence, EInventoryActionType Type,
		const FInventoryActionPayload& Payload)
	{
		std::vector<uint8_t> Bytes;
		AppendInventoryWords(Bytes, {GameActionMessageType, Sequence, static_cast<uint32_t>(Type)});
		switch (Type)
		{
		case EInventoryActionType::Drop:
		case EInventoryActionType::Use:
		case EInventoryActionType::StopViewingContents:
	case EInventoryActionType::OpenTrade:
			if (const uint32_t* Id = std::get_if<uint32_t>(&Payload))
			{
				AppendInventoryWords(Bytes, {*Id});
				return Bytes;
			}
			break;
		case EInventoryActionType::PutInContainer:
			if (const FPutInContainer* Item = std::get_if<FPutInContainer>(&Payload))
			{
				AppendInventoryWords(Bytes, {Item->ItemId, Item->ContainerId, static_cast<uint32_t>(Item->Slot)});
				return Bytes;
			}
			break;
		case EInventoryActionType::GetAndWield:
			if (const FWieldItem* Item = std::get_if<FWieldItem>(&Payload))
			{
				AppendInventoryWords(Bytes, {Item->ItemId, Item->LocationMask});
				return Bytes;
			}
			break;
		case EInventoryActionType::UseWithTarget:
			if (const FUseWithTarget* Use = std::get_if<FUseWithTarget>(&Payload))
			{
				AppendInventoryWords(Bytes, {Use->ToolId, Use->TargetId});
				return Bytes;
			}
			break;
		case EInventoryActionType::CreateTinkeringTool:
			if (const FCreateTinkeringTool* Salvage = std::get_if<FCreateTinkeringTool>(&Payload);
				Salvage && Salvage->ToolId && !Salvage->Items.empty() &&
				Salvage->Items.size() <= static_cast<size_t>(std::numeric_limits<int32_t>::max()))
			{
				AppendInventoryWords(Bytes, {Salvage->ToolId, static_cast<uint32_t>(Salvage->Items.size())});
				for (const uint32_t Id : Salvage->Items)
				{
					if (!Id)
					{
						return {};
					}
					AppendInventoryWords(Bytes, {Id});
				}
				return Bytes;
			}
			break;
		case EInventoryActionType::MergeStacks:
			if (const FStackMerge* Merge = std::get_if<FStackMerge>(&Payload))
			{
				AppendInventoryWords(Bytes, {Merge->SourceId, Merge->DestinationId, static_cast<uint32_t>(Merge->Amount)});
				return Bytes;
			}
			break;
		case EInventoryActionType::SplitToContainer:
			if (const FSplitToContainer* Split = std::get_if<FSplitToContainer>(&Payload))
			{
				AppendInventoryWords(Bytes, {Split->Placement.ItemId, Split->Placement.ContainerId,
					static_cast<uint32_t>(Split->Placement.Slot), static_cast<uint32_t>(Split->Amount)});
				return Bytes;
			}
			break;
		case EInventoryActionType::SplitToGround:
			if (const FSplitToGround* Split = std::get_if<FSplitToGround>(&Payload))
			{
				AppendInventoryWords(Bytes, {Split->SourceId, static_cast<uint32_t>(Split->Amount)});
				return Bytes;
			}
			break;
		case EInventoryActionType::SplitToWield:
			if (const FSplitToWield* Split = std::get_if<FSplitToWield>(&Payload))
			{
				AppendInventoryWords(Bytes, {Split->Wield.ItemId, Split->Wield.LocationMask,
					static_cast<uint32_t>(Split->Amount)});
				return Bytes;
			}
			break;
		case EInventoryActionType::Give:
			if (const FGiveItem* Give = std::get_if<FGiveItem>(&Payload))
			{
				AppendInventoryWords(Bytes, {Give->RecipientId, Give->ItemId, Give->Amount});
				return Bytes;
			}
			break;
	case EInventoryActionType::Buy:
	case EInventoryActionType::Sell:
		if (const FVendorOrder* Order = std::get_if<FVendorOrder>(&Payload); Order && WriteVendorOrder(Bytes, Type, *Order))
		{
			return Bytes;
		}
		break;
	case EInventoryActionType::AddToTrade:
		if (const FTradeAddAction* Add = std::get_if<FTradeAddAction>(&Payload); Add && Add->ItemId)
		{
			AppendInventoryWords(Bytes, {Add->ItemId, Add->Slot});
			return Bytes;
		}
		break;
	case EInventoryActionType::AcceptTrade:
		if (const FTradeSnapshot* Trade = std::get_if<FTradeSnapshot>(&Payload); Trade && WriteAcceptedTrade(Bytes, *Trade))
		{
			return Bytes;
		}
		break;
	case EInventoryActionType::CloseTrade:
	case EInventoryActionType::DeclineTrade:
	case EInventoryActionType::ResetTrade:
		if (std::holds_alternative<std::monostate>(Payload))
		{
			return Bytes;
		}
		break;
		default:
			break;
		}
		return {};
	}
}
