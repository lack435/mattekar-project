#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"

enum class EAcBiomeDressingBlockStatus : uint8
{
	Complete = 1,
	DeliberatelySparse = 2,
	ExclusionIncomplete = 3,
	FailedEmpty = 4,
};

enum class EAcBiomeDressingLayer : uint8
{
	Micro = 1,
	Meso = 2,
};

enum class EAcBiomeResponseClass : uint8
{
	Rigid = 0,
	MicroAggregate = 1,
	MesoPlacement = 2,
};

namespace AcBiomePlacementFlags
{
	inline constexpr uint32 Required = 1u << 0;
	inline constexpr uint32 FineStaticClearance = 1u << 1;
	inline constexpr uint32 RemasteredOnly = 1u << 2;
	inline constexpr uint32 FineTownClearance = 1u << 3;
	inline constexpr uint32 KnownMask = Required | FineStaticClearance | RemasteredOnly | FineTownClearance;
}

namespace AcBiomeExclusionBits
{
	constexpr uint32 Static = 1u << 2;
}

namespace AcBiomePlacementContract
{
	inline bool SurfaceTiltValid(const FString& Species, int16 Pitch, int16 Roll)
	{
		// Existing turns retain their encoding. Wall relief admits faces up to 80 degrees;
		// ground dressing retains the 45-degree bound.
		const int32 Limit = Species.StartsWith(TEXT("species/volcanic-wall-"), ESearchCase::CaseSensitive)
			? 7282 : 4096;
		return FMath::Abs(static_cast<int32>(Pitch)) <= Limit && FMath::Abs(static_cast<int32>(Roll)) <= Limit;
	}

	inline constexpr bool FlagsValid(uint32 Flags, EAcBiomeDressingLayer Layer)
	{
		const bool bFine = (Flags & AcBiomePlacementFlags::FineStaticClearance) != 0;
		const bool bTown = (Flags & AcBiomePlacementFlags::FineTownClearance) != 0;
		const bool bRemastered = (Flags & AcBiomePlacementFlags::RemasteredOnly) != 0;
		return (Flags & ~AcBiomePlacementFlags::KnownMask) == 0 &&
			(!bFine || (Layer == EAcBiomeDressingLayer::Micro && bRemastered)) &&
			(!bTown || (!bFine && Layer == EAcBiomeDressingLayer::Micro && bRemastered)) &&
			(!bRemastered || bFine || bTown);
	}

    /** Legacy read-only compatibility for pre-#9829 Local ACBD artifacts still on disk until
     *  Setup regenerates them; no producer emits FineTownClearance anymore, and SelectBlockPlacements
     *  ignores any legacy rows carrying it. */
    inline bool TownScopeValid(uint32 Flags, uint32 SchemaRevision, uint32 Landblock,
        const FString& Species)
    {
        return (Flags & AcBiomePlacementFlags::FineTownClearance) == 0 ||
            (SchemaRevision == 3 && Landblock == 0xA9B4 &&
                (Species == TEXT("species/terrain-outcrop-a9b4") || Species == TEXT("species/short-grass")));
    }

	inline constexpr bool AllowsExcludedParent(uint32 Flags, uint32 ExclusionBits)
	{
		return ((Flags & AcBiomePlacementFlags::FineStaticClearance) != 0 &&
			ExclusionBits == AcBiomeExclusionBits::Static) ||
            ((Flags & AcBiomePlacementFlags::FineTownClearance) != 0 &&
                (ExclusionBits & ~((1u << 1) | (1u << 2) | (1u << 5))) == 0);
	}

	inline constexpr bool IsAdmitted(uint32 Flags, bool bRemasteredOnlyAdmitted)
	{
		return (Flags & AcBiomePlacementFlags::RemasteredOnly) == 0 ||
			bRemasteredOnlyAdmitted;
	}
}

enum class EAcBiomeDynamicBoundShape : uint8
{
	Circle = 1,
	Capsule = 2,
};

struct FAcBiomeDigest
{
	TStaticArray<uint8, 32> Bytes{};

	bool IsZero() const;
	bool operator==(const FAcBiomeDigest& Other) const;
	bool operator<(const FAcBiomeDigest& Other) const;
	friend uint32 GetTypeHash(const FAcBiomeDigest& Digest);
};

