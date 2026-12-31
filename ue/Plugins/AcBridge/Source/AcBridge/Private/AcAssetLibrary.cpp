#include "AcAssetLibrary.h"
// This TU accesses FAcFrameContextV2 directly; do not depend on unity-build include order.
#include "AcFrameContext.h"
#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeContentCacheMeshRep.h"
#include "AcAssetLibraryTypes.h"
#include "AcIconResolver.h"
#include "AcSpellIconArt.h"
#include "AcPaletteResolver.h"
#include "AcPortalAssetResolver.h"
#include "AcSetupMeshResolver.h"
#include "AcContextualMeshResolver.h"
#include "AcParticleAssetResolver.h"
#include "AcAssetLibraryUtilities.h"
#include "AcSurfaceWeatherManifestLoader.h"
#include "AcMeshManifestLoader.h"
#include "AcAssetManifestLoaders.h"
#include "AcAssetLibraryRenditionParticipants.h"

#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarPlayerSettings.h"

#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "ac_bridge_protocol.h"

#include "AcBridgeLog.h"

static TAutoConsoleVariable<int32> CVarPortalRenditionPreview(TEXT("ac.Portal.RenditionPreview"), -1,
	TEXT("Portal-space Effects rendition preview: -1 uses catalog-backed Effects selection, 0 Classic, 1 Restored, 2 Remastered."));

// Load every manifest this domain serves, in the same order the monolithic subsystem's
// Initialize ran them (ADR 0010 P1: behavior-preserving extraction).
void UAcAssetLibrary::Initialize(UAcBridgeSubsystem& Owner)
{
	RuntimeContentCache = Owner.GetDomain<UAcRuntimeContentCacheDomain>();
	bRuntimeContentReady = false;
	RuntimeEnvCellCache = Owner.GetRuntimeEnvCellCache();
	bEnvCellRuntimeReady = false;
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	// Setup-mesh and contextual-mesh caches / residency / generation / observed-epoch now live on their
	// owned resolvers and are (re)initialized by their Initialize calls below. The imported Classic
	// Setup/GfxObj/landblock/envcell payload manifests are not loaded: DAT-derived Classic world art
	// is runtime-only for every session kind (the runtime bound-mesh corpus below carries it).
	LoadSetupLights();
	LoadWeatherProfiles();
	LoadTerrainSplatManifest();
	LoadSurfaceResponseAssets();
	bAsyncAuthoredSurfaceTiers = FApp::CanEverRender();
	LoadSurfaceShaderVariants();
	PaletteResolver = NewObject<UAcPaletteResolver>(this);
	PaletteResolver->Load(*this);
	// Particle runtime resolution lives on its own resolver; create it before LoadParticleManifests so
	// that call fills the resolver's lookup maps (and, via the friend Owner, the authored spec maps).
	ParticleResolver = NewObject<UAcParticleAssetResolver>(this);
	ParticleResolver->Initialize(*this, Owner.GetRuntimeParticleCache());
	LoadParticleManifests();
	LoadEnvCellShapeSlots();
	UE_LOG(LogAcAssets, Display,
		TEXT("Classic runtime-only: imported Setup/GfxObj/landblock/envcell payload maps are not loaded"));
	if (RuntimeContentCache)
	{
		const FString ArchivePath = AcUtil::AcLooseArtifactPath(
			TEXT("runtime-bound-mesh-corpus.accontent"));
		if (!ArchivePath.IsEmpty())
		{
			FString RuntimeError;
			uint64 RuntimeBudgetBytes = RuntimeContentCache->GetStats().BudgetBytes;
			FString RuntimeBudgetText;
			if (FParse::Value(FCommandLine::Get(),
					TEXT("AcRuntimeContentBudgetBytes="), RuntimeBudgetText))
			{
				RuntimeBudgetBytes = FCString::Strtoui64(*RuntimeBudgetText, nullptr, 10);
			}
			bRuntimeContentReady = RuntimeContentCache->ConfigureArchive(
				ArchivePath, RuntimeBudgetBytes, RuntimeError);
			// Every model of the streamed window is in use at once. A dense town a server builds can need more
			// than the budget, and a refused model leaves a hole. An explicit budget stays the limit.
			constexpr uint64 InUseLimitBytes = 1024ull * 1024ull * 1024ull;
			RuntimeContentCache->SetInUseLimitBytes(RuntimeBudgetText.IsEmpty() ? InUseLimitBytes : 0);
			if (!bRuntimeContentReady)
			{
				UE_LOG(LogAcAssets, Warning,
					TEXT("ADR0033 representative runtime archive rejected: %s"),
					*RuntimeError);
			}
		}
	}
	// ADR 0033 P3 envcells: open the EnvCell shape corpus on the dedicated second static cache. It
	// shares the -AcRuntimeContentBudgetBytes override with the setup-mesh cache; the contextual
	// route advertises its runtime service only after this succeeds.
	if (RuntimeEnvCellCache)
	{
		FString EnvCellArchivePath;
		FString EnvCellOverride;
		// An explicit override is trusted as-mounted and may hold different bytes than an accepted
		// Local set's like-named artifact, so it must never claim installed-set provenance.
		bool bEnvCellOverride = false;
		if (FParse::Value(FCommandLine::Get(),
				TEXT("AcRuntimeEnvCellArchive="), EnvCellOverride) && !EnvCellOverride.IsEmpty())
		{
			EnvCellArchivePath = EnvCellOverride;
			bEnvCellOverride = true;
		}
		else
		{
			EnvCellArchivePath = AcUtil::AcLooseArtifactPath(
				TEXT("runtime-envcell-shapes.accontent"));
		}
		if (!EnvCellArchivePath.IsEmpty())
		{
			FString EnvCellError;
			uint64 EnvCellBudgetBytes = RuntimeEnvCellCache->GetStats().BudgetBytes;
			FString EnvCellBudgetText;
			if (FParse::Value(FCommandLine::Get(),
					TEXT("AcRuntimeContentBudgetBytes="), EnvCellBudgetText))
			{
				EnvCellBudgetBytes = FCString::Strtoui64(*EnvCellBudgetText, nullptr, 10);
			}
			bEnvCellRuntimeReady = RuntimeEnvCellCache->ConfigureArchive(
				EnvCellArchivePath, EnvCellBudgetBytes, EnvCellError, /*bInUseFullPrecisionMeshUVs=*/ true);
			// Surface-building shells trace as closed slabs (AcRuntimeContentCacheMeshRep.cpp).
			RuntimeEnvCellCache->SetMeshRepSolidShell(
				AcRuntimeContentCachePrivate::EnvCellSolidShell());
			if (!bEnvCellRuntimeReady)
			{
				UE_LOG(LogAcAssets, Warning,
					TEXT("ADR0033 envcell runtime archive rejected: %s"), *EnvCellError);
			}
			// Milestone C installed-set provenance: unlike the skeletal SelectRoute route (which binds
			// a route id to the Local content id + artifact hash), the direct envcell route just opens
			// the resolved path -- but ResolveLooseArtifact only returns a path for an admitted Local
			// artifact once a set is accepted, so a ready route under an accepted set that lists the
			// corpus is installed-set-provenanced. Record that signal for the gate.
			if (bEnvCellRuntimeReady && !bEnvCellOverride)
			{
				const FMattekarLocalBootstrapSnapshot& Snapshot =
					FMattekarContentBootstrap::GetSnapshot();
				bEnvCellRuntimeProvenanceLocalSet = Snapshot.HasAcceptedLocal() &&
					Snapshot.FindLooseArtifact(
						TEXT("AcAssets/runtime-envcell-shapes.accontent")) != nullptr;
			}
		}
	}
	// ADR 0033 P3 effects/particles: open the particle GfxObj mesh corpus and enqueue every authorized
	// Gfx at boot. Owned by the particle resolver now (cache handle + mesh-path map live there).
	ParticleResolver->ConfigureRuntimeArchive();
	// Restored DAT art uses the same bounded runtime texture cache as Classic icons.
	// This library owns and pumps it, including while the bridge is disconnected.
	RestoredTextureCache = NewObject<UAcRuntimeContentCacheDomain>(this);
	RestoredTextureCache->InitializeStandalone();
	RestoredTextureResolver = NewObject<UAcIconResolver>(this);
	RestoredTextureResolver->Configure(RestoredTextureCache,
		TEXT("AcRuntimeRestoredTextureArchive="), TEXT("runtime-restored-textures.accontent"), TEXT("restored"));
	// Particle births cannot wait for a first async miss. Prewarm the bounded set.
	for (uint32 GfxId : { 0x01000FC4u, 0x010010F2u, 0x01001101u })
	{
		RestoredTextureResolver->ResolveTexture(GfxId, /*bForUI*/ false);
	}
	// ADR 0033 P3 Interface Art: the runtime UI-icon resolvers open their dedicated by-key ACTX corpora
	// (spell + item), each on its own runtime-content cache and sharing the -AcRuntimeContentBudgetBytes
	// override. Resolve*IconTexture takes the runtime branch only after Configure succeeds. See
	// UAcIconResolver for the resolve/pin/fallback contract.
	SpellIconResolver = NewObject<UAcIconResolver>(this);
	SpellIconResolver->Configure(Owner.GetRuntimeSpellIconCache(),
		TEXT("AcRuntimeSpellIconArchive="), TEXT("runtime-spell-icons.accontent"), TEXT("spell"));
	ItemIconResolver = NewObject<UAcIconResolver>(this);
	ItemIconResolver->Configure(Owner.GetRuntimeItemIconCache(),
		TEXT("AcRuntimeItemIconArchive="), TEXT("runtime-item-icons.accontent"), TEXT("item"));
	// Issue #1437: the celestial disc corpus (sun/moon textures keyed by GfxObj DID). Same by-key
	// texture resolver on its own cache; the lighting controller resolves published AcSky bodies here.
	CelestialResolver = NewObject<UAcIconResolver>(this);
	CelestialResolver->Configure(Owner.GetRuntimeCelestialArtCache(),
		TEXT("AcRuntimeCelestialArtArchive="), TEXT("runtime-celestial-art.accontent"), TEXT("celestial"));
	SetupMeshResolver = NewObject<UAcSetupMeshResolver>(this);
	SetupMeshResolver->Initialize(*this, RenditionSubsystem, RuntimeContentCache, bRuntimeContentReady);
	// Portal space uses the exact DAT Setup + image DIDs from the same cookless bound-mesh corpus.
	// Create it only after that archive is configured so it can prewarm the runtime records immediately.
	PortalResolver = NewObject<UAcPortalAssetResolver>(this);
	PortalResolver->Load(RuntimeContentCache, bRuntimeContentReady, RenditionSubsystem);
	PortalResolver->Prepare(GetPortalEffectsRendition());
	ContextualMeshResolver = NewObject<UAcContextualMeshResolver>(this);
	ContextualMeshResolver->Initialize(*this);
	RegisterStaticMeshRenditionParticipant();
	RegisterContextualMeshRenditionParticipant();
}

