#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "MattekarRepresentationPlanning.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "MattekarRenditionSubsystem.generated.h"

struct FMattekarRenditionCatalogSummary;
struct FMattekarRenditionAuthorityPolicySummary;

UENUM(BlueprintType)
enum class EMattekarRenditionFamily : uint8
{
	WorldArt = 0,
	Characters = 1,
	Animation = 2,
	Effects = 3,
	InterfaceArt = 4,
	AudioSources = 5,
	Environment = 6,
	Water = 7
};

UENUM(BlueprintType)
enum class EMattekarRenditionChoiceV1 : uint8
{
	Classic = 0,
	Restored = 1,
	Remastered = 2
};

UENUM(BlueprintType)
enum class EMattekarRenditionTransitionState : uint8
{
	Idle = 0,
	Preparing,
	WaitingForAbort,
	ReadyToCommit,
	Committed,
	RetainedPreviousGeneration,
	AbortUnresponsive,
	OwnerBlocked
};

UENUM(BlueprintType)
enum class EMattekarRenditionPackRole : uint8
{
	Base = 0,
	Local = 1,
	Development = 2
};

UENUM(BlueprintType)
enum class EMattekarRenditionPackState : uint8
{
	Missing = 0,
	Accepted,
	Rejected,
	AwaitingBootstrap
};

enum class EMattekarRenditionCause : uint8
{
	None = 0,
	Rendition = 1 << 0,
	Quality = 1 << 1,
	Accessibility = 1 << 2,
	Catalog = 1 << 3,
	Residency = 1 << 4
};
ENUM_CLASS_FLAGS(EMattekarRenditionCause);

/** Immutable service capabilities captured when a participant registers. */
enum class EMattekarRenditionServiceCapability : uint32
{
	None = 0,
	RuntimeContentCacheV1 = 1 << 0,
};
ENUM_CLASS_FLAGS(EMattekarRenditionServiceCapability);

/** Fixed eight-family ADR 0027 request vector. */
USTRUCT(BlueprintType)
struct MATTEKARRENDITION_API FMattekarRenditionRequestVector
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	TArray<EMattekarRenditionChoiceV1> Families;

	FMattekarRenditionRequestVector();
	static FMattekarRenditionRequestVector Uniform(EMattekarRenditionChoiceV1 Choice);
	bool Set(EMattekarRenditionFamily Family, EMattekarRenditionChoiceV1 Choice);
	EMattekarRenditionChoiceV1 Get(EMattekarRenditionFamily Family) const;
	bool IsValid() const;
	bool operator==(const FMattekarRenditionRequestVector& Other) const;
};

USTRUCT(BlueprintType)
struct MATTEKARRENDITION_API FMattekarRenditionFamilyStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::WorldArt;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionChoiceV1 Requested = EMattekarRenditionChoiceV1::Classic;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	uint8 AvailableMask = 0x01;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionChoiceV1 Effective = EMattekarRenditionChoiceV1::Classic;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FName FallbackReason = TEXT("SyntheticClassicNoOp");
};

USTRUCT(BlueprintType)
struct MATTEKARRENDITION_API FMattekarRenditionPackStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionPackRole Role = EMattekarRenditionPackRole::Base;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionPackState State = EMattekarRenditionPackState::Missing;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString Root;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString PackId;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString ContentId;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString CatalogHash;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 KeyCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RepresentationCandidateCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RuntimeRouteCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 CookedRouteCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString FailureReason;
};

USTRUCT(BlueprintType)
struct MATTEKARRENDITION_API FMattekarRenditionStatusSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	EMattekarRenditionTransitionState State = EMattekarRenditionTransitionState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 CatalogEpoch = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 TransactionToken = 0;
	/**
	 * C++-only combined reason attached to the currently requested generation.
	 * Deliberately unreflected; do not rely on it across reflected copies.
	 */
	EMattekarRenditionCause Cause = EMattekarRenditionCause::None;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 RequestedGeneration = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 CommittedGeneration = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 RetiringGeneration = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 AttemptIndex = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 ParticipantCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 TerminalCallbacks = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 DuplicateTerminalCallbacks = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 StaleCallbacks = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString PlanIdentity;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString FailureReason;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString CatalogSnapshotId;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 MergedKeyCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	bool bRepresentationPolicyLoaded = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RepresentationPolicyScopeCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RepresentationPolicyExactCount = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	bool bRendererCapabilityPublished = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RendererFeatureLevel = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int64 RendererRequiredCapabilityMask = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RuntimeContentCacheParticipantCount = 0;
	/** Most recent immutable per-target ADR 0033 plan produced by a resolver lookup. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString RepresentationPlanHash;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString RepresentationRouteId;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	FString AttemptedRuntimeRouteId;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	int32 RepresentationPlanReason = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	TArray<FMattekarRenditionPackStatus> Packs;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Rendition")
	TArray<FMattekarRenditionFamilyStatus> Families;
};

struct MATTEKARRENDITION_API FMattekarRenditionP1Limits
{
	static constexpr int32 MaxParticipants = 32;
	static constexpr int32 MaxResidentKeysPerParticipant = 4096;
	static constexpr int32 MaxContinuityBytes = 4096;
	static constexpr int32 MaxPreparedHandleBytes = 1024 * 1024;
	static constexpr int32 MaxTerminalCallbacksPerTransaction = 256;
	static constexpr int32 MaxFallbackAttempts = 3;
	static constexpr uint32 ContentContractRevision = 8;
	/** Local revision 11 drops the install-generated wide Olthoi file (ADR 0055: generated at run time). */
	static constexpr uint32 LegacyLocalContentContractRevision = 11;
	static constexpr int64 MaxCatalogFileBytes = 512ll * 1024ll * 1024ll;
	static constexpr int64 MaxEnvelopeFileBytes = 1024ll * 1024ll;
	static constexpr int64 MaxRecordFileBytes = 1024ll * 1024ll;
	static constexpr double PrepareDeadlineSeconds = 15.0;
	static constexpr double AbortAckDeadlineSeconds = 2.0;
};

