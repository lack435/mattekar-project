#pragma once

#include "Math/IntVector.h"
#include "Math/Transform.h"
#include "ac_bridge_protocol.h"

namespace AcParticlePoseSample
{
	inline AcVec3 PositionInCell(const FVector& Position, uint32 CellId, const FIntVector& WorldOrigin)
	{
		const FVector Absolute = Position + FVector(WorldOrigin);
		return {static_cast<float>(Absolute.X * 0.01 - ((CellId >> 24) & 255u) * 192.0),
			static_cast<float>(-Absolute.Y * 0.01 - ((CellId >> 16) & 255u) * 192.0),
			static_cast<float>(Absolute.Z * 0.01)};
	}

	inline AcQuat RotationInAc(const FQuat& Rotation)
	{
		return {static_cast<float>(-Rotation.W), static_cast<float>(Rotation.X),
			static_cast<float>(-Rotation.Y), static_cast<float>(Rotation.Z)};
	}
}
