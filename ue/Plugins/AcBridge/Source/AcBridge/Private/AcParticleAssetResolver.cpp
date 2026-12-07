#include "AcParticleAssetResolver.h"

#include "AcAssetLibrary.h"
#include "AcLightingController.h"
#include "AcAssetManifestLoaders.h"  // AcAssetLibraryPrivate::LoadParticleManifests
#include "AcRuntimeContentCacheDomain.h" // UAcRuntimeContentCacheDomain, EAcRuntimeContentRequestFailure, FAcRuntimeMaterialBindingData
#include "AcParticles.h"             // FAcParticleVisual, FAcParticleDrawPolicy, FAcParticleDegradeLevel
#include "AcParticleMaterials.h"     // AcParticleMaterials::Create/ApplyAdditiveBoost, FAcParticleSurfaceMaterials
#include "MattekarContentBootstrap.h" // FMattekarContentBootstrap::GetSnapshot
#include "MattekarRenditionSubsystem.h" // UMattekarRenditionSubsystem, EMattekarRenditionFamily/ChoiceV1
#include "MattekarRenditionCatalog.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Util/AcManifest.h" // AcUtil::AcLooseArtifactPath

#include "AcBridgeLog.h"

// Emissive transfer for ADDITIVE particle masters (M_RuntimeParticleAdditive, built by
// ue/Tools/build_runtime_content_base.py). The client adds these sprites into its gamma-encoded
// framebuffer with a hard clamp, so the master performs that add against the opaque scene behind
// each quad (SceneColor) rather than lifting the texel through a fixed power curve, which greyed
// and brightened dim glows. This scales it live; a sink updates every existing additive MID on
// change.
static TAutoConsoleVariable<float> CVarParticleAdditiveBoost(TEXT("ac.ParticleAdditiveBoost"), 1.0f,
	TEXT("Emissive multiplier for additive (SurfaceType Additive) particle materials. 1 = no overdrive."));

void UAcParticleAssetResolver::Initialize(UAcAssetLibrary& InOwner,
	UAcRuntimeContentCacheDomain* InRuntimeParticleCache)
{
	Owner = &InOwner;
	RuntimeParticleCache = InRuntimeParticleCache;
	bParticleRuntimeReady = false;
	bParticleRuntimeProvenanceLocalSet = false;
	bEffectMeshPathsInstalled = false;
	bPrewarmEnqueued = false;
	ManifestData.Reset();
	ManifestLoadFuture = {};
	RuntimeParticlePins.Reset();
	FailedParticleRuntimeGfx.Reset();
	ParticleMeshCache.Reset();
	ParticleVisualCache.Reset();
}

void UAcParticleAssetResolver::LoadManifests()
{
	const FString SpecPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("setup_particles.json"));
	const FString ScriptPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("script_particles.json"));
	const FString ProgramPath = AcUtil::AcClassicRuntimeManifestPath(TEXT("particle_programs_v1.json"));
	ManifestData.Reset();
	ManifestLoadFuture = {};
	bEffectMeshPathsInstalled = false;
	bPrewarmEnqueued = false;
	if (TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> Cached =
		AcAssetLibraryPrivate::FindCachedParticleManifestData(SpecPath, ScriptPath, ProgramPath))
	{
		ManifestData = MoveTemp(Cached);
		FinishManifestBind();
		return;
	}
	ManifestLoadFuture = AcAssetLibraryPrivate::StartAsyncParticleManifestLoad(
		SpecPath, ScriptPath, ProgramPath);
}

void UAcParticleAssetResolver::FinishManifestBind() const
{
	if (!ManifestData.IsValid())
	{
		return;
	}
	if (!bEffectMeshPathsInstalled && Owner && Owner->RenditionSubsystem != nullptr && IsInGameThread())
	{
		bEffectMeshPathsInstalled = true;
		if (!ManifestData->ParticleMeshPaths.IsEmpty())
		{
			FString EffectMeshError;
			if (!Owner->RenditionSubsystem->InstallClassicEffectMeshPaths(
				ManifestData->ParticleMeshPaths, EffectMeshError))
			{
				UE_LOG(LogAcAssets, Error,
					TEXT("Classic effect mesh adapter rejected: %s"), *EffectMeshError);
			}
		}
	}
	EnqueuePrewarmParticleMeshes();
}