struct MATTEKARRENDITION_API FMattekarRenditionPrepareContext
{
	uint64 CatalogEpoch = 1;
	uint64 TransactionToken = 0;
	uint64 ProposedGeneration = 0;
	uint64 PreviousGeneration = 0;
	int32 AttemptIndex = 0;
	EMattekarRenditionCause Cause = EMattekarRenditionCause::None;
	double DeadlineSeconds = 0.0;
	FMattekarRenditionRequestVector Request;
	/** Resolver-selected vector for this exact transaction attempt. */
	FMattekarRenditionRequestVector ProposedEffective;
	TArray<uint64> ResidentKeys;
	TArray<uint8> ContinuitySnapshot;
};

struct MATTEKARRENDITION_API FMattekarRenditionPreparedHandle
{
	uint64 PayloadIdentity = 0;
	int32 AccountedBytes = 0;
};

/** Presentation owners retain ownership and expose only bounded staged state. */
class MATTEKARRENDITION_API IMattekarRenditionParticipant
{
public:
	virtual ~IMattekarRenditionParticipant() = default;
	virtual FName GetParticipantId() const = 0;
	virtual uint8 GetFamilyMask() const = 0;
	virtual EMattekarRenditionServiceCapability GetServiceCapabilities() const
	{
		return EMattekarRenditionServiceCapability::None;
	}
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const { OutKeys.Reset(); }
	virtual bool CaptureContinuity(TArray<uint8>& OutBytes) const
	{
		OutBytes.Reset();
		return true;
	}
	/** Completion callbacks may be retained, but must be invoked on the game thread. */
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) = 0;
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) = 0;
	virtual void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle& Handle) = 0;
	virtual void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle> Handle,
		TFunction<void()> Acknowledge) = 0;
};

/** Deterministic coordinator exposed for native lifecycle proofs. */
class MATTEKARRENDITION_API FMattekarRenditionCoordinator
{
public:
	FMattekarRenditionCoordinator();
	~FMattekarRenditionCoordinator();

