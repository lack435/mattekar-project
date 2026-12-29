#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

enum class EAcEnvironmentSpatialPlacementKindV1 : uint8
{
	StaticComponent,
	HismGroup,
};

enum class EAcEnvironmentSpatialResponseClassV1 : uint8
{
	WeatherOnly,
	AggregateHistory,
	PlacementHistory,
};

struct FAcEnvironmentSpatialRegistrationV1
{
	FName OwnerId;
	uint64 StableGroupKey = 0;
	uint32 LandblockWord = 0;
	uint32 PlacementCount = 0;
	uint64 StreamGeneration = 0;
	int64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	EAcEnvironmentSpatialPlacementKindV1 Kind =
		EAcEnvironmentSpatialPlacementKindV1::StaticComponent;
	EAcEnvironmentSpatialResponseClassV1 ResponseClass =
		EAcEnvironmentSpatialResponseClassV1::WeatherOnly;
};

struct FAcEnvironmentSpatialRegistrationHandleV1
{
	FName OwnerId;
	uint64 StableGroupKey = 0;
	uint64 StreamGeneration = 0;
	int64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	uint64 RegistrationSerial = 0;

	bool IsValid() const
	{
		return !OwnerId.IsNone() && StableGroupKey != 0 && StreamGeneration != 0 &&
			EnvironmentStateGeneration != 0 && RegistrationSerial != 0;
	}
};

struct FAcEnvironmentSpatialSampleV1
{
	uint64 EnvironmentStateGeneration = 0;
	uint32 LandblockWord = 0;
	FVector AcLocalOrigin = FVector::ZeroVector;
	/** Where weather snow settles: snow-climate terrain (the season's included) with roads cleared. */
	float SnowClimate = 0.0f;
	/** The snow that lies here in clear weather: existing snow terrain or the season's cover, roads
	 *  cleared; equal to SnowClimate in the Default season (#7913). */
	float VisibleSnowCover = 0.0f;
	float SkyExposure = 0.0f;
	float RoadWeight = 0.0f;
	float WetnessDriver = 0.0f;
	float TerrainSnowDepthM = 0.0f;
	/** Dominant RegionDesc terrain-type byte at the sample; 0xff when unknown. */
	uint8 TerrainType = 0xff;
	/** Absolute UE Z of the terrain surface under the sample, when the heightfield is resident. */
	float TerrainHeightAbsoluteCm = 0.0f;
	/** Heightfield surface normal (absolute UE axes) under the sample; up when not resident. */
	FVector3f TerrainNormal = FVector3f::UpVector;
	bool bTerrainHeightValid = false;
	/** Absolute UE Z of the authored water surface over the sample's terrain cell, when that cell
	 *  carries water (UAcWorldStreamer::GetWaterSurfaceHeightAtAcCm). The waterline for wading. */
	float WaterSurfaceAbsoluteCm = 0.0f;
	bool bWaterSurfaceValid = false;
	/** The terrain shows water at the sample itself. A shore cell has a water surface under its dry bank too. */
	bool bWaterPaintedOnTerrain = false;
	bool bValid = false;
};

struct FAcEnvironmentSpatialServiceStatusV1
{
	uint64 EnvironmentStateGeneration = 0;
	int64 PresentationGeneration = 0;
	uint64 ServiceGeneration = 0;
	uint32 RegisteredGroupCount = 0;
	uint32 RegisteredPlacementCount = 0;
	uint32 MutationsThisFrame = 0;
	uint32 QueriesThisFrame = 0;
	uint64 InvalidRequestCount = 0;
	uint64 UnavailableRejectCount = 0;
	uint64 GenerationRejectCount = 0;
	uint64 IdentityConflictRejectCount = 0;
	uint64 RegistrationCapRejectCount = 0;
	uint64 ReplacementCount = 0;
	uint64 MutationBudgetRejectCount = 0;
	uint64 QueryBudgetRejectCount = 0;
	uint64 ConsumerQueryBudgetRejectCount = 0;
	uint64 StaleHandleRejectCount = 0;
	uint64 InvalidatedRegistrationCount = 0;
	bool bAvailable = false;
};

/** ADR 0029 P2B bounded identity, generation, and query-admission core. */
class ACBRIDGE_API FAcEnvironmentSpatialServiceV1 final
{
public:
	// The static owner may take 65,536 of these. The remaining bounded headroom covers added
	// remastered HISM populations and neighboring stream churn.
	static constexpr uint32 MaxRegisteredPlacements = 98304;
	static constexpr uint32 MaxMutationsPerFrame = 256;
	static constexpr uint32 MaxQueriesPerFrame = 256;
	static constexpr uint32 MaxQueriesPerConsumerPerFrame = 128;

	/** Opens the budget window consumed after this SurfaceResponse publication and before the
	 *  next one. Child domains ordered after SurfaceResponse therefore use this generation. */
	void BeginFrame(uint64 EnvironmentStateGeneration, int64 PresentationGeneration,
		bool bAvailable);
	/** Placement-cap headroom for a brand-new group only; ignores availability, generation,
	 *  request validity, mutation budget, and the replacement carve-out. */
	bool WouldAdmitNewGroup(uint32 PlacementCount) const;
	bool Register(const FAcEnvironmentSpatialRegistrationV1& Registration,
		FAcEnvironmentSpatialRegistrationHandleV1& OutHandle);
	/** A budget-rejected unregister leaves the handle live; its owner must retry next frame. */
	bool Unregister(const FAcEnvironmentSpatialRegistrationHandleV1& Handle);
	bool AdmitSemanticQuery(FName OwnerId, uint64 EnvironmentStateGeneration);
	const FAcEnvironmentSpatialServiceStatusV1& GetStatus() const { return Status; }

	static bool ResolveAbsoluteSample(const FVector& AbsoluteWorldCm,
		uint32& OutLandblockWord, FVector& OutAcLocalOrigin);

private:
	struct FRegistrationKey
	{
		FName OwnerId;
		uint64 StableGroupKey = 0;

		bool operator==(const FRegistrationKey& Other) const
		{
			return OwnerId == Other.OwnerId && StableGroupKey == Other.StableGroupKey;
		}
		friend uint32 GetTypeHash(const FRegistrationKey& Key)
		{
			return HashCombine(GetTypeHash(Key.OwnerId), GetTypeHash(Key.StableGroupKey));
		}
	};

	struct FRegistrationRecord
	{
		FAcEnvironmentSpatialRegistrationV1 Registration;
		FAcEnvironmentSpatialRegistrationHandleV1 Handle;
	};

	static bool SameRegistration(const FAcEnvironmentSpatialRegistrationV1& Left,
		const FAcEnvironmentSpatialRegistrationV1& Right);
	void ClearRegistrations();
	uint64 AllocateSerial();

	TMap<FRegistrationKey, FRegistrationRecord> Registrations;
	TMap<FName, uint32> ConsumerQueriesThisFrame;
	FAcEnvironmentSpatialServiceStatusV1 Status;
	uint64 NextRegistrationSerial = 1;
};
