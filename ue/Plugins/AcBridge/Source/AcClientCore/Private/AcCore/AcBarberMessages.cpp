#include "AcCore/AcBarberMessages.h"
#include "AcCore/AcByteReader.h"

#include <cstring>

namespace AcCore
{
	static bool ReadBarberTexturePair(FByteReader& Reader, FBarberTexturePair& Out)
	{
		return Reader.ReadU32(Out.TextureId) && Reader.ReadU32(Out.DefaultTextureId);
	}

	bool DecodeStartBarber(const uint8_t* Message, size_t Size, FStartBarberEvent& OutEvent)
	{
		OutEvent = {};
		FStartBarberEvent Event;
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope) || Event.Envelope.EventType != StartBarberEventType)
		{
			return false;
		}
		constexpr size_t PayloadOffset = 16;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		FBarberAppearance& Appearance = Event.Appearance;
		uint32_t Extra = 0;
		if (!Reader.ReadU32(Appearance.BasePaletteId) || !Reader.ReadU32(Appearance.HeadObjectId) ||
			!ReadBarberTexturePair(Reader, Appearance.Hair) || !ReadBarberTexturePair(Reader, Appearance.Eyes) ||
			!ReadBarberTexturePair(Reader, Appearance.Nose) || !ReadBarberTexturePair(Reader, Appearance.Mouth) ||
			!Reader.ReadU32(Appearance.SkinPaletteId) || !Reader.ReadU32(Appearance.HairPaletteId) ||
			!Reader.ReadU32(Appearance.EyesPaletteId) || !Reader.ReadU32(Appearance.SetupId) ||
			!Reader.ReadU32(Appearance.BoundOption) || !Reader.ReadU32(Extra))
		{
			return false;
		}
		OutEvent = Event;
		return true;
	}

	std::vector<uint8_t> EncodeFinishBarber(uint32_t Sequence, const FBarberAppearance& Appearance)
	{
		const uint32_t Words[] = {
			GameActionMessageType, Sequence, FinishBarberActionType,
			Appearance.BasePaletteId, Appearance.HeadObjectId,
			Appearance.Hair.TextureId, Appearance.Hair.DefaultTextureId,
			Appearance.Eyes.TextureId, Appearance.Eyes.DefaultTextureId,
			Appearance.Nose.TextureId, Appearance.Nose.DefaultTextureId,
			Appearance.Mouth.TextureId, Appearance.Mouth.DefaultTextureId,
			Appearance.SkinPaletteId, Appearance.HairPaletteId, Appearance.EyesPaletteId,
			Appearance.SetupId, Appearance.BoundOption, 0u,
		};
		static_assert(sizeof(Words) == 76);
		std::vector<uint8_t> Message(sizeof(Words));
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}
}