	bool RegisterParticipant(TSharedRef<IMattekarRenditionParticipant> Participant, FString& OutError);
	bool UnregisterParticipant(FName ParticipantId, double NowSeconds, FString& OutError);
	void InitializeRequest(const FMattekarRenditionRequestVector& Request);
	void SetEnvironmentPresentationDemand(bool bEnabled);
	void SetWaterPresentationDemand(bool bEnabled);
	void SetWorldArtPresentationDemand(bool bEnabled);
	void UpdateCatalogStatus(const FMattekarRenditionStatusSnapshot& DiscoveryStatus);
	void UpdateRepresentationPlanStatus(
		const FString& PlanHash, const FString& RouteId,
		const FString& AttemptedRuntimeRouteId,
		EMattekarRepresentationFallbackReason Reason);
	/** Permanently fail closed for this owner lifetime after boot-time composition fails. */
	void BlockOwnerAtInitialization(const FString& FailureReason);
	/** Returns true when the request starts immediately or is accepted into the serialized queue. */
	bool RequestTransition(
		const FMattekarRenditionRequestVector& Request,
		EMattekarRenditionCause Cause,
		double NowSeconds,
		FString& OutError);
	/** bHoldPrepareDeadline lets a prepare run past its deadline this frame. Only tests hold it. */
	void OnBeginFrame(double NowSeconds, bool bHoldPrepareDeadline = false);
	const FMattekarRenditionStatusSnapshot& GetStatus() const;
	bool IsTransitionActive() const;
	bool ParticipantHasServiceCapability(
		FName ParticipantId, EMattekarRenditionServiceCapability Capability) const;

private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

struct MATTEKARRENDITION_API FMattekarRenditionDiscoveryRoots
{
	FString BaseRoot;
	FString LocalRoot;
	FString DevelopmentRoot;
	bool bAllowDevelopmentPreview = false;
	bool bLocalBootstrapValidated = false;
};

/** One validated object record in a provider's complete transitive bundle. */
struct MATTEKARRENDITION_API FMattekarRenditionProviderObject
{
	TArray<uint8> PayloadKey;
	TArray<uint8> TargetKey;
	TArray<uint8> TargetCompositePreimage;
	FString ExpectedClass;
	TArray<FString> ObjectPaths;
	FString ProvidesContract;
	uint32 ProvidesContractRevision = 0;
	uint8 Relation = 0;
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::WorldArt;
	EMattekarRenditionChoiceV1 Rendition = EMattekarRenditionChoiceV1::Classic;
	bool bRequired = true;
	/** Schema-v1 semantic record identity retained for P1 route projection. */
	TArray<uint8> SemanticCoreId;
};

struct MATTEKARRENDITION_API FMattekarRenditionCompatibilityTuple
{
	FMattekarRenditionRequestVector Requested;
	FMattekarRenditionRequestVector Effective;
};

/**
 * Copy-on-write storage for a resolved bundle closure.
 *
 * A catalog emits one provider record per bundle member. Keeping an owning TArray on
 * every record therefore makes a large bundle quadratic in both copy time and memory.
 * Provider records and their runtime indexes share this immutable projection; the
 * uncommon authoring/test mutation path detaches first.
 */
class MATTEKARRENDITION_API FMattekarRenditionProviderObjectCollection
{
public:
	FMattekarRenditionProviderObjectCollection() = default;
	explicit FMattekarRenditionProviderObjectCollection(
		const TArray<FMattekarRenditionProviderObject>& InObjects)
		: Objects(MakeShared<TArray<FMattekarRenditionProviderObject>>(InObjects))
	{
	}

	int32 Num() const { return Objects.IsValid() ? Objects->Num() : 0; }
	bool IsEmpty() const { return Num() == 0; }

	FMattekarRenditionProviderObject& AddDefaulted_GetRef()
	{
		EnsureUnique();
		return Objects->AddDefaulted_GetRef();
	}

	int32 Add(const FMattekarRenditionProviderObject& Object)
	{
		EnsureUnique();
		return Objects->Add(Object);
	}

	void RemoveAt(int32 Index, int32 Count = 1)
	{
		EnsureUnique();
		Objects->RemoveAt(Index, Count);
	}

	FMattekarRenditionProviderObject& operator[](int32 Index)
	{
		EnsureUnique();
		return (*Objects)[Index];
	}

	const FMattekarRenditionProviderObject& operator[](int32 Index) const
	{
		return GetObjects()[Index];
	}

	FMattekarRenditionProviderObject* begin()
	{
		EnsureUnique();
		return Objects->GetData();
	}

	FMattekarRenditionProviderObject* end()
	{
		EnsureUnique();
		FMattekarRenditionProviderObject* Data = Objects->GetData();
		return Objects->IsEmpty() ? Data : Data + Objects->Num();
	}

	const FMattekarRenditionProviderObject* begin() const
	{
		return GetObjects().GetData();
	}

	const FMattekarRenditionProviderObject* end() const
	{
		const TArray<FMattekarRenditionProviderObject>& Values = GetObjects();
		const FMattekarRenditionProviderObject* Data = Values.GetData();
		return Values.IsEmpty() ? Data : Data + Values.Num();
	}

	void CopyTo(TArray<FMattekarRenditionProviderObject>& OutObjects) const
	{
		OutObjects = GetObjects();
	}

	bool SharesStorageWith(
		const FMattekarRenditionProviderObjectCollection& Other) const
	{
		return Objects.IsValid() && Objects == Other.Objects;
	}

private:
	const TArray<FMattekarRenditionProviderObject>& GetObjects() const
	{
		static const TArray<FMattekarRenditionProviderObject> Empty;
		return Objects.IsValid() ? *Objects : Empty;
	}

	void EnsureUnique()
	{
		if (!Objects.IsValid())
		{
			Objects = MakeShared<TArray<FMattekarRenditionProviderObject>>();
		}
		else if (!Objects.IsUnique())
		{
			Objects = MakeShared<TArray<FMattekarRenditionProviderObject>>(*Objects);
		}
	}

