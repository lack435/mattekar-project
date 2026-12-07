#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"

struct FAcWaterDigest
{
	TStaticArray<uint8, 32> Bytes{};

	bool IsZero() const;
	bool operator==(const FAcWaterDigest& Other) const;
	bool operator<(const FAcWaterDigest& Other) const;
	friend uint32 GetTypeHash(const FAcWaterDigest& Digest);
};

struct FAcWaterArtifactIdentities
{
	FAcWaterDigest Source;
	FAcWaterDigest Registry;
	FAcWaterDigest Classifier;
	FAcWaterDigest Mesher;
	FAcWaterDigest Recipe;

	bool operator==(const FAcWaterArtifactIdentities& Other) const;
};

struct FAcWaterTilePayload
{
	FAcWaterDigest TileId;
	FAcWaterDigest RegionId;
	uint32 FirstVertex = 0;
	uint32 VertexCount = 0;
	uint32 FirstTriangle = 0;
	uint32 TriangleCount = 0;
	uint64 VertexOffset = 0;
	uint64 VertexBytes = 0;
	uint64 TriangleOffset = 0;
	uint64 TriangleBytes = 0;
	uint64 SeamOffset = 0;
	uint64 SeamBytes = 0;
	uint64 FlowOffset = 0;
	uint64 FlowBytes = 0;

	uint64 TotalBytes() const
	{
		return VertexBytes + TriangleBytes + SeamBytes + FlowBytes;
	}
};

struct FAcWaterOwnershipRegionV1
{
	FAcWaterDigest RegionId;
	FAcWaterDigest BodyId;
	FAcWaterDigest TileId;
	FAcWaterDigest MaskDigest;
	uint32 SourceLandblock = 0;
	uint32 BodyIndex = 0;
	uint32 RegionIndex = 0;
	uint32 TileIndex = 0;
	uint32 FirstSample = 0;
	// ADR 0031 v1 body class (1..7, or 255 Unknown), retained from the owning ACWB body so the
	// runtime can select a per-body wave recipe (P3A). Read-only projection; not a format field.
	uint8 BodyClass = 0;
};

/** Exact immutable ACWM sample plane for one runtime ownership landblock. */
struct FAcWaterMaskRegionV1
{
	FAcWaterDigest RegionId;
	FAcWaterDigest BodyId;
	uint32 SourceLandblock = 0;
	uint32 BoundLandblock = 0;
	uint32 GridSide = 0;
	int32 MinimumXcm = 0;
	int32 MinimumYcm = 0;
	int32 MaximumXcm = 0;
	int32 MaximumYcm = 0;
	TArray<uint8> Coverage;
	TArray<uint8> Validity;
	TArray<uint8> RouteBoundary;
	// ADR 0031 P4A: the per-sample bank bit (inside the 2,400 cm bank band). Already parsed and
	// validated during ACWM read; retained here so the underwater base-boundary gate can exclude
	// near-shore camera samples. Read-retain, not a format field.
	TArray<uint8> Bank;
	// ADR 0031 P4B: the per-region bank band (cm, <= 19200) and a per-sample shore distance
	// normalized over the effective foam range for shore foam. ShoreBand: 0 = at the shoreline
	// (foam peak), 255 = far/open or land-side (no foam). Read-retain, not format fields.
	uint32 BankBandCm = 0;
	TArray<uint8> ShoreBand;
};

/** Strict, immutable ACWB/ACWT v1 pair. Registry/mask closure is owned by the group below. */
class ACBRIDGE_API FAcWaterArtifactPair final
{
public:
	static TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> AcwbBytes, TConstArrayView<uint8> AcwtBytes,
		FString& OutError);

	const FAcWaterArtifactIdentities& GetIdentities() const { return Identities; }
	const FAcWaterDigest& GetAcwbArtifactIdentity() const { return AcwbArtifactIdentity; }
	const FAcWaterDigest& GetAcwtArtifactIdentity() const { return AcwtArtifactIdentity; }
	const FAcWaterTilePayload* FindTile(const FAcWaterDigest& TileId) const;
	const FAcWaterOwnershipRegionV1* FindOwnershipRegion(
		const FAcWaterDigest& RegionId) const;
	const TArray<FAcWaterOwnershipRegionV1>& GetOwnershipRegions() const
	{
		return OwnershipRegions;
	}
	void GetTileIds(TArray<FAcWaterDigest>& OutTileIds) const;
	int32 GetTileCount() const { return Tiles.Num(); }

private:
	FAcWaterArtifactPair() = default;
	FAcWaterArtifactIdentities Identities;
	FAcWaterDigest AcwbArtifactIdentity;
	FAcWaterDigest AcwtArtifactIdentity;
	TMap<FAcWaterDigest, FAcWaterTilePayload> Tiles;
	TArray<FAcWaterOwnershipRegionV1> OwnershipRegions;
	TMap<FAcWaterDigest, int32> OwnershipRegionIndices;
};

