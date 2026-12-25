#pragma once

#include "AcCore/AcPhysicsDat.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace AcCore
{
	struct FDatMotionClip
	{
		uint32_t AnimationId = 0;
		int32_t LowFrame = 0;
		int32_t HighFrame = -1;
		float FrameRate = 30.0f;
	};

	struct FDatMotion
	{
		uint8_t Behavior = 0;
		uint8_t Presence = 0;
		std::vector<FDatMotionClip> Clips;
		FDatVector Velocity;
		FDatVector Omega;
	};

	using FDatMotionMap = std::unordered_map<uint32_t, FDatMotion>;

	struct FDatMotionTable
	{
		uint32_t Id = 0;
		uint32_t DefaultStyle = 0;
		std::unordered_map<uint32_t, uint32_t> StyleDefaults;
		FDatMotionMap Cycles;
		FDatMotionMap Modifiers;
		std::unordered_map<uint32_t, FDatMotionMap> Links;
	};

	/** Decode a complete 0x09 DAT record. On failure OutTable is empty. */
	AC_CORE_API bool DecodeDatMotionTable(const uint8_t* Bytes, size_t Size, FDatMotionTable& OutTable);
}
