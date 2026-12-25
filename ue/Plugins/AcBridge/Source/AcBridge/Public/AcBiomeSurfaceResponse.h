#pragma once

#include "AcBiomeDressingArtifact.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcEnvironmentPresentationState.h"
#include "Containers/Map.h"

/** Immutable identity of the accepted ACBX/ACBD/ACBO dependency closure. */
struct FAcBiomeArtifactGenerationV1
{
	FAcBiomeDigest Identity;
	uint64 RuntimeGeneration = 0;

	bool IsValid() const { return !Identity.IsZero() && RuntimeGeneration != 0; }
};

/** V2 additionally binds the single terrain/planting wear artifact. */
struct FAcBiomeArtifactGenerationV2
{
	FAcBiomeDigest Identity;
	uint64 RuntimeGeneration = 0;
	FAcBiomeDigest TownWearIdentity;
	bool IsValid() const { return !Identity.IsZero() && RuntimeGeneration != 0; }
};

struct FBiomeSurfaceResponseRegistrationV1
{
	FAcBiomeArtifactGenerationV2 Artifact;
	uint64 StableGroupKey = 0;
	uint32 LandblockWord = 0;
	uint64 StreamGeneration = 0;
	int64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	EAcBiomeResponseClass ResponseClass = EAcBiomeResponseClass::Rigid;
	uint8 CustomDataFloatCount = 0;
	TArray<FAcBiomeDigest> PlacementKeys;
};

struct FBiomeSurfaceResponseHandleV1
{
	FAcBiomeDigest ArtifactIdentity;
	uint64 StableGroupKey = 0;
	uint64 StreamGeneration = 0;
	int64 PresentationGeneration = 0;
	uint64 EnvironmentStateGeneration = 0;
	uint64 RegistrationSerial = 0;

	bool IsValid() const
	{
		return !ArtifactIdentity.IsZero() && StableGroupKey != 0 && StreamGeneration != 0 &&
			EnvironmentStateGeneration != 0 && RegistrationSerial != 0;
	}
};

struct FAcBiomeSurfaceResponseStatusV1
{
	uint32 RegisteredGroupCount = 0;
	uint32 RegisteredPlacementCount = 0;
	uint32 MicroHistoryCount = 0;
	uint32 MesoHistoryCount = 0;
	uint64 DuplicateRegisterRejectCount = 0;
	uint64 InvalidRegisterRejectCount = 0;
	uint64 StaleUnregisterRejectCount = 0;
	uint64 GenerationInvalidationCount = 0;
	uint64 RegistrationCapRejectCount = 0;
	uint64 MicroHistoryEvictionCount = 0;
	uint64 MesoHistoryFallbackCount = 0;
};

/**
 * ADR 0030 P3 added-HISM identity and history owner. This table is deliberately separate
 * from ADR 0016's fixed 16,384-entry retail placement history.
 */
class ACBRIDGE_API FAcBiomeSurfaceResponseRegistryV1 final
{
public:
	static constexpr uint32 CustomDataSchemaFloats = 3;
	// One group per biome HISM component. Covers Ultra's 7x7 resident window at the 128-component
	// block ceiling (6,272); at 1,536 a dense window filled the table and later blocks went bare.
	static constexpr uint32 MaxRegisteredGroups = 8192;
	static constexpr uint32 MaxRegisteredPlacements = 16384;
	static constexpr uint32 MaxMicroHistoryGroups = 1024;
	static constexpr uint32 MaxMesoHistoryPlacements = 4096;

	/** Same immutable identity retains history; a different accepted closure expires it. */
	void BeginArtifact(const FAcBiomeArtifactGenerationV2& Artifact);
	/** Advances RuntimeGeneration for the same immutable artifact without dropping live handles. */
	void AdvanceRuntimeGeneration(uint64 RuntimeGeneration);
	/** Invalidates live handles only. Histories remain dormant across presentation switches. */
	void BeginEnvironment(int64 PresentationGeneration, uint64 EnvironmentStateGeneration);
	bool Register(const FBiomeSurfaceResponseRegistrationV1& Registration,
		FBiomeSurfaceResponseHandleV1& OutHandle, FString& OutError);
	bool Unregister(const FBiomeSurfaceResponseHandleV1& Handle);
	/** Off/Classic release live placement tables while keeping bounded dormant history. */
	void ReleaseRegistrations();
	/** Full world/bridge epoch teardown clears response history and live handles. */
	void ResetWorld();

