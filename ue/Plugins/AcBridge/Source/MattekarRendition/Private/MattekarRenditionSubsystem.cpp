#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "MattekarRendererLaunchGate.h"

#include "Algo/Sort.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "Async/ParallelFor.h"
#include "Engine/GameViewportClient.h"
#include "FFXFrameInterpolationModule.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"
#include "SceneManagement.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "MattekarRepresentativeRuntimeRoute.h"

DEFINE_LOG_CATEGORY(LogMattekarRendition);

namespace
{
#if WITH_DEV_AUTOMATION_TESTS
	uint64 GRenditionSubsystemDeinitializeCount = 0;
	int32 GRenditionPrepareDeadlineHolds = 0;
	uint64 GRenditionSubsystemCleanDeinitializeCount = 0;
	uint64 GRenditionPackageProofDeinitializeCountBefore = 0;
	bool GRenditionPackageProofArmed = false;
#endif

	FMattekarRenditionRequestVector SingleFamilyPlanVector(
		EMattekarRenditionFamily Family,
		EMattekarRenditionChoiceV1 Choice)
	{
		FMattekarRenditionRequestVector Result;
		Result.Set(Family, Choice);
		return Result;
	}

	class FMattekarNoOpRenditionParticipant final : public IMattekarRenditionParticipant
	{
	public:
		FMattekarNoOpRenditionParticipant(FName InId, EMattekarRenditionFamily InFamily)
			: Id(InId), Family(InFamily)
		{
		}

		virtual FName GetParticipantId() const override { return Id; }
		virtual uint8 GetFamilyMask() const override
		{
			return static_cast<uint8>(1u << static_cast<uint8>(Family));
		}

		virtual void Prepare(
			const FMattekarRenditionPrepareContext& Context,
			TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
			TFunction<void(FName)>) override
		{
			TSharedRef<FMattekarRenditionPreparedHandle> Handle =
				MakeShared<FMattekarRenditionPreparedHandle>();
			Handle->PayloadIdentity =
				(Context.ProposedGeneration << 8) | static_cast<uint8>(Family);
			Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
			Ready(Handle);
		}

		virtual bool RebaseContinuity(
			const FMattekarRenditionPrepareContext&,
			const FMattekarRenditionPreparedHandle&) override
		{
			return true;
		}

		virtual void Commit(
			const FMattekarRenditionPrepareContext& Context,
			const FMattekarRenditionPreparedHandle&) override
		{
			CommittedGeneration = Context.ProposedGeneration;
		}

		virtual void Abort(
			const FMattekarRenditionPrepareContext&,
			TSharedPtr<const FMattekarRenditionPreparedHandle>,
			TFunction<void()> Acknowledge) override
		{
			Acknowledge();
		}

	private:
		FName Id;
		EMattekarRenditionFamily Family;
		uint64 CommittedGeneration = 1;
	};

	struct FRenditionFileStamp
	{
		bool bValid = false;
		int64 FileSize = -1;
		FDateTime ModificationTime;

		bool operator==(const FRenditionFileStamp& Other) const
		{
			return bValid == Other.bValid && FileSize == Other.FileSize &&
				ModificationTime == Other.ModificationTime;
		}
	};

	struct FRenditionDiscoveryCacheKey
	{
		FString BaseRoot;
		FString LocalRoot;
		bool bLocalBootstrapValidated = false;
		EMattekarLocalBootstrapState BootstrapState = EMattekarLocalBootstrapState::NoLocalContent;
		FString LocalContentId;
		uint64 LocalCommitGeneration = 0;
		FRenditionFileStamp BaseManifest;
		FRenditionFileStamp BaseEnvelope;
		FRenditionFileStamp BaseCatalog;
		FRenditionFileStamp LocalActive;

		bool operator==(const FRenditionDiscoveryCacheKey& Other) const
		{
			return bLocalBootstrapValidated == Other.bLocalBootstrapValidated &&
				BootstrapState == Other.BootstrapState &&
				LocalCommitGeneration == Other.LocalCommitGeneration &&
				BaseRoot == Other.BaseRoot &&
				LocalRoot == Other.LocalRoot &&
				LocalContentId == Other.LocalContentId &&
				BaseManifest == Other.BaseManifest &&
				BaseEnvelope == Other.BaseEnvelope &&
				BaseCatalog == Other.BaseCatalog &&
				LocalActive == Other.LocalActive;
		}
	};

	struct FRenditionDiscoveryCache
	{
		FCriticalSection Mutex;
		bool bShuttingDown = false;
		bool bPopulated = false;
		FRenditionDiscoveryCacheKey Key;
		TSharedPtr<const FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> Snapshot;
		bool bPrewarmInFlight = false;
		FRenditionDiscoveryCacheKey PrewarmKey;
		TSharedFuture<TSharedPtr<const FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe>> PrewarmFuture;
	};
}

static FRenditionFileStamp CaptureRenditionFileStamp(const FString& Path)
{
	FRenditionFileStamp Stamp;
	const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
	Stamp.bValid = Stat.bIsValid && !Stat.bIsDirectory;
	if (Stamp.bValid)
	{
		Stamp.FileSize = Stat.FileSize;
		Stamp.ModificationTime = Stat.ModificationTime;
	}
	return Stamp;
}

static FRenditionDiscoveryCacheKey BuildRenditionDiscoveryCacheKey(const FMattekarRenditionDiscoveryRoots& Roots)
{
	FRenditionDiscoveryCacheKey Key;
	Key.BaseRoot = Roots.BaseRoot;
	Key.LocalRoot = Roots.LocalRoot;
	Key.bLocalBootstrapValidated = Roots.bLocalBootstrapValidated;
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	Key.BootstrapState = Snapshot.State;
	Key.LocalContentId = Snapshot.ContentId;
	Key.LocalCommitGeneration = Snapshot.CommitGeneration;
	Key.BaseManifest = CaptureRenditionFileStamp(FPaths::Combine(Roots.BaseRoot, TEXT("rendition_manifest.json")));
	Key.BaseEnvelope = CaptureRenditionFileStamp(FPaths::Combine(Roots.BaseRoot, TEXT("rendition_pack.json")));
	Key.BaseCatalog = CaptureRenditionFileStamp(FPaths::Combine(Roots.BaseRoot, TEXT("rendition_catalog.bin")));
	Key.LocalActive = CaptureRenditionFileStamp(FPaths::Combine(Roots.LocalRoot, TEXT("active.json")));
	return Key;
}

static FMattekarRenditionDiscoveryRoots InstalledRenditionRoots()
{
	const FString Rendition = FMattekarContentBootstrap::GetInstalledContentRoot() / TEXT("Mattekar/Rendition");
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	FMattekarRenditionDiscoveryRoots Roots;
	Roots.BaseRoot = Rendition / TEXT("Base");
	Roots.LocalRoot = Snapshot.LocalRoot.IsEmpty() ? Rendition / TEXT("Local") : Snapshot.LocalRoot;
	Roots.bLocalBootstrapValidated = Snapshot.HasAcceptedLocal();
	return Roots;
}

