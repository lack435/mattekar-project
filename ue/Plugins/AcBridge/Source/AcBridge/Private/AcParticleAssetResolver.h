#pragma once

#include "UObject/Object.h"
#include "Async/Future.h"
#include "AcAssetLibrary.h" // UAcAssetLibrary + FAcParticleVisual/FAcParticleDrawPolicy/FAcParticleProgramLibrary
#include "AcParticleAssetResolver.generated.h"

namespace AcAssetLibraryPrivate
{
	struct FAcParticleManifestData;
}

class UAcAssetLibrary;
class UAcRuntimeContentCacheDomain;
class UStaticMesh;

// Runtime particle asset resolver (extracted from the UAcAssetLibrary god-class). Owns the ADR 0033 P3
// particle GfxObj mesh corpus route: the dedicated runtime particle content cache, the per-(variant,
// gfx) resolved-mesh + composed-surface caches, the session mesh pins and sticky per-gfx failure set,
// and the authored draw-policy / mesh-path / program lookup maps loaded from the particle manifests.
// It resolves a particle's runtime StaticMesh (keyed by GfxId; there is no imported cooked fallback)
// and builds its shared per-surface materials from the runtime binding facts, honouring
// the ac.ParticleAdditive* console overrides. The library owns one instance; its public
// ResolveParticle* / GetParticle* / FindParticle* methods are thin delegators, so every external
// caller is untouched.
//
// The authored emitter spec maps (SetupParticleSpecs / ScriptParticleSpecs / ScriptTransparentRamps /
// ScriptStopEmitters) stay on the library -- the object mirror and character presentation read them
// directly -- but this resolver's LoadManifests fills them (through the friend Owner) in the same
// single manifest parse that fills its own lookup maps.
UCLASS()
class UAcParticleAssetResolver : public UObject
{
	GENERATED_BODY()

public:
	// Bind the owning library and the dedicated runtime particle content cache (called from
	// UAcAssetLibrary::Initialize, before LoadManifests / ConfigureRuntimeArchive). The rendition
	// context (RenditionSubsystem, the effective Effects rendition, the library's TimedLoad profiler)
	// stays owned by the library and is read live via Owner.
	void Initialize(UAcAssetLibrary& InOwner, UAcRuntimeContentCacheDomain* InRuntimeParticleCache);

	// Start loading the particle manifests (zero-copy cache hit or async thread-pool parse).
	void LoadManifests();

	// Poll or await an in-flight async particle-manifest load and run game-thread post-bind steps
	// (effect-mesh path registration + runtime particle mesh prewarm).
	bool PollManifestLoad(bool bWait) const;
	void EnsureManifestsLoaded() const;

	// Open the particle GfxObj mesh corpus on the dedicated cache and enqueue every authorized Gfx at
	// boot (or as soon as the async manifest load completes). The resolve branch is taken only after
	// this succeeds.
	void ConfigureRuntimeArchive();

	// Release the session mesh pins and drop the runtime particle state (called from Deinitialize,
	// BEFORE the owning library nulls its cache handles), reproducing the pre-extraction teardown.
	void Reset();
	// Status-only hibernation (#8437): release runtime particle pins and cached meshes/MIDs while
	// keeping manifests and the mounted runtime archive intact for refocus.
	void FlushForHibernation();

	// Authored particle lookups (the library's same-named methods delegate here; each awaits any
	// in-flight async manifest load before reading).
	const FAcParticleDrawPolicy& GetParticleDrawPolicy(uint32 GfxId) const;
	const FAcParticleDrawPolicy* FindParticleDrawPolicy(uint32 GfxId) const;
	const TSharedPtr<const FAcParticleProgramLibrary>& GetParticlePrograms() const;
	const FString* FindParticleMeshPath(uint32 GfxId) const;
	const TMap<uint32, FString>& GetParticleMeshPaths() const;
	bool IsParentLocalEmitter(uint32 EmitterInfoId) const;
	const TArray<FAcEmitterSpec>* FindSetupParticleSpecs(uint32 SetupId) const;
	const TArray<FAcEmitterSpec>* FindScriptParticleSpecs(uint32 ScriptId) const;
	const TArray<UAcAssetLibrary::FAcTransparentRamp>* FindScriptTransparentRamps(uint32 ScriptId) const;
	const TArray<uint32>* FindScriptStopEmitters(uint32 ScriptId) const;
	const TMap<uint32, FVector2f>& GetScriptTextureVelocities() const;

