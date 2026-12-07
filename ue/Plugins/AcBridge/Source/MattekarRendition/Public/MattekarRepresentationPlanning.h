#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

enum class EMattekarRepresentationKind : uint8
{
	CookedObject = 0,
	RuntimeArchive = 1,
};

enum class EMattekarRepresentationPreference : uint8
{
	CookedOnly = 0,
	PreferRuntimeAllowCooked = 1,
};

enum class EMattekarArchiveRecordKind : uint8
{
	ActxV2 = 0,
	AcmbV1 = 1,
	AcsmV1 = 2,
	AcanV1 = 3,
	AcanV2 = 4,
	AcrgV1 = 5,
	AcwvV1 = 6,
};

enum class EMattekarPresentationObjectKind : uint8
{
	Texture = 0,
	MaterialBinding = 1,
	StaticMesh = 2,
	RigidAnimation = 3,
	SkeletalMesh = 4,
	Sound = 5,
};

enum class EMattekarRendererCapability : uint32
{
	None = 0,
	DistanceFields = 1 << 0,
	LumenCards = 1 << 1,
	SoftwareLumen = 1 << 2,
	GlobalDistanceField = 1 << 3,
	RayTracingGeometry = 1 << 4,
};
ENUM_CLASS_FLAGS(EMattekarRendererCapability);

enum class EMattekarDynamicGIMode : uint8
{
	None = 0,
	ScreenSpace = 1,
	Lumen = 2,
};

enum class EMattekarReflectionMode : uint8
{
	None = 0,
	ScreenSpace = 1,
	Lumen = 2,
};

enum class EMattekarLumenMode : uint8
{
	Disabled = 0,
	Software = 1,
	Hardware = 2,
};

enum class EMattekarRepresentationFallbackReason : uint8
{
	Selected = 0,
	PolicyCookedOnly = 1,
	RuntimeRecordIneligible = 2,
	ParticipantCapabilityMissing = 3,
	RendererUnsupported = 4,
	TransactionUnavailable = 5,
	CookedFallback = 6,
	TerminalMissing = 7,
	RuntimeBudgetPressure = 8,
	RuntimeConstructionFailure = 9,
	RuntimeArchiveUnavailable = 10,
	RuntimeSourceUnsupported = 11,
};

struct MATTEKARRENDITION_API FMattekarExactArchiveArtifactV1
{
	TArray<uint8, TInlineAllocator<32>> PackContentId;
	uint8 PackRole = 1;
	FString SetRelativePath;
	uint64 Bytes = 0;
	TArray<uint8, TInlineAllocator<32>> Sha256;
};

struct MATTEKARRENDITION_API FMattekarRuntimeRecordReferenceV1
{
	FMattekarExactArchiveArtifactV1 Artifact;
	FString ArchiveContract;
	uint32 ArchiveVersion = 0;
	EMattekarArchiveRecordKind RecordKind = EMattekarArchiveRecordKind::ActxV2;
	TArray<uint8> SemanticRecordKey;
	EMattekarPresentationObjectKind ObjectKind = EMattekarPresentationObjectKind::Texture;
	TArray<TArray<uint8>> DependencyKeys;
};

struct MATTEKARRENDITION_API FMattekarRepresentationRecordV2
{
	TArray<uint8, TInlineAllocator<32>> SemanticCoreId;
	EMattekarRepresentationKind Kind = EMattekarRepresentationKind::CookedObject;
	FString CookedObjectPath;
	FMattekarRuntimeRecordReferenceV1 Runtime;
	EMattekarRendererCapability ProvidedRendererCapabilities =
		EMattekarRendererCapability::None;
};

struct MATTEKARRENDITION_API FMattekarRepresentationRouteV1
{
	EMattekarRepresentationKind Kind = EMattekarRepresentationKind::CookedObject;
	TArray<uint8, TInlineAllocator<32>> RouteId;
	TArray<FMattekarRepresentationRecordV2> Records;
};

struct MATTEKARRENDITION_API FMattekarCandidateRepresentationsV2
{
	TArray<uint8, TInlineAllocator<32>> SemanticCandidateCoreId;
	TArray<FMattekarRepresentationRouteV1> Routes;
};

struct MATTEKARRENDITION_API FMattekarRepresentationPolicyScopeV1
{
	uint8 Namespace = 0;
	uint8 SemanticKind = 0;
	uint8 Family = 0;
	uint8 Rendition = 0;
	EMattekarRepresentationPreference Preference =
		EMattekarRepresentationPreference::CookedOnly;
	bool bHasSemanticKind = false;
};