static FRenditionDiscoveryCache& RenditionDiscoveryCache()
{
	static FRenditionDiscoveryCache Cache;
	return Cache;
}

static TSharedRef<FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> BuildDiscoverySnapshot(
	const FMattekarRenditionDiscoveryRoots& Roots)
{
	TSharedRef<FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> Snapshot =
		MakeShared<FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe>();
	TArray<FMattekarRenditionProviderRecord> DiscoveredProviders;
	Snapshot->bDiscoveryAccepted = FMattekarRenditionDiscovery::Discover(
		Roots, Snapshot->DiscoveryStatus, Snapshot->DiscoveryError, &DiscoveredProviders,
		&Snapshot->RepresentationPolicy);
	if (!Snapshot->bDiscoveryAccepted)
	{
		Snapshot->DiscoveryStatus.FailureReason = Snapshot->DiscoveryError;
		DiscoveredProviders.Reset();
	}
	else if (!Snapshot->DiscoveryError.IsEmpty())
	{
		UE_LOG(LogMattekarRendition, Warning, TEXT("%s"), *Snapshot->DiscoveryError);
	}
	const double IndexStarted = FPlatformTime::Seconds();
	const uint64 IndexMemoryStarted = FPlatformMemory::GetStats().UsedPhysical;
	FString ProviderPlanError;
	FString WavePlanError;
	FString ParticleTexturePlanError;
	FString CelestialTexturePlanError;
	FString CharacterSkinPlanError;
	FString SetupMeshPlanError;
	FString ContextualMeshPlanError;
	FString PreWorldArtPlanError;
	FString WaterPresentationPlanError;
	FString BiomePresentationPlanError;
	ParallelFor(11, [&](int32 TaskIndex)
	{
		switch (TaskIndex)
		{
		case 0:
			for (const FMattekarRenditionProviderRecord& Provider : DiscoveredProviders)
			{
				if (Provider.Family == EMattekarRenditionFamily::Effects &&
					Provider.ProvidesContract == TEXT("PortalSpaceTunnelV1"))
				{
					Snapshot->PortalSpaceProviders.Add(Provider);
				}
			}
			break;
		case 1:
			FMattekarRenditionProviderPlan::BuildAcPortalIconIndex(
				DiscoveredProviders, Snapshot->AcPortalIconProviders, ProviderPlanError);
			break;
		case 2:
			FMattekarRenditionProviderPlan::BuildAcPortalWaveIndex(
				DiscoveredProviders, Snapshot->AcPortalWaveProviders, WavePlanError);
			break;
		case 3:
			FMattekarRenditionProviderPlan::BuildAcPortalParticleTextureIndex(
				DiscoveredProviders, Snapshot->AcPortalParticleTextureProviders, ParticleTexturePlanError);
			break;
		case 4:
			FMattekarRenditionProviderPlan::BuildAcPortalCelestialTextureIndex(
				DiscoveredProviders, Snapshot->AcPortalCelestialTextureProviders, CelestialTexturePlanError);
			break;
		case 5:
			FMattekarRenditionProviderPlan::BuildAcPortalCharacterSkinIndex(
				DiscoveredProviders, Snapshot->AcPortalCharacterSkinProviders, CharacterSkinPlanError);
			break;
		case 6:
			FMattekarRenditionProviderPlan::BuildAcPortalSetupMeshIndex(
				DiscoveredProviders, Snapshot->AcPortalSetupMeshProviders, SetupMeshPlanError);
			break;
		case 7:
			FMattekarRenditionProviderPlan::BuildContextualMeshIndex(
				DiscoveredProviders, Snapshot->ContextualMeshProviders, ContextualMeshPlanError);
			break;
		case 8:
			FMattekarRenditionProviderPlan::BuildPreWorldArtIndex(
				DiscoveredProviders, Snapshot->PreWorldArtProviders, PreWorldArtPlanError);
			break;
		case 9:
			FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(
				DiscoveredProviders, Snapshot->WaterPresentationProviders, WaterPresentationPlanError);
			break;
		case 10:
			FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
				DiscoveredProviders, Snapshot->BiomePresentationProviders, BiomePresentationPlanError);
			break;
		default:
			break;
		}
	});
	const uint64 IndexBytes = Snapshot->AcPortalIconProviders.GetAllocatedSize() +
		Snapshot->AcPortalWaveProviders.GetAllocatedSize() +
		Snapshot->AcPortalParticleTextureProviders.GetAllocatedSize() +
		Snapshot->AcPortalCelestialTextureProviders.GetAllocatedSize() +
		Snapshot->AcPortalSetupMeshProviders.GetAllocatedSize() +
		Snapshot->ContextualMeshProviders.GetAllocatedSize() +
		Snapshot->PreWorldArtProviders.GetAllocatedSize() +
		Snapshot->WaterPresentationProviders.GetAllocatedSize() +
		Snapshot->BiomePresentationProviders.GetAllocatedSize() +
		Snapshot->PortalSpaceProviders.GetAllocatedSize();
	const uint64 IndexMemoryFinished = FPlatformMemory::GetStats().UsedPhysical;
	const int64 IndexProcessDelta = static_cast<int64>(IndexMemoryFinished) -
		static_cast<int64>(IndexMemoryStarted);
	UE_LOG(LogMattekarRendition, Display,
		TEXT("Rendition provider index: providers=%d entries=%d shallow_bytes=%llu process_delta_bytes=%lld ms=%.3f"),
		DiscoveredProviders.Num(), Snapshot->TotalIndexedEntries(),
		IndexBytes, IndexProcessDelta, (FPlatformTime::Seconds() - IndexStarted) * 1000.0);
	for (const FString* PlanError : {
		&ProviderPlanError, &WavePlanError, &ParticleTexturePlanError, &CelestialTexturePlanError,
		&SetupMeshPlanError, &ContextualMeshPlanError, &PreWorldArtPlanError,
		&WaterPresentationPlanError, &BiomePresentationPlanError })
	{
		if (!PlanError->IsEmpty())
		{
			UE_LOG(LogMattekarRendition, Warning, TEXT("%s"), **PlanError);
		}
	}
	return Snapshot;
}

void MattekarRenditionSubsystemInternal::StartStartupDiscoveryPrewarm()
{
	if (IsRunningCommandlet())
	{
		return;
	}
#if WITH_EDITOR
	if (FParse::Param(FCommandLine::Get(), TEXT("MattekarRenditionDevelopmentPreview")))
	{
		return;
	}
#endif
	const FMattekarRenditionDiscoveryRoots Roots = InstalledRenditionRoots();
	const FRenditionDiscoveryCacheKey CacheKey = BuildRenditionDiscoveryCacheKey(Roots);
	if (!CacheKey.BaseManifest.bValid && !CacheKey.LocalActive.bValid)
	{
		return;
	}
	FRenditionDiscoveryCache& Cache = RenditionDiscoveryCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Cache.bShuttingDown || (Cache.bPopulated && Cache.Key == CacheKey) ||
		(Cache.bPrewarmInFlight && Cache.PrewarmKey == CacheKey))
	{
		return;
	}
	Cache.bPrewarmInFlight = true;
	Cache.PrewarmKey = CacheKey;
	Cache.PrewarmFuture = Async(EAsyncExecution::ThreadPool,
		[Roots, CacheKey]() -> TSharedPtr<const FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe>
		{
			TSharedRef<FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> Built =
				BuildDiscoverySnapshot(Roots);
			FRenditionDiscoveryCache& InnerCache = RenditionDiscoveryCache();
			FScopeLock InnerLock(&InnerCache.Mutex);
			if (!InnerCache.bShuttingDown && Built->bDiscoveryAccepted && Built->DiscoveryError.IsEmpty())
			{
				InnerCache.bPopulated = true;
				InnerCache.Key = CacheKey;
				InnerCache.Snapshot = Built;
			}
			if (InnerCache.PrewarmKey == CacheKey)
			{
				InnerCache.bPrewarmInFlight = false;
				InnerCache.PrewarmFuture = {};
			}
			return Built;
		}).Share();
}

