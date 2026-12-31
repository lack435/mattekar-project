#include "AcBiomeDressingDomain.h"
#include "AcAheadAllowance.h"
#include "AcSeasonDomain.h"
#include "AcBiomeDressingMaterial.h"
#include "AcRegionalScenery.h"
#include "AcVolcanicWallDressing.h"
#include "AcBiomeAuthoredMotion.h"
#include "AcBiomeDressingCustomData.h"
#include "AcBiomeMotionResolver.h"
#include "AcBiomeResponsePresentationResolver.h"
#include "AcBiomeMesoResolver.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDomainProfile.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcFrameContext.h"
#include "AcHoldPacing.h"
#include "AcLightingController.h"
#include "AcObjectMirror.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcSpellGroundDomain.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcVegetationWindDomain.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldSet.h"
#include "MattekarContentBootstrap.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "MattekarRenditionSubsystem.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UObject/UObjectGlobals.h"

/** What a frame gives to the ground cover of a place the player waits for out of sight of it. */
static constexpr double SceneCoverSeconds = 0.004;
/** The most it gives while a loading picture hides the world, however long that frame was. */
static constexpr double MaximumArrivalCoverSeconds = 0.05;

// A fixed slice a frame is far too little where the graphics chip draws only a few frames per second: the arrival
// opened without its ground cover, with the processor idle (#10103). A share of the frame cannot run away: it
// lengthens even a frame the processor alone fills by no more than that share.
static TAutoConsoleVariable<float> CVarCoveredFrameShare(TEXT("ac.biome.CoveredFrameShare"), 0.1f,
	TEXT("Share of the last frame's time spent building ground cover while a loading picture hides the world\n")
	TEXT("(0..0.5). 0.1 default; 0 = only the slice a frame gets in play, for comparison."));

// Short grass at night: the blades face the low moon head-on and never shadow each other, so
// they read day-bright over dark ground. Scale their albedo tint toward this at full night.
static TAutoConsoleVariable<float> CVarNightGrassBrightness(TEXT("ac.NightGrassBrightness"), 0.3f,
	TEXT("Short-grass brightness at the night anchor as a multiple of its authored tint (0..2; fades\n")
	TEXT("with the night blend). 0.3 default; 1 = unchanged; lower keeps grass from reading as day."));
// The per-landblock/residency component + instance ceilings and MaximumBuildInstancesPerTick
// moved with the landblock streaming pipeline to AcBiomeDressingDomainStreaming.cpp.
// MaximumDynamicObjectUpdatesPerTick / MaximumMesoVisibilityUpdatesPerTick /
// MaximumMesoRegistrationsPerTick moved with the meso subsystem to AcBiomeMesoResolver.cpp.

static int32 BiomeStreamingRadius(EAcBiomeDressingQuality Quality)
{
	switch (Quality)
	{
	case EAcBiomeDressingQuality::Low: return 1;
	case EAcBiomeDressingQuality::Medium:
	case EAcBiomeDressingQuality::High: return 2;
	case EAcBiomeDressingQuality::Ultra: return 3;
	default: return 0;
	}
}

// BiomeCullDistances moved with the landblock streaming pipeline to AcBiomeDressingDomainStreaming.cpp.
// MaximumUnknownObjectRadiusCm / MaximumMesoCoordinateMagnitudeCm / MinimumUprightCosine and the
// AreMesoObjectInputsEqual helper moved with the meso subsystem to AcBiomeMesoResolver.cpp.

int32 UAcBiomeDressingDomain::GetCommittedLandblockCount() const
{
	int32 Count = 0;
	for (const TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		Count += Pair.Value.bRevealed ? 1 : 0;
	}
	return Count;
}

FAcEnvironmentSpatialServiceStatusV1
UAcBiomeDressingDomain::GetEnvironmentSpatialServiceStatus() const
{
	return SurfaceResponse ? SurfaceResponse->GetEnvironmentSpatialServiceStatus() :
		FAcEnvironmentSpatialServiceStatusV1{};
}

const FAcBiomeSurfaceResponseStatusV1& UAcBiomeDressingDomain::GetSurfaceResponseStatus() const
{
	static const FAcBiomeSurfaceResponseStatusV1 Empty;
	return ResponsePresentation ? ResponsePresentation->GetSurfaceResponseStatus() : Empty;
}

int32 UAcBiomeDressingDomain::GetDeformationStampCount() const
{
	return ResponsePresentation ? ResponsePresentation->GetDeformationStampCount() : 0;
}

uint64 UAcBiomeDressingDomain::GetDeformationFieldEpoch() const
{
	return ResponsePresentation ? ResponsePresentation->GetDeformationFieldEpoch() : 0;
}

bool UAcBiomeDressingDomain::IsDeformationReducedMotion() const
{
	return ResponsePresentation ? ResponsePresentation->IsDeformationReducedMotion() : false;
}

bool UAcBiomeDressingDomain::HasContactDemand() const
{
	return ResponsePresentation ? ResponsePresentation->HasContactDemand() : false;
}

UAcBiomeDressingDomain::UAcBiomeDressingDomain()
{
	// Owned as a default subobject rather than created in Initialize: the response pipeline
	// (artifact identity, registrations) runs on domains that are exercised without Initialize
	// (automation tests construct the domain directly), so the resolver must always exist. Its
	// collaborators stay null until Initialize, which reproduces the pre-resolver inline state --
	// the SurfaceResponse-gated methods no-op exactly as they did when SurfaceResponse was null.
	ResponsePresentation = CreateDefaultSubobject<UAcBiomeResponsePresentationResolver>(
		TEXT("ResponsePresentation"));
	// Same rationale as ResponsePresentation: the meso subsystem must exist on domains exercised
	// without Initialize. It takes no collaborators (its calls pass the block map / dynamic bounds /
	// presentation in), so a bare default subobject is fully functional.
	MesoResolver = CreateDefaultSubobject<UAcBiomeMesoResolver>(TEXT("MesoResolver"));
	// The motion resolver likewise takes every input as a call argument, so its certified set
	// is real on Initialize-less domains too.
	MotionResolver = CreateDefaultSubobject<UAcBiomeMotionResolver>(TEXT("MotionResolver"));
}