void UAcParticleAssetResolver::EnqueuePrewarmParticleMeshes() const
{
	if (bPrewarmEnqueued || !bParticleRuntimeReady || !RuntimeParticleCache || !ManifestData.IsValid() || !IsInGameThread())
	{
		return;
	}
	bPrewarmEnqueued = true;
	// Particle events are edge-triggered: unlike a resident world mesh, a first cast cannot
	// wait for an async miss and replay later. The complete DAT particle corpus is small
	// (~9 MB packed), so enqueue every authorized Gfx once the manifests are ready; individual
	// uses still acquire and pin through ResolveParticleMesh, preserving the ordinary contract.
	for (const TPair<uint32, FString>& Particle : ManifestData->ParticleMeshPaths)
	{
		RuntimeParticleCache->RequestBoundStaticMesh(Particle.Key);
	}
}

bool UAcParticleAssetResolver::PollManifestLoad(bool bWait) const
{
	if (!ManifestLoadFuture.IsValid())
	{
		if (ManifestData.IsValid())
		{
			FinishManifestBind();
		}
		return true;
	}
	if (!bWait && !ManifestLoadFuture.IsReady())
	{
		return false;
	}
	ManifestData = ManifestLoadFuture.Get();
	ManifestLoadFuture = {};
	FinishManifestBind();
	return true;
}

void UAcParticleAssetResolver::EnsureManifestsLoaded() const
{
	if (ManifestLoadFuture.IsValid())
	{
		PollManifestLoad(/*bWait=*/ true);
	}
	else if (ManifestData.IsValid() && (!bEffectMeshPathsInstalled || (!bPrewarmEnqueued && bParticleRuntimeReady)))
	{
		FinishManifestBind();
	}
}

void UAcParticleAssetResolver::ConfigureRuntimeArchive()
{
	// ADR 0033 P3 effects/particles: open the particle GfxObj mesh corpus on the dedicated particle
	// cache. Shares the -AcRuntimeContentBudgetBytes override with the other static caches; the
	// particle resolvers take their runtime branch only after this succeeds. Like envcells this is a
	// direct route (keyed by GfxId), not a representation-policy route.
	if (!RuntimeParticleCache)
	{
		return;
	}
	FString ParticleArchivePath;
	FString ParticleOverride;
	// An explicit override is trusted as-mounted and never claims installed-set provenance.
	bool bParticleOverride = false;
	if (FParse::Value(FCommandLine::Get(),
			TEXT("AcRuntimeParticleArchive="), ParticleOverride) && !ParticleOverride.IsEmpty())
	{
		ParticleArchivePath = ParticleOverride;
		bParticleOverride = true;
	}
	else
	{
		ParticleArchivePath = AcUtil::AcLooseArtifactPath(
			TEXT("runtime-particle-meshes.accontent"));
	}
	if (ParticleArchivePath.IsEmpty())
	{
		return;
	}
	FString ParticleError;
	uint64 ParticleBudgetBytes = RuntimeParticleCache->GetStats().BudgetBytes;
	FString ParticleBudgetText;
	if (FParse::Value(FCommandLine::Get(),
			TEXT("AcRuntimeContentBudgetBytes="), ParticleBudgetText))
	{
		ParticleBudgetBytes = FCString::Strtoui64(*ParticleBudgetText, nullptr, 10);
	}
	bParticleRuntimeReady = RuntimeParticleCache->ConfigureArchive(
		ParticleArchivePath, ParticleBudgetBytes, ParticleError);
	if (!bParticleRuntimeReady)
	{
		UE_LOG(LogAcAssets, Warning,
			TEXT("ADR0033 particle runtime archive rejected: %s"), *ParticleError);
	}
	if (bParticleRuntimeReady && !bParticleOverride)
	{
		const FMattekarLocalBootstrapSnapshot& Snapshot =
			FMattekarContentBootstrap::GetSnapshot();
		bParticleRuntimeProvenanceLocalSet = Snapshot.HasAcceptedLocal() &&
			Snapshot.FindLooseArtifact(
				TEXT("AcAssets/runtime-particle-meshes.accontent")) != nullptr;
	}
	if (bParticleRuntimeReady)
	{
		EnqueuePrewarmParticleMeshes();
	}
}

