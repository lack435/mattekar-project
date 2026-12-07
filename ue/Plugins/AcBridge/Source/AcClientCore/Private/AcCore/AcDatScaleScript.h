#pragma once

#include "AcCore/AcServerSound.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace AcCore
{
	struct FDatScaleHook
	{
		double Time = 0.0;
		float Scale = 1.0f;
	};

	struct FDatLightHook
	{
		double Time = 0.0;
		bool bEnabled = false;
	};

	struct FDatPhysicsStateScript
	{
		double Length = 0.0;
		std::vector<FDatScaleHook> ScaleHooks;
		std::vector<FDatLightHook> LightHooks;
		std::vector<FDatTimedSound> SoundHooks;
	};

	bool DecodeDatPhysicsStateScript(const uint8_t* Bytes, size_t Size, FDatPhysicsStateScript& OutScript);
	uint32_t SelectDatPhysicsScript(const uint8_t* Bytes, size_t Size, uint32_t ScriptType, float Intensity);
	bool ReadHookSound(const FDatAnimationHook& Hook, FHookSound& OutSound);
}