UAcBiomeDressingDomain::~UAcBiomeDressingDomain() = default;

void UAcBiomeDressingDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	VegetationWind = Owner.GetDomain<UAcVegetationWindDomain>();
	Season = Owner.GetDomain<UAcSeasonDomain>();
	SurfaceResponse = Owner.GetDomain<UAcSurfaceResponseDomain>();
	EnvironmentInteraction = Owner.GetDomain<UAcEnvironmentInteractionDomain>();
	// GetDomain returns the first registered runtime cache: the setup-mesh cache the asset
	// library configures with the Local bound-mesh corpus.
	RuntimeSetupCache = Owner.GetDomain<UAcRuntimeContentCacheDomain>();
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	StreamableManager = MakePimpl<FStreamableManager>();
	ResponsePresentation->Initialize(SurfaceResponse, EnvironmentInteraction, MotionResolver, Streamer, Assets,
		Owner.GetDomain<UAcObjectMirror>(), Owner.GetDomain<UAcSpellGroundDomain>());
	BiomeDressingQuality = UMattekarPlayerSettings::Get()->GetBiomeDressingQuality();
	LoadDynamicBoundsArtifact();
	RegisterRenditionParticipant();
}

void UAcBiomeDressingDomain::Deinitialize()
{
	UnregisterRenditionParticipant();
	DestroyAll();
	ResetMesoState();
	TeleportGate = nullptr;
	Season = nullptr;
	FlowerMeshes.Reset();
	HoldBudgetScale = 1.0;
	if (ResponsePresentation)
	{
		ResponsePresentation->ReleaseResponsePresentation(
			true, Subsystem ? Subsystem->GetWorld() : nullptr);
		ResponsePresentation->Shutdown();
	}
	if (MotionResolver) { MotionResolver->ResetCertifiedMotion(); }
	Artifact.Reset();
	PreparedArtifacts.Reset();
	DynamicBoundsArtifact.Reset();
	CompactCoverageArtifact.Reset();
	FamilyDressingArtifact.Reset();
	SpeciesBindings.Reset();
	RuntimeSpeciesPins.Reset();
	ProfileAsset = nullptr;
	ArtifactGeneration = 0;
	CatalogEpoch = 0;
	ProviderCandidateIdentity.Reset();
	FailedBlocks.Reset();
	BiomeDressingQuality = EAcBiomeDressingQuality::High;
	bMesoProfileEnabled = true;
	bRemasteredOnlyAdmitted = false;
#if WITH_DEV_AUTOMATION_TESTS
	TestResidentLandblocks.Reset();
	bUseTestResidentLandblocks = false;
	TestBuildInstancesPerTick = 0;
	bTestArtifactInjected = false;
	PreTestDynamicBoundsArtifact.Reset();
#endif
	Streamer = nullptr;
	Assets = nullptr;
	SurfaceResponse = nullptr;
	EnvironmentInteraction = nullptr;
	RuntimeSetupCache = nullptr;
	StreamableManager.Reset();
	RenditionSubsystem = nullptr;
	Subsystem = nullptr;
}

static bool HasSameArtifactIdentities(
	const FAcBiomeArtifactIdentities& Left, const FAcBiomeArtifactIdentities& Right)
{
	return Left.MatchesExceptExclusion(Right) && Left.Exclusion == Right.Exclusion;
}

static bool HasSameSpeciesBindings(
	const TArray<FAcBiomeSpeciesBinding>& Left, const TArray<FAcBiomeSpeciesBinding>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		const FAcBiomeSpeciesBinding& A = Left[Index];
		const FAcBiomeSpeciesBinding& B = Right[Index];
		if (A.SpeciesKey != B.SpeciesKey ||
			A.Mesh != B.Mesh ||
			A.AlternateMeshes != B.AlternateMeshes ||
			A.Material != B.Material ||
			A.MeshCandidateIdentity != B.MeshCandidateIdentity ||
			A.MaterialCandidateIdentity != B.MaterialCandidateIdentity ||
			A.LodPolicy != B.LodPolicy ||
			A.bCastShadow != B.bCastShadow ||
			A.bOmitted != B.bOmitted)
		{
			return false;
		}
	}
	return true;
}

static bool HasSameCompactCoverage(
	const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& Left,
	const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& Right)
{
	return Left == Right || (Left && Right && Left->HasSameDescriptor(*Right));
}

static bool HasSameFamilyDressing(
	const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& Left,
	const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& Right)
{
	return Left == Right || (Left && Right && Left->HasSameDescriptor(*Right));
}

void UAcBiomeDressingDomain::SetBiomeDressingQuality(EAcBiomeDressingQuality InQuality)
{
	if (!StaticEnum<EAcBiomeDressingQuality>()->IsValidEnumValue(
		static_cast<int64>(InQuality)))
	{
		InQuality = EAcBiomeDressingQuality::High;
	}
	if (BiomeDressingQuality == InQuality &&
		(InQuality != EAcBiomeDressingQuality::Off || !Artifact))
	{
		return;
	}
	BiomeDressingQuality = InQuality;
	if (BiomeDressingQuality == EAcBiomeDressingQuality::Off)
	{
		ClearResolvedCandidate();
		return;
	}
	// Keep resident grass visible until each block's replacement swaps in atomically (#8219).
	MarkResidentBlocksForRebuild();
}