/** Strict immutable ACWR v1 registry. Source-policy review remains an offline concern. */
class ACBRIDGE_API FAcWaterRegistryArtifact final
{
public:
	const FAcWaterDigest& GetArtifactIdentity() const { return ArtifactIdentity; }
	int32 GetSemanticKeyCount() const { return SemanticKeyCount; }
	int32 GetEntryCount() const { return EntryCount; }
	int32 GetOverrideCount() const { return OverrideCount; }

private:
	friend class FAcWaterArtifactGroup;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcWaterArtifactPairTest;
#endif

	static TSharedPtr<const FAcWaterRegistryArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> AcwrBytes,
		const FAcWaterArtifactIdentities& LocalIdentities,
		FString& OutError);

	FAcWaterRegistryArtifact() = default;
	FAcWaterDigest ArtifactIdentity;
	int32 SemanticKeyCount = 0;
	int32 EntryCount = 0;
	int32 OverrideCount = 0;
};

/** Strict immutable ACWM v1 routing mask bound to one validated ACWB index. */
class ACBRIDGE_API FAcWaterMaskArtifact final
{
public:
	static TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Parse(
		const FAcWaterArtifactPair& Index, TConstArrayView<uint8> AcwmBytes,
		FString& OutError);

	const FAcWaterDigest& GetArtifactIdentity() const { return ArtifactIdentity; }
	bool ContainsRegion(const FAcWaterDigest& RegionId) const;
	void GetRegionIds(TArray<FAcWaterDigest>& OutRegionIds) const;
	const FAcWaterMaskRegionV1* FindRegion(const FAcWaterDigest& RegionId) const;
	const FAcWaterMaskRegionV1* FindRegionByLandblock(uint32 BoundLandblock) const;
	bool ResolveOwnershipRegion(const FVector& AbsoluteUePositionCm,
		FAcWaterDigest& OutRegionId) const;
	// ADR 0031 P4A underwater base-boundary gate. Samples the ownership region containing the
	// absolute-UE cm position and returns conservative coverage/validity/bank over the bilinear
	// cell neighbourhood: OutCoverage is the MIN, OutValidity the AND, OutBank the OR across the
	// sampled cell and its +X/+Y/+XY neighbours (fail-closed: a sub-cell shore/mixed/bank boundary
	// yields a non-full coverage, cleared validity, or set bank). Returns false if the position is
	// outside the region's bounds or the region id is unknown.
	bool SampleRegion(const FAcWaterDigest& RegionId, const FVector& AbsoluteUePositionCm,
		uint8& OutCoverage, uint8& OutValidity, uint8& OutBank) const;

private:
	FAcWaterMaskArtifact() = default;
	FAcWaterDigest ArtifactIdentity;
	TArray<FAcWaterMaskRegionV1> Regions;
	TMap<FAcWaterDigest, int32> RegionById;
	TMap<uint32, int32> RegionByLandblock;
};

/** Immutable dependency closure for one exact ACWR/ACWB/ACWT/ACWM v1 generation. */
class ACBRIDGE_API FAcWaterArtifactGroup final
{
public:
	static constexpr uint64 MaximumGroupBytes = 512ull * 1024ull * 1024ull;

	static TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> AcwrBytes,
		TConstArrayView<uint8> AcwbBytes,
		TConstArrayView<uint8> AcwtBytes,
		TConstArrayView<uint8> AcwmBytes,
		FString& OutError);
	/** Pure pre-read aggregate bound used before allocating the four input buffers. */
	static bool ExceedsStagingByteCap(
		uint64 AcwrBytes, uint64 AcwbBytes, uint64 AcwtBytes, uint64 AcwmBytes);

	const FAcWaterRegistryArtifact& GetRegistry() const { return *Registry; }
	const FAcWaterArtifactPair& GetIndexAndTiles() const { return *IndexAndTiles; }
	const FAcWaterMaskArtifact& GetMask() const { return *Mask; }
	TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> GetMaskShared() const
	{
		return Mask;
	}

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcWaterArtifactPairTest;
#endif

	FAcWaterArtifactGroup() = default;
	TSharedPtr<const FAcWaterRegistryArtifact, ESPMode::ThreadSafe> Registry;
	TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> IndexAndTiles;
	TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Mask;
};

struct FAcWaterTileStagePlan
{
	FAcWaterDigest AcwrArtifactIdentity;
	FAcWaterDigest AcwbArtifactIdentity;
	FAcWaterDigest AcwtArtifactIdentity;
	FAcWaterDigest AcwmArtifactIdentity;
	TArray<FAcWaterTilePayload> Tiles;
	uint64 AsyncBytes = 0;
};

/** Pure pre-provider plan: canonical requests, bounded read count, and bounded bytes. */
class ACBRIDGE_API FAcWaterTileStagePlanner final
{
public:
	static constexpr int32 MaximumPendingTiles = 64;
	static constexpr uint64 MaximumAsyncBytes = 256ull * 1024ull * 1024ull;

	static bool Build(
		const FAcWaterArtifactGroup& Artifacts,
		TConstArrayView<FAcWaterDigest> RequestedTiles,
		FAcWaterTileStagePlan& OutPlan, FString& OutError);
};
