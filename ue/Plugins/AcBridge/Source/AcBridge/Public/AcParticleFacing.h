#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/Vector.h"

/** GfxObj degrade draw modes. These values are authored data, not geometry heuristics. */
enum class EAcParticleFacingMode : uint8
{
	Fixed = 1,
	Full = 2,
	AxisX = 3,
	AxisY = 4,
	AxisZ = 5,
};

/** One ordered GfxObj degrade entry. Distances are the raw AC-meter thresholds. */
struct FAcParticleDegradeLevel
{
	uint32 GfxId = 0; // Zero is an authored invisible terminal level.
	uint32 FacingMode = 1; // Preserve the raw mode, including future/unknown degrade entries.
	float MinDistance = 0.0f;
	float IdealDistance = 0.0f;
	float MaxDistance = 0.0f;
};

struct FAcParticleDrawPolicy
{
	EAcParticleFacingMode FacingMode = EAcParticleFacingMode::Fixed;
	uint32 DegradeId = 0;
	FVector AcSortCenter = FVector::ZeroVector;
	TArray<FAcParticleDegradeLevel> DegradeLevels;
};

/** Current retail world-view settings; UHT-safe copy, not a new serialized contract. */
struct FAcParticleViewSettings
{
	bool bValid = false;
	bool bForceHighest = false;
	int32 FixedLevel = -1;
	float DistanceOffsetM = 0;
	float Bias = 0;
	float SharedDistanceSquaredM2 = 0;
};