void UAcParticleAssetResolver::Reset()
{
	// Release every pinned runtime particle mesh back to the cache before dropping the session state,
	// exactly as the owning library's Deinitialize did (and before the library nulls the cache).
	for (uint64 Key : RuntimeParticlePins)
	{
		if (RuntimeParticleCache) { RuntimeParticleCache->ReleaseBoundStaticMesh(uint32(Key), uint32(Key >> 32)); }
	}
	RuntimeParticlePins.Reset();
	FailedParticleRuntimeGfx.Reset();
	RuntimeParticleCache = nullptr;
	bParticleRuntimeReady = false;
	bParticleRuntimeProvenanceLocalSet = false;
	bEffectMeshPathsInstalled = false;
	bPrewarmEnqueued = false;
	ManifestLoadFuture = {};
	ManifestData.Reset();
}

const FAcParticleDrawPolicy& UAcParticleAssetResolver::GetParticleDrawPolicy(uint32 GfxId) const
{
	EnsureManifestsLoaded();
	if (ManifestData.IsValid())
	{
		if (const FAcParticleDrawPolicy* Policy = ManifestData->ParticleDrawPolicies.Find(GfxId))
		{
			return *Policy;
		}
	}
	static const FAcParticleDrawPolicy FixedPolicy;
	return FixedPolicy;
}

const FAcParticleDrawPolicy* UAcParticleAssetResolver::FindParticleDrawPolicy(uint32 GfxId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->ParticleDrawPolicies.Find(GfxId) : nullptr;
}

const TSharedPtr<const FAcParticleProgramLibrary>& UAcParticleAssetResolver::GetParticlePrograms() const
{
	EnsureManifestsLoaded();
	if (ManifestData.IsValid())
	{
		return ManifestData->Programs;
	}
	static const TSharedPtr<const FAcParticleProgramLibrary> Empty;
	return Empty;
}

const FString* UAcParticleAssetResolver::FindParticleMeshPath(uint32 GfxId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->ParticleMeshPaths.Find(GfxId) : nullptr;
}

const TMap<uint32, FString>& UAcParticleAssetResolver::GetParticleMeshPaths() const
{
	EnsureManifestsLoaded();
	if (ManifestData.IsValid())
	{
		return ManifestData->ParticleMeshPaths;
	}
	static const TMap<uint32, FString> Empty;
	return Empty;
}

bool UAcParticleAssetResolver::IsParentLocalEmitter(uint32 EmitterInfoId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() && ManifestData->ParentLocalEmitterInfos.Contains(EmitterInfoId);
}

const TArray<FAcEmitterSpec>* UAcParticleAssetResolver::FindSetupParticleSpecs(uint32 SetupId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->SetupParticleSpecs.Find(SetupId) : nullptr;
}

const TArray<FAcEmitterSpec>* UAcParticleAssetResolver::FindScriptParticleSpecs(uint32 ScriptId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->ScriptParticleSpecs.Find(ScriptId) : nullptr;
}

const TArray<UAcAssetLibrary::FAcTransparentRamp>* UAcParticleAssetResolver::FindScriptTransparentRamps(uint32 ScriptId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->ScriptTransparentRamps.Find(ScriptId) : nullptr;
}

const TArray<uint32>* UAcParticleAssetResolver::FindScriptStopEmitters(uint32 ScriptId) const
{
	EnsureManifestsLoaded();
	return ManifestData.IsValid() ? ManifestData->ScriptStopEmitters.Find(ScriptId) : nullptr;
}

const TMap<uint32, FVector2f>& UAcParticleAssetResolver::GetScriptTextureVelocities() const
{
	EnsureManifestsLoaded();
	if (ManifestData.IsValid())
	{
		return ManifestData->ScriptTextureVelocities;
	}
	static const TMap<uint32, FVector2f> Empty;
	return Empty;
}

