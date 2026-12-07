#include "AcCore/AcQualityMessages.h"

#include "AcGameEventReader.h"

namespace AcCore
{
	bool DecodePrivateUpdateInt(const uint8_t* Message, size_t Size, FPrivateUpdateInt& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FPrivateUpdateInt Decoded{};
		if (!ReadGameEventType(Reader, PrivateUpdateIntMessageType, Decoded.Envelope) ||
			!Reader.ReadU8(Decoded.UpdateSequence) ||
			!Reader.ReadU32(Decoded.QualityKey) ||
			!Reader.ReadI32(Decoded.Value))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = Decoded;
		return true;
	}
}