void MattekarRenditionSubsystemInternal::ShutdownStartupDiscoveryPrewarm()
{
	FRenditionDiscoveryCache& Cache = RenditionDiscoveryCache();
	TSharedFuture<TSharedPtr<const FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe>> Pending;
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.bShuttingDown = true;
		Pending = Cache.PrewarmFuture;
	}
	if (Pending.IsValid())
	{
		Pending.Wait();
	}
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.PrewarmFuture = {};
		Cache.Snapshot.Reset();
		Cache.bPopulated = false;
		Cache.bPrewarmInFlight = false;
	}
}

void UMattekarRenditionSubsystem::PublishRendererCapabilitySnapshot()
{
	RendererCapability = {};
	bRendererCapabilityPublished = false;
	if (!GIsRHIInitialized)
	{
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("RHI is not initialized; representation planning remains conservatively cooked"));
		return;
	}
	RendererCapability.RHIFeatureLevel = GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM6
		? 2 : (GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 ? 1 : 0);
	RendererCapability.bPlatformSupportsDistanceFields =
		DoesPlatformSupportDistanceFields(GMaxRHIShaderPlatform);
	RendererCapability.bPlatformSupportsHardwareRayTracing = GRHISupportsRayTracing;
	RendererCapability.bDistanceFieldsEnabled = DoesProjectSupportDistanceFields();
	const IConsoleVariable* DynamicGIVariable =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicGlobalIlluminationMethod"));
	const IConsoleVariable* ReflectionVariable =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.ReflectionMethod"));
	if (DynamicGIVariable == nullptr || ReflectionVariable == nullptr)
	{
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("Renderer GI/reflection method is unavailable; ")
			TEXT("representation planning remains conservatively cooked"));
		return;
	}
	const int32 DynamicGI = DynamicGIVariable->GetInt();
	const int32 Reflections = ReflectionVariable->GetInt();
	// Renderer capability is a closed proof vocabulary. UE's Plugin GI value and
	// future enum additions have no ADR 0033 capability mapping yet, so never alias
	// them to "None" and accidentally admit a runtime route.
	if (DynamicGI < 0 || DynamicGI > 2 || Reflections < 0 || Reflections > 2)
	{
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("Unsupported renderer GI/reflection method (%d/%d); ")
			TEXT("representation planning remains conservatively cooked"),
			DynamicGI, Reflections);
		RendererCapability = {};
		return;
	}
	RendererCapability.DynamicGIMode = DynamicGI == 1
		? EMattekarDynamicGIMode::Lumen
		: (DynamicGI == 2 ? EMattekarDynamicGIMode::ScreenSpace : EMattekarDynamicGIMode::None);
	RendererCapability.ReflectionMode = Reflections == 1
		? EMattekarReflectionMode::Lumen
		: (Reflections == 2 ? EMattekarReflectionMode::ScreenSpace : EMattekarReflectionMode::None);
	RendererCapability.bHardwareRayTracingEnabled = IsRayTracingEnabled();
	const bool bLumenActive =
		RendererCapability.DynamicGIMode == EMattekarDynamicGIMode::Lumen ||
		RendererCapability.ReflectionMode == EMattekarReflectionMode::Lumen;
	const IConsoleVariable* LumenHardwareVariable = bLumenActive
		? IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing"))
		: nullptr;
	if (bLumenActive && LumenHardwareVariable == nullptr)
	{
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("Lumen hardware-RT mode is unavailable; ")
			TEXT("representation planning remains conservatively cooked"));
		RendererCapability = {};
		return;
	}
	const bool bHardwareLumen = bLumenActive &&
		LumenHardwareVariable->GetInt() != 0 &&
		RendererCapability.bHardwareRayTracingEnabled;
	RendererCapability.LumenMode = !bLumenActive
		? EMattekarLumenMode::Disabled
		: (bHardwareLumen ? EMattekarLumenMode::Hardware : EMattekarLumenMode::Software);
	RendererCapability.bRouteRequiresRayTracingGeometry = bHardwareLumen;
	FString Error;
	if (!RendererCapability.Validate(Error))
	{
		UE_LOG(LogMattekarRendition, Error,
			TEXT("Post-RHI renderer capability snapshot rejected: %s"), *Error);
		RendererCapability = {};
		return;
	}
	bRendererCapabilityPublished = true;
	UE_LOG(LogMattekarRendition, Display,
		TEXT("ADR0033 renderer capability published feature_level=%u required_mask=%u ")
		TEXT("distance_fields=%d hardware_rt=%d lumen_mode=%u"),
		RendererCapability.RHIFeatureLevel,
		static_cast<uint32>(RendererCapability.RequiredCapabilities()),
		RendererCapability.bDistanceFieldsEnabled ? 1 : 0,
		RendererCapability.bHardwareRayTracingEnabled ? 1 : 0,
		static_cast<uint8>(RendererCapability.LumenMode));
}