bool UAcBiomeDressingDomain::CaptureRenditionContinuity(TArray<uint8>& OutBytes) const
{
	OutBytes.Reset();
	static constexpr uint32 Schema = 1;
	uint64 HandleDigest = 1469598103934665603ull;
	auto Mix = [&HandleDigest](uint64 Value)
	{
		HandleDigest ^= Value;
		HandleDigest *= 1099511628211ull;
	};
	TArray<uint32> Landblocks;
	CommittedActors.GetKeys(Landblocks);
	Landblocks.Sort();
	for (uint32 Landblock : Landblocks)
	{
		const FCommittedBlock& Block = CommittedActors.FindChecked(Landblock);
		Mix(Landblock);
		Mix(Block.StreamGeneration);
		Mix(Block.Actor.IsValid() ? Block.Actor->GetUniqueID() : 0);
		Mix(static_cast<uint64>(Block.ComponentCount));
		Mix(static_cast<uint64>(Block.InstanceCount));
		for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Component :
			Block.MesoComponents)
		{
			Mix(Component.IsValid() ? Component->GetUniqueID() : 0);
		}
	}
	Mix(PendingBlock ? PendingBlock->Landblock : 0);
	Mix(PendingBlock && PendingBlock->Actor.IsValid()
		? PendingBlock->Actor->GetUniqueID() : 0);
	const uint32 CommittedCount = static_cast<uint32>(Landblocks.Num());
	OutBytes.Append(reinterpret_cast<const uint8*>(&Schema), sizeof(Schema));
	OutBytes.Append(reinterpret_cast<const uint8*>(&ArtifactGeneration), sizeof(ArtifactGeneration));
	OutBytes.Append(reinterpret_cast<const uint8*>(&CatalogEpoch), sizeof(CatalogEpoch));
	const uint64 ActiveMesoWorldEpoch = MesoResolver ? MesoResolver->GetActiveWorldEpoch() : 0;
	OutBytes.Append(reinterpret_cast<const uint8*>(&ActiveMesoWorldEpoch), sizeof(ActiveMesoWorldEpoch));
	OutBytes.Append(reinterpret_cast<const uint8*>(&CommittedCount), sizeof(CommittedCount));
	OutBytes.Append(reinterpret_cast<const uint8*>(&HandleDigest), sizeof(HandleDigest));
	return OutBytes.Num() <= FMattekarRenditionP1Limits::MaxContinuityBytes;
}

bool UAcBiomeDressingDomain::CommitPreparedArtifact(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, FString& OutError)
{
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> ProviderBounds =
		DynamicBoundsArtifact;
#if WITH_DEV_AUTOMATION_TESTS
	if (bTestArtifactInjected)
	{
		ProviderBounds = PreTestDynamicBoundsArtifact;
	}
#endif
	const bool bCommitted = CommitPreparedArtifactWithBounds(MoveTemp(InArtifacts), ProviderBounds,
		nullptr, nullptr,
		InSpeciesBindings, InGeneration, false, FString(), OutError);
#if WITH_DEV_AUTOMATION_TESTS
	if (bCommitted)
	{
		DynamicBoundsArtifact = MoveTemp(ProviderBounds);
		ResetTestArtifactOwnership(false);
	}
#endif
	return bCommitted;
}

bool UAcBiomeDressingDomain::CommitPreparedArtifact(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, FString& OutError)
{
	const bool bCommitted = CommitPreparedArtifactWithBounds(MoveTemp(InArtifacts),
		InDynamicBounds, nullptr, nullptr, InSpeciesBindings, InGeneration, true, FString(), OutError);
#if WITH_DEV_AUTOMATION_TESTS
	if (bCommitted)
	{
		ResetTestArtifactOwnership(false);
	}
#endif
	return bCommitted;
}

bool UAcBiomeDressingDomain::CommitPreparedArtifact(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, const FString& InProviderCandidateIdentity, FString& OutError)
{
	const bool bCommitted = CommitPreparedArtifactWithBounds(MoveTemp(InArtifacts),
		InDynamicBounds, nullptr, nullptr, InSpeciesBindings, InGeneration, true,
		InProviderCandidateIdentity, OutError);
#if WITH_DEV_AUTOMATION_TESTS
	if (bCommitted)
	{
		ResetTestArtifactOwnership(false);
	}
#endif
	return bCommitted;
}

bool UAcBiomeDressingDomain::CommitPreparedArtifact(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
	const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& InCompactCoverage,
	const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& InFamilyDressing,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, const FString& InProviderCandidateIdentity, FString& OutError)
{
	const bool bCommitted = CommitPreparedArtifactWithBounds(MoveTemp(InArtifacts),
		InDynamicBounds, InCompactCoverage, InFamilyDressing, InSpeciesBindings, InGeneration, true,
		InProviderCandidateIdentity, OutError);
#if WITH_DEV_AUTOMATION_TESTS
	if (bCommitted)
	{
		ResetTestArtifactOwnership(false);
	}
#endif
	return bCommitted;
}

void UAcBiomeDressingDomain::SetGroundFields(
	TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> InGroundFields)
{
	check(IsInGameThread());
	if (GroundFields == InGroundFields ||
		(GroundFields && InGroundFields && GroundFields->HasSamePayload(*InGroundFields)))
	{
		return;
	}
	GroundFields = MoveTemp(InGroundFields);
	// Plans already built or in flight sampled the old fields: the generation bump discards
	// them, and resident blocks swap in place once rebuilt.
	MarkResidentBlocksForRebuild();
}

