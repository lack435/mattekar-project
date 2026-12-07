#pragma once

#include "AcEnvironmentPresentationTypes.h"
#include "HAL/Platform.h"
#include "Math/IntVector.h"
#include "Math/Vector2D.h"

enum class EAcSurfaceDetailV1 : uint8
{
	Off,
	On,
};

enum class EAcWeatherEffectsQualityV1 : uint8
{
	Off,
	Low,
	High,
	Ultra,
};

struct FAcSurfaceResponseQualityV1
{
	EAcSurfaceDetailV1 SurfaceDetail = EAcSurfaceDetailV1::Off;
	EAcWeatherEffectsQualityV1 WeatherEffects = EAcWeatherEffectsQualityV1::Off;
};

/**
 * ADR 0029 P2A immutable per-tick publication. Values are semantic copies, never pointers
 * to mutable render resources. The owning SurfaceResponse domain replaces the publication
 * after its fixed-step advance and keeps it read-only until the next domain tick.
 */
struct ACBRIDGE_API FAcEnvironmentPresentationState
{
	uint32 BridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 TeleportSequence = 0;
	uint64 SourceFrameSerial = 0;
	uint64 EnvironmentStateGeneration = 0;
	int64 PresentationGeneration = 0;
	double WeatherClockSeconds = 0.0;
	EAcEnvironmentPrecipitationFamilyV1 Precipitation =
		EAcEnvironmentPrecipitationFamilyV1::None;
	float RainIntensity = 0.0f;
	float SnowfallRate = 0.0f;
	float Wetness = 0.0f;
	float SnowCoverDepth = 0.0f;
	FVector2D SurfaceWind = FVector2D::ZeroVector;
	float ShelterAmount = 0.0f;
	float ExteriorExposure = 0.0f;
	bool bIndoors = false;
	/** Known to be in an enclosed cell, whose air is the dungeon breeze rather than shelter from the wind. */
	bool bDungeonBreeze = false;
	FAcSurfaceResponseQualityV1 Quality;
	bool bValid = false;
	bool bWeatherValid = false;
	bool bCoverageValid = false;
	bool bWetnessValid = false;
	bool bSnowCoverValid = false;
	bool bSnowBufferValid = false;
	bool bSpatialServicesValid = false;
};

/** One gathered tick of owner inputs before neutral/unavailable policy is applied. */
struct FAcEnvironmentPresentationInputsV1
{
	uint32 BridgeEpoch = 0;
	uint64 WorldEpoch = 0;
	uint32 TeleportSequence = 0;
	uint64 SourceFrameSerial = 0;
	FIntVector WorldOrigin = FIntVector::ZeroValue;
	int64 PresentationGeneration = 0;
	double WeatherClockSeconds = 0.0;
	EAcEnvironmentPrecipitationFamilyV1 Precipitation =
		EAcEnvironmentPrecipitationFamilyV1::None;
	float RainIntensity = 0.0f;
	float SnowfallRate = 0.0f;
	float Wetness = 0.0f;
	float SnowCoverDepth = 0.0f;
	FVector2D SurfaceWind = FVector2D::ZeroVector;
	float ShelterAmount = 0.0f;
	float ExteriorExposure = 0.0f;
	bool bIndoors = false;
	bool bDungeonBreeze = false;
	EAcWeatherEffectsQualityV1 WeatherEffectsQuality = EAcWeatherEffectsQualityV1::Off;
	bool bFrameValid = false;
	bool bWeatherValid = false;
	bool bSurfaceDetailEnabled = false;
	bool bCoverageValid = false;
	bool bSnowBufferValid = false;
	bool bSpatialServicesValid = false;
};

/** Generation and neutralization policy kept separate from the renderer for focused testing. */
class ACBRIDGE_API FAcEnvironmentPresentationPublisherV1 final
{
public:
	void Initialize();
	void Publish(const FAcEnvironmentPresentationInputsV1& Inputs);
	/** Neutralize the snapshot; force a generation for bridge-loss/teardown contract boundaries. */
	void Invalidate(bool bForceGeneration = false);
	const FAcEnvironmentPresentationState& GetState() const { return State; }

private:
	struct FGenerationKey
	{
		uint32 BridgeEpoch = 0;
		uint64 WorldEpoch = 0;
		uint32 TeleportSequence = 0;
		FIntVector WorldOrigin = FIntVector::ZeroValue;
		int64 PresentationGeneration = 0;
		uint8 ValidityMask = 0;
		EAcSurfaceDetailV1 SurfaceDetail = EAcSurfaceDetailV1::Off;

		bool operator==(const FGenerationKey& Other) const;
	};

	void AdvanceGeneration();
	void PublishInvalidNeutral();
	FGenerationKey MakeGenerationKey(
		const FAcEnvironmentPresentationInputsV1& Inputs,
		const FAcEnvironmentPresentationState& Candidate) const;

	FAcEnvironmentPresentationState State;
	FGenerationKey GenerationKey;
	bool bInitialized = false;
};