struct MATTEKARRENDITION_API FMattekarRepresentationPolicyExactV1
{
	TArray<uint8> TargetKey;
	uint8 Family = 0;
	uint8 Rendition = 0;
	EMattekarRepresentationPreference Preference =
		EMattekarRepresentationPreference::CookedOnly;
};

/** Base-owned ADR 0033 policy. Local catalogs cannot add eligibility. */
struct MATTEKARRENDITION_API FMattekarRepresentationPolicyV1
{
	static constexpr uint32 ContentContractRevision = 8;
	uint32 DeclaredContentContractRevision = ContentContractRevision;
	TArray<FMattekarRepresentationPolicyScopeV1> Scopes;
	TArray<FMattekarRepresentationPolicyExactV1> Exact;

	bool Validate(FString& OutError) const;
	EMattekarRepresentationPreference Resolve(
		TArrayView<const uint8> TargetKey, uint8 Namespace, uint8 SemanticKind,
		uint8 Family, uint8 Rendition) const;
};

/** One immutable snapshot sampled after RHI initialization. */
struct MATTEKARRENDITION_API FMattekarRendererCapabilityV1
{
	uint8 RHIFeatureLevel = 0;
	bool bPlatformSupportsDistanceFields = false;
	bool bPlatformSupportsHardwareRayTracing = false;
	bool bDistanceFieldsEnabled = false;
	EMattekarDynamicGIMode DynamicGIMode = EMattekarDynamicGIMode::None;
	EMattekarReflectionMode ReflectionMode = EMattekarReflectionMode::None;
	EMattekarLumenMode LumenMode = EMattekarLumenMode::Disabled;
	bool bHardwareRayTracingEnabled = false;
	bool bRouteRequiresRayTracingGeometry = false;

	bool Validate(FString& OutError) const;
	EMattekarRendererCapability RequiredCapabilities() const;
};

struct MATTEKARRENDITION_API FMattekarRepresentationSelectionV1
{
	bool bInputValid = true;
	int32 RouteIndex = INDEX_NONE;
	EMattekarRepresentationFallbackReason Reason =
		EMattekarRepresentationFallbackReason::TerminalMissing;
	EMattekarRepresentationFallbackReason RuntimeFailureReason =
		EMattekarRepresentationFallbackReason::PolicyCookedOnly;
	TArray<uint8, TInlineAllocator<32>> AttemptedRuntimeRouteId;
};

struct MATTEKARRENDITION_API FMattekarRepresentationPlanAssignmentV2
{
	uint8 Family = 0;
	TArray<uint8> TargetKey;
	TArray<uint8, TInlineAllocator<32>> ProviderCandidateId;
	TArray<uint8, TInlineAllocator<32>> RepresentationRouteId;
};

struct MATTEKARRENDITION_API FMattekarRepresentationPlanReasonV2
{
	uint8 Family = 0;
	TArray<uint8> TargetKey;
	uint8 Reason = 0;
};

/** Pure representation planner and schema-v2 identity helpers; it performs no I/O or loads. */
class MATTEKARRENDITION_API FMattekarRepresentationPlannerV1
{
public:
	static bool HashRecordV2(
		const FMattekarRepresentationRecordV2& Record,
		TArray<uint8>& OutRecordCoreId,
		FString& OutError);
	static bool HashRouteV1(
		const FMattekarRepresentationRouteV1& Route,
		TArray<uint8>& OutRouteId,
		FString& OutError);
	static bool HashCandidateV2(
		const FMattekarCandidateRepresentationsV2& Candidate,
		TArray<uint8>& OutCandidateCoreId,
		FString& OutError);

	static FMattekarRepresentationSelectionV1 SelectRoute(
		TArrayView<const FMattekarRepresentationRouteV1> Routes,
		EMattekarRepresentationPreference Preference,
		const FMattekarRendererCapabilityV1& Renderer,
		bool bParticipantHasRuntimeContentCacheV1,
		TArrayView<const TArray<uint8>> UnavailableRouteIds);

	static bool HashPlanV2(
		TArrayView<const uint8> CatalogSnapshotId,
		TArrayView<const uint8> Requested,
		TArrayView<const uint8> Effective,
		TArrayView<const uint8> SelectedTupleId,
		TArrayView<const FMattekarRepresentationPlanAssignmentV2> Assignments,
		TArrayView<const FMattekarRepresentationPlanReasonV2> Reasons,
		TArray<uint8>& OutPlanHash,
		FString& OutError);

	static bool HashPlanChainV2(
		TArrayView<const TArray<uint8>> PlanHashes,
		TArray<uint8>& OutPlanChainId,
		FString& OutError);
};