	TSharedPtr<TArray<FMattekarRenditionProviderObject>> Objects;
};

/** One provider-bound target from an accepted whole-catalog snapshot. */
struct MATTEKARRENDITION_API FMattekarRenditionProviderRecord
{
	TArray<uint8> PayloadKey;
	TArray<uint8> TargetKey;
	/** Validated authoring preimage when TargetKey is ac.composite; empty otherwise. */
	TArray<uint8> TargetCompositePreimage;
	FString ExpectedClass;
	TArray<FString> ObjectPaths;
	FString ProvidesContract;
	uint32 ProvidesContractRevision = 0;
	uint8 Relation = 0;
	FString PackId;
	FString ProviderCandidateId;
	TArray<uint8> BundleKey;
	FString Recipe;
	uint32 RecipeRevision = 0;
	uint8 BundleFamilyMask = 0;
	TArray<FMattekarRenditionCompatibilityTuple> Compatibility;
	/** Parent members plus resolved dependency closure, in deterministic order. */
	FMattekarRenditionProviderObjectCollection BundleObjects;
	EMattekarRenditionPackRole Role = EMattekarRenditionPackRole::Base;
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::WorldArt;
	EMattekarRenditionChoiceV1 Rendition = EMattekarRenditionChoiceV1::Classic;
	/** Authority-policy preference for this exact target/provider role. */
	int8 AuthorityPriority = -1;
	/** Schema-v2 route closure bound to this semantic candidate. */
	FMattekarCandidateRepresentationsV2 Representations;
	/** Semantic candidate identity retained when legacy Local has no route section. */
	TArray<uint8> SemanticCandidateCoreId;
};

enum class EMattekarRenditionContextualMeshKind : uint8
{
	Landblock,
	EnvCellShape
};

/** Typed lookup key for a context-selected landblock or EnvCell StaticMesh. */
struct MATTEKARRENDITION_API FMattekarRenditionContextualMeshIndexKey
{
	uint32 Source = 0;
	EMattekarRenditionChoiceV1 Rendition = EMattekarRenditionChoiceV1::Classic;
	EMattekarRenditionContextualMeshKind Kind = EMattekarRenditionContextualMeshKind::Landblock;

	bool operator==(const FMattekarRenditionContextualMeshIndexKey& Other) const
	{
		return Source == Other.Source && Rendition == Other.Rendition && Kind == Other.Kind;
	}

	friend uint32 GetTypeHash(const FMattekarRenditionContextualMeshIndexKey& Key)
	{
		uint32 Hash = HashCombine(GetTypeHash(Key.Source),
			GetTypeHash(static_cast<uint8>(Key.Rendition)));
		return HashCombine(Hash, GetTypeHash(static_cast<uint8>(Key.Kind)));
	}
};

/** Typed lookup key for one JSON-pointer-addressed pre-world Texture2D. */
struct MATTEKARRENDITION_API FMattekarRenditionPreWorldArtIndexKey
{
	FString PointerHash;
	EMattekarRenditionChoiceV1 Rendition = EMattekarRenditionChoiceV1::Classic;

	bool operator==(const FMattekarRenditionPreWorldArtIndexKey& Other) const
	{
		return PointerHash == Other.PointerHash && Rendition == Other.Rendition;
	}

