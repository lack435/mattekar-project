#pragma once

// Engine-free. See re/wire/turbine-chat.md.
#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	inline constexpr uint32_t TurbineChatMessageType = 0xF7DEu;

	struct FTurbineChatBlob
	{
		std::vector<uint8_t> Payload;
	};

	struct FTurbineChatRoomBroadcast
	{
		std::array<uint32_t, 6> WireHeaderWords{};
		uint32_t RoomId = 0;
		std::u16string SenderName;
		std::u16string Text;
		std::vector<uint8_t> SenderMetadata;
	};

	struct FTurbineChatSendReceipt
	{
		uint32_t RequestId = 0;
		int32_t Result = 0;
	};

	// ACE's inbound size includes its header, GDLE's does not. Wrong type or truncation clears the result.
	bool DecodeTurbineChatBlob(const uint8_t* Message, size_t Size, FTurbineChatBlob& OutBlob);
	// The outbound size counts only the payload.
	std::vector<uint8_t> EncodeTurbineChatBlob(const FTurbineChatBlob& Blob);

	// Decode a complete inbound room broadcast or emit a complete outbound room send.
	// RequestId is the caller's chat request ID. Metadata bytes come from the caller.
	AC_CORE_API bool DecodeTurbineChatRoomBroadcast(
		const uint8_t* Message, size_t Size, FTurbineChatRoomBroadcast& OutBroadcast);
	AC_CORE_API bool DecodeTurbineChatSendReceipt(
		const uint8_t* Message, size_t Size, FTurbineChatSendReceipt& OutReceipt);
	AC_CORE_API std::vector<uint8_t> EncodeTurbineChatRoomSend(uint32_t RequestId, uint32_t RoomId,
		std::u16string_view Text, const std::vector<uint8_t>& SenderMetadata);
}
