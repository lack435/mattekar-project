#include "AcCore/AcConfirmationMessages.h"

#include <cassert>

int main()
{
	const uint8_t Request[] = {0xb0, 0xf7, 0, 0, 1, 0, 0, 0x50, 2, 0, 0, 0, 0x74, 2, 0, 0,
		7, 0, 0, 0, 0x78, 0x56, 0x34, 0x12, 3, 0, 'O', 'K', 0, 0x7f, 0, 0};
	const uint8_t Done[] = {0xb0, 0xf7, 0, 0, 1, 0, 0, 0x50, 3, 0, 0, 0, 0x76, 2, 0, 0,
		7, 0, 0, 0, 0x78, 0x56, 0x34, 0x12};
	AcCore::FConfirmationEvent Event;
	assert(AcCore::DecodeConfirmationEvent(Request, sizeof(Request), Event));
	assert(Event.Envelope.ObjectId == 0x50000001u && Event.Envelope.Sequence == 2);
	assert(Event.Type == 7 && Event.Context == 0x12345678u && Event.Prompt == "OK");
	for (size_t Size = 0; Size < sizeof(Request); ++Size)
	{
		assert(!AcCore::DecodeConfirmationEvent(Request, Size, Event));
		assert(Event.Envelope.ObjectId == 0 && Event.Context == 0 && Event.Prompt.empty());
	}
	assert(AcCore::DecodeConfirmationEvent(Done, sizeof(Done), Event));
	assert(Event.Envelope.EventType == AcCore::ConfirmationDoneEventType && Event.Prompt.empty());
	for (size_t Size = 0; Size < sizeof(Done); ++Size)
	{
		assert(!AcCore::DecodeConfirmationEvent(Done, Size, Event));
	}
	std::array<uint8_t, 24> Expected{0xb1, 0xf7, 0, 0, 4, 0, 0, 0, 0x75, 2, 0, 0,
		7, 0, 0, 0, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0};
	assert(AcCore::EncodeConfirmationResponse(4, 7, 0x12345678u, false) == Expected);
	Expected[20] = 1;
	assert(AcCore::EncodeConfirmationResponse(4, 7, 0x12345678u, true) == Expected);
	assert(!AcCore::DecodeConfirmationEvent(Expected.data(), Expected.size(), Event));
}
