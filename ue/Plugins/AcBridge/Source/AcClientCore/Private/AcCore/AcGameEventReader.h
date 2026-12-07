#pragma once

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"

#include <optional>

namespace AcCore
{
	// The UI dispatcher accepts a bare event as well as the ordered form.
	inline bool ReadGameEventType(FByteReader& Reader, uint32_t ExpectedType,
		std::optional<FGameEventEnvelope>& OutEnvelope)
	{
		uint32_t Type = 0;
		Reader.ReadU32(Type);
		if (Type == GameEventMessageType)
		{
			FGameEventEnvelope& Envelope = OutEnvelope.emplace();
			Reader.ReadU32(Envelope.ObjectId);
			Reader.ReadU32(Envelope.Sequence);
			Reader.ReadU32(Envelope.EventType);
			Type = Envelope.EventType;
		}
		return !Reader.HasFailed() && Type == ExpectedType;
	}
}
