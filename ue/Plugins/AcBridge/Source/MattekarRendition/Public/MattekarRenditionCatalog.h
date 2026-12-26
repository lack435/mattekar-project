#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "MattekarRepresentationPlanning.h"

class UObject;

/** Counts from one fully bounds-checked ADR 0028 MTRD v1 catalog. */
struct MATTEKARRENDITION_API FMattekarRenditionCatalogSummary
{
	uint16 SchemaVersion = 0;
	uint64 FileBytes = 0;
	TArray<uint32> SectionCounts;
	TArray<FString> Strings;
	TArray<TArray<uint8>> CanonicalKeys;
	TArray<uint32> PathReferences;
	TArray<uint32> ProvenanceCounts;
	TArray<uint8> FamilyRenditionMasks;
	/** Raw validated MattekarCompositeKeyV1 preimages, indexed like CanonicalKeys. */
	TArray<TArray<uint8>> CompositePreimages;

	/** Validated runtime fields retained for provider-plan construction. */
	struct FRuntimeRecord
	{
		TArray<uint8, TInlineAllocator<32>> CandidateCoreId;
		uint32 PayloadKeyIndex = 0;
		uint32 TargetKeyIndex = 0;
		uint32 ProvidesContractStringIndex = 0;
		uint32 ProvidesContractRevision = 0;
		uint32 ExpectedClassIndex = 0;
		uint32 FirstPathReference = 0;
		uint16 PathCount = 0;
		uint8 Family = 0;
		uint8 Rendition = 0;
		uint8 Coverage = 0;
		uint8 Relation = 0;
		uint8 CoverageRole = 0;
		uint32 BundleMemberCount = 0;
		uint32 DependencyCount = 0;
		TArray<uint8, TInlineAllocator<32>> RecordCoreId;
	};

	struct FRuntimeBundleMember
	{
		uint32 RecordIndex = 0;
		uint8 Kind = 0;
		uint8 CoverageRole = 0;
	};

	struct FRuntimeDependency
	{
		uint32 BundleKeyIndex = 0;
		uint32 LabelStringIndex = 0;
		uint8 MinimumRendition = 0;
		uint8 MaximumRendition = 0;
	};

	struct FRuntimeCompatibility
	{
		uint8 Requested[8] = {};
		uint8 Effective[8] = {};
	};

	/** One validated logical bundle candidate retained for whole-snapshot planning. */
	struct FRuntimeCandidate
	{
		TArray<uint8, TInlineAllocator<32>> CandidateCoreId;
		uint32 BundleKeyIndex = 0;
		uint32 RecipeStringIndex = 0;
		uint32 RecipeRevision = 0;
		uint8 Rendition = 0;
		uint8 FamilyMask = 0;
		uint8 Coverage = 0;
		uint8 Fallback = 0;
		TArray<FRuntimeBundleMember> Members;
		TArray<FRuntimeDependency> Dependencies;
		TArray<FRuntimeCompatibility> Compatibility;
	};

	TArray<FRuntimeRecord> RuntimeRecords;
	TArray<FRuntimeCandidate> RuntimeCandidates;
	/** Schema-v2 representation closures, bound one-for-one to RuntimeCandidates. */
	TArray<FMattekarCandidateRepresentationsV2> RepresentationCandidates;
};

/** Validated identity fields from one strict rendition_pack.json v1 envelope. */
struct MATTEKARRENDITION_API FMattekarRenditionEnvelopeSummary
{
	uint16 SchemaVersion = 0;
	FString PackId;
	uint8 Role = 0;
	uint32 ContentContractMin = 0;
	uint32 ContentContractMax = 0;
	FString PackContentId;
	FString CatalogHash;
	FString ArtifactTableHash;
};

struct MATTEKARRENDITION_API FMattekarRenditionFileSlotSummary
{
	FString Name;
	uint64 Bytes = 0;
	FString Sha256;
};

enum class EMattekarRenditionAuthorityMode : uint8
{
	BaseOnly = 0,
	LocalOnly = 1,
	PreferBaseAllowLocal = 2,
	PreferLocalAllowBase = 3,
	DevelopmentOnly = 4,
	PreferDevelopmentAllowBase = 5,
	PreferDevelopmentAllowLocal = 6,
};

