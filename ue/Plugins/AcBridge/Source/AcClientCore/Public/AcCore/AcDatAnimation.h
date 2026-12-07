#pragma once

#include "AcCore/AcPhysicsDat.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace AcCore
{
	enum class EAnimationHookType : uint32_t
	{
		Noop,
		Sound,
		SoundTable,
		Attack,
		AnimDone,
		ReplaceObject,
		Ethereal,
		TransparentPart,
		Luminous,
		LuminousPart,
		Diffuse,
		DiffusePart,
		Scale,
		CreateParticle,
		DestroyParticle,
		StopParticle,
		NoDraw,
		DefaultScript,
		DefaultScriptPart,
		CallPES,
		Transparent,
		SoundTweaked,
		SetOmega,
		TextureVelocity,
		TextureVelocityPart,
		SetLight,
		CreateBlockingParticle,
	};

	struct FDatAnimationHook
	{
		EAnimationHookType Type = EAnimationHookType::Noop;
		int32_t Direction = 0;
		uint8_t PayloadSize = 0;
		std::array<uint8_t, 40> Payload{};
	};

	struct FDatAnimationFrame
	{
		std::vector<FDatFrame> Parts;
		std::vector<FDatAnimationHook> Hooks;
	};

	struct FDatAnimation
	{
		uint32_t Id = 0;
		uint32_t Flags = 0;
		uint32_t PartCount = 0;
		std::vector<FDatFrame> RootFrames;
		std::vector<FDatAnimationFrame> Frames;
	};

	/** Decode an exact 0x03 DAT record. On failure OutAnimation is empty. */
	AC_CORE_API bool DecodeDatAnimation(const uint8_t* Bytes, size_t Size, FDatAnimation& OutAnimation);
}
