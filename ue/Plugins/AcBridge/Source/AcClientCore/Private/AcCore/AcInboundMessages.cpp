#include "AcCore/AcInboundMessages.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcTurbineChat.h"
#include "AcCore/AcRoutineCallbacks.h"

#include <type_traits>
#include <utility>

namespace AcCore
{
	template<typename MessageType>
	static bool Decode(bool (*Decoder)(const uint8_t*, size_t, MessageType&),
		const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage)
	{
		MessageType Value{};
		if (!Decoder(Bytes, Size, Value))
		{
			return false;
		}
		if constexpr (std::is_constructible_v<FInboundPayload, MessageType>)
		{
			if constexpr (std::is_same_v<MessageType, FQualityDelta>)
			{
				OutMessage.ObjectId = Value.ObjectId.value_or(OutMessage.ObjectId);
			}
			OutMessage.Payload = std::move(Value);
		}
		return true;
	}

	template<auto Decoder>
	static bool DecodeMessage(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage)
	{
		return Decode(Decoder, Bytes, Size, OutMessage);
	}

	template<bool (*Decoder)(const uint8_t*, size_t)>
	static bool DecodeEmpty(const uint8_t* Bytes, size_t Size, FInboundMessage&)
	{
		return Decoder(Bytes, Size);
	}

	struct FMessageDecoder
	{
		const char* Name = nullptr;
		bool (*Decode)(const uint8_t*, size_t, FInboundMessage&) = nullptr;
	};