void UAcAssetLibrary::Deinitialize()
{
	UnregisterStaticMeshRenditionParticipant();
	UnregisterContextualMeshRenditionParticipant();
	// Setup-mesh teardown (runtime-pin release + cache/residency reset) lives on the resolver now. Run
	// it here, BEFORE RuntimeContentCache is nulled below, so Reset can still release the runtime pins
	// through Owner->RuntimeContentCache (matching the pre-extraction ordering).
	if (SetupMeshResolver) { SetupMeshResolver->Reset(); }
	// Contextual-mesh teardown (cache/residency reset + runtime EnvCell shape-pin release) lives on the
	// resolver now. Run it here, BEFORE RuntimeEnvCellCache is nulled below, so Reset can still release
	// the runtime shape pins through Owner->RuntimeEnvCellCache (matching the pre-extraction ordering).
	if (ContextualMeshResolver) { ContextualMeshResolver->Reset(); }
	if (PortalResolver) { PortalResolver->Reset(); }
	RenditionSubsystem = nullptr;
	RuntimeContentCache = nullptr;
	bRuntimeContentReady = false;
	RuntimeEnvCellCache = nullptr;
	bEnvCellRuntimeReady = false;
	bEnvCellRuntimeProvenanceLocalSet = false;
	// Particle teardown (runtime mesh-pin release + cache/flag reset) lives on the resolver now; it
	// releases the pins through its own cache handle, matching the pre-extraction ordering.
	if (ParticleResolver) { ParticleResolver->Reset(); }
	if (SpellIconResolver) { SpellIconResolver->Reset(); }
	if (ItemIconResolver) { ItemIconResolver->Reset(); }
	if (CelestialResolver) { CelestialResolver->Reset(); }
	if (RestoredTextureResolver) { RestoredTextureResolver->Reset(); }
	if (RestoredTextureCache) { RestoredTextureCache->Deinitialize(); }
	RestoredTextureResolver = nullptr;
	RestoredTextureCache = nullptr;
	// A pending Restored terrain read finishes on its worker and is discarded with its future.
	RestoredTerrainArrayLoad.Reset();
	ClassicTerrainArrayLoad.Reset();
	RestoredSplatArray = nullptr;
	bRestoredTerrainArrayFailed = false;
	bClassicTerrainArrayFailed = false;
	bRestoredSplatArrayFlushed = false;
	bWorldPresentationHibernated = false;
	SurfaceIdentityLoadFuture = {};
	SurfaceIdentityRegistry.Reset();
	ResetAsyncAuthoredSurfaceTiers();
	bAsyncAuthoredSurfaceTiers = false;
	RequestedEntryTier = INDEX_NONE;
	RequestedPlainGroundTier = INDEX_NONE;
	bTownInteriorPipelinesRequested = false;
	EntryRoomMaterial = nullptr;
}