// ADR 0033 renderer-fallback retirement amendment / issue #1139 item 2: the capability predicate
// is a launch gate. A player build that fails a clause is refused here, before any world loads,
// with the unsupported-hardware dialog; it is never handed the raster rig plus cooked fallbacks.
// The editor only logs (the harness and every live loop run PIE, and a diagnostic raster ini is
// a legitimate editor session). -MattekarAllowUnsupportedRenderer downgrades a player-build
// refusal to a warning for developer diagnostics on the staged binary. The exit is immediate
// (the engine's own unsupported-RHI handling does the same) so the bridge never attaches.
void UMattekarRenditionSubsystem::EnforceRendererLaunchGate() const
{
	const FMattekarRendererLaunchGateInput Input =
		FMattekarRendererLaunchGate::SampleLiveInput(RendererCapability, bRendererCapabilityPublished);
	const FMattekarRendererLaunchGateVerdict Verdict = FMattekarRendererLaunchGate::Evaluate(Input);
	if (Verdict.bSkipped)
	{
		UE_LOG(LogMattekarRendition, Display,
			TEXT("ADR0033 renderer launch gate skipped: no real RHI (null RHI or commandlet)"));
		return;
	}
	if (Verdict.bSupported)
	{
		UE_LOG(LogMattekarRendition, Display,
			TEXT("ADR0033 renderer launch gate passed: adapter=%s feature_level=%u"),
			*GRHIAdapterName, Input.RHIFeatureLevel);
		return;
	}
	const FString Clauses = FString::Join(Verdict.FailedClauses, TEXT("; "));
	if (GIsEditor)
	{
		UE_LOG(LogMattekarRendition, Error,
			TEXT("ADR0033 renderer launch gate FAILED (editor keeps running; a player build would ")
			TEXT("refuse to start): adapter=%s %s"),
			*GRHIAdapterName, *Clauses);
		return;
	}
	if (!Verdict.bRefuse)
	{
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("ADR0033 renderer launch gate FAILED but -%s is set (developer diagnostic; ")
			TEXT("the look is untuned and runtime content may retreat to missing): adapter=%s %s"),
			FMattekarRendererLaunchGate::GetOverrideSwitch(), *GRHIAdapterName, *Clauses);
		return;
	}
	UE_LOG(LogMattekarRendition, Error,
		TEXT("ADR0033 renderer launch gate REFUSED the launch: adapter=%s %s"),
		*GRHIAdapterName, *Clauses);
	GLog->Flush();
	FMessageDialog::Open(EAppMsgType::Ok,
		FMattekarRendererLaunchGate::BuildRefusalMessage(Verdict, GRHIAdapterName),
		FMattekarRendererLaunchGate::GetRefusalTitle());
	FPlatformMisc::RequestExit(true, TEXT("MattekarRendererLaunchGate"));
}

void UMattekarRenditionSubsystem::DisableFrameInterpolationUnderNullRhi() const
{
	// AMD FSR's FFXFrameInterpolation (vendored third_party, ADR 0042) binds a viewport-created
	// handler in its constructor that asserts the game viewport's ViewportRHI is valid. Under the
	// null RHI that viewport has none, so the assert fires during UGameEngine::Init -- before
	// r.FidelityFX.FI.Enabled (pinned off in DefaultEngine.ini) is ever consulted -- and crashes
	// any -nullrhi boot of a packaged build, blocking headless smoke tests (issue #1454). Frame
	// interpolation is meaningless without a real swapchain, so quiesce the object here rather than
	// editing the vendored source: this runs from UGameInstance::Init, after the
	// FFXFrameInterpolation module (PostConfigInit) has constructed it and before the game viewport
	// is created. The bRealRHI predicate mirrors the ADR 0033 launch gate above.
	const bool bRealRHI = GIsRHIInitialized && !GUsingNullRHI && !IsRunningCommandlet();
	if (bRealRHI)
	{
		return;
	}

	IFFXFrameInterpolationModule* Module =
		FModuleManager::GetModulePtr<IFFXFrameInterpolationModule>(TEXT("FFXFrameInterpolation"));
	if (Module == nullptr)
	{
		return;
	}
	// GetImpl() returns the exact object the constructor passed to AddRaw (single inheritance, so
	// the interface pointer equals the concrete this), so RemoveAll drops precisely its bindings
	// and nothing else. Both delegates it registered are cleared: the viewport-created hook that
	// would assert, and the post-engine-init hook that would install its Slate / present render
	// path -- leaving frame interpolation fully inert for the headless run.
	void* Impl = Module->GetImpl();
	if (Impl == nullptr)
	{
		return;
	}
	UGameViewportClient::OnViewportCreated().RemoveAll(Impl);
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(Impl);
	UE_LOG(LogMattekarRendition, Display,
		TEXT("Disabled AMD FSR frame interpolation under null RHI (no real swapchain; issue #1454)"));
}

void UMattekarRenditionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PublishRendererCapabilitySnapshot();
	EnforceRendererLaunchGate();
	DisableFrameInterpolationUnderNullRhi();
	Coordinator = MakeUnique<FMattekarRenditionCoordinator>();
	FString ParticipantRegistrationError;
	static const FName ParticipantIds[MattekarRenditionSubsystemInternal::FamilyCount] = {
		TEXT("Mattekar.NoOp.WorldArt"),
		TEXT("Mattekar.NoOp.Characters"),
		TEXT("Mattekar.NoOp.Animation"),
		TEXT("Mattekar.NoOp.Effects"),
		TEXT("Mattekar.NoOp.InterfaceArt"),
		TEXT("Mattekar.NoOp.AudioSources"),
		TEXT("Mattekar.NoOp.Environment"),
		TEXT("Mattekar.NoOp.Water")
	};
	for (int32 Index = 0; Index < MattekarRenditionSubsystemInternal::FamilyCount; ++Index)
	{
		FString Error;
		if (!Coordinator->RegisterParticipant(
			MakeShared<FMattekarNoOpRenditionParticipant>(
				ParticipantIds[Index], static_cast<EMattekarRenditionFamily>(Index)),
			Error))
		{
			UE_LOG(LogMattekarRendition, Error,
				TEXT("Failed to register built-in participant %s: %s"),
				*ParticipantIds[Index].ToString(), *Error);
			if (ParticipantRegistrationError.IsEmpty())
			{
				ParticipantRegistrationError = FString::Printf(
					TEXT("BuiltInParticipantRegistrationFailed:%s:%s"),
					*ParticipantIds[Index].ToString(), *Error);
			}
		}
	}
	FMattekarRenditionStatusSnapshot DiscoveryStatus;
	FMattekarRenditionDiscoveryRoots Roots = InstalledRenditionRoots();
#if WITH_EDITOR
	FString DevelopmentRoot;
	if (FParse::Value(FCommandLine::Get(),
			TEXT("MattekarRenditionDevelopmentRoot="), DevelopmentRoot))
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("MattekarRenditionDevelopmentPreview")))
		{
			Roots.DevelopmentRoot = FPaths::ConvertRelativePathToFull(DevelopmentRoot);
			Roots.bAllowDevelopmentPreview = true;
			UE_LOG(LogMattekarRendition, Warning,
				TEXT("Editor-only unauthorized Development preview enabled explicitly: %s"),
				*Roots.DevelopmentRoot);
		}
		else
		{
			UE_LOG(LogMattekarRendition, Warning,
				TEXT("Ignoring MattekarRenditionDevelopmentRoot because "
					 "-MattekarRenditionDevelopmentPreview was not supplied: %s"),
				*DevelopmentRoot);
		}
	}