	// Runtime particle mesh + visual resolution (the library's same-named methods delegate here).
	const FAcParticleVisual* ResolveNativeParticleVisual(uint32 GfxId, bool& bOutPending,
		uint32 SelectedGfxId = 0, uint32 EmitterInfoId = 0);
	UStaticMesh* ResolveParticleMesh(uint32 GfxId, bool* bOutPending = nullptr, uint32 Variant = 0);
	const FAcParticleVisual* ResolveParticleVisual(uint32 GfxId, UStaticMesh* Mesh, uint32 Variant = 0,
		uint32 EmitterInfoId = 0);
	/** Rendition commit fence: subsequent particle spawns rebuild their MID from the committed source. */
	void InvalidateParticleRenditionCache() { ParticleVisualCache.Reset(); }
	/** Per frame (the library's tick): keep the additive MIDs' Boost on ac.ParticleAdditiveBoost
	 *  times the night glow gain (#2970), refreshing the cache only when it moves. */
	void Tick();

#if WITH_DEV_AUTOMATION_TESTS
	// Harness-only proof accessors (the library's Is*Particle* methods delegate here).
	bool IsRuntimeReady() const { return bParticleRuntimeReady; }
	bool IsRuntimeGfxFailed(uint32 GfxId) const { return FailedParticleRuntimeGfx.Contains(GfxId); }
	bool IsRuntimeProvenanceLocalSet() const { return bParticleRuntimeProvenanceLocalSet; }
	void ResolveRuntimeParticleForProof(uint32 GfxId, bool& bOutMeshRuntime, bool& bOutMidBuilt,
		bool& bOutTexRuntime, bool& bOutPending);
#endif

private:
	// The owning library, read live for the rendition context (RenditionSubsystem, GetEffectiveFamily
	// Rendition, the TimedLoad profiler) and the authored spec maps LoadManifests fills. A raw
	// back-pointer is safe: the library owns this resolver by UPROPERTY, so the two are collected
	// together and the library always outlives the resolver.
	UAcAssetLibrary* Owner = nullptr;

	/** ADR 0033 P3 effects/particles: the dedicated static-content cache, configured with the particle
	 *  GfxObj mesh corpus and keyed by GfxId. ResolveParticleMesh/ResolveParticleVisual drive this one
	 *  (not the setup-mesh RuntimeContentCache) for their runtime branch. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeParticleCache = nullptr;
	bool bParticleRuntimeReady = false;
	/** Milestone C: the particle corpus was resolved from an accepted Local set that admits it. */
	bool bParticleRuntimeProvenanceLocalSet = false;
	/** Particle GfxIds whose runtime mesh is pinned for the session (a bounded per-gfx set, resolved
	 *  on demand and retained -- unlike the per-frame-reconciled contextual EnvCell pins). */
	TSet<uint64> RuntimeParticlePins; // (alternate Gfx DID << 32) | root Gfx DID; zero alternate = root
	/** Particle GfxIds whose runtime construction failed (budget/construction/missing). Every
	 *  session fails closed: there is no imported fallback (sticky, per-epoch). */
	TSet<uint64> FailedParticleRuntimeGfx;

	/** Immutable parsed particle manifests (shared zero-copy with the process cache). */
	mutable TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe> ManifestData;
	mutable TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcParticleManifestData, ESPMode::ThreadSafe>> ManifestLoadFuture;
	mutable bool bEffectMeshPathsInstalled = false;
	mutable bool bPrewarmEnqueued = false;
	void FinishManifestBind() const;
	void EnqueuePrewarmParticleMeshes() const;
	/** Per-particle-mesh caches (null = "tried, missing"). */
	UPROPERTY(Transient)
	TMap<uint64, TObjectPtr<UStaticMesh>> ParticleMeshCache;
	UPROPERTY(Transient)
	TMap<uint64, FAcParticleVisual> ParticleVisualCache;
	/** The Boost the cached additive MIDs carry: ac.ParticleAdditiveBoost (retail sprites take no
	 *  night glow gain), kept current by Tick. */
	float AppliedAdditiveBoost = 1.0f;
};
