#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"

#include <vector>

namespace AcCore
{
	inline constexpr uint32_t StartBarberEventType = 0x0075u;
	inline constexpr uint32_t FinishBarberActionType = 0x0311u;

	struct FBarberTexturePair
	{
		uint32_t TextureId = 0;
		uint32_t DefaultTextureId = 0;
	};

	struct FBarberAppearance
	{
		uint32_t BasePaletteId = 0;
		uint32_t HeadObjectId = 0;
		FBarberTexturePair Hair;
		FBarberTexturePair Eyes;
		FBarberTexturePair Nose;
		FBarberTexturePair Mouth;
		uint32_t SkinPaletteId = 0;
		uint32_t HairPaletteId = 0;
		uint32_t EyesPaletteId = 0;
		uint32_t SetupId = 0;
		uint32_t BoundOption = 0;
	};

	struct FStartBarberEvent
	{
		FGameEventEnvelope Envelope;
		FBarberAppearance Appearance;
	};

	AC_CORE_API bool DecodeStartBarber(const uint8_t* Message, size_t Size, FStartBarberEvent& OutEvent);
	AC_CORE_API std::vector<uint8_t> EncodeFinishBarber(uint32_t Sequence, const FBarberAppearance& Appearance);
}