struct FAcBiomeDressingPlacement
{
	FAcBiomeDigest ZoneId;
	FAcBiomeDigest PlacementKey;
	FAcBiomeDigest QualityRank;
	FString ProfileKey;
	FString SpeciesKey;
	uint32 Landblock = 0;
	EAcBiomeDressingLayer Layer = EAcBiomeDressingLayer::Micro;
	uint32 CandidateCellX = 0;
	uint32 CandidateCellY = 0;
	int32 LocalXcm = 0;
	int32 LocalYcm = 0;
	int32 LocalZcm = 0;
	uint32 ScaleQ16_16 = 0;
	int16 YawTurnI16 = 0;
	int16 PitchTurnI16 = 0;
	int16 RollTurnI16 = 0;
	EAcBiomeResponseClass ResponseClass = EAcBiomeResponseClass::Rigid;
	uint32 Flags = 0;
	/** ACBD's existing schema field. */
	uint32 SchemaRevision = 1;
	float Variation01 = 0.0f;
	/** The ACBK kit a world family row came from (its kit table index); INDEX_NONE otherwise. */
	int32 FamilyKitIndex = INDEX_NONE;
	/** ADR 0049 runtime ground-cover fields the block planner sampled at this placement:
	 *  whole-instance scale, vertical scale, and the share of the runtime-derived height spread
	 *  kept. Neutral (1) unless a region steers the placement's kit. */
	float FieldScale = 1.0f;
	float FieldHeight = 1.0f;
	float FieldHeightVariation = 1.0f;
	/** ADR 0049 signed shade offset the dressing material applies (0: unchanged). */
	float FieldTint = 0.0f;
	/** ADR 0049 `kit/temperate-meadow.clump_share`: the lawn clump mesh (AcBiomeLawnClumps) the
	 *  planner chose for a meadow grass tuft, or INDEX_NONE for the species' own mesh. */
	int32 ClumpVariant = INDEX_NONE;

	/** Town wear (ACBW) the planner sampled at this placement: 0 outside an approved town. */
	float FieldWear = 0.0f;

	/** Whether town wear clears this placement: Micro ground cover only (never a town-clearance
	 *  prop), on a key-stable grain, so a worn path thins continuously. */
	bool IsWornAway(float Wear) const;
	/** Compose local yaw around the exact authored surface tilt encoded by ACBD; FieldWear lowers
	 *  ground cover toward worn ground. */
	FTransform MakeLocalTransform() const;
};

struct FAcBiomeDressingBlock
{
	uint32 Landblock = 0;
	EAcBiomeDressingBlockStatus Status = EAcBiomeDressingBlockStatus::FailedEmpty;
	TArray<FAcBiomeDressingPlacement> Placements;
};

struct FAcBiomeArtifactIdentities
{
	FAcBiomeDigest Source;
	FAcBiomeDigest Input;
	FAcBiomeDigest Registry;
	FAcBiomeDigest Bounds;
	FAcBiomeDigest Water;
	FAcBiomeDigest Exclusion;
	FAcBiomeDigest Classifier;
	FAcBiomeDigest Recipe;
	FAcBiomeDigest Producer;

	bool MatchesExceptExclusion(const FAcBiomeArtifactIdentities& Other) const;
};

struct FAcBiomeDynamicBoundTransform
{
	int64 WorldXcm = 0;
	int64 WorldYcm = 0;
	int32 WorldZcm = 0;
	/** Radians counter-clockwise about +Z in AC space; this is not a UE-space yaw. */
	double YawRadians = 0.0;
	double UniformScale = 1.0;
	bool bUpright = false;
};

struct FAcBiomeDynamicWorldBound
{
	EAcBiomeDynamicBoundShape Shape = EAcBiomeDynamicBoundShape::Circle;
	int64 StartXcm = 0;
	int64 StartYcm = 0;
	int64 EndXcm = 0;
	int64 EndYcm = 0;
	uint32 RadiusCm = 0;
	int32 MinimumZcm = 0;
	int32 MaximumZcm = 0;
};

struct FAcBiomeDynamicBound
{
	FString SemanticKey;
	FAcBiomeDigest SemanticKeyDigest;
	FAcBiomeDigest BoundId;
	int32 CenterXcm = 0;
	int32 CenterYcm = 0;
	int32 CenterZcm = 0;
	int32 EndpointAXcm = 0;
	int32 EndpointAYcm = 0;
	int32 EndpointBXcm = 0;
	int32 EndpointBYcm = 0;
	int32 MinimumZcm = 0;
	int32 MaximumZcm = 0;
	uint32 RadiusCm = 0;
	EAcBiomeDynamicBoundShape Shape = EAcBiomeDynamicBoundShape::Circle;
	FAcBiomeDigest SourceMeshIdentity;
	uint32 ProducerRevision = 0;
	uint32 ReviewRevision = 0;

	/** Pure AC-space conversion; callers supply the active planner coordinate cap. */
	bool TransformToWorld(const FAcBiomeDynamicBoundTransform& Transform,
		int64 MaximumCoordinateMagnitudeCm, FAcBiomeDynamicWorldBound& OutBound,
		FString& OutError) const;
};

/** Strict standalone ACBO v1 reader. It owns no ADR 0028 provider or runtime activation. */
class ACBRIDGE_API FAcBiomeDynamicBoundsArtifact final
{
public:
	static TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);

	const FAcBiomeDynamicBound* FindBySemanticKey(const FString& SemanticKey) const;
	const FAcBiomeDynamicBound* FindByBoundId(const FAcBiomeDigest& BoundId) const;
	const FAcBiomeDigest& GetSourceIdentity() const { return SourceIdentity; }
	const FAcBiomeDigest& GetMeshCatalogIdentity() const { return MeshCatalogIdentity; }
	const FAcBiomeDigest& GetArtifactIdentity() const { return ArtifactIdentity; }
	uint32 GetProducerRevision() const { return ProducerRevision; }
	int32 GetRecordCount() const { return Bounds.Num(); }