void UAcBiomeDressingDomain::RefreshWorldSetTiers()
{
	const FString& CurrentRoot = AcWorldSet::GetTierRoot();
	if (WorldTierRoot == CurrentRoot)
	{
		return;
	}
	WorldTierRoot = CurrentRoot;
	CompactCoverageArtifact.Reset();
	FamilyDressingArtifact.Reset();
	GroundFields.Reset();
	DestroyAll();
	FailedBlocks.Reset();
	bWorldTiersLoading = !WorldTierRoot.IsEmpty();
	if (!bWorldTiersLoading)
	{
		return;
	}
	const TWeakObjectPtr<UAcBiomeDressingDomain> WeakOwner(this);
	Async(EAsyncExecution::ThreadPool, [WeakOwner, Root = WorldTierRoot]()
	{
		AcWorldSet::FBiomeTiers Tiers = AcWorldSet::LoadBiomeTiers(Root);
		AsyncTask(ENamedThreads::GameThread, [WeakOwner, Root, Tiers = MoveTemp(Tiers)]() mutable
		{
			UAcBiomeDressingDomain* Owner = WeakOwner.Get();
			if (Owner && Owner->WorldTierRoot == Root)
			{
				Owner->bWorldTiersLoading = false;
			}
			if (Owner && Owner->Artifact && Owner->WorldTierRoot == Root && AcWorldSet::GetTierRoot() == Root)
			{
				Owner->CompactCoverageArtifact = MoveTemp(Tiers.Coverage);
				Owner->FamilyDressingArtifact = MoveTemp(Tiers.Dressing);
				Owner->SetGroundFields(MoveTemp(Tiers.Fields));
			}
		});
	});
}

void UAcBiomeDressingDomain::ReloadGroundCoverForAuthoring(
	TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> InGroundFields)
{
	check(IsInGameThread());
	const FString ContentRoot = FMattekarContentBootstrap::GetInstalledContentRoot();
	FString Error;
	// Only tiers the committed provider uses are reopened; a failed reopen keeps the old one.
	if (CompactCoverageArtifact)
	{
		if (TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Reopened =
			FAcBiomeCompactCoverageArtifact::OpenTier(FAcBiomeCompactCoverageArtifact::TierDirectory(ContentRoot), Error))
		{
			CompactCoverageArtifact = MoveTemp(Reopened);
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome coverage tier kept as it was: %s"), *Error);
		}
	}
	if (FamilyDressingArtifact)
	{
		if (TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Reopened =
			FAcBiomeFamilyDressingArtifact::OpenTier(FAcBiomeFamilyDressingArtifact::TierDirectory(ContentRoot), Error))
		{
			FamilyDressingArtifact = MoveTemp(Reopened);
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome family dressing tier kept as it was: %s"), *Error);
		}
	}
	GroundFields = MoveTemp(InGroundFields);
	DestroyAll();
	FailedBlocks.Reset();
}

bool UAcBiomeDressingDomain::CommitPreparedArtifactWithBounds(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
	const TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>& InCompactCoverage,
	const TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>& InFamilyDressing,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, bool bReplaceDynamicBounds,
	const FString& InProviderCandidateIdentity, FString& OutError)
{
	if (!IsInGameThread())
	{
		OutError = TEXT("biome artifact commit must run on the game thread");
		return false;
	}
	if (!ValidatePreparedArtifact(
			InArtifacts, InDynamicBounds, InSpeciesBindings, InGeneration, OutError))
	{
		return false;
	}
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& EffectiveBounds =
		bReplaceDynamicBounds ? InDynamicBounds : DynamicBoundsArtifact;
	FAcBiomeArtifactGenerationV2 ResponseGeneration;
	ResponseGeneration.Identity = AcMakeBiomeResponseArtifactIdentity(
		InArtifacts->GetDressing()->GetIdentities(), EffectiveBounds->GetArtifactIdentity(),
		InProviderCandidateIdentity);
	ResponseGeneration.RuntimeGeneration = InGeneration;
	ResponseGeneration.TownWearIdentity = Streamer ? Streamer->GetTownWearIdentity() : FAcBiomeDigest{};
	const bool bSameResponseArtifact = !ResponsePresentation ||
		(ResponsePresentation->GetResponseArtifactGeneration().Identity == ResponseGeneration.Identity &&
		 ResponsePresentation->GetResponseArtifactGeneration().TownWearIdentity == ResponseGeneration.TownWearIdentity);
	const bool bSameProvider =
#if WITH_DEV_AUTOMATION_TESTS
		!bTestArtifactInjected &&
#endif
		PreparedArtifacts && Artifact && DynamicBoundsArtifact &&
		EffectiveBounds &&
		ProviderCandidateIdentity == InProviderCandidateIdentity &&
		HasSameArtifactIdentities(Artifact->GetIdentities(), InArtifacts->GetDressing()->GetIdentities()) &&
		Artifact->GetSourceIdentity() == InArtifacts->GetDressing()->GetSourceIdentity() &&
		Artifact->GetExclusionIdentity() == InArtifacts->GetDressing()->GetExclusionIdentity() &&
		Artifact->GetPlacementCount() == InArtifacts->GetDressing()->GetPlacementCount() &&
		PreparedArtifacts->GetExclusion()->GetArtifactIdentity() == InArtifacts->GetExclusion()->GetArtifactIdentity() &&
		DynamicBoundsArtifact->GetArtifactIdentity() == EffectiveBounds->GetArtifactIdentity() &&
		HasSameCompactCoverage(CompactCoverageArtifact, InCompactCoverage) &&
		HasSameFamilyDressing(FamilyDressingArtifact, InFamilyDressing) &&
		HasSameSpeciesBindings(SpeciesBindings, InSpeciesBindings) &&
		bSameResponseArtifact;
	if (bSameProvider)
	{
		// Same provider/artifacts/species (e.g. a live High <-> Ultra quality transition): keep
		// resident blocks and lazily-opened tier chunks intact instead of wiping the world (#8219).
		PreparedArtifacts = MoveTemp(InArtifacts);
		Artifact = PreparedArtifacts->GetDressing();
		SpeciesBindings = InSpeciesBindings;
		ArtifactGeneration = InGeneration;
		if (ResponsePresentation) { ResponsePresentation->AdvanceRuntimeGeneration(InGeneration); }
		return true;
	}
	DestroyAll();
#if WITH_DEV_AUTOMATION_TESTS
	if (bReplaceDynamicBounds && !bTestArtifactInjected)
	{
		PreTestDynamicBoundsArtifact = DynamicBoundsArtifact;
		bTestArtifactInjected = true;
	}
#endif
	if (bReplaceDynamicBounds)
	{
		DynamicBoundsArtifact = InDynamicBounds;
	}
	PreparedArtifacts = MoveTemp(InArtifacts);
	Artifact = PreparedArtifacts->GetDressing();
	CompactCoverageArtifact = InCompactCoverage;
	FamilyDressingArtifact = InFamilyDressing;
	SpeciesBindings = InSpeciesBindings;
	ArtifactGeneration = InGeneration;
	ProviderCandidateIdentity = InProviderCandidateIdentity;
	if (ResponsePresentation) { ResponsePresentation->BeginArtifact(ResponseGeneration); }
	RebuildCertifiedMotionMeshes();
	FailedBlocks.Reset();
	return true;
}