const FAcParticleVisual* UAcParticleAssetResolver::ResolveNativeParticleVisual(uint32 GfxId,
	bool& bOutPending, uint32 SelectedGfxId)
{
	EnsureManifestsLoaded();
	bOutPending = false;
	if (!ManifestData.IsValid())
	{
		return nullptr;
	}
	const FString* Path = ManifestData->ParticleMeshPaths.Find(GfxId);
	const FAcParticleDrawPolicy* Policy = ManifestData->ParticleDrawPolicies.Find(GfxId);
	if (!Path || !Policy) { return nullptr; }
	const uint32 Variant = SelectedGfxId == GfxId ? 0 : SelectedGfxId;
	if (Variant && !Policy->DegradeLevels.ContainsByPredicate(
		[Variant](const FAcParticleDegradeLevel& Level) { return Level.GfxId == Variant; })) { return nullptr; }
	// An early request must not cache a permanent miss while the runtime corpus binds.
	if (!bParticleRuntimeReady) { bOutPending = true; return nullptr; }
	UStaticMesh* Mesh = ResolveParticleMesh(GfxId, &bOutPending, Variant);
	return Mesh ? ResolveParticleVisual(GfxId, Mesh, Variant) : nullptr;
}

UStaticMesh* UAcParticleAssetResolver::ResolveParticleMesh(
	uint32 GfxId, bool* bOutPending, uint32 Variant)
{
	EnsureManifestsLoaded();
	const uint64 Key = (uint64(Variant) << 32) | GfxId;
	if (bOutPending != nullptr) { *bOutPending = false; }
	if (const TObjectPtr<UStaticMesh>* Cached = ParticleMeshCache.Find(Key))
	{
		return *Cached;
	}
	// ADR 0033 P3: the runtime particle cache (geometry from the ACSM corpus keyed by GfxId, like the
	// envcell direct route) is the only source; there is no imported cooked particle mesh to fall
	// back to. A resolved runtime mesh is pinned for the session and cached; a pending worker build
	// returns null WITHOUT caching so the next spawn retries; a typed budget/construction failure is
	// sticky and terminal (cached null below).
	if (bParticleRuntimeReady && RuntimeParticleCache != nullptr &&
		!FailedParticleRuntimeGfx.Contains(Key))
	{
		if (UStaticMesh* Runtime = RuntimeParticleCache->FindBoundStaticMesh(GfxId, Variant))
		{
			if (!RuntimeParticlePins.Contains(Key))
			{
				UStaticMesh* Acquired = RuntimeParticleCache->AcquireBoundStaticMesh(GfxId, Variant);
				if (Acquired == Runtime)
				{
					RuntimeParticlePins.Add(Key);
				}
				else
				{
					if (Acquired != nullptr) { RuntimeParticleCache->ReleaseBoundStaticMesh(GfxId, Variant); }
					FailedParticleRuntimeGfx.Add(Key);
					Runtime = nullptr;  // pin race: terminal, cached null below
				}
			}
			if (Runtime != nullptr)
			{
				ParticleMeshCache.Add(Key, Runtime);
				return Runtime;
			}
		}
		else
		{
			EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
			FString RuntimeError;
			if (RuntimeParticleCache->GetRequestFailure(GfxId, Variant, Failure, RuntimeError))
			{
				FailedParticleRuntimeGfx.Add(Key);
				UE_LOG(LogAcAssets, Warning,
					TEXT("ADR0033 particle gfx 0x%08X variant 0x%08X runtime resolve failed terminally: %s"),
					GfxId, Variant, *RuntimeError);
			}
			else if (RuntimeParticleCache->RequestBoundStaticMesh(GfxId, Variant))
			{
				if (bOutPending != nullptr) { *bOutPending = true; }
				return nullptr;  // worker build in flight; retried on the next spawn (not cached)
			}
			else
			{
				// A full worker queue is a transient refusal, not a typed content failure. Keep
				// the Gfx retryable; setup effects will ask again after the queue drains.
				if (RuntimeParticleCache->GetRequestFailure(GfxId, Variant, Failure, RuntimeError))
				{
					FailedParticleRuntimeGfx.Add(Key);
					UE_LOG(LogAcAssets, Warning,
						TEXT("ADR0033 particle gfx 0x%08X variant 0x%08X runtime resolve failed terminally: %s"),
						GfxId, Variant, *RuntimeError);
				}
				else
				{
					if (bOutPending != nullptr) { *bOutPending = true; }
					return nullptr;
				}
			}
		}
		// Fell through on a typed failure or pin race.
	}
	// Terminal miss (runtime unavailable, typed failure, or pin race): cache the null so a miss does
	// not retry per spawn.
	ParticleMeshCache.Add(Key, nullptr);
	return nullptr;
}

