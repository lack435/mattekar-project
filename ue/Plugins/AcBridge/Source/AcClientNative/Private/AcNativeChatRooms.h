#pragma once

#include "AcCore/AcCommunicationEvents.h"
#include "AcNativeSessionTypes.h"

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
bool AcDecodeNativeRoomChat(const AcCore::FChatRoomTracker& Tracker, const uint8* Data, size_t Size,
	FAcNativeGameplayText& OutLine);