bool UAcBiomeDressingDomain::ValidatePreparedArtifact(
	const TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe>& InArtifacts,
	const TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe>& InDynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, FString& OutError) const
{
	OutError.Reset();
	if (!InArtifacts || !InArtifacts->GetExclusion() || !InArtifacts->GetDressing() ||
		InGeneration == 0)
	{
		OutError = TEXT("validated biome artifact pair and nonzero generation are required");
		return false;
	}
	if (!InDynamicBounds)
	{
		OutError = TEXT("a validated ACBO artifact resolved by content bootstrap is required");
		return false;
	}
	if (!(InArtifacts->GetExclusion()->GetIdentities().Bounds ==
		InDynamicBounds->GetArtifactIdentity()))
	{
		OutError = TEXT("ACBX does not bind the resolved ACBO artifact bytes");
		return false;
	}
	TSet<FString> SpeciesKeys;
	for (const FAcBiomeSpeciesBinding& Binding : InSpeciesBindings)
	{
		if (Binding.SpeciesKey.IsEmpty() || (Binding.bOmitted ? Binding.Mesh != nullptr : !Binding.Mesh) ||
			Binding.MeshCandidateIdentity.IsEmpty() ||
			Binding.MaterialCandidateIdentity.IsEmpty() || Binding.LodPolicy.IsEmpty() ||
			SpeciesKeys.Contains(Binding.SpeciesKey))
		{
			OutError = TEXT("biome species bindings are incomplete or duplicated");
			return false;
		}
		SpeciesKeys.Add(Binding.SpeciesKey);
	}
	return true;
}

void UAcBiomeDressingDomain::LoadDynamicBoundsArtifact()
{
	DynamicBoundsArtifact.Reset();
	FString Path = AcUtil::AcLooseArtifactPath(
		TEXT("payload/environment/biome/dynamic_bounds.bin"));
	if (Path.IsEmpty())
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("biome dynamic bounds unavailable from the accepted content provider"));
		return;
	}
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("biome dynamic bounds could not be read: %s"), *Path);
		return;
	}
	FString Error;
	DynamicBoundsArtifact = FAcBiomeDynamicBoundsArtifact::Parse(Bytes, Error);
	if (!DynamicBoundsArtifact)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("biome dynamic bounds rejected: %s (%s)"),
			*Path, *Error);
		return;
	}
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	UE_LOG(LogAcWorldStream, Log,
		TEXT("loaded %d biome dynamic bounds from %s (provider generation %llu)"),
		DynamicBoundsArtifact->GetRecordCount(), *Path,
		static_cast<unsigned long long>(
			Snapshot.HasAcceptedLocal() ? Snapshot.CommitGeneration : 0));
}

FString UAcBiomeDressingDomain::MakeDynamicBoundSemanticKey(uint32 ModelId)
{
	const TCHAR* Prefix = (ModelId >> 24) == 0x01u ? TEXT("gfx") : TEXT("setup");
	return FString::Printf(TEXT("%s/0x%08x"), Prefix, ModelId);
}

FAcBiomeMesoCullReadiness UAcBiomeDressingDomain::GetMesoCullReadiness(
	uint32 Landblock) const
{
	return MesoResolver ? MesoResolver->GetMesoCullReadiness(Landblock) : FAcBiomeMesoCullReadiness{};
}

bool UAcBiomeDressingDomain::IsBlockDressingSettled(uint32 Landblock) const
{
	if (!WantedLandblocks.Contains(Landblock) || FailedBlocks.Contains(Landblock))
	{
		return true;
	}
	if (const FCommittedBlock* Block = CommittedActors.Find(Landblock))
	{
		return Block->bRevealed && !Block->bNeedsRebuild;
	}
	const bool bHasSparseBlock = Artifact && Artifact->FindBlock(Landblock) != nullptr;
	if (!bHasSparseBlock && !HasCompactBlock(Landblock) && !HasFamilyBlock(Landblock))
	{
		return true;
	}
	// A block the residency cap keeps out is never built, so it cannot hold the reveal.
	return CommittedActors.Num() >= MaximumActiveLandblocks;
}

bool UAcBiomeDressingDomain::IsLandblockRevealSafe(uint32 Landblock) const
{
	if (bWorldTiersLoading && !WantedLandblocks.IsEmpty())
	{
		return false;
	}
	// The player sees the ground cover of the blocks beside theirs as soon as the tunnel lifts,
	// so the reveal waits for those too; the rings beyond stream in under distance fade.
	const int32 CenterX = static_cast<int32>((Landblock >> 8) & 0xFFu);
	const int32 CenterY = static_cast<int32>(Landblock & 0xFFu);
	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			const int32 X = CenterX + DeltaX;
			const int32 Y = CenterY + DeltaY;
			if (X >= 0 && X <= 0xFF && Y >= 0 && Y <= 0xFF &&
				!IsBlockDressingSettled(static_cast<uint32>((X << 8) | Y)))
			{
				return false;
			}
		}
	}
	const FCommittedBlock* Block = CommittedActors.Find(Landblock);
	if (!Block || Block->MesoInstances.IsEmpty() || !Block->bMesoVisible)
	{
		return true;
	}
	const FAcBiomeMesoCullReadiness Readiness = GetMesoCullReadiness(Landblock);
	return Readiness.Status == EAcBiomeMesoCullReadiness::Ready &&
		Block->AppliedCullGeneration == Readiness.CullGeneration;
}