#endif
	const bool bCanUseDiscoveryCache = !Roots.bAllowDevelopmentPreview;
	FRenditionDiscoveryCacheKey CacheKey;
	DiscoverySnapshot.Reset();
	if (bCanUseDiscoveryCache)
	{
		const double CacheStarted = FPlatformTime::Seconds();
		CacheKey = BuildRenditionDiscoveryCacheKey(Roots);
		TSharedFuture<TSharedPtr<const FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe>> PendingPrewarm;
		bool bJoinedPrewarm = false;
		{
			FRenditionDiscoveryCache& Cache = RenditionDiscoveryCache();
			FScopeLock Lock(&Cache.Mutex);
			if (Cache.bPopulated && Cache.Key == CacheKey && Cache.Snapshot.IsValid())
			{
				DiscoverySnapshot = Cache.Snapshot;
			}
			else if (Cache.PrewarmFuture.IsValid() && Cache.PrewarmKey == CacheKey)
			{
				PendingPrewarm = Cache.PrewarmFuture;
				bJoinedPrewarm = true;
			}
		}
		if (!DiscoverySnapshot.IsValid() && PendingPrewarm.IsValid())
		{
			DiscoverySnapshot = PendingPrewarm.Get();
		}
		if (DiscoverySnapshot.IsValid())
		{
			UE_LOG(LogMattekarRendition, Display,
				TEXT("Rendition discovery + provider index: %s entries=%d ms=%.3f"),
				bJoinedPrewarm ? TEXT("prewarmed") : TEXT("cached"),
				DiscoverySnapshot->TotalIndexedEntries(),
				(FPlatformTime::Seconds() - CacheStarted) * 1000.0);
		}
	}
	if (!DiscoverySnapshot.IsValid())
	{
		TSharedRef<FMattekarRenditionDiscoverySnapshot, ESPMode::ThreadSafe> Built =
			BuildDiscoverySnapshot(Roots);
		DiscoverySnapshot = Built;
		if (bCanUseDiscoveryCache && Built->bDiscoveryAccepted && Built->DiscoveryError.IsEmpty())
		{
			FRenditionDiscoveryCache& Cache = RenditionDiscoveryCache();
			FScopeLock Lock(&Cache.Mutex);
			if (!Cache.bShuttingDown)
			{
				Cache.bPopulated = true;
				Cache.Key = CacheKey;
				Cache.Snapshot = Built;
			}
		}
	}
	DiscoveryStatus = DiscoverySnapshot->DiscoveryStatus;
	DiscoveryStatus.bRendererCapabilityPublished = bRendererCapabilityPublished;
	DiscoveryStatus.RendererFeatureLevel = RendererCapability.RHIFeatureLevel;
	DiscoveryStatus.RendererRequiredCapabilityMask = static_cast<int64>(
		static_cast<uint32>(RendererCapability.RequiredCapabilities()));
	Coordinator->UpdateCatalogStatus(DiscoveryStatus);
	if (!ParticipantRegistrationError.IsEmpty())
	{
		Coordinator->BlockOwnerAtInitialization(ParticipantRegistrationError);
	}
	const double PlanStarted = FPlatformTime::Seconds();
	Coordinator->InitializeRequest(FMattekarRenditionRequestVector::Uniform(
		EMattekarRenditionChoiceV1::Classic));
	UE_LOG(LogMattekarRendition, Display, TEXT("Rendition initial plan: ms=%.3f"),
		(FPlatformTime::Seconds() - PlanStarted) * 1000.0);
	BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddUObject(
		this, &UMattekarRenditionSubsystem::HandleBeginFrame);
}

void UMattekarRenditionSubsystem::Deinitialize()
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bHadBeginFrameBinding = BeginFrameHandle.IsValid();
	const bool bHadCoordinator = Coordinator.IsValid();
	bool bRemovedBeginFrameBinding = false;
#endif
	if (BeginFrameHandle.IsValid())
	{
#if WITH_DEV_AUTOMATION_TESTS
		bRemovedBeginFrameBinding =
			FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
#else
		FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
#endif
		BeginFrameHandle.Reset();
	}
	Coordinator.Reset();
	DiscoverySnapshot.Reset();
	EffectMeshPaths.Reset();
	RendererCapability = {};
	bRendererCapabilityPublished = false;
#if WITH_DEV_AUTOMATION_TESTS
	++GRenditionSubsystemDeinitializeCount;
	const uint64 PackageProofTeardownDelta =
		GRenditionSubsystemDeinitializeCount -
		GRenditionPackageProofDeinitializeCountBefore;
	const bool bCleanDeinitialize =
		bHadBeginFrameBinding && bRemovedBeginFrameBinding && bHadCoordinator &&
		!FCoreDelegates::OnBeginFrame.IsBoundToObject(this) &&
		!BeginFrameHandle.IsValid() && !Coordinator.IsValid();
	if (bCleanDeinitialize)
	{
		++GRenditionSubsystemCleanDeinitializeCount;
		if (GRenditionPackageProofArmed && PackageProofTeardownDelta == 1)
		{
			UE_LOG(LogMattekarRendition, Display,
				TEXT("MATTEKAR_P1D_PACKAGE_TEARDOWN PASS teardown_clean=1 ")
				TEXT("teardown_delta=%llu"), PackageProofTeardownDelta);
		}
	}
	if (GRenditionPackageProofArmed &&
		(!bCleanDeinitialize || PackageProofTeardownDelta != 1))
	{
		UE_LOG(LogMattekarRendition, Error,
			TEXT("MATTEKAR_P1D_PACKAGE_TEARDOWN FAIL teardown_clean=%d ")
			TEXT("teardown_delta=%llu"),
			bCleanDeinitialize ? 1 : 0, PackageProofTeardownDelta);
	}
	GRenditionPackageProofArmed = false;
#endif
	Super::Deinitialize();
}

void UMattekarRenditionSubsystem::InitializeRequest(
	const FMattekarRenditionRequestVector& Request)
{
	if (Coordinator.IsValid())
	{
		Coordinator->InitializeRequest(Request);
	}
}

void UMattekarRenditionSubsystem::SetBiomeDressingDemand(bool bEnabled)
{
	if (Coordinator.IsValid())
	{
		Coordinator->SetEnvironmentPresentationDemand(bEnabled);
	}
}

void UMattekarRenditionSubsystem::RefreshInstalledLocalSource()
{
	if (!Coordinator)
	{
		return;
	}
	DiscoverySnapshot = BuildDiscoverySnapshot(InstalledRenditionRoots());
	FMattekarRenditionStatusSnapshot Status = DiscoverySnapshot->DiscoveryStatus;
	Status.bRendererCapabilityPublished = bRendererCapabilityPublished;
	Status.RendererFeatureLevel = RendererCapability.RHIFeatureLevel;
	Status.RendererRequiredCapabilityMask = static_cast<int64>(
		static_cast<uint32>(RendererCapability.RequiredCapabilities()));
	Coordinator->UpdateCatalogStatus(Status);
}

void UMattekarRenditionSubsystem::SetWaterPresentationDemand(bool bEnabled)
{
	if (Coordinator.IsValid())
	{
		Coordinator->SetWaterPresentationDemand(bEnabled);
	}
}

void UMattekarRenditionSubsystem::SetWorldArtPresentationDemand(bool bEnabled)
{
	if (Coordinator.IsValid())
	{
		Coordinator->SetWorldArtPresentationDemand(bEnabled);
	}
}

bool UMattekarRenditionSubsystem::RequestTransition(
	const FMattekarRenditionRequestVector& Request,
	EMattekarRenditionCause Cause,
	FString& OutError)
{
	return Coordinator.IsValid() && Coordinator->RequestTransition(
		Request, Cause, FPlatformTime::Seconds(), OutError);
}

bool UMattekarRenditionSubsystem::RegisterParticipant(
	TSharedRef<IMattekarRenditionParticipant> Participant,
	FString& OutError)
{
	return Coordinator.IsValid() &&
		Coordinator->RegisterParticipant(MoveTemp(Participant), OutError);
}

