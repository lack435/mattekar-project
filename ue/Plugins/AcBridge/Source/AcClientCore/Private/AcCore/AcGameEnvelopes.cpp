// Engine-free (ADR 0059 section 2). Implements re/wire/physics-messages.md.
#include "AcCore/AcGameEnvelopes.h"

#include "AcCore/AcByteReader.h"

namespace AcCore
{
	bool DecodeGameEventEnvelope(const uint8_t* Message, size_t Size, FGameEventEnvelope& OutMessage)
	{
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != GameEventMessageType ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU32(OutMessage.Sequence) ||
			!Reader.ReadU32(OutMessage.EventType))
		{
			OutMessage = FGameEventEnvelope{};
			return false;
		}
		return true;
	}

	bool DecodeGameActionEnvelope(const uint8_t* Message, size_t Size, FGameActionEnvelope& OutMessage)
	{
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != GameActionMessageType ||
			!Reader.ReadU32(OutMessage.Sequence) ||
			!Reader.ReadU32(OutMessage.ActionType))
		{
			OutMessage = FGameActionEnvelope{};
			return false;
		}
		return true;
	}
}
