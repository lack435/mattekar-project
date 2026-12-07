#pragma once

// Engine-free. See re/wire/first-light-messages.md and re/wire/title-updates.md.
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	constexpr uint32_t CharacterTitleTableEventType = 0x0029u;
	constexpr uint32_t AddOrSetCharacterTitleEventType = 0x002Bu;

	struct FCharacterTitleTable
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t WireVersion = 0;
		uint32_t DisplayTitleId = 0;
		std::vector<uint32_t> TitleIds;
	};

	constexpr uint32_t SetDisplayCharacterTitleActionType = 0x002Cu;
	// See re/wire/title-actions.md.
	// Encode a full GameAction with the caller's sequence. The server decides which title displays.
	AC_CORE_API std::array<uint8_t, 16> EncodeSetDisplayCharacterTitle(uint32_t Sequence, uint32_t TitleId);

	// Accept a bare or ordered title table. Wrong types and truncation clear the result.
	bool DecodeCharacterTitleTable(const uint8_t* Message, size_t Size, FCharacterTitleTable& OutMessage);

	struct FAddOrSetCharacterTitle
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t TitleId = 0;
		uint32_t DisplayFlag = 0;
	};

	// Accept a bare or ordered update. Any nonzero display flag requests display.
	bool DecodeAddOrSetCharacterTitle(const uint8_t* Message, size_t Size, FAddOrSetCharacterTitle& OutMessage);
}