// Shared surface materials per Gfx, never per birth; opacity belongs to each primitive.
const FAcParticleVisual* UAcParticleAssetResolver::ResolveParticleVisual(uint32 GfxId, UStaticMesh* Mesh,
	uint32 Variant)
{
	const uint64 Key = (uint64(Variant) << 32) | GfxId;
	// Classic particles are runtime-only. Imported meshes carry blank legacy masters, not
	// usable surface bindings; never pretend those slots can render or consume primitive alpha.
	if (!Mesh || !bParticleRuntimeReady || !RuntimeParticleCache || !RuntimeParticlePins.Contains(Key))
	{
		return nullptr;
	}
	if (const FAcParticleVisual* Cached = ParticleVisualCache.Find(Key); Cached && Cached->Mesh == Mesh)
	{
		return Cached;
	}
	FAcParticleVisual Visual;
	Visual.Mesh = Mesh;
	const EMattekarRenditionChoiceV1 Requested =
		static_cast<EMattekarRenditionChoiceV1>(
			Owner->GetRequestedEffectsRendition());
	// These single-surface graphics belong exclusively to the amber spring's low and rising emitters.
	// Keep the source geometry, motion, facing, lifetime and per-primitive opacity on both draw paths.
	if (Requested == EMattekarRenditionChoiceV1::Remastered && Mesh->GetStaticMaterials().Num() == 1 &&
		(GfxId == 0x01001626 || GfxId == 0x01001686))
	{
		const TCHAR* Path = GfxId == 0x01001626 ?
			TEXT("/Game/Mattekar/RuntimeContent/Effects/Geysers/M_AmberGeyserMist.M_AmberGeyserMist") :
			TEXT("/Game/Mattekar/RuntimeContent/Effects/Geysers/M_AmberGeyserPlume.M_AmberGeyserPlume");
		if (UMaterialInterface* Material = Owner->TimedLoad<UMaterialInterface>(Path))
		{
			FAcParticleSurfaceMaterials& Surface = Visual.Surfaces.AddDefaulted_GetRef();
			Surface.FullOpacity = Material;
			Surface.Fading = Material;
			return &ParticleVisualCache.Add(Key, MoveTemp(Visual));
		}
	}
	FMattekarRenditionAssetResolution Resolution;
	const bool bCatalogResolved = Owner->RenditionSubsystem &&
		Owner->RenditionSubsystem->ResolveAcPortalParticleTexture(GfxId, Requested, Resolution) &&
		Resolution.ExpectedClass == TEXT("/Script/Engine.Texture2D");
	const bool bUseRestored = bCatalogResolved &&
		Resolution.EffectiveRendition >= EMattekarRenditionChoiceV1::Restored;
	for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
	{
		FAcParticleSurfaceMaterials Materials;
		FAcRuntimeMaterialBindingData Binding;
		UTexture2D* Texture = nullptr;
		if (!RuntimeParticleCache->FindBoundStaticMeshSurface(GfxId, Slot, Binding, Texture, Variant))
		{
			UE_LOG(LogAcAssets, Warning, TEXT("particle 0x%08X is missing runtime surface slot %d"),
				GfxId, Slot);
			return nullptr;
		}
		// Existing Restored portal catalog entries target single-surface art. A Gfx-level
		// replacement must never be broadcast over unrelated secondary surface textures.
		if (bUseRestored && Texture && Mesh->GetStaticMaterials().Num() == 1)
		{
			const bool bRuntimeRestored = UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, GfxId, 0);
			UTexture2D* Restored = bRuntimeRestored ? Owner->ResolveRestoredTexture(GfxId, 0)
				: Owner->TimedLoad<UTexture2D>(*Resolution.ObjectPath);
			if (bRuntimeRestored && !Restored && Owner->IsRestoredTexturePending(GfxId, 0))
			{
				// Do not memoize a Classic visual while its selected Restored texture loads.
				return nullptr;
			}
			if (Restored)
			{
				Texture = Restored;
			}
		}
		FString Error;
		if (!AcParticleMaterials::Create(Binding, Texture, Materials, Error))
		{
			UE_LOG(LogAcAssets, Warning, TEXT("particle 0x%08X surface 0x%08X: %s"),
				GfxId, Binding.SurfaceId, *Error);
			return nullptr;
		}
		for (UMaterialInterface* Material : { Materials.FullOpacity.Get(), Materials.Fading.Get() })
		{
			AcParticleMaterials::ApplyAdditiveBoost(Material, AppliedAdditiveBoost);
		}
		Visual.Surfaces.Add(Materials);
	}
	return &ParticleVisualCache.Add(Key, MoveTemp(Visual));
}

