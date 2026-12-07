#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "AcAssetLibrary.h" // FAcLight, UAcAssetLibrary::FAcTransparentRamp
#include "AcParticles.h" // FAcEmitterSpec

class FJsonObject;
class UMaterialInterface;
class UTexture;
class UMaterialParameterCollection;

// Heterogeneous stateless asset-manifest parsers (setup lights, terrain splat,
// particles) extracted from UAcAssetLibrary. Pure data: each fills only its out-params and reads no
// library instance state, so they live as free helpers the library's thin Load* wrappers call once.
// Kept out of the god-class where the resolvers, the runtime material/MID caches, and the
// world-streamer subscribers stay.
namespace AcAssetLibraryPrivate
{
	struct FAcParticleManifestData
	{
		TMap<uint32, FAcParticleDrawPolicy> ParticleDrawPolicies;
		TMap<uint32, TArray<FAcEmitterSpec>> SetupParticleSpecs;
		TMap<uint32, TArray<FAcEmitterSpec>> ScriptParticleSpecs;
		TMap<uint32, TArray<UAcAssetLibrary::FAcTransparentRamp>> ScriptTransparentRamps;
		TMap<uint32, TArray<uint32>> ScriptStopEmitters;
		TMap<uint32, FVector2f> ScriptTextureVelocities;
		TMap<uint32, FString> ParticleMeshPaths;
		TSet<uint32> ParentLocalEmitterInfos;
		TSharedPtr<const FAcParticleProgramLibrary> Programs;
	};

	// Parse setup_lights.json (schema v2) into the per-setup authored light-source table. An invalid
	// descriptor resets the out-map (refusing partial lighting).
	void LoadSetupLightManifest(TMap<uint32, TArray<FAcLight>>& OutSetupLightDefs);

	// Parse the authored terrain_splat.json into the splat material, the active terrain array, the
	// applied-rendition byte, the world-origin MPC, and the finest authored ground layer's repeat in
	// world centimetres (zero when none is listed). The imported Classic "array" and "region"
	// payloads are not read; the caller installs the runtime-built Classic array, and the Restored
	// array is built from its Local loose artifact on demand (issue #1682).
	void LoadTerrainSplatManifest(TObjectPtr<UMaterialInterface>& OutSplatMaterial,
		TObjectPtr<UTexture>& OutClassicSplatArray,
		TObjectPtr<UTexture>& OutSplatArray,
		uint8& OutAppliedTerrainRendition,
		TObjectPtr<UMaterialParameterCollection>& OutWorldOriginMPC,
		float& OutTerrainRepeatCentimeters);

	// The smallest positive "tile_scale_m" anywhere in a terrain splat manifest: each authored
	// ground layer records its detail repeat there, however the manifest nests it. Zero when none.
	double FinestTileScaleMeters(const FJsonObject& Manifest);

	// Zero-copy cache lookup for setup/script/program particle manifests keyed by all three file stamps.
	TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe> FindCachedParticleManifestData(
		const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath);

	// Parse setup/script/program particle manifests in parallel on the thread pool and populate the
	// process cache. Deduplicates concurrent loads for the same three-file stamp.
	TSharedFuture<TSharedPtr<const FAcParticleManifestData, ESPMode::ThreadSafe>>
		StartAsyncParticleManifestLoad(
			const FString& SpecPath, const FString& ScriptPath, const FString& ProgramPath);

	// Drain any in-flight background particle-manifest load before module shutdown / process exit.
	void WaitForParticleManifestLoads();

	// Parse setup/script playback and draw policies, synthesizing typed authorization identities.
	// Particle geometry and surface bindings come only from runtime content, never imported assets.
	void LoadParticleManifests(TMap<uint32, FAcParticleDrawPolicy>& OutParticleDrawPolicies,
		TMap<uint32, TArray<FAcEmitterSpec>>& OutSetupParticleSpecs,
		TMap<uint32, TArray<FAcEmitterSpec>>& OutScriptParticleSpecs,
		TMap<uint32, TArray<UAcAssetLibrary::FAcTransparentRamp>>& OutScriptTransparentRamps,
		TMap<uint32, TArray<uint32>>& OutScriptStopEmitters,
		TMap<uint32, FVector2f>& OutScriptTextureVelocities,
		TMap<uint32, FString>& OutParticleMeshPaths,
		TSharedPtr<const FAcParticleProgramLibrary>& OutPrograms);
}