bool UMattekarRenditionSubsystem::UnregisterParticipant(
	FName ParticipantId,
	FString& OutError)
{
	if (!Coordinator.IsValid())
	{
		OutError.Reset();
		return true;
	}
	return Coordinator->UnregisterParticipant(
		ParticipantId, FPlatformTime::Seconds(), OutError);
}

void UMattekarRenditionSubsystem::ApplyRepresentationPlan(
	FMattekarRenditionAssetResolution& Resolution,
	FName ParticipantId,
	const FMattekarRenditionRequestVector& Requested,
	const FMattekarRenditionRequestVector& Effective,
	const TSet<FString>* UnavailableRuntimeRouteIds,
	EMattekarRepresentationFallbackReason RuntimeUnavailableReason) const
{
	MattekarRenditionSubsystemInternal::AttachRepresentativeRuntimeRoute(Resolution);
	if (Resolution.RepresentationCandidates.Routes.IsEmpty() ||
		Resolution.TargetKey.Num() < 4)
	{
		return;
	}
	static const FMattekarRepresentationPolicyV1 EmptyPolicy;
	const FMattekarRepresentationPolicyV1& ActivePolicy = DiscoverySnapshot.IsValid()
		? DiscoverySnapshot->RepresentationPolicy : EmptyPolicy;
	const EMattekarRepresentationPreference Preference =
		MattekarRenditionSubsystemInternal::ResolveRepresentationPolicyForAssetKey(
		ActivePolicy, Resolution.TargetKey,
		static_cast<uint8>(Resolution.Family),
		static_cast<uint8>(Resolution.EffectiveRendition));
	const bool bParticipantHasRuntimeCache = bRendererCapabilityPublished &&
		Coordinator.IsValid() && !ParticipantId.IsNone() &&
		Coordinator->ParticipantHasServiceCapability(
			ParticipantId,
			EMattekarRenditionServiceCapability::RuntimeContentCacheV1);
	TArray<TArray<uint8>> Unavailable;
	if (UnavailableRuntimeRouteIds)
	{
		Unavailable.Reserve(UnavailableRuntimeRouteIds->Num());
		for (const FString& RouteId : *UnavailableRuntimeRouteIds)
		{
			TArray<uint8> Bytes;
			if (!MattekarRenditionSubsystemInternal::DecodeHexDigest(RouteId, Bytes))
			{
				Resolution.RepresentationReason =
					EMattekarRepresentationFallbackReason::TerminalMissing;
				Coordinator->UpdateRepresentationPlanStatus(
					{}, {}, {}, Resolution.RepresentationReason);
				return;
			}
			Unavailable.Add(MoveTemp(Bytes));
		}
	}
	const FMattekarRepresentationSelectionV1 Selection =
		FMattekarRepresentationPlannerV1::SelectRoute(
			Resolution.RepresentationCandidates.Routes, Preference, RendererCapability,
			bParticipantHasRuntimeCache, Unavailable);
	if (!Selection.bInputValid)
	{
		Resolution.RepresentationReason =
			EMattekarRepresentationFallbackReason::TerminalMissing;
		Coordinator->UpdateRepresentationPlanStatus(
			{}, {}, {}, Resolution.RepresentationReason);
		return;
	}
	auto Hex = [](TArrayView<const uint8> Bytes)
	{
		static constexpr TCHAR Digits[] = TEXT("0123456789abcdef");
		FString Result;
		Result.Reserve(Bytes.Num() * 2);
		for (uint8 Byte : Bytes)
		{
			Result.AppendChar(Digits[Byte >> 4]);
			Result.AppendChar(Digits[Byte & 0x0F]);
		}
		return Result;
	};
	Resolution.RepresentationReason = Selection.Reason;
	Resolution.RuntimeFailureReason = Selection.RuntimeFailureReason;
	if (Selection.RuntimeFailureReason ==
			EMattekarRepresentationFallbackReason::TransactionUnavailable &&
		RuntimeUnavailableReason !=
			EMattekarRepresentationFallbackReason::TransactionUnavailable)
	{
		Resolution.RepresentationReason = RuntimeUnavailableReason;
		Resolution.RuntimeFailureReason = RuntimeUnavailableReason;
	}
	Resolution.AttemptedRuntimeRouteId = Hex(Selection.AttemptedRuntimeRouteId);
	if (Resolution.RepresentationCandidates.Routes.IsValidIndex(Selection.RouteIndex))
	{
		const FMattekarRepresentationRouteV1& Route =
			Resolution.RepresentationCandidates.Routes[Selection.RouteIndex];
		Resolution.PlannedRepresentation = Route.Kind;
		Resolution.RepresentationRouteId = Hex(Route.RouteId);

		TArray<uint8> SnapshotId;
		TArray<uint8> ProviderCandidateId;
		TArray<uint8> RequestedBytes;
		TArray<uint8> EffectiveBytes;
		if (Requested.IsValid() && Effective.IsValid())
		{
			RequestedBytes.Reserve(8);
			EffectiveBytes.Reserve(8);
			for (int32 Index = 0; Index < 8; ++Index)
			{
				RequestedBytes.Add(static_cast<uint8>(Requested.Families[Index]));
				EffectiveBytes.Add(static_cast<uint8>(Effective.Families[Index]));
			}
		}
		FMattekarRepresentationPlanAssignmentV2 Assignment;
		Assignment.Family = static_cast<uint8>(Resolution.Family);
		Assignment.TargetKey = Resolution.TargetKey;
		Assignment.RepresentationRouteId.Append(Route.RouteId);
		FMattekarRepresentationPlanReasonV2 Reason;
		Reason.Family = Assignment.Family;
		Reason.TargetKey = Resolution.TargetKey;
		Reason.Reason = static_cast<uint8>(Resolution.RepresentationReason);
		TArray<uint8> PlanHash;
		FString PlanError;
		if (RequestedBytes.Num() == 8 && EffectiveBytes.Num() == 8 &&
			MattekarRenditionSubsystemInternal::DecodeHexDigest(Coordinator->GetStatus().CatalogSnapshotId, SnapshotId) &&
			MattekarRenditionSubsystemInternal::DecodeHexDigest(Resolution.ProviderCandidateId, ProviderCandidateId))
		{
			Assignment.ProviderCandidateId.Append(ProviderCandidateId);
			const TArray<FMattekarRepresentationPlanAssignmentV2> Assignments = {Assignment};
			const TArray<FMattekarRepresentationPlanReasonV2> Reasons = {Reason};
			if (FMattekarRepresentationPlannerV1::HashPlanV2(
					SnapshotId, RequestedBytes, EffectiveBytes, {}, Assignments, Reasons,
					PlanHash, PlanError))
			{
				Resolution.RepresentationPlanHash = Hex(PlanHash);
			}
		}
		if (Resolution.RepresentationPlanHash.IsEmpty())
		{
			UE_LOG(LogMattekarRendition, Error,
				TEXT("ADR0033 read-only representation plan identity rejected: %s"),
				*PlanError);
		}
	}
	Coordinator->UpdateRepresentationPlanStatus(
		Resolution.RepresentationPlanHash, Resolution.RepresentationRouteId,
		Resolution.AttemptedRuntimeRouteId, Resolution.RepresentationReason);
}

