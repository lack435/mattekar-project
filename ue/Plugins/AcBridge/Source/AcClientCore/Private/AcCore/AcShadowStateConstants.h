#pragma once

#include <cstddef>
#include <cstdint>

// FShadowState's wire constants: physics-description timestamp slots, physics states, quality stamp kinds and the
// quality ids it interprets. Shared by AcShadowState.cpp and its split units.
namespace AcCore
{
	static constexpr size_t PositionTimestamp = 0;
	static constexpr size_t MovementTimestamp = 1;
	static constexpr size_t StateTimestamp = 2;
	static constexpr size_t VectorTimestamp = 3;
	static constexpr size_t TeleportTimestamp = 4;
	static constexpr size_t ServerControlTimestamp = 5;
	static constexpr size_t ForcePositionTimestamp = 6;
	static constexpr size_t DescriptionTimestamp = 7;
	static constexpr size_t InstanceTimestamp = 8;
	static constexpr uint32_t NoDrawPhysicsState = 0x20u;
	static constexpr uint32_t HiddenPhysicsState = 0x4000u;
	static constexpr uint32_t IntegerStamp = 0x10000u;
	static constexpr uint32_t FloatStamp = 0x20000u;
	static constexpr uint32_t PositionStamp = 0x30000u;
	static constexpr uint32_t StringStamp = 0x50000u;
	static constexpr uint32_t DataIdStamp = 0x60000u;
	static constexpr uint32_t InstanceIdStamp = 0x70000u;
	static constexpr uint32_t BooleanStamp = 0xD0000u;
	static constexpr uint32_t LongIntegerStamp = 0xE0000u;
	static constexpr uint32_t StackSizeQuality = 12;
	static constexpr uint32_t EffectsQuality = 18;
	static constexpr uint32_t StructureQuality = 92;
	static constexpr uint32_t ContainerInstanceId = 2;
}