private:
	FAcBiomeDigest SourceIdentity;
	FAcBiomeDigest MeshCatalogIdentity;
	FAcBiomeDigest ArtifactIdentity;
	uint32 ProducerRevision = 0;
	TArray<FAcBiomeDynamicBound> Bounds;
	TMap<FAcBiomeDigest, int32> IndexBySemanticKeyDigest;
	TMap<FAcBiomeDigest, int32> IndexByBoundId;
};

struct FAcBiomeExclusionCell
{
	uint32 Landblock = 0;
	uint16 X = 0;
	uint16 Y = 0;
	uint32 ZoneIndex = 0;
	uint32 ExclusionBits = 0;
	uint32 WaterCoverage = 0;
	uint32 Flags = 0;
	FAcBiomeDigest ZoneId;
};

struct FAcBiomeExclusionBlock
{
	uint32 Landblock = 0;
	EAcBiomeDressingBlockStatus Status = EAcBiomeDressingBlockStatus::FailedEmpty;
	TArray<FAcBiomeExclusionCell> Cells;
};

/** Strict standalone ACBX v1 reader; it owns no provider or runtime activation. */
class ACBRIDGE_API FAcBiomeExclusionArtifact final
{
public:
	static TSharedPtr<const FAcBiomeExclusionArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);

	const FAcBiomeExclusionBlock* FindBlock(uint32 Landblock) const;
	const FAcBiomeArtifactIdentities& GetIdentities() const { return Identities; }
	const FAcBiomeDigest& GetArtifactIdentity() const { return ArtifactIdentity; }

private:
	FAcBiomeArtifactIdentities Identities;
	FAcBiomeDigest ArtifactIdentity;
	TMap<uint32, FAcBiomeExclusionBlock> Blocks;
};

/** Emitted species dropped because the active provider no longer binds them (#9878). */
struct ACBRIDGE_API FAcBiomeUnboundSpeciesSummary
{
	TMap<FString, int32> PlacementCountsBySpecies;
	int32 AdmittedPlacementCount = 0;
	int32 DroppedPlacementCount = 0;
};

/**
 * Immutable ADR 0030 ACBD v1 reader. Parse is input-size-bounded and safe to run away
 * from the game thread. It validates the complete internal envelope before exposing a
 * block; ACBX/provider dependency closure remains the caller's ADR 0028 responsibility.
 */
class ACBRIDGE_API FAcBiomeDressingArtifact final
{
public:
	static constexpr int32 P2MaximumProviderCoverageLandblocks = 4096;
	// Whole-corpus validation, not the live streaming population. Holtburg's
	// Expanded Holtburg plus the other biome recipes currently emits about 325k rows.
	static constexpr int32 P2MaximumProviderCoveragePlacements = 524'288;

	static TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);

	const FAcBiomeDressingBlock* FindBlock(uint32 Landblock) const;
	void GetLandblocks(TArray<uint32>& OutLandblocks) const;
	const FAcBiomeDigest& GetSourceIdentity() const { return SourceIdentity; }
	const FAcBiomeDigest& GetExclusionIdentity() const { return ExclusionIdentity; }
	const FAcBiomeArtifactIdentities& GetIdentities() const { return Identities; }
	int32 GetPlacementCount() const { return PlacementCount; }
	/** Bounded whole-artifact check used before a provider candidate becomes commit-ready.
	 *  Rejects budget/structural errors and artifacts where zero admitted placements match any
	 *  bound species; partial unbound species are reported in OutUnbound so the caller can drop
	 *  only those placements with a warning instead of blanking the whole world. */
	bool ValidateSpeciesCoverage(
		TConstArrayView<FString> BoundSpeciesKeys,
		bool bRemasteredOnlyAdmitted,
		int32 MaximumLandblocks,
		int32 MaximumPlacements,
		FString& OutError,
		FAcBiomeUnboundSpeciesSummary* OutUnbound = nullptr) const;

private:
	FAcBiomeDigest SourceIdentity;
	FAcBiomeDigest ExclusionIdentity;
	FAcBiomeArtifactIdentities Identities;
	TMap<uint32, FAcBiomeDressingBlock> Blocks;
	int32 PlacementCount = 0;
};

/** Pair accepted only after ACBX semantics and exact ACBD dependency closure validate. */
class ACBRIDGE_API FAcBiomePreparedArtifacts final
{
public:
	static TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> AcbxBytes, TConstArrayView<uint8> AcbdBytes,
		FString& OutError);

	const TSharedPtr<const FAcBiomeExclusionArtifact, ESPMode::ThreadSafe>& GetExclusion() const
	{
		return Exclusion;
	}
	const TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe>& GetDressing() const
	{
		return Dressing;
	}

private:
	FAcBiomePreparedArtifacts() = default;
	TSharedPtr<const FAcBiomeExclusionArtifact, ESPMode::ThreadSafe> Exclusion;
	TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Dressing;
};
