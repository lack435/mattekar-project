#pragma once

// Engine-free. See re/wire/first-light-messages.md.
#include "AcCore/AcGameEnvelopes.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace AcCore
{
	constexpr uint32_t PrivateUpdateIntMessageType = 0x02CDu;

	struct FPrivateUpdateInt
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint8_t UpdateSequence = 0;
		uint32_t QualityKey = 0;
		int32_t Value = 0;
	};

	// Accept a bare or ordered update. Wrong types and truncation clear the result.
	bool DecodePrivateUpdateInt(const uint8_t* Message, size_t Size, FPrivateUpdateInt& OutMessage);
}