	friend uint32 GetTypeHash(const FMattekarRenditionPreWorldArtIndexKey& Key)
	{
		return HashCombine(GetTypeHash(Key.PointerHash),
			GetTypeHash(static_cast<uint8>(Key.Rendition)));
	}
};

enum class EMattekarRenditionIconUsage : uint8
{
	Item,
	Spell
};

/** Immutable result for one typed target under the current provider plan. */
struct MATTEKARRENDITION_API FMattekarRenditionAssetResolution
{
	FString ObjectPath;
	FString ExpectedClass;
	FString ProviderCandidateId;
	FString PackId;
	TArray<FMattekarRenditionProviderObject> BundleObjects;
	uint64 CatalogEpoch = 0;
	EMattekarRenditionPackRole ProviderRole = EMattekarRenditionPackRole::Base;
	EMattekarRenditionChoiceV1 EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
	/** Resolver-selected representation; ObjectPath remains the exact cooked fallback. */
	FString RepresentationRouteId;
	FString RepresentationPlanHash;
	FString AttemptedRuntimeRouteId;
	EMattekarRepresentationKind PlannedRepresentation = EMattekarRepresentationKind::CookedObject;
	EMattekarRepresentationFallbackReason RepresentationReason =
		EMattekarRepresentationFallbackReason::PolicyCookedOnly;
	EMattekarRepresentationFallbackReason RuntimeFailureReason =
		EMattekarRepresentationFallbackReason::PolicyCookedOnly;
	FMattekarCandidateRepresentationsV2 RepresentationCandidates;
	TArray<uint8> TargetKey;
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::WorldArt;
	TArray<uint8> SemanticCandidateCoreId;
};

/** One complete, compatibility-selected water artifact/material/route bundle. */
struct MATTEKARRENDITION_API FMattekarWaterPresentationResolution
{
	TArray<uint8> TargetKey;
	FString ProviderCandidateId;
	FString PackId;
	FString Recipe;
	uint32 RecipeRevision = 0;
	uint64 CatalogEpoch = 0;
	FMattekarRenditionRequestVector Requested;
	FMattekarRenditionRequestVector Effective;
	FString RouteDefinitionPath;
	FString RouteMaterialPath;
	FString SurfaceResponseMaterialPath;
	FMattekarCandidateRepresentationsV2 RepresentationCandidates;
	EMattekarRenditionPackRole ProviderRole = EMattekarRenditionPackRole::Base;
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::Water;
	EMattekarRenditionChoiceV1 EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
};

/**
 * One biome species projected from a biome bundle: an authored mesh and material (Base
 * Remastered), or the retail Setup the runtime builds from the Local bound-mesh corpus (Local
 * Restored; MeshPath and MaterialPath are then empty).
 */
struct MATTEKARRENDITION_API FMattekarBiomeSpeciesResolution
{
	FString SpeciesKey;
	FString MeshPath;
	FString MaterialPath;
	FString CandidateIdentity;
	uint32 SetupId = 0;
	/** Other shapes for this same species, material and placement contract. */
	TArray<FString> AlternateMeshPaths;
};

/** One complete compatibility-selected Environment biome profile/species bundle. */
struct MATTEKARRENDITION_API FMattekarBiomePresentationResolution
{
	TArray<uint8> TargetKey;
	FString ProviderCandidateId;
	FString PackId;
	FString Recipe;
	uint32 RecipeRevision = 0;
	uint64 CatalogEpoch = 0;
	FMattekarRenditionRequestVector Requested;
	FMattekarRenditionRequestVector Effective;
	FString ProfileDefinitionPath;
	FString MicroMeshPath;
	FString MicroMaterialPath;
	FString MesoMeshPath;
	FString MesoMaterialPath;
	TArray<FMattekarBiomeSpeciesResolution> Species;
	FMattekarCandidateRepresentationsV2 RepresentationCandidates;
	EMattekarRenditionPackRole ProviderRole = EMattekarRenditionPackRole::Base;
	EMattekarRenditionFamily Family = EMattekarRenditionFamily::Environment;
	EMattekarRenditionChoiceV1 EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
};

/** Typed lookup key for one canonical or placement-variant AC Setup mesh. */
struct MATTEKARRENDITION_API FMattekarRenditionSetupMeshIndexKey
{
	uint32 SetupDid = 0;
	uint32 PlacementVariant = 0;
	EMattekarRenditionChoiceV1 Rendition = EMattekarRenditionChoiceV1::Classic;
	bool bHasPlacementVariant = false;

	bool operator==(const FMattekarRenditionSetupMeshIndexKey& Other) const
	{
		return SetupDid == Other.SetupDid &&
			PlacementVariant == Other.PlacementVariant &&
			Rendition == Other.Rendition &&
			bHasPlacementVariant == Other.bHasPlacementVariant;
	}

	friend uint32 GetTypeHash(const FMattekarRenditionSetupMeshIndexKey& Key)
	{
		uint32 Hash = HashCombine(GetTypeHash(Key.SetupDid), GetTypeHash(Key.PlacementVariant));
		Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Key.Rendition)));
		return HashCombine(Hash, GetTypeHash(Key.bHasPlacementVariant));
	}
};