void UAcAssetLibrary::FlushWorldPresentationCaches()
{
	bWorldPresentationHibernated = true;
	if (SetupMeshResolver) { SetupMeshResolver->FlushForHibernation(); }
	if (ContextualMeshResolver) { ContextualMeshResolver->FlushForHibernation(); }
	if (PortalResolver) { PortalResolver->FlushForHibernation(); }
	if (ParticleResolver) { ParticleResolver->FlushForHibernation(); }
	if (PaletteResolver) { PaletteResolver->FlushForHibernation(); }
	if (CelestialResolver) { CelestialResolver->FlushForHibernation(); }
	if (RestoredTextureResolver) { RestoredTextureResolver->FlushForHibernation(); }
	if (RestoredTextureCache) { RestoredTextureCache->FlushForHibernation(); }
	SurfaceShaderMaterials.Reset();
	// Without the Classic array the Restored one is the only ground there is: keep it.
	if (ClassicSplatArray && (RestoredSplatArray != nullptr || RestoredTerrainArrayLoad.IsValid()))
	{
		RestoredTerrainArrayLoad.Reset();
		RestoredSplatArray = nullptr;
		SplatArray = ClassicSplatArray;
		AppliedTerrainRendition = 0;
		bRestoredSplatArrayFlushed = true;
	}
}

void UAcAssetLibrary::ResumeWorldPresentationCaches()
{
	bWorldPresentationHibernated = false;
	if (bRestoredSplatArrayFlushed)
	{
		bRestoredSplatArrayFlushed = false;
		ApplyWorldArtRenditionToTerrain(CommittedWorldArtEffective, RequestedTerrainRendition);
	}
	if (RestoredTextureResolver)
	{
		for (uint32 GfxId : { 0x01000FC4u, 0x010010F2u, 0x01001101u })
		{
			RestoredTextureResolver->ResolveTexture(GfxId, /*bForUI*/ false);
		}
	}
}

void UAcAssetLibrary::LoadWeatherProfiles()
{
	AcAssetLibraryPrivate::LoadWeatherProfileManifest(WeatherProfiles, TerrainClimates, TerrainFootings);
}

// Load the DAT particle-emitter data (datpipe export-particles): setup_particles.json holds
// setup -> [emitter parameter records] (raw AC values). Playback maps supply authorization and
// draw policies; surface bindings come exclusively from the runtime content cache.
void UAcAssetLibrary::LoadParticleManifests()
{
	ParticleResolver->LoadManifests();
}

void UAcAssetLibrary::EnsureParticleManifestsLoaded() const
{
	if (ParticleResolver)
	{
		ParticleResolver->EnsureManifestsLoaded();
	}
}

void UAcAssetLibrary::PollAsyncManifestLoads(bool bRequireReady)
{
	if (ParticleResolver)
	{
		ParticleResolver->PollManifestLoad(bRequireReady);
	}
	if (SurfaceIdentityLoadFuture.IsValid() && (bRequireReady || SurfaceIdentityLoadFuture.IsReady()))
	{
		EnsureSurfaceIdentityRegistryLoaded();
	}
}

const TArray<FAcEmitterSpec>* UAcAssetLibrary::FindSetupParticleSpecs(uint32 SetupId) const
{
	if (const TArray<FAcEmitterSpec>* Direct = SetupParticleSpecs.Find(SetupId))
	{
		return Direct;
	}
	return ParticleResolver ? ParticleResolver->FindSetupParticleSpecs(SetupId) : nullptr;
}

const TArray<FAcEmitterSpec>* UAcAssetLibrary::FindScriptParticleSpecs(uint32 ScriptId) const
{
	if (const TArray<FAcEmitterSpec>* Direct = ScriptParticleSpecs.Find(ScriptId))
	{
		return Direct;
	}
	return ParticleResolver ? ParticleResolver->FindScriptParticleSpecs(ScriptId) : nullptr;
}

const TArray<UAcAssetLibrary::FAcTransparentRamp>* UAcAssetLibrary::FindScriptTransparentRamps(uint32 ScriptId) const
{
	if (const TArray<FAcTransparentRamp>* Direct = ScriptTransparentRamps.Find(ScriptId))
	{
		return Direct;
	}
	return ParticleResolver ? ParticleResolver->FindScriptTransparentRamps(ScriptId) : nullptr;
}

const TArray<uint32>* UAcAssetLibrary::FindScriptStopEmitters(uint32 ScriptId) const
{
	if (const TArray<uint32>* Direct = ScriptStopEmitters.Find(ScriptId))
	{
		return Direct;
	}
	return ParticleResolver ? ParticleResolver->FindScriptStopEmitters(ScriptId) : nullptr;
}

const FAcParticleDrawPolicy& UAcAssetLibrary::GetParticleDrawPolicy(uint32 GfxId) const
{
	if (ParticleResolver) { return ParticleResolver->GetParticleDrawPolicy(GfxId); }
	static const FAcParticleDrawPolicy FixedPolicy;
	return FixedPolicy;
}

const FAcParticleDrawPolicy* UAcAssetLibrary::FindParticleDrawPolicy(uint32 GfxId) const
{
	return ParticleResolver ? ParticleResolver->FindParticleDrawPolicy(GfxId) : nullptr;
}

bool UAcAssetLibrary::IsParentLocalEmitter(uint32 EmitterInfoId) const
{
	return ParticleResolver && ParticleResolver->IsParentLocalEmitter(EmitterInfoId);
}

