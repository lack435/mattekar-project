#include "AcCore/AcConfirmationMessages.h"
#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"

#include <utility>

namespace AcCore
{
	bool DecodeConfirmationEvent(const uint8_t* Message, size_t Size, FConfirmationEvent& OutEvent)
	{
		OutEvent = {};
		FConfirmationEvent Event;
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope)
			|| (Event.Envelope.EventType != ConfirmationRequestEventType
				&& Event.Envelope.EventType != ConfirmationDoneEventType))
		{
			return false;
		}
		constexpr size_t PayloadOffset = 16;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!Reader.ReadU32(Event.Type) || !Reader.ReadU32(Event.Context)
			|| (Event.Envelope.EventType == ConfirmationRequestEventType && !ReadPackedText(Reader, Event.Prompt)))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}

	void EncodeConfirmationResponse(
		uint32_t Sequence, uint32_t Type, uint32_t Context, bool bAccepted, std::array<uint8_t, 24>& OutMessage)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, ConfirmationResponseActionType,
			Type, Context, bAccepted ? 1u : 0u};
		std::memcpy(OutMessage.data(), Words, sizeof(Words));
	}
}
