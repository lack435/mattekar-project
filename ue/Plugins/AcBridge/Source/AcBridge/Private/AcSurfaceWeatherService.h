#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcSurfaceWeatherService.generated.h"

class FAcBakedTerrainReader;
class UAcWorldStreamer;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class UStaticMeshComponent;
struct FAcSurfaceWeatherProfile;

/** The authored surface tier refresh in flight (UAcWorldStreamer::RefreshAuthoredSurfaceTierFamilies):
 *  the bases whose families just loaded and the wrappers built over them, which alone are rebuilt. */
struct FAcAuthoredTierRefreshScope
{
	const TSet<const UMaterialInterface*>& LoadedBases;
	const TSet<const UMaterialInterface*>& StaleWrappers;
	const TSet<const UMaterialInterface*>& StaleSharedWrappers;
	TSet<const UMaterialInterface*> ReplacedKeylessWrappers;
	bool bReplacedAny = false;
};

/**
 * The world streamer's surface-weather wrappers (#8671): the tier-selected weather MIDs it wraps over
 * streamed and mirrored mesh slots, their reusable cache, the reverse maps from each live wrapper to
 * its stable source and key, and the GC roots that keep both alive. Owned by UAcWorldStreamer (its
 * outer), whose public surface-weather methods delegate here; the streamer keeps the residency walks
 * and the landblock coverage each wrapper binds. Wrappers are created with the streamer as their
 * outer (UAcWorldStreamer::IsActorSurfaceWeatherMaterial relies on it). Game thread.
 */
UCLASS()
class UAcSurfaceWeatherService final : public UObject
{
	GENERATED_BODY()

public:
	/** The landblock's weather wrapper over Source (reused from the cache when one matches), or null when
	 *  Source is a fade with no known original or the tier has no buildable parent. */
	UMaterialInstanceDynamic* ResolveSurfaceWeatherMID(UMaterialInterface* Source, uint32 Word,
		float ResponseStrength, uint8 SnowBindingClass,
		const FAcSurfaceWeatherProfile& Profile, uint32 InstanceKey,
		float BiomeMotionStrength, float BiomeMotionArchetype);
	/** Wrap an authored replacement's slot in a cache-owned, tier-selected weather MID that keeps the
	 *  authored material's own weather targets. The native wrapper it replaces supplies the landblock
	 *  coverage and scales the authored response strength; without one the slot stays as authored
	 *  (dry). Tier refresh and the coverage debug override then reach it like any wrapper. */
	UMaterialInstanceDynamic* BindAuthoredSurfaceWeather(UMeshComponent& Visual, int32 Slot,
		UMaterialInterface* NativeWrapper, FName Identity, bool bExposedSurface = false);
	/** UAcWorldStreamer::BindAuthoredExteriorWeather. */
	void BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
		UMaterialInterface* NativeWrapper, FName Identity);
	/** UAcWorldStreamer::BindPresentationSurfaceWeather. */
	UMaterialInstanceDynamic* BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
		UMaterialInterface* Original);
	/** UAcWorldStreamer::BindOwnedExteriorWeather. */
	bool BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper);
	/** Cache MID as Key's shared wrapper standing for Source, and root both. */
	void RegisterSurfaceWeatherWrapper(const FAcWeatherMaterialKey& Key, UMaterialInstanceDynamic& MID,
		UMaterialInterface& Source);
	/** Record a per-placement snow MID made over Current (a wrapper or a bare finish): it stands for
	 *  Current's source and keeps Current's key, outside the shared cache (issue #2701). */
	void RegisterStaticSnowWrapper(UMaterialInstanceDynamic& MID, UMaterialInterface& Current);

	/** The key a live wrapper was built under, or null when Wrapper is not one of ours. */
	const FAcWeatherMaterialKey* FindSurfaceWeatherKey(const UMaterialInterface* Wrapper) const;
	bool GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const;
	UMaterialInterface* GetSurfaceWeatherSource(const UMaterialInterface* Material) const;
	bool IsCurrentSurfaceWeather(const UMaterialInterface* Material) const;
	UMaterialInstanceDynamic* RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper, const FAcWeatherMaterialKey& Key);

	/** Rebase every weather wrapper on Mesh to the active shader generation (UAcWorldStreamer's method of
	 *  the same name); during an authored tier refresh, only the stale ones. */
	void RefreshSurfaceWeatherMaterialsForTier(UMeshComponent* Mesh);
	bool IsRefreshingAuthoredTierFamilies() const { return ActiveTierRefresh != nullptr; }
	/** Drop the cached wrappers built over LoadedBases and name every live wrapper that is (OutStaleShared:
	 *  the cached ones among them). */
	void CollectStaleAuthoredWrappers(const TSet<const UMaterialInterface*>& LoadedBases,
		TSet<const UMaterialInterface*>& OutStaleWrappers, TSet<const UMaterialInterface*>& OutStaleSharedWrappers);
	/** The refresh RefreshSurfaceWeatherMaterialsForTier is part of; null outside one. */
	void SetActiveTierRefresh(FAcAuthoredTierRefreshScope* Scope) { ActiveTierRefresh = Scope; }
	/** Forget the reverse maps of the stale wrappers Scope replaced. */
	void ForgetStaleAuthoredWrappers(const FAcAuthoredTierRefreshScope& Scope);
	/** Drop every cached wrapper and reverse-map entry not built for KeepGeneration. Kept names live
	 *  wrappers the cache does not hold (per-placement snow) whose entries stay. */
	void PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration, TSet<UMaterialInstanceDynamic*> Kept);

	/** Re-apply the coverage height switch (ac.surface.DebugOpenObjects) to every live wrapper. */
	void RefreshSurfaceWeatherDebugOverrides(const FAcBakedTerrainReader& Terrain);
	/** Release weather wrappers owned by one mirrored object when it despawns. */
	void ReleaseSurfaceWeatherInstance(uint32 InstanceKey);
	/** Remember the resident landblock window; false when it is the one already kept. */
	bool SetKeepWindow(const TSet<uint32>& KeepWords);
	/** Evict cached wrappers outside KeepWords and rebuild the roots. */
	void PruneToWindow(const TSet<uint32>& KeepWords);
	void RebuildSurfaceWeatherSourceRoots();
	/** The deferred rebuild ReleaseSurfaceWeatherInstance asks for, before the next garbage collection: the roots
	 *  matter to nothing else, and rebuilding them after every despawn cost 0.2 ms a frame in a fight. */
	void RebuildSurfaceWeatherSourceRootsIfDirty();
	/** Rebuild SourceRoots before garbage collection if a release asked for it, and after it drops retired
	 *  wrappers (#10012). */
	void RegisterGarbageCollect();
	void UnregisterGarbageCollect();
	virtual void BeginDestroy() override;
	/** Domain teardown: forget every wrapper. */
	void Reset();
	/** Bridge loss: drop the session's cache, window and roots. The key map stays, as it always has;
	 *  its dead wrappers fall out at the next root rebuild. */
	void ResetSession();