FVector2f UAcAssetLibrary::FindSetupTextureVelocity(uint32 SetupId) const
{
	const TMap<uint32, FVector2f>& Rates = !ScriptTextureVelocities.IsEmpty()
		? ScriptTextureVelocities
		: (ParticleResolver ? ParticleResolver->GetScriptTextureVelocities() : ScriptTextureVelocities);
	return SetupTextureVelocity(GetParticlePrograms().Get(), Rates, SetupId);
}

FVector2f UAcAssetLibrary::SetupTextureVelocity(const FAcParticleProgramLibrary* Programs, const TMap<uint32, FVector2f>& Rates,
	uint32 SetupId)
{
	const FAcParticleSetupProgram* Setup = Programs ? Programs->Setups.Find(SetupId) : nullptr;
	const FVector2f* Rate = Setup && Setup->DefaultScript ? Rates.Find(Setup->DefaultScript) : nullptr;
	return Rate ? *Rate : FVector2f::ZeroVector;
}

const TSharedPtr<const FAcParticleProgramLibrary>& UAcAssetLibrary::GetParticlePrograms() const
{
	if (ParticleResolver) { return ParticleResolver->GetParticlePrograms(); }
	static const TSharedPtr<const FAcParticleProgramLibrary> Empty;
	return Empty;
}

void UAcAssetLibrary::InvalidateParticleRenditionCache()
{
	if (ParticleResolver) { ParticleResolver->InvalidateParticleRenditionCache(); }
}

const FAcParticleVisual* UAcAssetLibrary::ResolveNativeParticleVisual(uint32 GfxId, bool& bOutPending,
	uint32 SelectedGfxId, uint32 EmitterInfoId)
{
	if (ParticleResolver)
	{
		return ParticleResolver->ResolveNativeParticleVisual(GfxId, bOutPending, SelectedGfxId, EmitterInfoId);
	}
	bOutPending = false;
	return nullptr;
}

UStaticMesh* UAcAssetLibrary::ResolveParticleMesh(uint32 GfxId, bool* bOutPending, uint32 Variant)
{
	if (ParticleResolver) { return ParticleResolver->ResolveParticleMesh(GfxId, bOutPending, Variant); }
	if (bOutPending != nullptr) { *bOutPending = false; }
	return nullptr;
}

uint64 UAcAssetLibrary::GetRuntimeSpellIconResidencyGeneration() const
{
	return (SpellIconResolver ? SpellIconResolver->GetResidencyGeneration() : 0) +
		(RestoredTextureResolver ? RestoredTextureResolver->GetResidencyGeneration() : 0) +
		// A Reversed spell's rim colour is retail's red fill from the item corpus (#7821): moves once it lands.
		(ItemIconResolver && ItemIconResolver->FindResidentTexture(AcSpellIconArt::ReversedFillDid) ? 1 : 0) +
		// Magic polls this signal without an action-bar transition participant. A
		// warm Classic/Restored switch must refresh even when no texture is built.
		(RenditionSubsystem ? static_cast<uint64>(RenditionSubsystem->GetStatusSnapshotRef().CommittedGeneration) : 0);
}

UTexture2D* UAcAssetLibrary::ResolveSpellIconTexture(uint32 IconDid, bool bReversed, bool* bOutReversedFill)
{
	if (bOutReversedFill)
	{
		*bOutReversedFill = false;
	}
	// Magic's spell list consumes this direct route as well as the action bar. Every spell, Reversed or
	// not, takes the requested rendition's Restored icon first (#7821).
	FMattekarRenditionAssetResolution Resolution;
	EMattekarRenditionChoiceV1 Requested = EMattekarRenditionChoiceV1::Classic;
	if (RenditionSubsystem)
	{
		for (const FMattekarRenditionFamilyStatus& Family : RenditionSubsystem->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::InterfaceArt) { Requested = Family.Requested; break; }
		}
	}
	if (RenditionSubsystem && RenditionSubsystem->ResolveAcPortalIcon(IconDid,
		EMattekarRenditionIconUsage::Spell, Requested, Resolution) &&
		IsRuntimeRestoredTexture(Resolution, IconDid, 1))
	{
		if (UTexture2D* Restored = ResolveRestoredTexture(IconDid, 1)) { return Restored; }
	}
	if (bReversed && SpellIconResolver != nullptr && SpellIconResolver->IsRuntimeReady())
	{
		if (UTexture2D* Reversed = SpellIconResolver->ResolveTextureVariant(IconDid, 1))
		{
			if (bOutReversedFill)
			{
				*bOutReversedFill = true;
			}
			return Reversed;
		}
		if (SpellIconResolver->IsVariantPending(IconDid, 1))
		{
			return nullptr;
		}
		// A corpus from before the Reversed fill (S1) has no variant 1: the plain icon, drawn with the rim.
	}
	return SpellIconResolver != nullptr ? SpellIconResolver->ResolveTexture(IconDid) : nullptr;
}

UTexture2D* UAcAssetLibrary::ResolveSpellChromeTexture(uint32 Did)
{
	return SpellIconResolver != nullptr && Did != 0u ? SpellIconResolver->ResolveTexture(Did) : nullptr;
}

uint64 UAcAssetLibrary::GetRuntimeItemIconResidencyGeneration() const
{
	return (ItemIconResolver ? ItemIconResolver->GetResidencyGeneration() : 0) +
		(RestoredTextureResolver ? RestoredTextureResolver->GetResidencyGeneration() : 0);
}

bool UAcAssetLibrary::IsRuntimeItemIconBuilding() const
{
	return (ItemIconResolver && ItemIconResolver->IsBuilding()) ||
		(RestoredTextureResolver && RestoredTextureResolver->IsBuilding());
}

bool UAcAssetLibrary::IsItemIconBuildPending(uint32 IconDid) const
{
	return (ItemIconResolver && ItemIconResolver->IsBuildPending(IconDid)) ||
		(RestoredTextureResolver && RestoredTextureResolver->IsBuildPending(IconDid, 2));
}

FString UAcAssetLibrary::DescribeRuntimeItemIconBuild() const
{
	return FString::Printf(TEXT("item={%s} restored={%s}"),
		ItemIconResolver ? *ItemIconResolver->DescribeBuild() : TEXT("none"),
		RestoredTextureResolver ? *RestoredTextureResolver->DescribeBuild() : TEXT("none"));
}

UTexture2D* UAcAssetLibrary::ResolveItemIconTexture(uint32 IconDid)
{
	return ItemIconResolver != nullptr ? ItemIconResolver->ResolveTexture(IconDid) : nullptr;
}

