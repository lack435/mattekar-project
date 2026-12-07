#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "AcAssetLibrary.h" // FAcWeatherProfile, EAcTerrainClimate, FAcSurfaceWeatherProfile, FAcSurfaceSlotIdentity

// Surface/weather manifest parsers (extracted from UAcAssetLibrary). Pure data: each fills only its
// out-map parameters and reads no library runtime state, so they live as free helpers the library's
// thin Load* wrappers call once. Kept out of the god-class where the resolvers, the runtime
// material/MPC handles, and the world-streamer subscribers stay.
namespace AcAssetLibraryPrivate
{
	struct FAcSurfaceIdentityRegistry
	{
		TMap<FName, FAcSurfaceWeatherProfile> SurfaceWeatherProfiles;
		TMap<uint32, FAcSurfaceWeatherProfile> MaterialTypeWeatherProfiles;
		TMap<uint32, FAcSurfaceWeatherProfile> SurfaceDidWeatherProfiles;
		TMap<uint64, FAcSurfaceWeatherProfile> SlotWeatherProfiles;
		int32 RejectedIdentityRecords = 0;
	};

	// Parse weather_profiles.json into the day-group semantic weather profiles + the terrain-climate
	// table (both keyed as the runtime looks them up: day-group index, terrain-type byte). Resets both
	// out-maps first (a reload replaces, rather than merges into, the prior set).
	void LoadWeatherProfileManifest(TMap<int32, FAcWeatherProfile>& OutProfiles,
		TMap<uint8, EAcTerrainClimate>& OutClimates,
		TMap<uint8, EAcTerrainFootingV1>& OutFootings);

	// What a foot lands on, from the RegionDesc terrain-type name the manifest carries
	// ("BarrenRock", "forestfloor", "sand-yellow", ...). Unrecognized names are Unknown.
	EAcTerrainFootingV1 ClassifyTerrainFooting(const FString& TerrainName);

	// Zero-copy cache lookup for surface_response.json (schema 2) keyed by (Path, FileSize, MTime).
	TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>
		FindCachedSurfaceIdentityRegistry(const FString& RegistryPath);

	// Parse surface_response.json (schema 2) asynchronously on the thread pool and populate the
	// process cache. Deduplicates concurrent loads for the same file stamp.
	TSharedFuture<TSharedPtr<const FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>>
		StartAsyncSurfaceIdentityRegistryLoad(const FString& RegistryPath);

	// Drain any in-flight background surface-identity load before module shutdown / process exit.
	void WaitForSurfaceIdentityRegistryLoads();

	// Parse the surface-response identity registry (surface_response.json schema 2) into the layered
	// surface weather-profile identity maps: the registry definitions, the client-material-type and
	// surface-DID overlays, and the (gfx,surface) slot overrides. Slot identity itself comes from the
	// runtime mesh's canonical "surface_0x<SurfaceDid>" slot name at resolve time, so there is no
	// per-mesh-path sidecar (the imported setup_surface_slots.json table went with the imported
	// Classic world-art payload).
	void LoadSurfaceIdentityRegistry(
		TMap<FName, FAcSurfaceWeatherProfile>& OutSurfaceWeatherProfiles,
		TMap<uint32, FAcSurfaceWeatherProfile>& OutMaterialTypeWeatherProfiles,
		TMap<uint32, FAcSurfaceWeatherProfile>& OutSurfaceDidWeatherProfiles,
		TMap<uint64, FAcSurfaceWeatherProfile>& OutSlotWeatherProfiles);
}