bool UMattekarRenditionSubsystem::IsTransitionActive() const
{
	return Coordinator.IsValid() && Coordinator->IsTransitionActive();
}

bool UMattekarRenditionSubsystem::ResolveAcPortalIcon(
	uint32 IconDid,
	EMattekarRenditionIconUsage Usage,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalIcon(
		DiscoverySnapshot->AcPortalIconProviders, Coordinator->GetStatus().CatalogEpoch, IconDid, Usage,
		Requested, OutResolution);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveAcPortalWave(
	uint32 WaveDid,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalWave(
		DiscoverySnapshot->AcPortalWaveProviders, Coordinator->GetStatus().CatalogEpoch, WaveDid,
		Requested, OutResolution, ExcludedCandidateIds);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveAcPortalParticleTexture(
	uint32 GfxDid, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalParticleTexture(
			DiscoverySnapshot->AcPortalParticleTextureProviders, Coordinator->GetStatus().CatalogEpoch,
			GfxDid, Requested, OutResolution);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveAcPortalCelestialTexture(
	uint32 GfxDid, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalCelestialTexture(
			DiscoverySnapshot->AcPortalCelestialTextureProviders, Coordinator->GetStatus().CatalogEpoch,
			GfxDid, Requested, OutResolution);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveAcPortalCharacterSkin(
	uint32 SetupDid, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalCharacterSkin(
			DiscoverySnapshot->AcPortalCharacterSkinProviders, Coordinator->GetStatus().CatalogEpoch,
			SetupDid, Requested, OutResolution);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveAcPortalSetupMesh(
	uint32 SetupDid,
	TOptional<uint32> PlacementVariant,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds,
	FName ParticipantId,
	const TSet<FString>* UnavailableRuntimeRouteIds,
	EMattekarRepresentationFallbackReason RuntimeUnavailableReason) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveAcPortalSetupMesh(
			DiscoverySnapshot->AcPortalSetupMeshProviders, Coordinator->GetStatus().CatalogEpoch,
			SetupDid, PlacementVariant, Requested, OutResolution, ExcludedCandidateIds);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, ParticipantId,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition),
			UnavailableRuntimeRouteIds, RuntimeUnavailableReason);
	}
	return bResolved;
}

uint32 UMattekarRenditionSubsystem::GetAcPortalSetupMeshVariantCount(
	uint32 SetupDid,
	EMattekarRenditionChoiceV1 Requested) const
{
	if (!Coordinator.IsValid() || !DiscoverySnapshot.IsValid())
	{
		return 1u;
	}
	return FMattekarRenditionProviderPlan::CountAcPortalSetupMeshVariants(
		DiscoverySnapshot->AcPortalSetupMeshProviders, SetupDid, Requested);
}

bool UMattekarRenditionSubsystem::ResolveContextualMesh(
	EMattekarRenditionContextualMeshKind Kind,
	uint32 Source,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds,
	FName ParticipantId) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveContextualMesh(
		DiscoverySnapshot->ContextualMeshProviders, Coordinator->GetStatus().CatalogEpoch, Kind, Source,
		Requested, OutResolution, ExcludedCandidateIds);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, ParticipantId,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolvePreWorldArt(
	const FString& PointerHash,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds) const
{
	const bool bResolved = Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolvePreWorldArt(
		DiscoverySnapshot->PreWorldArtProviders, Coordinator->GetStatus().CatalogEpoch, PointerHash,
		Requested, OutResolution, ExcludedCandidateIds);
	if (bResolved)
	{
		ApplyRepresentationPlan(
			OutResolution, NAME_None,
			SingleFamilyPlanVector(OutResolution.Family, Requested),
			SingleFamilyPlanVector(OutResolution.Family, OutResolution.EffectiveRendition));
	}
	return bResolved;
}

bool UMattekarRenditionSubsystem::ResolveRuntimeSkeletalMesh(
	uint32 SetupDid,
	const FMattekarExactArchiveArtifactV1& Artifact,
	FName ParticipantId,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* UnavailableRuntimeRouteIds,
	EMattekarRepresentationFallbackReason RuntimeUnavailableReason) const
{
	OutResolution = {};
	if (!Coordinator.IsValid() ||
		!MattekarRenditionSubsystemInternal::BuildRepresentativeSkeletalRoute(OutResolution, SetupDid, Artifact))
	{
		return false;
	}
	// Reuse the shared representation planner and its capability/renderer/typed-fallback logic;
	// the pre-filled candidate makes AttachRepresentativeRuntimeRoute a no-op for this family.
	ApplyRepresentationPlan(
		OutResolution, ParticipantId,
		SingleFamilyPlanVector(EMattekarRenditionFamily::Characters,
			EMattekarRenditionChoiceV1::Classic),
		SingleFamilyPlanVector(EMattekarRenditionFamily::Characters,
			OutResolution.EffectiveRendition),
		UnavailableRuntimeRouteIds, RuntimeUnavailableReason);
	return true;
}

bool UMattekarRenditionSubsystem::ResolveRuntimeSetupMesh(
	uint32 SetupDid,
	TOptional<uint32> PlacementVariant,
	const FMattekarExactArchiveArtifactV1& Artifact,
	FName ParticipantId,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* UnavailableRuntimeRouteIds,
	EMattekarRepresentationFallbackReason RuntimeUnavailableReason) const
{
	OutResolution = {};
	if (!Coordinator.IsValid() ||
		!MattekarRenditionSubsystemInternal::BuildRepresentativeSetupMeshRoute(
			OutResolution, SetupDid, Artifact, PlacementVariant))
	{
		return false;
	}
	// Reuse the shared representation planner and its capability/renderer/typed-fallback logic; the
	// pre-filled candidate makes AttachRepresentativeRuntimeRoute a no-op for this resolution.
	ApplyRepresentationPlan(
		OutResolution, ParticipantId,
		SingleFamilyPlanVector(EMattekarRenditionFamily::WorldArt,
			EMattekarRenditionChoiceV1::Classic),
		SingleFamilyPlanVector(EMattekarRenditionFamily::WorldArt,
			OutResolution.EffectiveRendition),
		UnavailableRuntimeRouteIds, RuntimeUnavailableReason);
	return true;
}

bool UMattekarRenditionSubsystem::ResolveRuntimeWave(
	uint32 WaveDid,
	const FMattekarExactArchiveArtifactV1& Artifact,
	FName ParticipantId,
	EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution,
	const TSet<FString>* UnavailableRuntimeRouteIds,
	EMattekarRepresentationFallbackReason RuntimeUnavailableReason) const
{
	OutResolution = {};
	if (!Coordinator.IsValid() ||
		!MattekarRenditionSubsystemInternal::BuildRepresentativeWaveRoute(OutResolution, WaveDid, Artifact, Requested))
	{
		return false;
	}
	// Reuse the shared planner and its capability/renderer/typed-fallback logic; the pre-filled
	// candidate makes AttachRepresentativeRuntimeRoute a no-op for this family.
	ApplyRepresentationPlan(
		OutResolution, ParticipantId,
		SingleFamilyPlanVector(EMattekarRenditionFamily::AudioSources, Requested),
		SingleFamilyPlanVector(EMattekarRenditionFamily::AudioSources,
			OutResolution.EffectiveRendition),
		UnavailableRuntimeRouteIds, RuntimeUnavailableReason);
	return true;
}

bool UMattekarRenditionSubsystem::ResolveWaterPresentation(
	TArrayView<const uint8> TargetKey,
	const FMattekarRenditionRequestVector& Requested,
	FMattekarWaterPresentationResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds) const
{
	return Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveWaterPresentation(
			DiscoverySnapshot->WaterPresentationProviders, Coordinator->GetStatus().CatalogEpoch,
			TargetKey, Requested, OutResolution, ExcludedCandidateIds);
}

bool UMattekarRenditionSubsystem::GetUniqueWaterPresentationTarget(
	TArray<uint8>& OutTargetKey) const
{
	OutTargetKey.Reset();
	if (!DiscoverySnapshot.IsValid() || DiscoverySnapshot->WaterPresentationProviders.Num() != 1)
	{
		return false;
	}
	const TArray<FMattekarRenditionProviderRecord>& Candidates =
		DiscoverySnapshot->WaterPresentationProviders.CreateConstIterator().Value();
	if (Candidates.IsEmpty() || Candidates[0].TargetKey.IsEmpty())
	{
		return false;
	}
	OutTargetKey = Candidates[0].TargetKey;
	return true;
}

int32 UMattekarRenditionSubsystem::GetWaterPresentationTargetCount() const
{
	return DiscoverySnapshot.IsValid() ? DiscoverySnapshot->WaterPresentationProviders.Num() : 0;
}

bool UMattekarRenditionSubsystem::ResolveBiomePresentation(
	TArrayView<const uint8> TargetKey,
	const FMattekarRenditionRequestVector& Requested,
	FMattekarBiomePresentationResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds) const
{
	return Coordinator.IsValid() && DiscoverySnapshot.IsValid() &&
		FMattekarRenditionProviderPlan::ResolveBiomePresentation(
			DiscoverySnapshot->BiomePresentationProviders, Coordinator->GetStatus().CatalogEpoch,
			TargetKey, Requested, OutResolution, ExcludedCandidateIds);
}

bool UMattekarRenditionSubsystem::GetUniqueBiomePresentationTarget(
	TArray<uint8>& OutTargetKey) const
{
	OutTargetKey.Reset();
	if (!DiscoverySnapshot.IsValid() || DiscoverySnapshot->BiomePresentationProviders.Num() != 1)
	{
		return false;
	}
	const TArray<FMattekarRenditionProviderRecord>& Candidates =
		DiscoverySnapshot->BiomePresentationProviders.CreateConstIterator().Value();
	if (Candidates.IsEmpty() || Candidates[0].TargetKey.IsEmpty())
	{
		return false;
	}
	OutTargetKey = Candidates[0].TargetKey;
	return true;
}

int32 UMattekarRenditionSubsystem::GetBiomePresentationTargetCount() const
{
	return DiscoverySnapshot.IsValid() ? DiscoverySnapshot->BiomePresentationProviders.Num() : 0;
}

bool UMattekarRenditionSubsystem::ResolveEffectMesh(
	uint32 GfxDid,
	const FMattekarRenditionRequestVector& Requested,
	FString& OutPath,
	FString* OutCandidateIdentity) const
{
	OutPath.Reset();
	if (OutCandidateIdentity != nullptr) { OutCandidateIdentity->Reset(); }
	if (GfxDid == 0 || !Requested.IsValid()) { return false; }
	const FString* Path = EffectMeshPaths.Find(GfxDid);
	if (Path == nullptr || Path->IsEmpty()) { return false; }
	OutPath = *Path;
	if (OutCandidateIdentity != nullptr)
	{
		*OutCandidateIdentity = FMD5::HashAnsiString(
			*FString::Printf(TEXT("ClassicEffectsAssetV1|%08X|%s"),
				GfxDid, **Path));
	}
	return true;
}

bool UMattekarRenditionSubsystem::InstallClassicEffectMeshPaths(
	const TMap<uint32, FString>& InEffectMeshPaths,
	FString& OutError)
{
	OutError.Reset();
	if (!Coordinator.IsValid() || InEffectMeshPaths.IsEmpty())
	{
		OutError = TEXT("ClassicEffectMeshInputInvalid");
		return false;
	}
	// Deterministic paths are typed authorization identities for runtime particle assets.
	EffectMeshPaths = InEffectMeshPaths;

	// This projection is installed once during domain initialization, before character
	// residency or resolution. Do not publish a catalog change here because that starts a
	// transaction immediately, while the remaining presentation participants are
	// still registering.
	return true;
}

FMattekarRenditionStatusSnapshot
UMattekarRenditionSubsystem::GetStatusSnapshot() const
{
	return Coordinator.IsValid()
		? Coordinator->GetStatus() : FMattekarRenditionStatusSnapshot();
}

const FMattekarRenditionStatusSnapshot&
UMattekarRenditionSubsystem::GetStatusSnapshotRef() const
{
	static const FMattekarRenditionStatusSnapshot Empty;
	return Coordinator.IsValid() ? Coordinator->GetStatus() : Empty;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UMattekarRenditionSubsystem::IsBeginFrameBoundForTesting() const
{
	return BeginFrameHandle.IsValid();
}

bool UMattekarRenditionSubsystem::HasCoordinatorForTesting() const
{
	return Coordinator.IsValid();
}

uint64 UMattekarRenditionSubsystem::GetBeginFrameInvocationCountForTesting() const
{
	return BeginFrameInvocationCountForTesting;
}

uint64 UMattekarRenditionSubsystem::GetDeinitializeCountForTesting()
{
	return GRenditionSubsystemDeinitializeCount;
}

uint64 UMattekarRenditionSubsystem::GetCleanDeinitializeCountForTesting()
{
	return GRenditionSubsystemCleanDeinitializeCount;
}

void UMattekarRenditionSubsystem::ArmPackageProofForTesting()
{
	GRenditionPackageProofDeinitializeCountBefore =
		GRenditionSubsystemDeinitializeCount;
	GRenditionPackageProofArmed = true;
}

UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting::FPrepareDeadlineHoldForTesting()
{
	++GRenditionPrepareDeadlineHolds;
}

UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting::~FPrepareDeadlineHoldForTesting()
{
	--GRenditionPrepareDeadlineHolds;
}
#endif

void UMattekarRenditionSubsystem::HandleBeginFrame()
{
	bool bHoldPrepareDeadline = false;
#if WITH_DEV_AUTOMATION_TESTS
	++BeginFrameInvocationCountForTesting;
	bHoldPrepareDeadline = GRenditionPrepareDeadlineHolds > 0;
#endif
	if (Coordinator.IsValid())
	{
		Coordinator->OnBeginFrame(FPlatformTime::Seconds(), bHoldPrepareDeadline);
	}
}