	bool AdvanceMicroHistory(const FBiomeSurfaceResponseHandleV1& Handle,
		float Target01, float Dt, float& OutHistory01);
	bool AdvanceMesoHistory(const FBiomeSurfaceResponseHandleV1& Handle,
		const FAcBiomeDigest& PlacementKey, float Target01, float Dt,
		float& OutHistory01, bool& bOutAggregateFallback);
	const FAcBiomeSurfaceResponseStatusV1& GetStatus() const { return Status; }
	uint64 GetEnvironmentStateGeneration() const { return ActiveEnvironmentStateGeneration; }
	int64 GetPresentationGeneration() const { return ActivePresentationGeneration; }

private:
	struct FRegistrationRecord
	{
		FBiomeSurfaceResponseRegistrationV1 Registration;
		FBiomeSurfaceResponseHandleV1 Handle;
		float EvictedMicroHistory01 = 0.0f;
		bool bMicroHistoryEvicted = false;
	};
	struct FHistoryRecord
	{
		float History01 = 0.0f;
	};

	static bool SameIdentity(const FAcBiomeDigest& A, const FAcBiomeDigest& B);
	static bool IsCanonicalPlacementTable(const TArray<FAcBiomeDigest>& Keys);
	static float AdvanceHistory(float Current, float Target, float Dt);
	bool Resolve(const FBiomeSurfaceResponseHandleV1& Handle,
		const FRegistrationRecord*& OutRecord) const;
	/** Recounts every registered placement: only for a whole-table change, never per registration (#9462). */
	void RefreshCounts();
	void RefreshTableCounts();

	FAcBiomeArtifactGenerationV2 ActiveArtifact;
	int64 ActivePresentationGeneration = 0;
	uint64 ActiveEnvironmentStateGeneration = 0;
	uint64 NextRegistrationSerial = 1;
	TMap<uint64, FRegistrationRecord> Registrations;
	TMap<uint64, FHistoryRecord> MicroHistory;
	TMap<FAcBiomeDigest, FHistoryRecord> MesoHistory;
	FAcBiomeSurfaceResponseStatusV1 Status;
};

struct FAcBiomeDeformationStampV1
{
	uint32 SourceObjectId = 0;
	uint64 ObjectEpoch = 0;
	FVector CenterAbsoluteCm = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	float RadiusCm = 0.0f;
	float Strength01 = 0.0f;
	float RemainingSeconds = 0.0f;
	bool bPlayer = false;
};

/** Bounded, recoverable presentation field. It never writes snow, water, physics, or gameplay. */
class ACBRIDGE_API FAcBiomeDeformationFieldV1 final
{
public:
	static constexpr uint32 MaxPlayerStampsPerFrame = 1;
	static constexpr uint32 MaxCreatureStampsPerFrame = 8;
	static constexpr uint32 MaxRetainedStamps = 32;
	static constexpr uint32 MaxShaderStamps = 4;

	void Update(const FAcEnvironmentPresentationState& Environment,
		const FAcEnvironmentContactFrame& Contacts, bool bReducedMotion, float Dt);
	void Reset();
	const FVector2D& GetWind() const { return Wind; }
	void GetShaderStamps(TArray<FAcBiomeDeformationStampV1>& Out) const;
	uint64 GetFieldEpoch() const { return FieldEpoch; }
	uint64 GetConsumedContactGeneration() const { return ConsumedContactGeneration; }
	int32 GetStampCount() const { return Stamps.Num(); }
	bool IsReducedMotion() const { return bReduced; }

private:
	void AdvanceEpoch();
	FVector2D Wind = FVector2D::ZeroVector;
	TArray<FAcBiomeDeformationStampV1> Stamps;
	FPresentationSourceEpochV1 ActiveSourceEpoch;
	uint64 ActiveWorldEpoch = 0;
	uint64 ConsumedContactGeneration = 0;
	uint64 FieldEpoch = 1;
	bool bReduced = false;
	bool bWasValid = false;
};

/** Domain-separated digest of the accepted pair/bounds and provider-pack identity. */
ACBRIDGE_API FAcBiomeDigest AcMakeBiomeResponseArtifactIdentity(
	const FAcBiomeArtifactIdentities& Identities, const FAcBiomeDigest& DynamicBoundsIdentity,
	const FString& ProviderCandidateIdentity);

/** Canonical semantic history key; deliberately excludes rendition and runtime cost fields. */
ACBRIDGE_API uint64 AcMakeBiomeResponseGroupKey(uint32 Landblock,
	const FAcBiomeDigest& ZoneId, EAcBiomeDressingLayer Layer,
	const FString& SpeciesSemanticTarget, EAcBiomeResponseClass ResponseClass);