	static FMessageDecoder FindEvent(uint32_t Type)
	{
		switch (Type)
		{
		case PlayerDescriptionEventType:
			return {"PlayerDescription", DecodeMessage<DecodePlayerDescription>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicInteger):
			return {"UpdateInt", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicLongInteger):
			return {"UpdateInt64", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicBoolean):
			return {"UpdateBool", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicString):
			return {"UpdateString", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateInstanceId):
			return {"PrivateUpdateInstanceID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicInstanceId):
			return {"UpdateInstanceID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivatePosition):
			return {"PrivateUpdatePosition", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateFloat):
			return {"PrivateUpdateFloat", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicFloat):
			return {"UpdateFloat", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateString):
			return {"PrivateUpdateString", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateDataId):
			return {"PrivateUpdateDataID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicDataId):
			return {"UpdateDataID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicPosition):
			return {"UpdatePosition", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveInteger):
			return {"PrivateRemoveInt", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveInteger):
			return {"RemoveInt", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveBoolean):
			return {"PrivateRemoveBool", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveBoolean):
			return {"RemoveBool", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveFloat):
			return {"PrivateRemoveFloat", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveFloat):
			return {"RemoveFloat", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveString):
			return {"PrivateRemoveString", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveString):
			return {"RemoveString", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveDataId):
			return {"PrivateRemoveDataID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveDataId):
			return {"RemoveDataID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveInstanceId):
			return {"PrivateRemoveInstanceID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveInstanceId):
			return {"RemoveInstanceID", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemovePosition):
			return {"PrivateRemovePosition", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemovePosition):
			return {"RemovePosition", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PrivateRemoveLongInteger):
			return {"PrivateRemoveInt64", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EQualityDeltaType::PublicRemoveLongInteger):
			return {"RemoveInt64", DecodeMessage<DecodeQualityDelta>};
		case static_cast<uint32_t>(EPrivateQualityType::Integer):
		case static_cast<uint32_t>(EPrivateQualityType::LongInteger):
		case static_cast<uint32_t>(EPrivateQualityType::Boolean):
		case static_cast<uint32_t>(EPrivateQualityType::Skill):
		case static_cast<uint32_t>(EPrivateQualityType::SkillRanks):
		case static_cast<uint32_t>(EPrivateQualityType::SkillClass):
		case static_cast<uint32_t>(EPrivateQualityType::Attribute):
		case static_cast<uint32_t>(EPrivateQualityType::AttributeRanks):
		case static_cast<uint32_t>(EPrivateQualityType::Vital):
		case static_cast<uint32_t>(EPrivateQualityType::VitalLevel):
			return {"Private quality update", DecodeMessage<DecodePrivateQualityUpdate>};
		case FriendsUpdateEventType:
			return {"FriendsUpdate", DecodeMessage<DecodeFriendsUpdate>};
		case AllegianceUpdateEventType:
			return {"AllegianceUpdate", DecodeMessage<DecodeSocialEvent>};
		case AllegianceUpdateAbortedEventType:
			return {"AllegianceUpdateAborted", DecodeMessage<DecodeSocialEvent>};
		case AllegianceInfoResponseEventType:
			return {"AllegianceInfoResponse", DecodeMessage<DecodeSocialEvent>};
		case AllegianceLoginNotificationEventType:
			return {"AllegianceLoginNotification", DecodeMessage<DecodeSocialEvent>};
		case FellowshipFullUpdateEventType:
			return {"FellowshipFullUpdate", DecodeMessage<DecodeSocialEvent>};
		case FellowshipDisbandEventType:
			return {"FellowshipDisband", DecodeMessage<DecodeSocialEvent>};
		case FellowshipUpdateFellowEventType:
			return {"FellowshipUpdateFellow", DecodeMessage<DecodeSocialEvent>};
		case FellowshipQuitEventType:
			return {"FellowshipQuit", DecodeMessage<DecodeSocialEvent>};
		case FellowshipDismissEventType:
			return {"FellowshipDismiss", DecodeMessage<DecodeSocialEvent>};
		case FellowshipFellowUpdateDoneEventType:
			return {"FellowshipFellowUpdateDone", DecodeMessage<DecodeSocialEvent>};
		case FellowshipFellowStatsDoneEventType:
			return {"FellowshipFellowStatsDone", DecodeMessage<DecodeSocialEvent>};
		case CharacterTitleTableEventType:
			return {"CharacterTitleTable", DecodeMessage<DecodeCharacterTitleTable>};
		case AddOrSetCharacterTitleEventType:
			return {"AddOrSetCharacterTitle", DecodeMessage<DecodeAddOrSetCharacterTitle>};
		case ContractTrackerTableEventType:
			return {"ContractTrackerTable", DecodeMessage<DecodeContractTrackerTable>};
		case ContractTrackerUpdateEventType:
			return {"ContractTrackerUpdate", DecodeMessage<DecodeContractTrackerUpdate>};
		case ConfirmationRequestEventType:
			return {"ConfirmationRequest", DecodeMessage<DecodeConfirmationEvent>};
		case ConfirmationDoneEventType:
			return {"ConfirmationDone", DecodeMessage<DecodeConfirmationEvent>};
		case static_cast<uint32_t>(EBookEventType::Contents):
			return {"BookContents", DecodeMessage<DecodeBookEvent>};
		case static_cast<uint32_t>(EBookEventType::AddPageResponse):
			return {"BookAddPageResponse", DecodeMessage<DecodeBookEvent>};
		case static_cast<uint32_t>(EBookEventType::DeletePageResponse):
			return {"BookDeletePageResponse", DecodeMessage<DecodeBookEvent>};
		case static_cast<uint32_t>(EBookEventType::PageDataResponse):
			return {"BookPageDataResponse", DecodeMessage<DecodeBookEvent>};
		case static_cast<uint32_t>(EChessEventType::JoinResponse):
			return {"ChessJoinResponse", DecodeMessage<DecodeChessEvent>};
		case static_cast<uint32_t>(EChessEventType::Start):
			return {"ChessStart", DecodeMessage<DecodeChessEvent>};
		case static_cast<uint32_t>(EChessEventType::MoveResponse):
			return {"ChessMoveResponse", DecodeMessage<DecodeChessEvent>};
		case static_cast<uint32_t>(EChessEventType::OpponentTurn):
			return {"ChessOpponentTurn", DecodeMessage<DecodeChessEvent>};
		case static_cast<uint32_t>(EChessEventType::OpponentStalemate):
			return {"ChessOpponentStalemate", DecodeMessage<DecodeChessEvent>};
		case static_cast<uint32_t>(EChessEventType::GameOver):
			return {"ChessGameOver", DecodeMessage<DecodeChessEvent>};
		case GameEvent01C8Type:
			return {"GameEvent 0x01C8", DecodeMessage<DecodeGameEvent01C8>};
		case AppraiseDoneEventType:
			return {"AppraiseDone", DecodeEmpty<DecodeAppraiseDone>};
		case ReturnPingEventType:
			return {"ReturnPing", DecodeEmpty<DecodeReturnPing>};
		case AppraisalResponseEventType:
			return {"AppraisalResponse", DecodeMessage<DecodeAppraisalResponse>};
		case ItemManaResponseEventType:
			return {"ItemManaResponse", DecodeMessage<DecodeItemManaResponse>};
		case static_cast<uint32_t>(EMagicCombatEventType::QueryHealthResponse):
			return {"QueryHealthResponse", DecodeMessage<DecodeMagicCombatEvent>};
		case static_cast<uint32_t>(ECommunicationEventType::ChannelIndex):
			return {"ChannelIndex", DecodeMessage<DecodeCommunicationEvent>};
		case static_cast<uint32_t>(ECommunicationEventType::ChatRoomTracker):
			return {"ChatRoomTracker", DecodeMessage<DecodeCommunicationEvent>};
		default:
			break;
		}
		switch (static_cast<ECommunicationEventType>(Type))
		{
		case ECommunicationEventType::PopUpString:
		case ECommunicationEventType::ChannelBroadcast:
		case ECommunicationEventType::ChannelList:
		case ECommunicationEventType::HearEmote:
		case ECommunicationEventType::HearSoulEmote:
		case ECommunicationEventType::SetSquelchDatabase:
		case ECommunicationEventType::WeenieError:
		case ECommunicationEventType::WeenieErrorWithString:
		case ECommunicationEventType::HearSpeech:
		case ECommunicationEventType::HearRangedSpeech:
		case ECommunicationEventType::HearDirectSpeech:
		case ECommunicationEventType::TransientString:
		case ECommunicationEventType::TransientStringAlias:
		case ECommunicationEventType::PopUpStringAlias:
		case ECommunicationEventType::QueryAgeResponse:
		case ECommunicationEventType::PortalStormBrewing:
		case ECommunicationEventType::PortalStormImminent:
		case ECommunicationEventType::PortalStorm:
		case ECommunicationEventType::PortalStormSubsided:
			return {"Communication event", DecodeMessage<DecodeCommunicationEvent>};
		default:
			break;
		}
		switch (static_cast<EHousingEventType>(Type))
		{
		case EHousingEventType::HouseProfile:
			return {"HouseProfile", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::HouseData:
			return {"HouseData", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::HouseStatus:
			return {"HouseStatus", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::UpdateRentTime:
			return {"UpdateRentTime", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::UpdateRentPayment:
			return {"UpdateRentPayment", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::UpdateRestrictions:
			return {"UpdateRestrictions", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::UpdateHouseAccessRestrictions:
			return {"UpdateHouseAccessRestrictions", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::HouseTransaction:
			return {"HouseTransaction", DecodeMessage<DecodeHousingEvent>};
		case EHousingEventType::AvailableHouses:
			return {"AvailableHouses", DecodeMessage<DecodeHousingEvent>};
		default:
			break;
		}
		switch (static_cast<EInventoryEventType>(Type))
		{
		case EInventoryEventType::PutInContainer:
		case EInventoryEventType::Wield:
		case EInventoryEventType::Remove:
		case EInventoryEventType::CloseContainer:
		case EInventoryEventType::VendorInfo:
		case EInventoryEventType::InventoryFailure:
		case EInventoryEventType::ViewContents:
		case EInventoryEventType::SetStackSize:
		case EInventoryEventType::Drop:
		case EInventoryEventType::UseDone:
		case EInventoryEventType::RegisterTrade:
		case EInventoryEventType::OpenTrade:
		case EInventoryEventType::CloseTrade:
		case EInventoryEventType::AddToTrade:
		case EInventoryEventType::RemoveFromTrade:
		case EInventoryEventType::AcceptTrade:
		case EInventoryEventType::DeclineTrade:
		case EInventoryEventType::ResetTrade:
		case EInventoryEventType::TradeFailure:
		case EInventoryEventType::ClearTradeAcceptance:
		case EInventoryEventType::SalvageResult:
			return {"Inventory event", DecodeMessage<DecodeInventoryEvent>};
		default:
			break;
		}
		switch (static_cast<EMagicCombatEventType>(Type))
		{
		case EMagicCombatEventType::PlayerDeath:
		case EMagicCombatEventType::AttackDone:
		case EMagicCombatEventType::RemoveSpell:
		case EMagicCombatEventType::VictimNotification:
		case EMagicCombatEventType::KillerNotification:
		case EMagicCombatEventType::AttackerNotification:
		case EMagicCombatEventType::DefenderNotification:
		case EMagicCombatEventType::EvasionAttackerNotification:
		case EMagicCombatEventType::EvasionDefenderNotification:
		case EMagicCombatEventType::CommenceAttack:
		case EMagicCombatEventType::UpdateSpell:
		case EMagicCombatEventType::UpdateEnchantment:
		case EMagicCombatEventType::RemoveEnchantment:
		case EMagicCombatEventType::UpdateMultipleEnchantments:
		case EMagicCombatEventType::RemoveMultipleEnchantments:
		case EMagicCombatEventType::PurgeEnchantments:
		case EMagicCombatEventType::DispelEnchantment:
		case EMagicCombatEventType::DispelMultipleEnchantments:
		case EMagicCombatEventType::PurgeBadEnchantments:
			return {"Magic or combat event", DecodeMessage<DecodeMagicCombatEvent>};
		default:
			return {};
		}
	}

	static constexpr uint32_t AdminEnvironsMessageType = 0xEA60u;

	static bool DecodeAdminEnvirons(const uint8_t* Bytes, size_t Size, FAdminEnvirons& Out)
	{
		FByteReader Reader(Bytes, Size);
		uint32_t Opcode = 0;
		return Reader.ReadU32(Opcode) && Opcode == AdminEnvironsMessageType &&
			Reader.ReadU32(Out.Mode) && Reader.GetRemaining() == 0;
	}

	static FMessageDecoder FindMessage(uint32_t Type)
	{
		switch (Type)
		{
		case static_cast<uint32_t>(EAccountNoticeType::AccountBooted):
		case static_cast<uint32_t>(EAccountNoticeType::AccountBanned):
		case static_cast<uint32_t>(EAccountNoticeType::AwaitingSubscriptionExpiration):
			return {"Account notice", DecodeMessage<DecodeAccountNotice>};
		case CharacterListMessageType: return {"CharacterList", DecodeMessage<DecodeCharacterList>};
		case CharacterErrorMessageType: return {"CharacterError", DecodeMessage<DecodeCharacterError>};
		case CharacterCreateResponseMessageType: return {"CharacterCreateResponse", DecodeMessage<DecodeCharacterCreateResponse>};
		case CharacterLogoffMessageType: return {"CharacterLogoffResponse", DecodeEmpty<DecodeCharacterLogoffResponse>};
		case CharacterDeleteResponseMessageType: return {"CharacterDeleteResponse", DecodeEmpty<DecodeCharacterDeleteResponse>};
		case EnterGameServerReadyMessageType: return {"EnterGameServerReady", DecodeEmpty<DecodeEnterGameServerReady>};
		case WorldInfoMessageType: return {"WorldInfo", DecodeMessage<DecodeWorldInfo>};
		case AdminEnvironsMessageType: return {"AdminEnvirons", DecodeMessage<DecodeAdminEnvirons>};
		case TextboxStringMessageType: return {"TextboxString", DecodeMessage<DecodeTextboxString>};
		case static_cast<uint32_t>(EInventoryEventType::Remove):
			return {"RemoveItem", DecodeMessage<DecodeInventoryEvent>};
		case static_cast<uint32_t>(EInventoryEventType::SetStackSize):
			return {"SetStackSize", DecodeMessage<DecodeInventoryEvent>};
		case LegacyLoginStringMessageType: return {"LegacyLoginString", DecodeMessage<DecodeLegacyLoginString>};
		case DddInterrogationMessageType: return {"DDD Interrogation", DecodeMessage<DecodeDddInterrogation>};
		case DddBeginMessageType: return {"DDD Begin", DecodeMessage<DecodeDddBegin>};
		case DddEndMessageType: return {"DDD End", DecodeEmpty<DecodeDddEnd>};
		case DddStatusMessageType: return {"DDD Status", DecodeEmpty<DecodeDddStatus>};
		case DddErrorMessageType: return {"DDD Error", DecodeMessage<DecodeDddError>};
		case CreateObjectMessageType: return {"CreateObject", DecodeMessage<DecodeCreateObject>};
		case CreatePlayerMessageType: return {"CreatePlayer", DecodeMessage<DecodeCreatePlayer>};
		case TurbineChatMessageType: return {"TurbineChat", DecodeMessage<DecodeTurbineChatBlob>};
		case UpdateObjectMessageType: return {"UpdateObject", DecodeMessage<DecodeUpdateObject>};
		case ObjectDescriptionUpdateMessageType:
			return {"ObjectDescriptionUpdate", DecodeMessage<DecodeObjectDescriptionUpdate>};
		case DeleteObjectMessageType: return {"DeleteObject", DecodeMessage<DecodeDeleteObject>};
		case UpdatePositionMessageType: return {"UpdatePosition", DecodeMessage<DecodeUpdatePosition>};
		case ParentEventMessageType: return {"ParentEvent", DecodeMessage<DecodeParentEvent>};
		case PickupEventMessageType: return {"PickupEvent", DecodeMessage<DecodePickupEvent>};
		case SetStateMessageType: return {"SetState", DecodeMessage<DecodeSetState>};
		case VectorUpdateMessageType: return {"VectorUpdate", DecodeMessage<DecodeVectorUpdate>};
		case SoundEventMessageType: return {"SoundEvent", DecodeMessage<DecodeSoundEvent>};
		case PlayerTeleportMessageType: return {"PlayerTeleport", DecodeMessage<DecodePlayerTeleport>};
		case PlayScriptIdMessageType: return {"PlayScriptId", DecodeMessage<DecodePlayScriptId>};
		case PlayScriptTypeMessageType: return {"PlayScriptType", DecodeMessage<DecodePlayScriptType>};
		case UpdateMotionMessageType: return {"UpdateMotion", DecodeMessage<DecodeUpdateMotion>};
		case UpdatePositionAndMovementMessageType:
			return {"UpdatePositionAndMovement", DecodeMessage<DecodeUpdatePositionAndMovement>};
		default:
			return FindEvent(Type); // Retail also dispatches bare events.
		}
	}

	static bool HasObjectPrefix(uint32_t Opcode)
	{
		switch (Opcode)
		{
		case CreatePlayerMessageType:
		case CreateObjectMessageType:
		case UpdateObjectMessageType:
		case ObjectDescriptionUpdateMessageType:
		case DeleteObjectMessageType:
		case UpdatePositionMessageType:
		case UpdateMotionMessageType:
		case UpdatePositionAndMovementMessageType:
		case ParentEventMessageType:
		case PickupEventMessageType:
		case SetStateMessageType:
		case VectorUpdateMessageType:
		case SoundEventMessageType:
		case PlayScriptIdMessageType:
		case PlayScriptTypeMessageType:
			return true;
		default:
			return false;
		}
	}

	EInboundDecode DecodeInboundMessage(const uint8_t* Bytes, size_t Size, FInboundMessage& OutMessage)
	{
		OutMessage = {};
		if (!ReadMessageType(Bytes, Size, OutMessage.Type.Opcode))
		{
			return EInboundDecode::Malformed;
		}
		FMessageDecoder Decoder{};
		const uint32_t Opcode = OutMessage.Type.Opcode;
		if (Opcode == GameEventMessageType)
		{
			FGameEventEnvelope Envelope{};
			if (!DecodeGameEventEnvelope(Bytes, Size, Envelope))
			{
				OutMessage.Name = "GameEvent envelope";
				return EInboundDecode::Malformed;
			}
			OutMessage.Type.Event = Envelope.EventType;
			OutMessage.ObjectId = Envelope.ObjectId;
			Decoder = FindEvent(Envelope.EventType);
		}
		else
		{
			Decoder = FindMessage(Opcode);
			if (HasObjectPrefix(Opcode))
			{
				FByteReader Reader(Bytes + 4, Size - 4);
				Reader.ReadU32(OutMessage.ObjectId);
			}
		}
		OutMessage.Name = Decoder.Name;
		if (!Decoder.Decode)
		{
			return EInboundDecode::Unknown;
		}
		return Decoder.Decode(Bytes, Size, OutMessage) ? EInboundDecode::Decoded : EInboundDecode::Malformed;
	}
}