// BuildMesoObjectObservation / SynchronizeMesoObjects / RegisterCommittedBlock / SetMesoVisible /
// UpdateMesoVisibility moved to UAcBiomeMesoResolver. TickDomain, AdvancePendingBlock and DestroyBlock
// drive them through the owned MesoResolver below.

void UAcBiomeDressingDomain::ResetMesoState()
{
	if (MesoResolver)
	{
		MesoResolver->ResetMesoState();
	}
}

void UAcBiomeDressingDomain::RebuildCertifiedMotionMeshes()
{
	if (MotionResolver)
	{
		MotionResolver->RebuildCertifiedMotionMeshes(Artifact.Get(), SpeciesBindings);
	}
}

double UAcBiomeDressingDomain::GetArrivalCoverSeconds(double FrameSeconds)
{
	const double Share = FMath::Clamp(static_cast<double>(CVarCoveredFrameShare.GetValueOnGameThread()), 0.0, 0.5);
	return FMath::Clamp(FrameSeconds * Share, 0.0, MaximumArrivalCoverSeconds);
}

void UAcBiomeDressingDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
#if WITH_DEV_AUTOMATION_TESTS
	const uint64 TickStartCycles = FPlatformTime::Cycles64();
	ON_SCOPE_EXIT
	{
		LastTickMilliseconds = static_cast<float>(FPlatformTime::ToMilliseconds64(
			FPlatformTime::Cycles64() - TickStartCycles));
	};