private:
	friend class FAcWorldStreamerWeatherPruningTest;
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcAuthoredSurfaceTierAsyncTest;

	UAcWorldStreamer& GetStreamer() const;
	/** Record the key Wrapper was built under, and list it under its object for ReleaseSurfaceWeatherInstance. */
	void SetWrapperKey(UMaterialInstanceDynamic& Wrapper, const FAcWeatherMaterialKey& Key);
	/** OldKey's wrapper (Current, standing for Source) at the current tier; a shared one comes from the
	 *  cache. Null when the tier has no buildable parent. */
	UMaterialInstanceDynamic* RebuildSurfaceWeatherWrapper(UMaterialInterface& Current, UMaterialInterface& Source,
		const FAcWeatherMaterialKey& OldKey, bool bShared);
	/** Rebase one AcSurfaceTier::OwnedMaterialsTag slot's own MID onto the current tier MIC. */
	void RebaseOwnedSurfaceTier(UMeshComponent& Mesh, int32 Slot);

	TMap<FAcWeatherMaterialKey, UMaterialInstanceDynamic*> MIDCache;
	TMap<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>> SourceByWrapper;
	TMap<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey> KeyByWrapper;
	/** The wrappers made for one mirrored object (InstanceKey), so its despawn does not read every wrapper there is.
	 *  Only a list to look through: KeyByWrapper says which of them still stand. */
	TMap<uint32, TArray<TWeakObjectPtr<UMaterialInterface>>> WrappersByInstance;
	TSet<uint32> KeepWords;
	UPROPERTY(Transient)
	TSet<TObjectPtr<UMaterialInstanceDynamic>> MIDRoots;
	/** Preserve dynamic palette/override sources while a live weather wrapper refers back to them.
	 *  Without this root, GC can collect the source after Mesh->SetMaterial replaces it, preventing
	 *  a later landblock crossing from unwrapping stale coverage parameters correctly. */
	UPROPERTY(Transient)
	TSet<TObjectPtr<UMaterialInterface>> SourceRoots;
	bool bSourceRootsDirty = false;
	FAcAuthoredTierRefreshScope* ActiveTierRefresh = nullptr;
	FDelegateHandle PreGarbageCollectHandle;
	FDelegateHandle PostGarbageCollectHandle;
};