void UAcParticleAssetResolver::Tick()
{
	// The night glow gain moves with the day/night blend, so the cached additive MIDs follow it
	// here rather than from a cvar sink. A step under 1% is not visible; skipping it keeps the
	// dusk ramp to a few hundred refreshes instead of one per frame.
	const float Boost = FMath::Max(0.0f, CVarParticleAdditiveBoost.GetValueOnGameThread())
		* UAcLightingController::GetGlowGain();
	if (FMath::IsNearlyEqual(Boost, AppliedAdditiveBoost, 0.01f * FMath::Max(Boost, AppliedAdditiveBoost)))
	{
		return;
	}
	AppliedAdditiveBoost = Boost;
	// Refresh both the full-opacity and fading MIDs.
	for (const TPair<uint64, FAcParticleVisual>& Entry : ParticleVisualCache)
	{
		for (const FAcParticleSurfaceMaterials& Surface : Entry.Value.Surfaces)
		{
			for (UMaterialInterface* Face : { Surface.FullOpacity.Get(), Surface.Fading.Get() })
			{
				AcParticleMaterials::ApplyAdditiveBoost(Face, Boost);
			}
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcParticleAssetResolver::ResolveRuntimeParticleForProof(
	uint32 GfxId, bool& bOutMeshRuntime, bool& bOutMidBuilt,
	bool& bOutTexRuntime, bool& bOutPending)
{
	bOutMeshRuntime = false;
	bOutMidBuilt = false;
	bOutTexRuntime = false;
	bOutPending = false;
	// Start each drive from a clean per-gfx state so the worker build is re-attempted every tick
	// until it lands (or fails), exactly as a fresh spawn would.
	ParticleMeshCache.Remove(GfxId);
	ParticleVisualCache.Remove(GfxId);
	FailedParticleRuntimeGfx.Remove(GfxId);
	if (RuntimeParticlePins.Contains(GfxId))
	{
		if (RuntimeParticleCache != nullptr) { RuntimeParticleCache->ReleaseBoundStaticMesh(GfxId); }
		RuntimeParticlePins.Remove(GfxId);
	}
	UStaticMesh* Mesh = ResolveParticleMesh(GfxId);
	// A pending runtime build returns null WITHOUT caching; a terminal result (runtime mesh, or a
	// terminal null) is cached. So an uncached null is a build still in flight.
	bOutPending = Mesh == nullptr && !ParticleMeshCache.Contains(GfxId);
	bOutMeshRuntime = RuntimeParticlePins.Contains(GfxId);
	const FAcParticleVisual* Visual = ResolveParticleVisual(GfxId, Mesh);
	bOutMidBuilt = Visual && !Visual->Surfaces.IsEmpty() &&
		Cast<UMaterialInstanceDynamic>(Visual->Surfaces[0].FullOpacity) != nullptr;
	bOutTexRuntime = bOutMeshRuntime && RuntimeParticleCache != nullptr &&
		RuntimeParticleCache->FindBoundStaticMeshPrimaryTexture(GfxId) != nullptr;
}
#endif