UTexture2D* UAcAssetLibrary::FindResidentItemIconTexture(uint32 IconDid)
{
	return ItemIconResolver != nullptr ? ItemIconResolver->FindResidentTexture(IconDid) : nullptr;
}

bool UAcAssetLibrary::IsRuntimeRestoredTexture(const FMattekarRenditionAssetResolution& Resolution,
	uint32 SourceId, uint32 Variant)
{
	const TCHAR* Usage = Variant == 0 ? TEXT("Particles") : Variant == 1 ? TEXT("Spell") : TEXT("Item");
	return IsRuntimeRestoredTexture(Resolution, SourceId, Variant, Usage);
}

bool UAcAssetLibrary::IsRuntimeRestoredTexture(const FMattekarRenditionAssetResolution& Resolution,
	uint32 SourceId, uint32 Variant, const TCHAR* Usage)
{
	return Variant <= 2 && Resolution.ProviderRole == EMattekarRenditionPackRole::Local &&
		Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Restored &&
		Resolution.ExpectedClass == TEXT("/Script/Engine.Texture2D") &&
		Resolution.ObjectPath == FString::Printf(
			TEXT("/Game/AcAssets/RuntimeRestored/%s/%08X.%08X"), Usage, SourceId, SourceId);
}

UTexture2D* UAcAssetLibrary::ResolveRestoredTexture(uint32 SourceId, uint32 Variant)
{
	return RestoredTextureResolver ? RestoredTextureResolver->ResolveTextureVariant(SourceId, Variant, /*bForUI*/ Variant != 0) : nullptr;
}

bool UAcAssetLibrary::IsRestoredTexturePending(uint32 SourceId, uint32 Variant) const
{
	return RestoredTextureResolver && RestoredTextureResolver->IsVariantPending(SourceId, Variant);
}

UTexture2D* UAcAssetLibrary::ResolveCelestialTexture(uint32 GfxDid, uint32 Variant, bool bForUI)
{
	return CelestialResolver != nullptr ? CelestialResolver->ResolveTextureVariant(GfxDid, Variant, bForUI) : nullptr;
}

UTexture2D* UAcAssetLibrary::ResolveSkyLayerTexture(uint32 GfxDid, uint8& OutEffective)
{
	OutEffective = static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	const EMattekarRenditionChoiceV1 Requested = static_cast<EMattekarRenditionChoiceV1>(
		GetRequestedFamilyRendition(EMattekarRenditionFamily::Environment));
	FMattekarRenditionAssetResolution Resolution;
	if (Requested >= EMattekarRenditionChoiceV1::Restored && RenditionSubsystem &&
		RenditionSubsystem->ResolveAcPortalCelestialTexture(GfxDid, Requested, Resolution) &&
		IsRuntimeRestoredTexture(Resolution, GfxDid, 0, TEXT("Sky")))
	{
		if (UTexture2D* Restored = ResolveRestoredTexture(GfxDid, 0))
		{
			OutEffective = static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
			return Restored;
		}
		if (IsRestoredTexturePending(GfxDid, 0))
		{
			// Draw nothing for the few frames the selected tile builds rather than flash Classic.
			return nullptr;
		}
		// A terminal Local failure falls to the retail tile (ADR 0027 section 4).
	}
	return ResolveCelestialTexture(GfxDid, 0, /*bForUI*/ false);
}

const FString* UAcAssetLibrary::FindParticleMeshPath(uint32 GfxId) const
{
	return ParticleResolver ? ParticleResolver->FindParticleMeshPath(GfxId) : nullptr;
}

const FAcParticleVisual* UAcAssetLibrary::ResolveParticleVisual(uint32 GfxId, UStaticMesh* Mesh, uint32 Variant,
	uint32 EmitterInfoId)
{
	return ParticleResolver ? ParticleResolver->ResolveParticleVisual(GfxId, Mesh, Variant, EmitterInfoId) : nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcAssetLibrary::IsParticleRuntimeReady() const
{
	return ParticleResolver ? ParticleResolver->IsRuntimeReady() : false;
}

bool UAcAssetLibrary::IsParticleRuntimeGfxFailed(uint32 GfxId) const
{
	return ParticleResolver ? ParticleResolver->IsRuntimeGfxFailed(GfxId) : false;
}

bool UAcAssetLibrary::IsParticleRuntimeProvenanceLocalSet() const
{
	return ParticleResolver ? ParticleResolver->IsRuntimeProvenanceLocalSet() : false;
}

void UAcAssetLibrary::ResolveRuntimeParticleForProof(
	uint32 GfxId, bool& bOutMeshRuntime, bool& bOutMidBuilt,
	bool& bOutTexRuntime, bool& bOutPending)
{
	if (ParticleResolver)
	{
		ParticleResolver->ResolveRuntimeParticleForProof(
			GfxId, bOutMeshRuntime, bOutMidBuilt, bOutTexRuntime, bOutPending);
		return;
	}
	bOutMeshRuntime = false;
	bOutMidBuilt = false;
	bOutTexRuntime = false;
	bOutPending = false;
}

void UAcAssetLibrary::ResolveRuntimeSpellIconForProof(
	uint32 IconDid, bool& bOutRuntime, bool& bOutPending, bool& bOutBudgetFailure,
	UTexture2D*& OutRuntimeTexture)
{
	bOutRuntime = false;
	bOutPending = false;
	bOutBudgetFailure = false;
	OutRuntimeTexture = nullptr;
	if (SpellIconResolver)
	{
		SpellIconResolver->ResolveForProof(
			IconDid, bOutRuntime, bOutPending, bOutBudgetFailure, OutRuntimeTexture);
	}
}

void UAcAssetLibrary::ResolveRuntimeItemIconForProof(
	uint32 IconDid, bool& bOutRuntime, bool& bOutPending, bool& bOutBudgetFailure,
	UTexture2D*& OutRuntimeTexture)
{
	bOutRuntime = false;
	bOutPending = false;
	bOutBudgetFailure = false;
	OutRuntimeTexture = nullptr;
	if (ItemIconResolver)
	{
		ItemIconResolver->ResolveForProof(
			IconDid, bOutRuntime, bOutPending, bOutBudgetFailure, OutRuntimeTexture);
	}
}

bool UAcAssetLibrary::IsSpellIconRuntimeFailed(uint32 IconDid) const
{
	return SpellIconResolver != nullptr && SpellIconResolver->IsRuntimeFailed(IconDid);
}

bool UAcAssetLibrary::IsSpellIconRuntimeProvenanceLocalSet() const
{
	return SpellIconResolver != nullptr && SpellIconResolver->IsRuntimeProvenanceLocalSet();
}

bool UAcAssetLibrary::IsItemIconRuntimeProvenanceLocalSet() const
{
	return ItemIconResolver != nullptr && ItemIconResolver->IsRuntimeProvenanceLocalSet();
}
#endif

bool UAcAssetLibrary::IsSpellIconRuntimeReady() const
{
	return SpellIconResolver != nullptr && SpellIconResolver->IsRuntimeReady();
}

bool UAcAssetLibrary::IsItemIconRuntimeReady() const
{
	return ItemIconResolver != nullptr && ItemIconResolver->IsRuntimeReady();
}

bool UAcAssetLibrary::IsItemIconRuntimeFailed(uint32 IconDid) const
{
	return ItemIconResolver != nullptr && ItemIconResolver->IsRuntimeFailed(IconDid);
}

// Portal-space transition (ADR 0012 P2): the tunnel mesh + swirl/backdrop/composite/warp/dissolve
// layer materials are owned by UAcPortalAssetResolver (loaded in Initialize); these are thin,
// null-safe delegators so UAcTeleportGate is untouched.
UStaticMesh* UAcAssetLibrary::GetPortalTunnelMesh(bool& bOutAuthored)
{
	bOutAuthored = false;
	return PortalResolver != nullptr
		? PortalResolver->GetTunnelMesh(GetPortalEffectsRendition(), bOutAuthored) : nullptr;
}

UMaterialInstanceDynamic* UAcAssetLibrary::MakePortalBackdropMID(UObject* Outer)
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->MakeBackdropMID(Outer);
}

