#pragma once

#include "CoreMinimal.h"
#include "AcWaterArtifacts.h"
#include "AcPresentationFrame.h"

/**
 * ADR 0031 section 7 water-owned interaction field. A bounded, recoverable presentation field of
 * rain-ring and wake stamps. It writes no gameplay/physics/snow/foliage state; world-origin rebase
 * is a no-op (stamps store absolute cm); teleport/portal/epoch/discontinuity clears it. It is a
 * PURE stamp manager: it resolves no bodies and reads no ACWM -- UAcWaterDomain performs all gating
 * and body resolution and hands it already-admitted, body-tagged inputs.
 */
enum class EAcWaterFieldStampKindV1 : uint8
{
	RainRing,
	Wake,
};

struct FAcWaterFieldStampV1
{
	EAcWaterFieldStampKindV1 Kind = EAcWaterFieldStampKindV1::Wake;
	FAcWaterDigest BodyId;
	FVector CenterAbsoluteCm = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	float RadiusCm = 0.0f;
	float Strength01 = 0.0f;
	float RemainingSeconds = 0.0f;
	bool bPlayer = false;
	// Exact identity for dedup (never a lossy hash).
	uint32 SourceObjectId = 0;
	uint64 ObjectEpoch = 0;
	uint64 ImpactEpoch = 0;
	uint64 ImpactId = 0;
};

/** Admitted, body-tagged wake observation (UAcWaterDomain already applied the wake gate). */
struct FAcWaterWakeInputV1
{
	FAcWaterDigest BodyId;
	uint32 SourceObjectId = 0;
	uint64 ObjectEpoch = 0;
	FVector StartAbsoluteCm = FVector::ZeroVector;
	FVector EndAbsoluteCm = FVector::ZeroVector;
	float RadiusCm = 0.0f;
	bool bPlayer = false;
};

/** Admitted, body-tagged rain-ring observation (UAcWaterDomain drained it exactly-once). */
struct FAcWaterRainInputV1
{
	FAcWaterDigest BodyId;
	FVector CenterAbsoluteCm = FVector::ZeroVector;
	uint64 ImpactEpoch = 0;
	uint64 ImpactId = 0;
};

/** Per-frame gate: coherence verdict + epochs (for the epoch-edge clear) + reduced-motion. */
struct FAcWaterFieldGateV1
{
	uint64 WorldEpoch = 0;
	FPresentationSourceEpochV1 SourceEpoch;
	bool bCoherent = false;
	bool bReducedMotion = false;
};

class ACBRIDGE_API FAcWaterInteractionFieldV1 final
{
public:
	static constexpr uint32 MaxWakePlayerPerFrame = 1;
	static constexpr uint32 MaxWakeCreaturePerFrame = 8;
	static constexpr uint32 MaxRetainedStamps = 48;
	static constexpr uint32 MaxShaderStamps = 6;
	static constexpr float StampLifetimeSeconds = 1.4f;
	static constexpr float RainRingRadiusCm = 300.0f;
	static constexpr float MinWakeRadiusCm = 25.0f;
	static constexpr float MaxWakeRadiusCm = 240.0f;

	void Update(const FAcWaterFieldGateV1& Gate,
		TConstArrayView<FAcWaterWakeInputV1> Wakes,
		TConstArrayView<FAcWaterRainInputV1> Rains, float Dt);
	void Reset();
	void GetShaderStamps(TArray<FAcWaterFieldStampV1>& Out) const;
	uint64 GetFieldEpoch() const { return FieldEpoch; }
	int32 GetStampCount() const { return Stamps.Num(); }
	bool IsReducedMotion() const { return bReduced; }

private:
	void AdvanceEpoch();
	TArray<FAcWaterFieldStampV1> Stamps;
	FPresentationSourceEpochV1 ActiveSourceEpoch;
	uint64 ActiveWorldEpoch = 0;
	uint64 FieldEpoch = 1;
	bool bReduced = false;
	bool bWasCoherent = false;
};
