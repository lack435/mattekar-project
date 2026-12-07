#pragma once

// Engine-free (ADR 0059 section 2). See re/wire/physics-messages.md for the wire layouts.
#include <cstddef>
#include <cstdint>

namespace AcCore
{
	constexpr uint32_t GameEventMessageType = 0xF7B0u;
	constexpr uint32_t GameActionMessageType = 0xF7B1u;

	struct FGameEventEnvelope
	{
		uint32_t ObjectId = 0;
		uint32_t Sequence = 0;
		uint32_t EventType = 0;
	};

	struct FGameActionEnvelope
	{
		uint32_t Sequence = 0;
		uint32_t ActionType = 0;
	};

	/**
	 * Decode only the envelope. False, with the output reset, for another type or a truncated
	 * envelope. The nested type is returned as a raw value. The payload starts at byte 16 for
	 * GameEvent and byte 12 for GameAction and is left to the caller.
	 */
	bool DecodeGameEventEnvelope(const uint8_t* Message, size_t Size, FGameEventEnvelope& OutMessage);
	bool DecodeGameActionEnvelope(const uint8_t* Message, size_t Size, FGameActionEnvelope& OutMessage);
}
