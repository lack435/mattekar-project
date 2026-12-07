#pragma once

#include "HAL/Platform.h"
#include "Math/Vector.h"

class UStaticMeshComponent;

namespace AcSandstoneVariation
{
	// Scenery slots 0/1 remain the native snow history/mode. Static components
	// use their own primitive slot; both inputs default to zero in the material.
	inline constexpr int32 InstanceDataIndex = 2;
	inline constexpr int32 PrimitiveDataIndex = 7;
	bool IsSupported(uint32 ModelId);
	// The absolute UE centimetre point a placement's seed hashes: the native AC
	// placement (landblock offset plus landblock-local metres, summed in double), never a
	// presented transform. Road-paving lifts and float-precision presentation sums
	// cannot reach it, so a mirrored object and its streamed copy hash one point.
	FVector NativeAbsoluteCentimetres(uint32 LandblockWord, const FVector& LandblockLocalMeters);
	uint16 PlacementSeed(uint32 ModelId, const FVector& AbsoluteCentimetres);
	void BindStatic(UStaticMeshComponent& Component, uint32 ModelId, uint32 LandblockWord,
		const FVector& LandblockLocalMeters);
}
