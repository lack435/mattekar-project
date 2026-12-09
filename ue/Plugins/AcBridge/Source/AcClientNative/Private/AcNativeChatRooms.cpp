#include "AcNativeChatRooms.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcTurbineChat.h"
#include "Containers/StringConv.h"

static constexpr uint32 EnteredChatRoomNotice = 0x051B;
static constexpr uint32 LeftChatRoomNotice = 0x051C;

namespace
{
	struct FAcNativeRoomDefinition
	{
		EAcNativeChatRoom Room;
		uint32_t AcCore::FChatRoomTracker::*Id;
		int32 ListenOption;
		uint32 TextType;
		const TCHAR* Name;
	};
}

// Room IDs come from the tracker. The text types are retail's chat log categories.
static constexpr FAcNativeRoomDefinition NativeRoomDefinitions[] = {
	{EAcNativeChatRoom::Allegiance, &AcCore::FChatRoomTracker::AllegianceRoomId, 0x1B, 0x12, TEXT("Allegiance")},
	{EAcNativeChatRoom::General, &AcCore::FChatRoomTracker::GeneralRoomId, 0x23, 0x1B, TEXT("General")},
	{EAcNativeChatRoom::Trade, &AcCore::FChatRoomTracker::TradeRoomId, 0x24, 0x1C, TEXT("Trade")},
	{EAcNativeChatRoom::LookingForGroup, &AcCore::FChatRoomTracker::LookingForGroupRoomId, 0x25, 0x1D, TEXT("LFG")},
	{EAcNativeChatRoom::Roleplay, &AcCore::FChatRoomTracker::RoleplayRoomId, 0x26, 0x1E, TEXT("Roleplay")},
	{EAcNativeChatRoom::Society, &AcCore::FChatRoomTracker::SocietyRoomId, 0x2E, 0x20, TEXT("Society")},
	{EAcNativeChatRoom::Olthoi, &AcCore::FChatRoomTracker::OlthoiRoomId, INDEX_NONE, 0x08, TEXT("Olthoi")},
};

static const FAcNativeRoomDefinition* FindNativeRoomDefinition(EAcNativeChatRoom Room)
{
	for (const FAcNativeRoomDefinition& Definition : NativeRoomDefinitions)
	{
		if (Definition.Room == Room)
		{
			return &Definition;
		}
	}
	return nullptr;
}

int32 AcNativeRoomListenOption(EAcNativeChatRoom Room)
{
	const FAcNativeRoomDefinition* Definition = FindNativeRoomDefinition(Room);
	return Definition ? Definition->ListenOption : INDEX_NONE;
}

uint32 AcNativeRoomId(const AcCore::FChatRoomTracker& Tracker, EAcNativeChatRoom Room)
{
	const FAcNativeRoomDefinition* Definition = FindNativeRoomDefinition(Room);
	return Definition ? Tracker.*Definition->Id : 0;
}

uint32 AcResolveNativeRoom(const AcCore::FChatRoomTracker& Tracker, EAcNativeChatRoom Room,
	uint64 OptionBits, bool bOlthoi)
{
	const FAcNativeRoomDefinition* Definition = FindNativeRoomDefinition(Room);
	if (!Definition)
	{
		return 0;
	}
	const bool bEligible = Definition->ListenOption == INDEX_NONE
		? bOlthoi : (OptionBits & (uint64{1} << Definition->ListenOption)) != 0;
	return bEligible ? Tracker.*Definition->Id : 0;
}

bool AcObserveNativeRoomMembership(const AcCore::FInboundMessage& Message, uint32 CharacterId,
	AcCore::FChatRoomTracker& InOutTracker, AcCore::FPlayerStateActions* PlayerState)
{
	if (!CharacterId)
	{
		return false;
	}
	const AcCore::FCommunicationEvent* Event = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
	if (!Event || (Event->Envelope && Event->Envelope->ObjectId != CharacterId))
	{
		return false;
	}
	if (const AcCore::FChatRoomTracker* Tracker = std::get_if<AcCore::FChatRoomTracker>(&Event->Payload))
	{
		InOutTracker = *Tracker;
		return false;
	}
	if (PlayerState && Event->Type == AcCore::ECommunicationEventType::WeenieErrorWithString)
	{
		const AcCore::FCommunicationError& Notice = std::get<AcCore::FCommunicationError>(Event->Payload);
		if (Notice.ErrorCode == EnteredChatRoomNotice || Notice.ErrorCode == LeftChatRoomNotice)
		{
			const FUTF8ToTCHAR Channel(Notice.Text.data(), static_cast<int32>(Notice.Text.size()));
			const int32 OptionId = AcNativeRoomListenOption(AcFindNativeRoomByName(
				FStringView(Channel.Get(), Channel.Length())));
			if (OptionId != INDEX_NONE && PlayerState->ObservePlayerOption(static_cast<uint32>(OptionId),
				Notice.ErrorCode == EnteredChatRoomNotice))
			{
				return true;
			}
		}
	}
	return false;
}

static FString FromRoomText(const std::u16string& Text)
{
	const FUTF16ToTCHAR Converted(reinterpret_cast<const UTF16CHAR*>(Text.data()), static_cast<int32>(Text.size()));
	return FString(Converted.Length(), Converted.Get());
}

bool AcDecodeNativeRoomChat(const AcCore::FChatRoomTracker& Tracker, const uint8* Data, size_t Size,
	FAcNativeGameplayText& OutLine)
{
	OutLine = {};
	AcCore::FTurbineChatRoomBroadcast Broadcast;
	if (!AcCore::DecodeTurbineChatRoomBroadcast(Data, Size, Broadcast) || !Broadcast.RoomId ||
		Broadcast.Text.empty() || Broadcast.SenderName.empty())
	{
		return false;
	}
	AcCore::FByteReader Metadata(Broadcast.SenderMetadata.data(), Broadcast.SenderMetadata.size());
	uint32 SenderId = 0;
	int32 Result = 0;
	uint32 WireType = 0;
	if (!Metadata.ReadU32(SenderId) || !Metadata.ReadI32(Result) || Result < 0 || !Metadata.ReadU32(WireType))
	{
		return false;
	}
	// ACE can report a society faction as its own chat type or as Society.
	const EAcNativeChatRoom Room = WireType >= 7 && WireType <= 9
		? EAcNativeChatRoom::Society : static_cast<EAcNativeChatRoom>(WireType);
	const FAcNativeRoomDefinition* Definition = FindNativeRoomDefinition(Room);
	if (!Definition || WireType > 10 || Broadcast.RoomId != Tracker.*Definition->Id)
	{
		return false;
	}
	OutLine.SpeakerName = FromRoomText(Broadcast.SenderName);
	OutLine.SpeakerId = SenderId;
	OutLine.ChatType = Definition->TextType;
	const FString Prefix = FString::Printf(TEXT("[%s] "), Definition->Name);
	OutLine.SpeakerStart = Prefix.Len();
	OutLine.Text = Prefix + FString::Printf(TEXT("%s says, \"%s\""), *OutLine.SpeakerName, *FromRoomText(Broadcast.Text));
	return true;
}