struct MATTEKARRENDITION_API FMattekarRenditionAuthorityScope
{
	uint8 Namespace = 0;
	uint8 Kind = 0;
	uint8 Family = 0;
	uint8 Rendition = 0;
	EMattekarRenditionAuthorityMode Mode = EMattekarRenditionAuthorityMode::BaseOnly;
	bool bHasKind = false;
};

struct MATTEKARRENDITION_API FMattekarRenditionAuthorityExact
{
	TArray<uint8> TargetKey;
	uint8 Family = 0;
	uint8 Rendition = 0;
	EMattekarRenditionAuthorityMode Mode = EMattekarRenditionAuthorityMode::BaseOnly;
};

/** Parsed Base policy used to authorize one provider role for a semantic target. */
struct MATTEKARRENDITION_API FMattekarRenditionAuthorityPolicySummary
{
	uint32 ContentContractRevision = 0;
	TArray<FMattekarRenditionAuthorityScope> ScopeDefaults;
	TArray<FMattekarRenditionAuthorityExact> ExactOverrides;

	/** Returns -1 when the provider role is denied, otherwise preference 0 or 1. */
	int32 EvaluateProvider(
		TArrayView<const uint8> TargetKey, uint8 Family, uint8 Rendition,
		uint8 ProviderRole, bool bAllowDevelopmentPreview) const;
};

struct MATTEKARRENDITION_API FMattekarBaseManifestSummary
{
	uint32 ContentContractRevision = 0;
	FString PackId;
	FString ContentId;
	/** Recomputed from the manifest's complete container and loose-artifact rows. */
	FString ArtifactTableHash;
	FMattekarRenditionFileSlotSummary Envelope;
	FMattekarRenditionFileSlotSummary Catalog;
	FMattekarRenditionFileSlotSummary Authority;
	FMattekarRenditionFileSlotSummary RepresentationPolicy;
};

struct MATTEKARRENDITION_API FMattekarInstallRecordSummary
{
	uint32 AcceptedContractRevision = 0;
	uint64 CommitGeneration = 0;
	bool bComplete = false;
	FString PackId;
	FString ContentId;
	FMattekarRenditionFileSlotSummary Envelope;
	FMattekarRenditionFileSlotSummary Catalog;
};

struct MATTEKARRENDITION_API FMattekarActiveRecordSummary
{
	uint64 CommitGeneration = 0;
	FString SetRelativePath;
	FString InstallRecordPath;
	FString InstallRecordSha256;
	FString PackId;
	FString ContentId;
};

/** ADR 0028 v1 absolute safety ceilings; P1 tuning must stay at or below them. */
struct MATTEKARRENDITION_API FMattekarRenditionLimits
{
	static constexpr uint64 RequestedFamilyCount = 8;
	static constexpr uint64 CompleteFamilyVectors = 6561;
	static constexpr uint64 PlanCacheEntries = 8192;
	static constexpr uint64 TotalCacheEntries = 524288;
	static constexpr uint64 ParticipantCacheEntries = 262144;
	static constexpr uint64 TotalStrongReferenceBytes = 4ull * 1024 * 1024 * 1024;
	static constexpr uint64 ParticipantStrongReferenceBytes = 2ull * 1024 * 1024 * 1024;
	static constexpr uint64 TotalPendingLoads = 8192;
	static constexpr uint64 ParticipantPendingLoads = 2048;
	static constexpr uint64 TotalNegativeEntries = 524288;
	static constexpr uint64 ParticipantNegativeEntries = 262144;
	static constexpr uint64 EvictionEntriesPerTick = 256;
	static constexpr uint64 EvictionBytesPerTick = 64ull * 1024 * 1024;
	static constexpr uint64 GraphNodes = 262144;
	static constexpr uint64 GraphEdges = 1048576;
	static constexpr uint64 GraphDepth = 64;
};

/** Tuned P2 owner budgets. These remain below the absolute v1 ceilings above. */
struct MATTEKARRENDITION_API FMattekarRenditionCacheBudget
{
	uint64 Entries = 4096;
	uint64 StrongReferenceBytes = FMattekarRenditionLimits::ParticipantStrongReferenceBytes;
	uint64 PendingLoads = FMattekarRenditionLimits::ParticipantPendingLoads;
	uint64 NegativeEntries = 4096;
	uint64 EvictionsPerPass = FMattekarRenditionLimits::EvictionEntriesPerTick;
};