#endif
	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsResponse = 0.0, MsCollect = 0.0, MsRadius = 0.0, MsPrune = 0.0, MsPending = 0.0,
		MsScan = 0.0, MsMeso = 0.0, MsRetire = 0.0, MsAwaited = 0.0;
	const FAcAheadAllowance::FSpend Spend;
	// While a loading hold covers the world the per-tick build caps follow the Frame Rate Limit (#4480).
	// So does the character scene, but for the cover of a place made ready beside the one shown.
	HoldBudgetScale = Ctx.bCharacterScene && !Ctx.bStreamsAhead ? AcHoldPacing::GetSceneBudgetScale(Ctx.bStreamsCovered) : TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0;
	const bool bStartingCoveringHold = TeleportGate && TeleportGate->WillBeginCoveringHoldThisTick(Ctx);
	const bool bCoveredByPortal = bStartingCoveringHold || (TeleportGate && TeleportGate->HidesWorld());
	UpdateNightGrass();
	ApplySmallCoverDistanceScaleIfChanged();
	if (!bStartingCoveringHold)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsRetire);
		DrainRetiredBlocks(false);
	}
	bool bSkipResponseBehindCover = bStartingCoveringHold;
	if (!bSkipResponseBehindCover && bCoveredByPortal && !CommittedActors.IsEmpty())
	{
		for (const TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
		{
			if (!WantedLandblocks.Contains(Pair.Key))
			{
				bSkipResponseBehindCover = true;
				break;
			}
		}
	}
	if (!bSkipResponseBehindCover)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsResponse);
		if (ResponsePresentation)
		{
			ResponsePresentation->UpdateResponsePresentation(
				CommittedActors, Ctx.World, Dt, Artifact.Get(), BiomeDressingQuality);
		}
	}
	if (!Artifact || BiomeDressingQuality == EAcBiomeDressingQuality::Off ||
		!Ctx.bInWorld || !Ctx.World)
	{
		if (Ctx.World)
		{
			if (UAcRegionalScenerySubsystem* Regional = Ctx.World->GetSubsystem<UAcRegionalScenerySubsystem>())
			{
				Regional->ClearVisible();
			}
		}
		if (BiomeDressingQuality == EAcBiomeDressingQuality::Off &&
			(Artifact || PreparedArtifacts || !SpeciesBindings.IsEmpty()))
		{
			ClearResolvedCandidate();
		}
		else if (!Ctx.bInWorld)
		{
			DestroyAll();
			ResetMesoState();
		}
		WantedLandblocks.Reset();
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (!bTestArtifactInjected)
#endif
	{
		RefreshWorldSetTiers();
	}
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Presentation =
		Ctx.PresentationProvider.GetPresentationFrame();
	const bool bPresentationValid = Presentation && Presentation->bCoherent &&
		Presentation->bObjectTableComplete && Presentation->bInWorld &&
		Presentation->SourceEpoch.IsValid();
	if (bPresentationValid)
	{
		MesoResolver->BeginWorldIfSourceChanged(Presentation->SourceEpoch, CommittedActors);
	}
	TSet<uint32> Resident;
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsCollect);
		CollectResidentLandblocks(Resident);
	}
	if (UAcRegionalScenerySubsystem* Regional = Ctx.World->GetSubsystem<UAcRegionalScenerySubsystem>())
	{
		if (Streamer && bPresentationValid && Presentation->bHavePlayerLandblock && bRemasteredOnlyAdmitted)
		{
			// One landblock of it can take several milliseconds.
			bRegionalWaits = !FAcAheadAllowance::HasRoomForStep();
			if (!bRegionalWaits)
			{
				Regional->Update(*Streamer, Resident, Presentation->PlayerLandblock, BiomeStreamingRadius(BiomeDressingQuality));
			}
		}
		else
		{
			bRegionalWaits = false;
			Regional->ClearVisible();
		}
	}
	RemoveUncoveredLandblocks(Resident);
	if (bPresentationValid && Presentation->bHavePlayerLandblock)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsRadius);
		FilterResidentLandblocksToBiomeRadius(Resident, Presentation->PlayerLandblock,
			BiomeStreamingRadius(BiomeDressingQuality));
	}
	WantedLandblocks = Resident;
	FollowClearings();
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsPrune);
		TArray<uint32> Remove;
		const bool bSpring = Season && Season->GetEffectiveSeason() == EAcSeason::Spring;
		// During an ease crossing (flowers invisible at weight ~0) spread flower <-> grass swaps across ticks
		// so resident blocks do not rebuild every HISM LOD tree on one frame (#8198).
		const bool bPaceFlowers = !bSpring || !Season || Season->GetSpringWeight() < 0.05f;
		bool bUpdatedFlowersThisTick = false;
		for (TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
		{
			if (!Resident.Contains(Pair.Key))
			{
				Remove.Add(Pair.Key);
			}
			else if (!Pair.Value.Flowers.IsEmpty() && Pair.Value.bFlowering != bSpring &&
				(!bPaceFlowers || !bUpdatedFlowersThisTick))
			{
				UpdateFlowers(Pair.Key, Pair.Value);
				bUpdatedFlowersThisTick = true;
			}
		}
		// Behind a loading hold's cover (including Tick 0 before TeleportGate ticks, #9947) the window that was left goes a slice a frame (#9462).
		// On Tick 0 itself, let the portal tunnel raise before pruning; ClearDeparturesOnceVisible flushes if cover does not engage.
		if (!bStartingCoveringHold)
		{
			const bool bCovered = TeleportGate && TeleportGate->HidesWorld();
			const double PruneDeadline = FPlatformTime::Seconds() + AcHoldPacing::ScaleSeconds(0.004, HoldBudgetScale);
			int32 Pruned = 0;
			for (uint32 Landblock : Remove)
			{
				if (bCovered && AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
					PruneDeadline, FPlatformTime::Seconds(), Pruned)) { break; }
				DestroyBlock(Landblock, true);
				++Pruned;
			}
		}
		if (PendingBlock && !Resident.Contains(PendingBlock->Landblock))
		{
			if (!PendingBlock->bAwaitingResponseRegistration)
			{
				if (AActor* Actor = PendingBlock->Actor.Get())
				{
					RetireBlockActor(*Actor);
				}
			}
			if (PendingBlock->ReplacedBlock)
			{
				RetireReplacedBlock(PendingBlock->Landblock, *PendingBlock->ReplacedBlock, true);
			}
			PendingBlock.Reset();
		}
	}
	const uint32 NearestTo = bPresentationValid && Presentation->bHavePlayerLandblock ? Presentation->PlayerLandblock : 0;
	const double AwaitedSeconds = Ctx.bCharacterScene && Ctx.bStreamsCovered ? SceneCoverSeconds
		: !bStartingCoveringHold && TeleportGate && TeleportGate->HidesArrival() ? GetArrivalCoverSeconds(Dt) : 0.0;
	if (PendingBlock && !bStartingCoveringHold && !Ctx.bStreamRests && !FAcAheadAllowance::IsSpent())
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsPending);
		AdvancePendingBlock();
	}
	if (!PendingBlock && !bStartingCoveringHold && !Ctx.bStreamRests && FAcAheadAllowance::HasRoomForStep())
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsScan);
		StartNextBlock(Resident, NearestTo, *Ctx.World);
	}
	if (AwaitedSeconds > 0.0 && !Ctx.bStreamRests)
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsAwaited);
		// The player waits for it, so one block follows the other within the frame, and the next is planned meanwhile.
		const double Deadline = FPlatformTime::Seconds() + AwaitedSeconds;
		bool bAdvances = true;
		while (bAdvances && FPlatformTime::Seconds() < Deadline)
		{
			bAdvances = PendingBlock ? !PendingBlock->bAwaitingResponseRegistration : StartNextBlock(Resident, NearestTo, *Ctx.World);
			if (bAdvances && PendingBlock)
			{
				AdvancePendingBlock();
			}
		}
		if (PendingBlock)
		{
			PlanNextBlock(Resident, NearestTo);
		}
	}
	{
		AcDomainProfile::FScopedMs Scope(bProfile, MsMeso);
		MesoResolver->UpdatePresentation(
			bPresentationValid, Presentation.Get(), DynamicBoundsArtifact.Get(), CommittedActors,
			HoldBudgetScale);
	}
	if (bProfile)
	{
		UE_LOG(LogAcWorldStream, Log,
			TEXT("[biome-prof] resident %d committed %d instances %d | response %.3f | collect %.3f | radius %.3f | prune %.3f | pending %.3f | scan %.3f | meso %.3f | retire %.3f | awaited %.3f"),
			Resident.Num(), CommittedActors.Num(), CommittedInstanceCount, MsResponse, MsCollect, MsRadius, MsPrune,
			MsPending, MsScan, MsMeso, MsRetire, MsAwaited);
	}
}

void UAcBiomeDressingDomain::RegisterNightGrassMaterial(UMaterialInstanceDynamic& Material)
{
	// Called right after the authored tint is (re)applied, so the current value is the base.
	FLinearColor Base = FLinearColor::White;
	Material.GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("BiomeColorTint")), Base);
	NightGrassMaterials.Add(&Material, Base);
	if (AppliedNightGrassFactor != 1.0f)
	{
		FLinearColor Scaled = Base * AppliedNightGrassFactor;
		Scaled.A = Base.A;
		Material.SetVectorParameterValue(TEXT("BiomeColorTint"), Scaled);
	}
}