UMaterialInstanceDynamic* UAcAssetLibrary::MakePortalDissolveMID(UObject* Outer)
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->MakeDissolveMID(Outer);
}

UMaterialInstanceDynamic* UAcAssetLibrary::MakePortalCompositeMID(UObject* Outer)
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->MakeCompositeMID(Outer);
}

UMaterialInstanceDynamic* UAcAssetLibrary::MakePortalWarpMID(UObject* Outer)
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->MakeWarpMID(Outer);
}

UStaticMesh* UAcAssetLibrary::GetPortalBackdropMesh()
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->GetBackdropMesh();
}

UStaticMesh* UAcAssetLibrary::GetPortalShardMesh()
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->GetShardMesh();
}

UMaterialInstanceDynamic* UAcAssetLibrary::MakePortalSkyMID(UObject* Outer)
{
	if (PortalResolver == nullptr) { return nullptr; }
	PortalResolver->Prepare(GetPortalEffectsRendition());
	return PortalResolver->MakeSkyMID(Outer);
}

void UAcAssetLibrary::LoadSetupLights()
{
	AcAssetLibraryPrivate::LoadSetupLightManifest(SetupLightDefs);
	if (!RuntimeContentCache)
	{
		return;
	}
	TMap<uint32, TArray<FVector3f>> FixtureLights;
	for (const TPair<uint32, TArray<FAcLight>>& Setup : SetupLightDefs)
	{
		for (const FAcLight& Light : Setup.Value)
		{
			if (Light.Type != EAcSetupLightType::Directional)
			{
				FixtureLights.FindOrAdd(Setup.Key).Add(FVector3f(FVector(Light.AcOffset.X, -Light.AcOffset.Y, Light.AcOffset.Z) * 100.0));
			}
		}
	}
	RuntimeContentCache->SetFixtureLights(MoveTemp(FixtureLights));
}

