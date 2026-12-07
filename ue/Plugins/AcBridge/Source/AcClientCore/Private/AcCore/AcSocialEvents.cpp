#include "AcCore/AcSocialEvents.h"

#include "AcGameEventReader.h"

#include <cstring>
#include <utility>

namespace AcCore
{
	std::array<uint8_t, 16> EncodeSetDisplayCharacterTitle(uint32_t Sequence, uint32_t TitleId)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, SetDisplayCharacterTitleActionType, TitleId};
		std::array<uint8_t, 16> Message{};
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	bool DecodeCharacterTitleTable(const uint8_t* Message, size_t Size, FCharacterTitleTable& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FCharacterTitleTable Decoded{};
		uint32_t Count = 0;
		if (!ReadGameEventType(Reader, CharacterTitleTableEventType, Decoded.Envelope) ||
			!Reader.ReadU32(Decoded.WireVersion) ||
			!Reader.ReadU32(Decoded.DisplayTitleId) ||
			!Reader.ReadU32(Count) ||
			Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			OutMessage = {};
			return false;
		}
		Decoded.TitleIds.resize(Count);
		for (uint32_t& TitleId : Decoded.TitleIds)
		{
			Reader.ReadU32(TitleId);
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeAddOrSetCharacterTitle(const uint8_t* Message, size_t Size, FAddOrSetCharacterTitle& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FAddOrSetCharacterTitle Decoded{};
		if (!ReadGameEventType(Reader, AddOrSetCharacterTitleEventType, Decoded.Envelope) ||
			!Reader.ReadU32(Decoded.TitleId) ||
			!Reader.ReadU32(Decoded.DisplayFlag))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = Decoded;
		return true;
	}
}
