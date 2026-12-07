#pragma once

#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcQualityMessages.h"

namespace AcCore
{
	enum class EPrivateQualityType : uint32_t
	{
		None = 0,
		Integer = PrivateUpdateIntMessageType,
		LongInteger = 0x02CF,
		Boolean = 0x02D1,
		Float = 0x02D3,
		String = 0x02D5,
		DataId = 0x02D7,
		InstanceId = 0x02D9,
		Position = 0x02DB,
		Skill = 0x02DD,
		SkillRanks = 0x02DF,
		SkillClass = 0x02E1,
		Attribute = 0x02E3,
		AttributeRanks = 0x02E5,
		Vital = 0x02E7,
		VitalLevel = 0x02E9,
	};

	struct FPrivateQualityUpdate
	{
		EPrivateQualityType Type = EPrivateQualityType::None;
		uint8_t Timestamp = 0;
		uint32_t Key = 0;
		std::variant<std::monostate, uint32_t, int32_t, int64_t, FPlayerDescriptionAttribute,
			FPlayerDescriptionVital, FPlayerDescriptionSkill> Value;
	};

	// Accepts a GameEvent or a bare private quality update. See re/wire/shadow-state.md.
	bool DecodePrivateQualityUpdate(const uint8_t* Bytes, size_t Size, FPrivateQualityUpdate& OutUpdate);
}