uint8 UAcAssetLibrary::GetEffectiveFamilyRendition(
	EMattekarRenditionFamily RequestedFamily) const
{
	if (!RenditionSubsystem)
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	for (const FMattekarRenditionFamilyStatus& Family :
		RenditionSubsystem->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == RequestedFamily)
		{
			return static_cast<uint8>(Family.Effective);
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

uint8 UAcAssetLibrary::GetPortalEffectsRendition() const
{
	const UAcBridgeSubsystem* Owner = GetTypedOuter<UAcBridgeSubsystem>();
	const UAcLegacyViewDomain* Legacy = Owner ? Owner->GetDomain<UAcLegacyViewDomain>() : nullptr;
	if (Legacy && Legacy->IsSceneEmulationActive())
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	const int32 Preview = CVarPortalRenditionPreview.GetValueOnGameThread();
	if (Preview >= 0 && Preview <= static_cast<int32>(EMattekarRenditionChoiceV1::Remastered))
	{
		return static_cast<uint8>(Preview);
	}
	// Effects is resolved per target, not by the synthetic family-wide effective.
	// Only the exact complete portal provider may publish this sidecar's richer row.
	if (RenditionSubsystem && PortalResolver)
	{
		for (const FMattekarRenditionFamilyStatus& Family : RenditionSubsystem->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::Effects)
			{
				return PortalResolver->GetPublishedRendition(static_cast<uint8>(Family.Requested));
			}
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

uint8 UAcAssetLibrary::GetEffectiveWorldArtRendition() const
{
	return GetEffectiveFamilyRendition(EMattekarRenditionFamily::WorldArt);
}

// --- Setup-mesh resolve + residency: thin delegators to the owned UAcSetupMeshResolver (ADR 0010
// extraction). The subsystem owns the cache, residency machinery, and static-mesh participant; every
// external caller (object mirror, world streamer, proof harness) keeps calling these on the library. ---
uint64 UAcAssetLibrary::GetSetupMeshGeneration() const
{
	return SetupMeshResolver ? SetupMeshResolver->GetSetupMeshGeneration() : 1;
}

UStaticMesh* UAcAssetLibrary::ResolveMirroredMesh(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	bool* bOutPending,
	FString* OutCandidateIdentity)
{
	// Clear the out-params up front so the null-resolver fallback matches the pre-extraction
	// contract (the old path always cleared them via ResolveMirroredSetupMesh); the resolver clears
	// them again on the normal path, which is harmless.
	if (bOutPending) { *bOutPending = false; }
	if (OutCandidateIdentity) { OutCandidateIdentity->Reset(); }
	return SetupMeshResolver
		? SetupMeshResolver->ResolveMirroredMesh(
			SetupId, PlacementVariant, bOutPending, OutCandidateIdentity)
		: nullptr;
}

bool UAcAssetLibrary::IsSetupMeshEmptyByDesign(
	uint32 SetupId, TOptional<uint32> PlacementVariant) const
{
	return SetupMeshResolver && SetupMeshResolver->IsSetupMeshEmptyByDesign(SetupId, PlacementVariant);
}

bool UAcAssetLibrary::PlansRemasteredSetupMesh(uint32 SetupId)
{
	return SetupMeshResolver && SetupMeshResolver->PlansRemasteredSetupMesh(SetupId);
}

UStaticMesh* UAcAssetLibrary::ResolveStreamedMesh(
	uint32 SetupId,
	bool* bOutPending,
	FString* OutCandidateIdentity,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	return ResolveStreamedMesh(
		SetupId, {}, bOutPending, OutCandidateIdentity, OutRepresentationResolution);
}

UStaticMesh* UAcAssetLibrary::ResolveStreamedMesh(
	uint32 SetupId,
	TOptional<uint32> PlacementVariant,
	bool* bOutPending,
	FString* OutCandidateIdentity,
	FMattekarRenditionAssetResolution* OutRepresentationResolution)
{
	// Clear the out-params up front (see ResolveMirroredMesh) so the null-resolver fallback
	// preserves the old always-cleared contract.
	if (bOutPending) { *bOutPending = false; }
	if (OutCandidateIdentity) { OutCandidateIdentity->Reset(); }
	if (OutRepresentationResolution) { *OutRepresentationResolution = {}; }
	return SetupMeshResolver
		? SetupMeshResolver->ResolveStreamedMesh(
			SetupId, PlacementVariant, bOutPending, OutCandidateIdentity, OutRepresentationResolution)
		: nullptr;
}

uint32 UAcAssetLibrary::GetStreamedSetupMeshVariantCount(uint32 SetupId) const
{
	return SetupMeshResolver ? SetupMeshResolver->GetStreamedSetupMeshVariantCount(SetupId) : 1u;
}

void UAcAssetLibrary::BeginMirroredSetupMeshResidencyFrame()
{
	if (SetupMeshResolver) { SetupMeshResolver->BeginMirroredSetupMeshResidencyFrame(); }
}

void UAcAssetLibrary::TouchMirroredSetupMeshResidency(uint32 SetupId, TOptional<uint32> PlacementVariant)
{
	if (SetupMeshResolver)
	{
		SetupMeshResolver->TouchMirroredSetupMeshResidency(SetupId, PlacementVariant);
	}
}

void UAcAssetLibrary::EndMirroredSetupMeshResidencyFrame()
{
	if (SetupMeshResolver) { SetupMeshResolver->EndMirroredSetupMeshResidencyFrame(); }
}

void UAcAssetLibrary::BeginStreamedSetupMeshResidencyFrame()
{
	if (SetupMeshResolver) { SetupMeshResolver->BeginStreamedSetupMeshResidencyFrame(); }
}

void UAcAssetLibrary::TouchStreamedSetupMeshResidency(uint32 SetupId)
{
	if (SetupMeshResolver) { SetupMeshResolver->TouchStreamedSetupMeshResidency(SetupId); }
}

void UAcAssetLibrary::EndStreamedSetupMeshResidencyFrame(bool bRetainPrevious)
{
	if (SetupMeshResolver) { SetupMeshResolver->EndStreamedSetupMeshResidencyFrame(bRetainPrevious); }
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcAssetLibrary::SetSetupMeshProofResidency(
	uint32 SetupId, bool bResident, TOptional<uint32> PlacementVariant)
{
	if (SetupMeshResolver) { SetupMeshResolver->SetSetupMeshProofResidency(SetupId, bResident, PlacementVariant); }
}
#endif

void UAcAssetLibrary::ClearMirroredSetupMeshResidency()
{
	if (SetupMeshResolver) { SetupMeshResolver->ClearMirroredSetupMeshResidency(); }
}

void UAcAssetLibrary::ClearStreamedSetupMeshResidency()
{
	if (SetupMeshResolver) { SetupMeshResolver->ClearStreamedSetupMeshResidency(); }
}


void UAcAssetLibrary::BeginContextualMeshResidencyFrame()
{
	if (ContextualMeshResolver) { ContextualMeshResolver->BeginContextualMeshResidencyFrame(); }
}

void UAcAssetLibrary::TouchLandblockMeshResidency(uint32 LandblockWord)
{
	if (ContextualMeshResolver) { ContextualMeshResolver->TouchLandblockMeshResidency(LandblockWord); }
}

void UAcAssetLibrary::TouchEnvCellMeshResidency(uint32 ShapeKey)
{
	if (ContextualMeshResolver) { ContextualMeshResolver->TouchEnvCellMeshResidency(ShapeKey); }
}

void UAcAssetLibrary::EndContextualMeshResidencyFrame()
{
	if (ContextualMeshResolver) { ContextualMeshResolver->EndContextualMeshResidencyFrame(); }
}

void UAcAssetLibrary::ClearContextualMeshResidency()
{
	if (ContextualMeshResolver) { ContextualMeshResolver->ClearContextualMeshResidency(); }
}

bool UAcAssetLibrary::CanResolveLandblockMesh(uint32 LandblockWord) const
{
	return ContextualMeshResolver ? ContextualMeshResolver->CanResolveLandblockMesh(LandblockWord) : false;
}

void UAcAssetLibrary::RegisterStaticMeshRenditionParticipant()
{
	if (SetupMeshResolver) { SetupMeshResolver->RegisterStaticMeshRenditionParticipant(); }
}

void UAcAssetLibrary::UnregisterStaticMeshRenditionParticipant()
{
	if (SetupMeshResolver) { SetupMeshResolver->UnregisterStaticMeshRenditionParticipant(); }
}


void UAcAssetLibrary::RegisterContextualMeshRenditionParticipant()
{
	if (ContextualMeshResolver) { ContextualMeshResolver->RegisterContextualMeshRenditionParticipant(); }
}

void UAcAssetLibrary::UnregisterContextualMeshRenditionParticipant()
{
	if (ContextualMeshResolver) { ContextualMeshResolver->UnregisterContextualMeshRenditionParticipant(); }
}

uint64 UAcAssetLibrary::GetContextualMeshGeneration() const
{
	return ContextualMeshResolver ? ContextualMeshResolver->GetContextualMeshGeneration() : 1;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcAssetLibrary::IsEnvCellRuntimeShapeFailed(uint32 ShapeKey) const
{
	return ContextualMeshResolver && ContextualMeshResolver->IsEnvCellRuntimeShapeFailed(ShapeKey);
}
#endif

UMaterialInstanceDynamic* UAcAssetLibrary::ResolvePalMID(uint32 TexId, const AcPalette& Pal, uint32 ContentHash)
{
	return PaletteResolver != nullptr ? PaletteResolver->ResolvePalMID(TexId, Pal, ContentHash) : nullptr;
}

UMaterialInterface* UAcAssetLibrary::GetPaletteMaster() const
{
	return PaletteResolver != nullptr ? PaletteResolver->GetMaster() : nullptr;
}

UMaterialInterface* UAcAssetLibrary::GetPaletteDissolveMaster() const
{
	return PaletteResolver != nullptr ? PaletteResolver->GetDissolveMaster() : nullptr;
}

void UAcAssetLibrary::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	FlushReadyAsyncAuthoredSurfaceTiers();
	PollAsyncManifestLoads(Ctx.bInWorld);
	if (RestoredTextureCache) { RestoredTextureCache->Pump(Dt); }
	const uint64 CatalogEpoch = RenditionSubsystem
		? RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch : 1;
	// The setup-mesh half (participant poll, per-epoch failed-cache repair + Setup generation bump,
	// stale Setup-load eviction) is owned by the resolver, which tracks its own observed catalog epoch.
	// It shares this one per-tick stale-eviction budget with the contextual loop below (mirrored
	// entries evicted first), and the combined total is logged once here -- exactly as the
	// pre-extraction single-counter/single-log pair of loops behaved.
	uint64 ReleasedStaleLoads = 0;
	if (SetupMeshResolver) { SetupMeshResolver->Tick(CatalogEpoch, ReleasedStaleLoads); }
	// Contextual half (owned by the resolver): on the SAME catalog-epoch change it bumps the contextual
	// generation and drops the contextual failed-candidate set, then continues this SAME per-tick
	// stale-eviction budget. The combined total is logged once below -- exactly as the pre-extraction
	// single-counter/single-log pair of loops behaved.
	if (ContextualMeshResolver) { ContextualMeshResolver->Tick(CatalogEpoch, ReleasedStaleLoads); }
	if (PortalResolver && !bWorldPresentationHibernated) { PortalResolver->Prepare(GetPortalEffectsRendition()); }
	if (ParticleResolver) { ParticleResolver->Tick(); }
	PollRestoredTerrainArray();
	PollClassicTerrainArray();
	if (ReleasedStaleLoads > 0)
	{
		UE_LOG(LogAcAssets, Display,
			TEXT("Asset library: released %llu stale rendition load(s) after catalog epoch %llu"),
			ReleasedStaleLoads, CatalogEpoch);
	}
}

UStaticMesh* UAcAssetLibrary::ResolveLandblockMesh(uint32 LandblockWord, bool* bOutPending)
{
	if (bOutPending) { *bOutPending = false; }
	return ContextualMeshResolver
		? ContextualMeshResolver->ResolveLandblockMesh(LandblockWord, bOutPending) : nullptr;
}

// Slot map sidecar (envcell_shapes.json): shape key -> { material slot name -> representative surface
// index }. datpipe bakes each shape mesh with one representative surface per slot and names the slot
// "surface_0x{repId:X8}"; at spawn the runtime finds each mesh slot BY THAT NAME and retextures it to
// the shared MIC for cell.Surfaces[index]. Name-keyed because UE Interchange sorts imported material
// slots by name, not glTF primitive order -- a positional map mistextures every non-ascending shape.
void UAcAssetLibrary::LoadEnvCellShapeSlots()
{
	AcAssetLibraryPrivate::LoadEnvCellShapeSlotManifest(EnvCellShapeSlots, EnvCellWrappedTextureSlots);
}

bool UAcAssetLibrary::ShouldWrapEnvCellTexture(uint32 ShapeKey, int32 SurfaceIndex) const
{
	const TSet<int32>* Slots = EnvCellWrappedTextureSlots.Find(ShapeKey);
	return !Slots || Slots->Contains(SurfaceIndex);
}

void UAcAssetLibrary::MarkBuildingShellSetup(uint32 SetupId, TFunctionRef<bool(TArray<FAcShellRoom>&)> GatherRooms)
{
	if (!RuntimeContentCache || RuntimeContentCache->HasBuildingSource(SetupId))
	{
		return;
	}
	FAcMeshRepSolidShell Shell = AcRuntimeContentCachePrivate::BuildingSolidShell(SetupId);
	if (Shell.bCardsBothSides)
	{
		Shell.bRoomsUnknown = !GatherRooms(Shell.Rooms);
	}
	if (!Shell.Rooms.IsEmpty())
	{
		Shell.RoomArchive = GetRuntimeEnvCellArchive();
	}
	RuntimeContentCache->AddBuildingSource(SetupId, Shell);
}

// Async (ADR 0014 P2b): loads off the game thread; null while pending, sets *bOutPending. See ResolveAsync.
TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> UAcAssetLibrary::GetRuntimeEnvCellArchive() const
{
	return bEnvCellRuntimeReady && RuntimeEnvCellCache ? RuntimeEnvCellCache->GetArchive() : nullptr;
}

UStaticMesh* UAcAssetLibrary::ResolveEnvCellMesh(uint32 ShapeKey, bool* bOutPending)
{
	if (bOutPending) { *bOutPending = false; }
	return ContextualMeshResolver
		? ContextualMeshResolver->ResolveEnvCellMesh(ShapeKey, bOutPending) : nullptr;
}

// AC surface id -> a runtime material constructed from the accepted Local envcell corpus.
UMaterialInterface* UAcAssetLibrary::ResolveSurfaceMIC(uint32 SurfaceId, bool bPreferStandardDetail,
	bool bRequireOriginalViewTexture)
{
	// The domain memoizes the MID; a surface the corpus does not carry returns null and the caller keeps
	// the baked (canonical) slot material.
	if (bEnvCellRuntimeReady && RuntimeEnvCellCache != nullptr)
	{
		if (UMaterialInstanceDynamic* Runtime = RuntimeEnvCellCache->FindRuntimeSurfaceMaterial(
			SurfaceId, bPreferStandardDetail, bRequireOriginalViewTexture))
		{
			return Runtime;
		}
	}
	if (!bRequireOriginalViewTexture)
	{
		UE_LOG(LogAcAssets, Verbose, TEXT("envcells: no shared MIC for surface 0x%08X; baked slot material kept"),
			SurfaceId);
	}
	return nullptr;
}