/** Deterministic typed projection of the accepted provider snapshot. */
class MATTEKARRENDITION_API FMattekarRenditionProviderPlan
{
public:
	// Sidecar parity for the accepted portal bundle: tunnel, backdrop, composite, warp, dissolve.
	static bool HasPortalSpaceProvider(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TConstArrayView<FString> AssetPaths);
	static bool ParseAcPortalIconKey(
		TArrayView<const uint8> Key,
		uint32& OutIconDid,
		EMattekarRenditionIconUsage& OutUsage);
	/** Builds all usable entries and reports nonfatal per-key quarantines. */
	static void BuildAcPortalIconIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalIcon(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 IconDid,
		EMattekarRenditionIconUsage Usage,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution);
	static bool ParseAcPortalWaveKey(
		TArrayView<const uint8> Key,
		uint32& OutWaveDid);
	static void BuildAcPortalWaveIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalWave(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 WaveDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
	static bool ParseAcPortalParticleTextureKey(
		TArrayView<const uint8> Key,
		uint32& OutGfxDid);
	static void BuildAcPortalParticleTextureIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalParticleTexture(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution);
	/** Environment sky art (issue #1832): a celestial GfxObj's Texture2D, keyed like the
	 *  particle texture with the "celestial-tex" usage role. */
	static bool ParseAcPortalCelestialTextureKey(
		TArrayView<const uint8> Key,
		uint32& OutGfxDid);
	static void BuildAcPortalCelestialTextureIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalCelestialTexture(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution);
	static bool ParseAcPortalSetupKey(
		TArrayView<const uint8> Key,
		uint32& OutSetupDid,
		TOptional<uint32>& OutPlacementVariant);
	/** Builds Setup mesh entries from complete provider bundles and quarantines ambiguities. */
	static void BuildAcPortalSetupMeshIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<FMattekarRenditionSetupMeshIndexKey,
			FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalSetupMesh(
		const TMap<FMattekarRenditionSetupMeshIndexKey,
			FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
	/** Number of consecutive authored placement variants available for SetupDid in the requested rendition
	 *  (1 = canonical only; N > 1 = canonical plus consecutive Remastered PlacementVariant 1..N-1). */
	static uint32 CountAcPortalSetupMeshVariants(
		const TMap<FMattekarRenditionSetupMeshIndexKey,
			FMattekarRenditionProviderRecord>& ProviderIndex,
		uint32 SetupDid,
		EMattekarRenditionChoiceV1 Requested);
	/** Restored Characters skins (issue #2718): CHARACTERS SkeletalMesh providers on a canonical AC
	 *  Setup key, one entry per (Setup, rendition); ambiguous buckets quarantine. */
	static void BuildAcPortalCharacterSkinIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<uint64, FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveAcPortalCharacterSkin(
		const TMap<uint64, FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		uint32 SetupDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution);
	static bool ParseContextualMeshPreimage(
		TArrayView<const uint8> Preimage,
		EMattekarRenditionContextualMeshKind& OutKind,
		uint32& OutSource);
	/** Builds bundle-aware contextual mesh entries and quarantines per-target ambiguities. */
	static void BuildContextualMeshIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<FMattekarRenditionContextualMeshIndexKey,
			FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolveContextualMesh(
		const TMap<FMattekarRenditionContextualMeshIndexKey,
			FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		EMattekarRenditionContextualMeshKind Kind,
		uint32 Source,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
	static bool ParsePreWorldArtPreimage(
		TArrayView<const uint8> Preimage,
		FString& OutPointerHash);
	/** Builds pre-world Texture2D entries and quarantines per-pointer ambiguities. */
	static void BuildPreWorldArtIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<FMattekarRenditionPreWorldArtIndexKey,
			FMattekarRenditionProviderRecord>& OutIndex,
		FString& OutError);
	static bool ResolvePreWorldArt(
		const TMap<FMattekarRenditionPreWorldArtIndexKey,
			FMattekarRenditionProviderRecord>& ProviderIndex,
		uint64 CatalogEpoch,
		const FString& PointerHash,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
	static void BuildWaterPresentationIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<FString, TArray<FMattekarRenditionProviderRecord>>& OutIndex,
		FString& OutError);
	static bool ResolveWaterPresentation(
		const TMap<FString, TArray<FMattekarRenditionProviderRecord>>& ProviderIndex,
		uint64 CatalogEpoch,
		TArrayView<const uint8> TargetKey,
		const FMattekarRenditionRequestVector& Requested,
		FMattekarWaterPresentationResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
	static void BuildBiomePresentationIndex(
		TConstArrayView<FMattekarRenditionProviderRecord> Providers,
		TMap<FString, TArray<FMattekarRenditionProviderRecord>>& OutIndex,
		FString& OutError);
	static bool ResolveBiomePresentation(
		const TMap<FString, TArray<FMattekarRenditionProviderRecord>>& ProviderIndex,
		uint64 CatalogEpoch,
		TArrayView<const uint8> TargetKey,
		const FMattekarRenditionRequestVector& Requested,
		FMattekarBiomePresentationResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr);
};

/** Read-only exact-root discovery; never scans, mounts, activates, or repairs. */
class MATTEKARRENDITION_API FMattekarRenditionDiscovery
{
public:
	static bool Discover(
		const FMattekarRenditionDiscoveryRoots& Roots,
		FMattekarRenditionStatusSnapshot& InOutStatus,
		FString& OutError,
		TArray<FMattekarRenditionProviderRecord>* OutProviders = nullptr,
		FMattekarRepresentationPolicyV1* OutRepresentationPolicy = nullptr);
	/** Per-family available rendition masks: the compiled-in Classic baseline (bit 0) plus every
	 *  accepted pack's catalog family masks. Indexed by EMattekarRenditionFamily. */
	static TStaticArray<uint8, 8> MergeAvailableMasks(
		TConstArrayView<FMattekarRenditionPackStatus> Packs,
		TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs);
#if WITH_DEV_AUTOMATION_TESTS
	static bool BuildProviderSnapshotForTesting(
		TConstArrayView<FMattekarRenditionPackStatus> Packs,
		TConstArrayView<FMattekarRenditionCatalogSummary> Catalogs,
		bool bAllowDevelopmentPreview,
		TArray<FMattekarRenditionProviderRecord>& OutProviders,
		FString& OutDiagnostic,
		const FMattekarRenditionAuthorityPolicySummary* Authority = nullptr);
#endif
};

/** Bridge-independent GameInstance owner of the P1 synthetic resolver lifecycle. */
UCLASS()
class MATTEKARRENDITION_API UMattekarRenditionSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void InitializeRequest(const FMattekarRenditionRequestVector& Request);
	void RefreshInstalledLocalSource();
	void SetBiomeDressingDemand(bool bEnabled);
	void SetWaterPresentationDemand(bool bEnabled);
	void SetWorldArtPresentationDemand(bool bEnabled);
	bool RequestTransition(
		const FMattekarRenditionRequestVector& Request,
		EMattekarRenditionCause Cause,
		FString& OutError);
	bool RegisterParticipant(
		TSharedRef<IMattekarRenditionParticipant> Participant,
		FString& OutError);
	bool UnregisterParticipant(FName ParticipantId, FString& OutError);
	bool IsTransitionActive() const;

	bool HasPortalSpaceProvider(TConstArrayView<FString> AssetPaths) const;

	/** Resolve one AC Portal icon semantic through the accepted provider snapshot. */
	bool ResolveAcPortalIcon(
		uint32 IconDid,
		EMattekarRenditionIconUsage Usage,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution) const;
	/** Resolve one client-authored Wave DID without transferring voice ownership. */
	bool ResolveAcPortalWave(
		uint32 WaveDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr) const;
	/** Resolve an additive particle Texture2D through the Effects family. */
	bool ResolveAcPortalParticleTexture(
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution) const;
	/** Resolve a celestial (sky) GfxObj Texture2D through the Environment family (#1832). */
	bool ResolveAcPortalCelestialTexture(
		uint32 GfxDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution) const;
	/** Resolve a Setup's character skin through the Characters family (issue #2718): the Restored
	 *  skinned mesh when the request allows it and a provider exists, else a lower rendition. */
	bool ResolveAcPortalCharacterSkin(
		uint32 SetupDid,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution) const;
	/** Resolve one canonical or placement-variant AC Setup StaticMesh. */
	bool ResolveAcPortalSetupMesh(
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr,
		FName ParticipantId = NAME_None,
		const TSet<FString>* UnavailableRuntimeRouteIds = nullptr,
		EMattekarRepresentationFallbackReason RuntimeUnavailableReason =
			EMattekarRepresentationFallbackReason::TransactionUnavailable) const;
	/** Number of consecutive authored placement variants for SetupDid in the requested rendition (at least 1). */
	uint32 GetAcPortalSetupMeshVariantCount(
		uint32 SetupDid,
		EMattekarRenditionChoiceV1 Requested) const;
	/** Resolve a context-selected landblock or EnvCell shape StaticMesh. */
	bool ResolveContextualMesh(
		EMattekarRenditionContextualMeshKind Kind,
		uint32 Source,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr,
		FName ParticipantId = NAME_None) const;
	/** Resolve one JSON-pointer-addressed pre-world Texture2D. */
	bool ResolvePreWorldArt(
		const FString& PointerHash,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr) const;
	/**
	 * ADR 0033 P3: plan the runtime-or-cooked route for one (Setup, Motion) runtime-skeletal
	 * slice. Unlike the setup-mesh path this route is self-contained -- the caller (the character
	 * presentation domain) supplies the configured skeletal archive artifact -- so it does not
	 * depend on a Local-set catalog record. The CHARACTERS-family participant must advertise the
	 * runtime-cache capability for the runtime route to be admitted.
	 */
	bool ResolveRuntimeSkeletalMesh(
		uint32 SetupDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		FName ParticipantId,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* UnavailableRuntimeRouteIds = nullptr,
		EMattekarRepresentationFallbackReason RuntimeUnavailableReason =
			EMattekarRepresentationFallbackReason::TransactionUnavailable) const;
	/**
	 * ADR 0033 P3: plan the runtime-or-cooked route for one AudioSources wave DID. Like the
	 * skeletal route this is self-contained -- the caller (the audio domain) supplies the configured
	 * sound archive artifact -- so it does not depend on a Local-set catalog record. The
	 * AudioSources-family participant must advertise the runtime-cache capability for the runtime
	 * route to be admitted.
	 */
	bool ResolveRuntimeWave(
		uint32 WaveDid,
		const FMattekarExactArchiveArtifactV1& Artifact,
		FName ParticipantId,
		EMattekarRenditionChoiceV1 Requested,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* UnavailableRuntimeRouteIds = nullptr,
		EMattekarRepresentationFallbackReason RuntimeUnavailableReason =
			EMattekarRepresentationFallbackReason::TransactionUnavailable) const;
	/**
	 * Zero-cook world-art A1: plan the runtime-or-cooked route for one WorldArt Setup mesh DID from
	 * the broadened bound-mesh corpus. Self-contained like the skeletal/wave routes -- the caller (the
	 * asset library, which owns the configured corpus archive) supplies the artifact -- so any Setup
	 * present in the corpus resolves without a per-Setup Local-set catalog record. The catalog-named
	 * representative Setup keeps its existing catalog route (AttachRepresentativeRuntimeRoute); this
	 * covers the broad set the catalog does not name. The WorldArt participant must advertise the
	 * runtime-cache capability for the runtime route to be admitted.
	 */
	bool ResolveRuntimeSetupMesh(
		uint32 SetupDid,
		TOptional<uint32> PlacementVariant,
		const FMattekarExactArchiveArtifactV1& Artifact,
		FName ParticipantId,
		FMattekarRenditionAssetResolution& OutResolution,
		const TSet<FString>* UnavailableRuntimeRouteIds = nullptr,
		EMattekarRepresentationFallbackReason RuntimeUnavailableReason =
			EMattekarRepresentationFallbackReason::TransactionUnavailable) const;
	/** Resolve one complete dormant ADR 0031 water bundle by exact semantic target. */
	bool ResolveWaterPresentation(
		TArrayView<const uint8> TargetKey,
		const FMattekarRenditionRequestVector& Requested,
		FMattekarWaterPresentationResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr) const;
	/** Return the sole complete water target admitted by the current provider snapshot. */
	bool GetUniqueWaterPresentationTarget(TArray<uint8>& OutTargetKey) const;
	int32 GetWaterPresentationTargetCount() const;
	bool ResolveBiomePresentation(
		TArrayView<const uint8> TargetKey,
		const FMattekarRenditionRequestVector& Requested,
		FMattekarBiomePresentationResolution& OutResolution,
		const TSet<FString>* ExcludedCandidateIds = nullptr) const;
	bool GetUniqueBiomePresentationTarget(TArray<uint8>& OutTargetKey) const;
	int32 GetBiomePresentationTargetCount() const;
	bool ResolveEffectMesh(
		uint32 GfxDid,
		const FMattekarRenditionRequestVector& Requested,
		FString& OutPath,
		FString* OutCandidateIdentity = nullptr) const;
	/** Install the Classic effect-mesh authorization identities (GfxObj DID -> typed EffectsAssetV1
	 *  path) before live residency begins. Classic has no cooked character providers to install: the
	 *  imported setup_skeletal.json is retired and Classic rigs are served by the runtime corpus. */
	bool InstallClassicEffectMeshPaths(
		const TMap<uint32, FString>& EffectMeshPaths,
		FString& OutError);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Rendition")
	FMattekarRenditionStatusSnapshot GetStatusSnapshot() const;
	const FMattekarRenditionStatusSnapshot& GetStatusSnapshotRef() const;
	const FMattekarRendererCapabilityV1& GetRendererCapabilitySnapshot() const
	{
		return RendererCapability;
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool IsBeginFrameBoundForTesting() const;
	bool HasCoordinatorForTesting() const;
	uint64 GetBeginFrameInvocationCountForTesting() const;
	static uint64 GetDeinitializeCountForTesting();
	static uint64 GetCleanDeinitializeCountForTesting();
	static void ArmPackageProofForTesting();

	/**
	 * While one lives, no subsystem's prepare times out. The deadline is wall clock, so a machine that starves the
	 * workers fails it with nothing wrong; a test about something else waits for the prepare itself. Game thread only.
	 */
	struct MATTEKARRENDITION_API FPrepareDeadlineHoldForTesting
	{
		FPrepareDeadlineHoldForTesting();
		~FPrepareDeadlineHoldForTesting();
		UE_NONCOPYABLE(FPrepareDeadlineHoldForTesting)
	};
#endif

private:
	void HandleBeginFrame();
	void PublishRendererCapabilitySnapshot();
	void EnforceRendererLaunchGate() const;
	void DisableFrameInterpolationUnderNullRhi() const;
	void ApplyRepresentationPlan(
		FMattekarRenditionAssetResolution& Resolution, FName ParticipantId,
		const FMattekarRenditionRequestVector& Requested,
		const FMattekarRenditionRequestVector& Effective,
		const TSet<FString>* UnavailableRuntimeRouteIds = nullptr,
		EMattekarRepresentationFallbackReason RuntimeUnavailableReason =
			EMattekarRepresentationFallbackReason::TransactionUnavailable) const;

	TUniquePtr<FMattekarRenditionCoordinator> Coordinator;
	TSharedPtr<const struct FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> DiscoverySnapshot;
	TMap<uint32, FString> EffectMeshPaths;
	FMattekarRendererCapabilityV1 RendererCapability;
	bool bRendererCapabilityPublished = false;
	FDelegateHandle BeginFrameHandle;
#if WITH_DEV_AUTOMATION_TESTS
	uint64 BeginFrameInvocationCountForTesting = 0;
#endif
};