struct MATTEKARRENDITION_API FMattekarRenditionCacheUsage
{
	uint64 Entries = 0;
	uint64 StrongReferenceBytes = 0;
	uint64 PendingLoads = 0;
	uint64 NegativeEntries = 0;
};

enum class EMattekarRenditionCachePressure : uint8
{
	None,
	EntryLimit,
	StrongReferenceByteLimit,
	PendingLoadLimit,
	NegativeEntryLimit,
};

namespace Chaos { class FTriangleMeshImplicitObject; }

/** Shared, allocation-free cache admission and identity rules used by migrated owners. */
class MATTEKARRENDITION_API FMattekarRenditionCachePolicy
{
public:
	static EMattekarRenditionCachePressure CheckAdmission(
		const FMattekarRenditionCacheUsage& Usage,
		const FMattekarRenditionCacheUsage& Addition,
		const FMattekarRenditionCacheBudget& Budget = {});
	static uint64 BoundedEvictionCount(
		uint64 CurrentEntries, uint64 TargetEntries,
		const FMattekarRenditionCacheBudget& Budget = {});
	static bool IsReusable(
		const FString& CachedCandidateIdentity, uint64 CachedCatalogEpoch,
		const FString& PlannedCandidateIdentity, uint64 PlannedCatalogEpoch);
	/**
	 * What holding Object keeps in memory. A static mesh's collision is counted from its triangles: outside the editor the
	 * engine writes the whole collision body into memory to size it, 5 to 17 ms for one structure (#9328).
	 */
	static uint64 EstimateStrongReferenceBytes(UObject* Object);
	/** A cooked triangle mesh: position and remap; indices, material, remap, bounds and a share of the tree's nodes. */
	static uint64 EstimateTriangleMeshBytes(const Chaos::FTriangleMeshImplicitObject& Triangles);
};

/** Core-only MTRD parser shared by the future resolver and content bootstrap. */
class MATTEKARRENDITION_API FMattekarRenditionCatalog
{
public:
	static bool ValidateCanonicalAssetKey(
		TArrayView<const uint8> Key,
		FString& OutError);

	static bool Parse(
		TArrayView<const uint8> Bytes,
		FMattekarRenditionCatalogSummary& OutCatalog,
		FString& OutError);

	static bool ParseEnvelope(
		TArrayView<const uint8> EnvelopeBytes,
		TArrayView<const uint8> CatalogBytes,
		uint8 ExpectedRole,
		FMattekarRenditionEnvelopeSummary& OutEnvelope,
		FString& OutError,
		FMattekarRenditionCatalogSummary* OutCatalog = nullptr);
};

/**
 * Field-by-field parsers for the ADR 0028 v1 authority/install/active JSON records.
 * Each mirrors the Python reference (tools/rendition/*.py) and the frozen contract
 * in docs/rendition-authority-v1.md byte-for-byte: strict bounded JSON, canonical
 * checksum preimages, canonical asset-key reconstruction, portable relative names,
 * reserved sidecar names (case-folded), and canonical array ordering.
 *
 * These validate one record's own bytes. Cross-object bind() and multi-record
 * ancestry resolution are the runtime subsystem's job (P1/P4) and are not parsed
 * here; the shared P0 fixtures are all single-record accept/reject cases.
 */
class MATTEKARRENDITION_API FMattekarRenditionRecords
{
public:
	static bool ParseAuthorityPolicy(
		TArrayView<const uint8> Bytes, bool bForShipping, FString& OutError,
		FMattekarRenditionAuthorityPolicySummary* OutSummary = nullptr);
	static bool ParseRepresentationPolicy(
		TArrayView<const uint8> Bytes,
		FString& OutError,
		FMattekarRepresentationPolicyV1* OutPolicy = nullptr);
	static bool ParseBaseManifest(
		TArrayView<const uint8> Bytes,
		FString& OutError,
		FMattekarBaseManifestSummary* OutSummary = nullptr);
	static bool ParseInstallRecord(
		TArrayView<const uint8> Bytes,
		FString& OutError,
		FMattekarInstallRecordSummary* OutSummary = nullptr);
	static bool ParseActiveRecord(
		TArrayView<const uint8> Bytes,
		FString& OutError,
		FMattekarActiveRecordSummary* OutSummary = nullptr);
	static bool ParseProviderPlanFixture(TArrayView<const uint8> Bytes, FString& OutError);
};
