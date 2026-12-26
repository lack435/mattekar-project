#pragma once

#include "AcCore/AcCommunicationEvents.h"
#include "AcNativeSessionTypes.h"

namespace AcCore
{
	struct FInboundMessage;
	class FPlayerStateActions;
}

struct FAcNativeRoomOption
{
	EAcNativeChatRoom Room = EAcNativeChatRoom::None;
	bool bListen = false;
};

TOptional<FAcNativeRoomOption> AcParseNativeRoomOption(const FString& Command);
EAcNativeChatRoom AcFindNativeRoomByName(FStringView Name);
int32 AcNativeRoomListenOption(EAcNativeChatRoom Room);
uint32 AcNativeRoomId(const AcCore::FChatRoomTracker& Tracker, EAcNativeChatRoom Room);
uint32 AcResolveNativeRoom(const AcCore::FChatRoomTracker& Tracker, EAcNativeChatRoom Room,
	uint64 OptionBits, bool bOlthoi);
/** Retail's line for room speech that can not be sent. */
FString AcNativeRoomRefusal(const AcCore::FChatRoomTracker& Tracker, EAcNativeChatRoom Room, uint32& OutChatType);
// Applies ChatRoomTracker (bare on GDLE or GameEvent-wrapped on ACE) and room-membership notices.
// Returns true when a listening option in PlayerState changed.
bool AcObserveNativeRoomMembership(const AcCore::FInboundMessage& Message, uint32 CharacterId,
	AcCore::FChatRoomTracker& InOutTracker, AcCore::FPlayerStateActions* PlayerState);
bool AcDecodeNativeRoomChat(const AcCore::FChatRoomTracker& Tracker, const uint8* Data, size_t Size,
	FAcNativeGameplayText& OutLine);