void UAcBiomeDressingDomain::UpdateNightGrass()
{
	const float Setting = CVarNightGrassBrightness.GetValueOnGameThread();
	const float Factor = FMath::Lerp(1.0f, FMath::IsFinite(Setting) ? FMath::Clamp(Setting, 0.0f, 2.0f) : 1.0f,
		FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f));
	if (FMath::IsNearlyEqual(Factor, AppliedNightGrassFactor, 0.002f))
	{
		return;
	}
	AppliedNightGrassFactor = Factor;
	for (auto It = NightGrassMaterials.CreateIterator(); It; ++It)
	{
		UMaterialInstanceDynamic* Material = It->Key.Get();
		if (!Material)
		{
			It.RemoveCurrent();
			continue;
		}
		FLinearColor Scaled = It->Value * Factor;
		Scaled.A = It->Value.A;
		Material->SetVectorParameterValue(TEXT("BiomeColorTint"), Scaled);
	}
}

void UAcBiomeDressingDomain::OnBridgeLost()
{
	const FAcBiomeArtifactGenerationV2 RetainedArtifact = ResponsePresentation
		? ResponsePresentation->GetResponseArtifactGeneration() : FAcBiomeArtifactGenerationV2{};
	DestroyAll();
	ResetMesoState();
	if (ResponsePresentation)
	{
		ResponsePresentation->ReleaseResponsePresentation(
			true, Subsystem ? Subsystem->GetWorld() : nullptr);
	}
	if (Artifact && RetainedArtifact.IsValid())
	{
		if (ResponsePresentation) { ResponsePresentation->BeginArtifact(RetainedArtifact); }
		// The artifact and species bindings survive the loss, so the certified motion set they
		// derive stays valid. Re-deriving it walks every placement in the world (~42 ms, #2177);
		// only the binding revision must reset so the next refresh republishes.
		if (MotionResolver) { MotionResolver->InvalidateOriginalMotionBindings(); }
	}
	else if (MotionResolver)
	{
		MotionResolver->ResetCertifiedMotion();
	}
}

void UAcBiomeDressingDomain::OnWorldPresentationHibernated()
{
	OnBridgeLost();
	if (UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		if (UAcRegionalScenerySubsystem* Regional = World->GetSubsystem<UAcRegionalScenerySubsystem>())
		{
			Regional->ClearVisible();
		}
	}
	FlowerMeshes.Reset();
	WantedLandblocks.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
int32 UAcBiomeDressingDomain::GetCertifiedMotionMeshCountForTesting() const
{
	return MotionResolver ? MotionResolver->GetCertifiedMotionMeshCount() : 0;
}

void UAcBiomeDressingDomain::ResetTestArtifactOwnership(bool bRestorePreTestDynamicBounds)
{
	TestResidentLandblocks.Reset();
	bUseTestResidentLandblocks = false;
	TestBuildInstancesPerTick = 0;
	if (bRestorePreTestDynamicBounds && bTestArtifactInjected)
	{
		DynamicBoundsArtifact = MoveTemp(PreTestDynamicBoundsArtifact);
	}
	PreTestDynamicBoundsArtifact.Reset();
	bTestArtifactInjected = false;
}

bool UAcBiomeDressingDomain::CommitPreparedArtifactForTesting(
	TSharedPtr<const FAcBiomePreparedArtifacts, ESPMode::ThreadSafe> InArtifacts,
	TSharedPtr<const FAcBiomeDynamicBoundsArtifact, ESPMode::ThreadSafe> InDynamicBounds,
	const TArray<FAcBiomeSpeciesBinding>& InSpeciesBindings,
	uint64 InGeneration, FString& OutError)
{
	return CommitPreparedArtifactWithBounds(MoveTemp(InArtifacts), InDynamicBounds,
		nullptr, nullptr, InSpeciesBindings, InGeneration, true, FString(), OutError);
}

void UAcBiomeDressingDomain::ClearPreparedArtifactForTesting()
{
	DestroyAll();
	ResetMesoState();
	Artifact.Reset();
	CompactCoverageArtifact.Reset();
	FamilyDressingArtifact.Reset();
	PreparedArtifacts.Reset();
	SpeciesBindings.Reset();
	ArtifactGeneration = 0;
	FailedBlocks.Reset();
	if (ResponsePresentation)
	{
		ResponsePresentation->ReleaseResponsePresentation(
			true, Subsystem ? Subsystem->GetWorld() : nullptr);
	}
	if (MotionResolver) { MotionResolver->ResetCertifiedMotion(); }
	ResetTestArtifactOwnership(true);
}

void UAcBiomeDressingDomain::SetResidentLandblocksForTesting(
	const TSet<uint32>& InLandblocks)
{
	bUseTestResidentLandblocks = true;
	TestResidentLandblocks = InLandblocks;
}

void UAcBiomeDressingDomain::ResetPerformanceMetricsForTesting()
{
	LastTickMilliseconds = 0.0f;
	LastCommitMilliseconds = 0.0f;
}

void UAcBiomeDressingDomain::SetBuildInstancesPerTickForTesting(int32 InBudget)
{
	TestBuildInstancesPerTick = FMath::Max(0, InBudget);
}

AActor* UAcBiomeDressingDomain::GetCommittedActorForTesting(uint32 Landblock) const
{
	const FCommittedBlock* Committed = CommittedActors.Find(Landblock);
	return Committed ? Committed->Actor.Get() : nullptr;
}

AActor* UAcBiomeDressingDomain::GetPendingActorForTesting() const
{
	return PendingBlock ? PendingBlock->Actor.Get() : nullptr;
}

int32 UAcBiomeDressingDomain::GetRegisteredMesoLandblockCountForTesting() const
{
	return MesoResolver ? MesoResolver->GetRegisteredLandblockCount() : 0;
}

int32 UAcBiomeDressingDomain::GetCommittedMesoComponentCountForTesting() const
{
	int32 Count = 0;
	for (const TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		Count += Pair.Value.MesoComponents.Num();
	}
	return Count;
}

int32 UAcBiomeDressingDomain::GetCommittedMesoInstanceCountForTesting() const
{
	int32 Count = 0;
	for (const TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		Count += Pair.Value.MesoInstances.Num();
	}
	return Count;
}
#endif
