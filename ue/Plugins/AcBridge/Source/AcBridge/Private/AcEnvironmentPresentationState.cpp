#include "AcEnvironmentPresentationState.h"

static constexpr uint8 ValidState = 1u << 0;
static constexpr uint8 ValidWeather = 1u << 1;
static constexpr uint8 ValidCoverage = 1u << 2;
static constexpr uint8 ValidWetness = 1u << 3;
static constexpr uint8 ValidSnowCover = 1u << 4;
static constexpr uint8 ValidSnowBuffer = 1u << 5;
static constexpr uint8 ValidSpatialServices = 1u << 6;

bool FAcEnvironmentPresentationPublisherV1::FGenerationKey::operator==(
	const FGenerationKey& Other) const
{
	return BridgeEpoch == Other.BridgeEpoch && WorldEpoch == Other.WorldEpoch &&
		TeleportSequence == Other.TeleportSequence && WorldOrigin == Other.WorldOrigin &&
		PresentationGeneration == Other.PresentationGeneration &&
		ValidityMask == Other.ValidityMask && SurfaceDetail == Other.SurfaceDetail;
}

void FAcEnvironmentPresentationPublisherV1::AdvanceGeneration()
{
	checkf(State.EnvironmentStateGeneration != MAX_uint64,
		TEXT("environment presentation generation exhausted"));
	++State.EnvironmentStateGeneration;
}

void FAcEnvironmentPresentationPublisherV1::PublishInvalidNeutral()
{
	const uint64 Generation = State.EnvironmentStateGeneration;
	State = {};
	State.EnvironmentStateGeneration = Generation;
	GenerationKey = {};
}

void FAcEnvironmentPresentationPublisherV1::Initialize()
{
	AdvanceGeneration();
	PublishInvalidNeutral();
	bInitialized = true;
}

FAcEnvironmentPresentationPublisherV1::FGenerationKey
FAcEnvironmentPresentationPublisherV1::MakeGenerationKey(
	const FAcEnvironmentPresentationInputsV1& Inputs,
	const FAcEnvironmentPresentationState& Candidate) const
{
	FGenerationKey Key;
	Key.BridgeEpoch = Candidate.BridgeEpoch;
	Key.WorldEpoch = Candidate.WorldEpoch;
	Key.TeleportSequence = Candidate.TeleportSequence;
	Key.WorldOrigin = Inputs.bFrameValid ? Inputs.WorldOrigin : FIntVector::ZeroValue;
	Key.PresentationGeneration = Candidate.PresentationGeneration;
	Key.SurfaceDetail = Candidate.Quality.SurfaceDetail;
	// Weather Effects changes ordinary values but does not reconstruct bindings;
	// Surface Detail does, so only Surface Detail belongs in the generation key.
	Key.ValidityMask = (Candidate.bValid ? ValidState : 0) |
		(Candidate.bWeatherValid ? ValidWeather : 0) |
		(Candidate.bCoverageValid ? ValidCoverage : 0) |
		(Candidate.bWetnessValid ? ValidWetness : 0) |
		(Candidate.bSnowCoverValid ? ValidSnowCover : 0) |
		(Candidate.bSnowBufferValid ? ValidSnowBuffer : 0) |
		(Candidate.bSpatialServicesValid ? ValidSpatialServices : 0);
	return Key;
}

void FAcEnvironmentPresentationPublisherV1::Publish(
	const FAcEnvironmentPresentationInputsV1& Inputs)
{
	FAcEnvironmentPresentationState Candidate;
	Candidate.BridgeEpoch = Inputs.bFrameValid ? Inputs.BridgeEpoch : 0;
	Candidate.WorldEpoch = Inputs.bFrameValid ? Inputs.WorldEpoch : 0;
	Candidate.TeleportSequence = Inputs.bFrameValid ? Inputs.TeleportSequence : 0;
	Candidate.SourceFrameSerial = Inputs.bFrameValid ? Inputs.SourceFrameSerial : 0;
	Candidate.PresentationGeneration = Inputs.bFrameValid ? Inputs.PresentationGeneration : 0;
	Candidate.bValid = Inputs.bFrameValid && Inputs.bWeatherValid;
	Candidate.bWeatherValid = Candidate.bValid;
	if (Candidate.bWeatherValid)
	{
		Candidate.Quality.SurfaceDetail = Inputs.bSurfaceDetailEnabled
			? EAcSurfaceDetailV1::On : EAcSurfaceDetailV1::Off;
		Candidate.Quality.WeatherEffects = Inputs.WeatherEffectsQuality;
		Candidate.WeatherClockSeconds = FMath::Max(Inputs.WeatherClockSeconds, 0.0);
		Candidate.Precipitation = Inputs.Precipitation;
		Candidate.RainIntensity = FMath::Clamp(Inputs.RainIntensity, 0.0f, 1.0f);
		Candidate.SnowfallRate = FMath::Clamp(Inputs.SnowfallRate, 0.0f, 1.0f);
		Candidate.SurfaceWind = Inputs.SurfaceWind;
		Candidate.ShelterAmount = FMath::Clamp(Inputs.ShelterAmount, 0.0f, 1.0f);
		Candidate.ExteriorExposure = FMath::Clamp(Inputs.ExteriorExposure, 0.0f, 1.0f);
		Candidate.bIndoors = Inputs.bIndoors;
		Candidate.bDungeonBreeze = Inputs.bDungeonBreeze;
	}
	Candidate.bCoverageValid = Candidate.bValid && Inputs.bCoverageValid;
	const bool bSurfaceFieldsValid = Candidate.bCoverageValid &&
		Candidate.Quality.SurfaceDetail == EAcSurfaceDetailV1::On;
	Candidate.bWetnessValid = bSurfaceFieldsValid;
	Candidate.bSnowCoverValid = bSurfaceFieldsValid;
	Candidate.bSnowBufferValid = bSurfaceFieldsValid && Inputs.bSnowBufferValid;
	Candidate.bSpatialServicesValid = bSurfaceFieldsValid && Inputs.bSpatialServicesValid;
	if (Candidate.bWetnessValid)
	{
		Candidate.Wetness = FMath::Clamp(Inputs.Wetness, 0.0f, 1.0f);
	}
	if (Candidate.bSnowCoverValid)
	{
		Candidate.SnowCoverDepth = FMath::Max(Inputs.SnowCoverDepth, 0.0f);
	}

	const FGenerationKey CandidateKey = MakeGenerationKey(Inputs, Candidate);
	if (!bInitialized)
	{
		State.EnvironmentStateGeneration = 1;
		bInitialized = true;
	}
	else if (!(CandidateKey == GenerationKey))
	{
		AdvanceGeneration();
	}
	const uint64 Generation = State.EnvironmentStateGeneration;
	State = MoveTemp(Candidate);
	State.EnvironmentStateGeneration = Generation;
	GenerationKey = CandidateKey;
}

void FAcEnvironmentPresentationPublisherV1::Invalidate(bool bForceGeneration)
{
	if (!bInitialized)
	{
		Initialize();
		return;
	}
	// A mapped writer can fail to settle for several consecutive UE ticks. The first miss
	// invalidates the public snapshot; later misses must not churn its generation while no
	// coherent source frame has been published between them. Bridge loss and teardown force
	// their own generation even from this neutral state because they are contract boundaries.
	if (!bForceGeneration && !State.bValid && GenerationKey == FGenerationKey{})
	{
		return;
	}
	AdvanceGeneration();
	PublishInvalidNeutral();
}
