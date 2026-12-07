#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcCreateObject.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace AcCore
{
	enum class EQualityDeltaType : uint32_t
	{
		None = 0,
		PublicInteger = 0x02CE,
		PublicLongInteger = 0x02D0,
		PublicBoolean = 0x02D2,
		PrivateFloat = 0x02D3,
		PublicFloat = 0x02D4,
		PrivateString = 0x02D5,
		PublicString = 0x02D6,
		PrivateDataId = 0x02D7,
		PublicDataId = 0x02D8,
		PrivateInstanceId = 0x02D9,
		PublicInstanceId = 0x02DA,
		PrivatePosition = 0x02DB,
		PublicPosition = 0x02DC,
		// Removals carry the key alone (#5817).
		PrivateRemoveInteger = 0x01D1,
		PublicRemoveInteger = 0x01D2,
		PrivateRemoveBoolean = 0x01D3,
		PublicRemoveBoolean = 0x01D4,
		PrivateRemoveFloat = 0x01D5,
		PublicRemoveFloat = 0x01D6,
		PrivateRemoveString = 0x01D7,
		PublicRemoveString = 0x01D8,
		PrivateRemoveDataId = 0x01D9,
		PublicRemoveDataId = 0x01DA,
		PrivateRemoveInstanceId = 0x01DB,
		PublicRemoveInstanceId = 0x01DC,
		PrivateRemovePosition = 0x01DD,
		PublicRemovePosition = 0x01DE,
		PrivateRemoveLongInteger = 0x02B8,
		PublicRemoveLongInteger = 0x02B9,
	};

	// The quality kind a delta changes, and whether it removes the key.
	enum class EQualityKind : uint8_t { None, Integer, LongInteger, Boolean, Float, String, DataId, InstanceId, Position };

	AC_CORE_API EQualityKind GetQualityKind(EQualityDeltaType Type);
	AC_CORE_API bool IsQualityRemoval(EQualityDeltaType Type);
	AC_CORE_API bool IsPublicQualityDelta(EQualityDeltaType Type);

	struct FQualityDelta
	{
		EQualityDeltaType Type = EQualityDeltaType::None;
		uint8_t Timestamp = 0;
		std::optional<uint32_t> ObjectId;
		uint32_t Key = 0;
		std::variant<std::monostate, int32_t, uint32_t, int64_t, double, FObjectPosition, FPackedName> Value;
		std::optional<FGameEventEnvelope> Envelope;
	};

	// Accepts a bare or ordered update. An absent ObjectId selects the local player.
	bool DecodeQualityDelta(const uint8_t* Message, size_t Size, FQualityDelta& OutDelta);

	// Retail weenie quality stamps accept equal bytes and order a half-cycle tie by numeric value.
	bool IsCurrentQualityStamp(uint8_t Candidate, uint8_t Previous);
}
