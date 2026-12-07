#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"

#include <array>
#include <string>

namespace AcCore
{
	constexpr uint32_t ConfirmationRequestEventType = 0x0274u;
	constexpr uint32_t ConfirmationResponseActionType = 0x0275u;
	constexpr uint32_t ConfirmationDoneEventType = 0x0276u;

	struct FConfirmationEvent
	{
		FGameEventEnvelope Envelope;
		uint32_t Type = 0;
		uint32_t Context = 0;
		std::string Prompt;
	};

	// Accept a complete inbound GameEvent. Wrong types or truncation clear the output.
	AC_CORE_API bool DecodeConfirmationEvent(const uint8_t* Message, size_t Size, FConfirmationEvent& OutEvent);

	// The transport owner supplies the action sequence and verifies the request is pending.
	AC_CORE_API void EncodeConfirmationResponse(
		uint32_t Sequence, uint32_t Type, uint32_t Context, bool bAccepted, std::array<uint8_t, 24>& OutMessage);

	inline std::array<uint8_t, 24> EncodeConfirmationResponse(
		uint32_t Sequence, uint32_t Type, uint32_t Context, bool bAccepted)
	{
		std::array<uint8_t, 24> Message{};
		EncodeConfirmationResponse(Sequence, Type, Context, bAccepted, Message);
		return Message;
	}
}
