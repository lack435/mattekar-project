#pragma once

#include "CoreMinimal.h"
#include "Engine/World.h"    // UWorld::OriginLocation (world-origin rebasing)
#include "AcWorldStreamerTypes.h" // FAcScenePlacement

// Stateless AC->UE frame math shared by the domains (ADR 0010): free functions only.
// The moment a helper here wants a cache or any mutable state, it belongs in a domain.
namespace AcUtil
{
	constexpr float AcToUe = 100.0f;        // AC meters -> UE centimeters
	constexpr float AcLandblockMeters = 192.0f; // a landblock is 8x8 cells of 24m
	constexpr int32 AcExteriorLandblockCount = 255; // byte 0xFF is reserved; valid axes are 0x00..0xFE

	// AC world position (meters) -> UE actor location (cm) under C=(x,-y,z)*AcToUe, minus the given
	// world-origin-rebasing offset (cm) so content renders numerically near the origin. CSM shadow-map
	// depth precision fails ~20km+ from the origin and AC world coords reach ~32-49km, so every
	// absolute-world placement subtracts the current (periodically re-centered) world origin -- see
	// UAcBridgeSubsystem::MaybeRebaseWorldOrigin. Z is never rebased (origin Z stays 0; AC heights are
	// small). Relative offsets, cell-local heights, and directions must NOT go through this.
	inline FVector AcWorldToUe(const FVector& AcWorldMeters, const FIntVector& WorldOriginCm)
	{
		return FVector(
			AcWorldMeters.X * AcToUe - static_cast<float>(WorldOriginCm.X),
			-AcWorldMeters.Y * AcToUe - static_cast<float>(WorldOriginCm.Y),
			AcWorldMeters.Z * AcToUe - static_cast<float>(WorldOriginCm.Z));
	}
	// Convenience overload using the world's current origin (null-safe).
	inline FVector AcWorldToUe(const FVector& AcWorldMeters, const UWorld* World)
	{
		return AcWorldToUe(AcWorldMeters, World != nullptr ? World->OriginLocation : FIntVector::ZeroValue);
	}

	// Per-placement world transform: landblock offset + cell-local pos, under C=(x,-y,z)*100, with the
	// AcQuat conjugated by C (FQuat(x,-y,z,-w)) and the object scale. Shared by buildings + scenery.
	// OriginCm is the current world-origin-rebasing offset (World->OriginLocation), subtracted so the
	// static HISM transforms land in the current re-centered frame like every other placement.
	inline FTransform PlacementWorldTransform(uint32 Word, const FAcScenePlacement& P, const FIntVector& OriginCm)
	{
		const float LandblockX = static_cast<float>((Word >> 8) & 0xFF);
		const float LandblockY = static_cast<float>(Word & 0xFF);
		const FVector AcWorld(
			LandblockX * AcLandblockMeters + P.AcPos.X,
			LandblockY * AcLandblockMeters + P.AcPos.Y,
			P.AcPos.Z);
		const FVector Location = AcWorldToUe(AcWorld, OriginCm);
		const FQuat Rotation(P.AcRot.X, -P.AcRot.Y, P.AcRot.Z, -P.AcRot.W);
		return FTransform(Rotation, Location, FVector(P.Scale));
	}
}
