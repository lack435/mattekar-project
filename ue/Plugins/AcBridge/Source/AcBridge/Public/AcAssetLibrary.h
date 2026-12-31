#pragma once

#include "HAL/PlatformTime.h"        // FPlatformTime::Seconds -- cold-stream load profiler (ac.stream.Profile)
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"  // LoadObject -- wrapped by TimedLoad for the profiler
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "AcAssetLibraryFailedMeshCache.h" // FAcFailedSetupMeshCache -- setup-mesh negative cache
#include "AcDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Templates/Function.h"
#include "Async/Future.h"
#include "Async/TaskGraphFwd.h"
#include "AcParticles.h"
#include "AcParticlePrograms.h"
#include "AcAssetLibrary.generated.h"

namespace AcAssetLibraryPrivate
{
	struct FAcSurfaceIdentityRegistry;
}

struct FStreamableHandle;
class UStaticMesh;
class USkeletalMesh;
class UAnimSequence;
class UTexture;
class UTexture2D;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMattekarRenditionSubsystem;
class UAcRuntimeContentCacheDomain;
class FAcRuntimeContentArchive;
class UAcIconResolver;
class UAcPaletteResolver;
class UAcPortalAssetResolver;
class UAcSetupMeshResolver;
class UAcContextualMeshResolver;
class UAcParticleAssetResolver;
class IMattekarRenditionParticipant;
class FAcStaticMeshRenditionParticipant;
class FAcContextualMeshRenditionParticipant;
class FAcStaticMeshRenditionOwnerPolicyTest;
class FAcStaticMeshRenditionParticipantStateTest;
class FAcRestoredTerrainArraySelectionTest;
struct FMattekarRenditionAssetResolution;
struct FAcClassicTerrainArrayLoad;
struct FAcRestoredTerrainArrayLoad;
enum class EMattekarRepresentationFallbackReason : uint8;
enum class EMattekarRenditionFamily : uint8;

/** Where a Setup mesh plan came from. None is the "no plan built" default a caller starts from and
 *  the terminal value the retry policy never retries; every successful plan is one of the two real
 *  sources. (The imported Classic setup_meshes.json placement/canonical sources are gone: DAT-derived
 *  Classic world art is runtime-only for every session kind.) */
enum class EAcSetupMeshPlanSource : uint8
{
	None,
	CatalogCandidate,
	RuntimeArchive,
};

struct FAcRenditionStaticMeshPendingLoad
{
	FString CandidateIdentity;
	TSharedPtr<FStreamableHandle> Handle;
	FSoftObjectPath PrimaryPath;
	TArray<FSoftObjectPath> BundlePaths;
	TArray<FString> BundleExpectedClasses;
	TArray<bool> BundleRequired;
	uint64 CatalogEpoch = 0;
	EAcSetupMeshPlanSource Source = EAcSetupMeshPlanSource::None;
	bool bCatalogCandidate = false;
	uint32 RuntimeSourceId = 0;
	/** Runtime bound-mesh variant (issue #1515): 0 = canonical, else the wield placement id. Paired
	 *  with RuntimeSourceId in every request/find/acquire/release so a wield-posed mesh is bound. */
	uint32 RuntimeVariant = 0;
	FString RuntimeRouteId;
};

inline constexpr int32 AcObjectRootPartIndex = 0xFFFF;

/** Explicit ADR 0016 physical response. Render class remains in the imported MIC;
 * this record contains only physical family/profile identity and weather constants. */
struct FAcSurfaceWeatherProfile
{
	FName Name = TEXT("Neutral");
	FName PhysicalFamily = TEXT("Neutral");
	FName Provenance = TEXT("UnauditedNeutral");
	FName Confidence = TEXT("Unknown");
	float Porosity = 0.45f;
	float WetDarkening = 0.76f;
	float WetRoughness = 0.52f;
	float WetSpecular = 0.50f;
	float SnowRetention = 0.68f;
};

/** Exact exporter sidecar identity for one material slot. GfxDid is zero when a
 * merged setup slot was contributed by more than one GfxObj. */
struct FAcSurfaceSlotIdentity
{
	uint32 SurfaceDid = 0;
	uint32 GfxDid = 0;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FAcSurfaceShaderTierChanged, uint8, uint64);
DECLARE_MULTICAST_DELEGATE_OneParam(FAcAuthoredSurfaceTierFamiliesReady, const TSet<const UMaterialInterface*>&);

/** LIGHTINFO.type from acclient: the key stored beside each SetupModel.Lights descriptor. */
enum class EAcSetupLightType : uint8
{
	Point = 0,
	Directional = 1,
	Spot = 2,
};

/** One complete AC LIGHTINFO authored in a Setup, from setup_lights.json schema v2.
 *  Frame is AC setup space (meters, wxyz quaternion); color bytes were linear fixed-function
 *  factors in acclient, not sRGB art. Finite point/spot range is FalloffM * 1.5; FLT_MAX is
 *  the retail data's unbounded sentinel and is bounded only at the renderer boundary. */
struct FAcLight
{
	EAcSetupLightType Type = EAcSetupLightType::Point;
	FVector AcOffset = FVector::ZeroVector;
	FQuat AcOrientation = FQuat::Identity;
	FLinearColor Color = FLinearColor::White;
	float Intensity = 0.0f;
	float FalloffM = 0.0f;
	float ConeAngleRad = 0.0f;
};

enum class EAcWeatherKind : uint8
{
	Clear = 0,
	Cloudy = 1,
	Rain = 2,
};

enum class EAcTerrainClimate : uint8
{
	None,
	Snow,
	Dust,
	Ash
};

/** What a foot lands on, resolved from the RegionDesc terrain-type name (footstep effects). */
enum class EAcTerrainFootingV1 : uint8
{
	Unknown,
	Grass,
	Forest,
	Dirt,
	Mud,
	Marsh,
	YellowSand,
	GreySand,
	Rock,
	Snow,
	Ice,
	Water,
	Volcanic,
};

/** One semantic day-group record from datpipe weather_profiles.json (ADR 0015). */
struct FAcWeatherProfile
{
	int32 DayGroupIndex = 0;
	FString Name;
	EAcWeatherKind Kind = EAcWeatherKind::Clear;
	float RainIntensity = 0.0f;
	float CloudCoverage = 0.0f;
	bool bStormCapable = false;
	FVector2D Wind = FVector2D::ZeroVector;
	float FogNearM = 0.0f;
	float FogFarM = 0.0f;
	FLinearColor FogColor = FLinearColor::Transparent;
};

/**
 * The stateful manifest / asset-resolution domain (ADR 0010): lookup + caches. It performs only
 * raw-animation async/LRU maintenance per tick and spawns no actors. Registered
 * FIRST on the subsystem, so every later domain (and, during the migration, the subsystem
 * itself) can read it. Loads the datpipe/import manifests once at Initialize and resolves
 * ids -> loaded assets (meshes, anims, MIDs) through per-kind caches.
 */
UCLASS()
class ACBRIDGE_API UAcAssetLibrary : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	//~ UAcDomain: load every manifest once (same order the monolithic subsystem used).
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	/** Status-only hibernation (#8437): drop strong GPU asset caches, runtime pins, and the
	 *  Restored terrain array while keeping manifests and mounted archives intact for refocus. */
	void FlushWorldPresentationCaches();
	/** Restart deferred world asset loads dropped by FlushWorldPresentationCaches(). */
	void ResumeWorldPresentationCaches();

	// --- Cold-stream load profiler (ac.stream.Profile; ADR 0012 "no measured stream time") ---
	// Every Resolve* funnels its blocking LoadObject through TimedLoad, which accumulates the
	// wall-time + count of loads that actually hit disk/DDC (cache hits never reach it -- the
	// resolves check their cache first). The streamer/object-mirror read these as a DELTA around
	// each spawn loop to split "of which was LoadObject" out of the total spawn time, so a baseline
	// says whether the PIE cold-entry stall is blocking asset loads vs geometry/collision build.
	// Plain doubles (game-thread only, like every other domain field); not UPROPERTY (POD stats).
	double ProfLoadSeconds = 0.0; // cumulative seconds spent in blocking LoadObject across all resolves
	int32  ProfLoadCount = 0;     // cumulative count of blocking LoadObject calls (disk/DDC misses)

	/** Wrap one blocking LoadObject in the cold-stream profiler. Used at every Resolve* load site so
	 *  the timing is centralized; returns exactly what LoadObject would (null on miss). */
	template <class T>
	T* TimedLoad(const TCHAR* ObjectPath)
	{
		const double Start = FPlatformTime::Seconds();
		T* Obj = LoadObject<T>(nullptr, ObjectPath);
		ProfLoadSeconds += FPlatformTime::Seconds() - Start;
		++ProfLoadCount;
		return Obj;
	}

	/** Mark a landblock building shell's Setup so the runtime cache omits non-image/clipmap
	 *  sections from render, collision and distance-field/Lumen inputs. The visible shell's
	 *  distance field and Lumen cards cover both sides (AcRuntimeContentCacheMeshRep.h); its room
	 *  side is carded only where a room or open air sees it, so GatherRooms supplies the building's
	 *  rooms (called only for the Setup's first mark; false when they could not be read, which
	 *  cards the whole room side instead). Call before the Setup's first ResolveStreamedMesh; a
	 *  no-op without the runtime cache. */
	void MarkBuildingShellSetup(uint32 SetupId, TFunctionRef<bool(TArray<FAcShellRoom>&)> GatherRooms);
	/** Canonical Setup mesh for streamed scene/scenery/EnvCell statics. This intentionally does
	 *  not treat the landblock placement id as a Setup placement-pose qualifier: the legacy
	 *  streamed owner always used the canonical mesh, and P2 preserves that Classic behavior. */
	UStaticMesh* ResolveStreamedMesh(
		uint32 SetupId,
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	/** Placement-variant Setup mesh for streamed scenery (unset -> canonical; 1..N-1 -> authored variants). */
	UStaticMesh* ResolveStreamedMesh(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant,
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr,
		FMattekarRenditionAssetResolution* OutRepresentationResolution = nullptr);
	/** Number of consecutive authored placement variants for a streamed Setup under the active rendition (>= 1). */
	uint32 GetStreamedSetupMeshVariantCount(uint32 SetupId) const;
	/** The Setup mesh for a mirrored object, touching the mirror's residency source. PlacementVariant
	 *  selects the wield-posed mesh for the object's live placement_id (issue #1515); unset -> the
	 *  canonical Resting/Default mesh. A placement the runtime corpus does not carry is normalized back
	 *  to canonical inside the resolver, so the mirror may pass a raw wield placement unconditionally. */
	UStaticMesh* ResolveMirroredMesh(
		uint32 SetupId,
		TOptional<uint32> PlacementVariant = TOptional<uint32>(),
		bool* bOutPending = nullptr,
		FString* OutCandidateIdentity = nullptr);
	/** True when the runtime corpus marks this Setup as having no drawable triangles (every polygon
	 *  NoPos on a fully transparent surface, say): retail draws nothing, so a caller whose resolve came
	 *  back empty should too, instead of a placeholder (issue #1532). False for missing/failed art. */
	bool IsSetupMeshEmptyByDesign(
		uint32 SetupId, TOptional<uint32> PlacementVariant = TOptional<uint32>()) const;
	/** True when this Setup would be drawn with its Remastered model, whatever World Art is set to: the catalog
	 *  names one and it has not failed to load (the world art review, AcWorldArtCoverage). */
	bool PlansRemasteredSetupMesh(uint32 SetupId);
	/** Monotonic shared Setup-cache generation used by presentation owners to gate refresh work.
	 *  Delegates to the owned UAcSetupMeshResolver (out-of-line so this header stays free of it). */
	uint64 GetSetupMeshGeneration() const;
	/** Monotonic generation for context-selected terrain and EnvCell shape meshes. Delegates to the
	 *  owned UAcContextualMeshResolver (out-of-line so this header stays free of it). */
	uint64 GetContextualMeshGeneration() const;
	/** Frame-scoped active residency keeps the owner cache bounded to presentation still in use. */
	void BeginMirroredSetupMeshResidencyFrame();
	void TouchMirroredSetupMeshResidency(uint32 SetupId,
		TOptional<uint32> PlacementVariant = TOptional<uint32>());
	void EndMirroredSetupMeshResidencyFrame();
	void ClearMirroredSetupMeshResidency();
	/** Independent world-streamer residency source, unioned with the mirror before cache pruning. */
	void BeginStreamedSetupMeshResidencyFrame();
	void TouchStreamedSetupMeshResidency(uint32 SetupId);
	/** bRetainPrevious: the streamer's residency window repeated, so keep last frame's keys and
	 *  only add what this frame touched (spawn-time resolves). */
	void EndStreamedSetupMeshResidencyFrame(bool bRetainPrevious = false);
	void ClearStreamedSetupMeshResidency();
#if WITH_DEV_AUTOMATION_TESTS
	/** Independent harness residency; bridge-loss cleanup must not erase a packaged proof request. */
	void SetSetupMeshProofResidency(uint32 SetupId, bool bResident, TOptional<uint32> PlacementVariant = {});
	/** Harness-only: whether the envcell shape corpus opened (the runtime shape route is active). */
	bool IsEnvCellRuntimeReady() const { return bEnvCellRuntimeReady; }
	/** Harness-only: whether an envcell shape retreated to cooked (typed runtime failure). Delegates to
	 *  the owned UAcContextualMeshResolver (out-of-line; FailedEnvCellRuntimeShapes lives there now). */
	bool IsEnvCellRuntimeShapeFailed(uint32 ShapeKey) const;
	/** Harness-only: whether the opened corpus was admitted by an accepted Local set (Milestone C). */
	bool IsEnvCellRuntimeProvenanceLocalSet() const { return bEnvCellRuntimeProvenanceLocalSet; }
	/** Harness-only: whether the particle mesh corpus opened (the runtime particle route is active).
	 *  Delegates to the owned UAcParticleAssetResolver (the runtime state lives there now). */
	bool IsParticleRuntimeReady() const;
	/** Harness-only: whether a particle GfxId retreated to cooked (typed runtime failure). */
	bool IsParticleRuntimeGfxFailed(uint32 GfxId) const;
	/** Harness-only: whether the opened particle corpus was admitted by an accepted Local set (C). */
	bool IsParticleRuntimeProvenanceLocalSet() const;
	/**
	 * Harness-only: drive the live particle mesh + MID resolvers for GfxId from a clean per-gfx state
	 * and report what happened. bOutMeshRuntime = the mesh resolved through the runtime cache (pinned);
	 * bOutMidBuilt = ResolveParticleVisual produced a surface MID; bOutTexRuntime = its texture came from
	 * the runtime cache (not a cooked load); bOutPending = the runtime worker build is still in flight.
	 */
	void ResolveRuntimeParticleForProof(
		uint32 GfxId, bool& bOutMeshRuntime, bool& bOutMidBuilt,
		bool& bOutTexRuntime, bool& bOutPending);
	/** Harness-only icon accessors -- delegate to the spell/item UAcIconResolver instances. */
	bool IsSpellIconRuntimeFailed(uint32 IconDid) const;
	bool IsSpellIconRuntimeProvenanceLocalSet() const;
	/**
	 * Harness-only: drive the live spell-icon texture resolver for IconDid from a clean per-icon state
	 * and report what happened. bOutRuntime = the texture resolved through the runtime cache (pinned);
	 * bOutPending = the worker build is still in flight (returned null without a typed failure);
	 * bOutBudgetFailure = the terminal failure was specifically budget pressure (not a missing record
	 * or construction error); OutRuntimeTexture = the resident runtime texture (null unless bOutRuntime).
	 */
	void ResolveRuntimeSpellIconForProof(
		uint32 IconDid, bool& bOutRuntime, bool& bOutPending, bool& bOutBudgetFailure,
		UTexture2D*& OutRuntimeTexture);
	bool IsItemIconRuntimeProvenanceLocalSet() const;
	/** Harness-only: drive the live item-icon texture resolver for IconDid from a clean per-icon state
	 *  and report what happened, mirroring ResolveRuntimeSpellIconForProof. */
	void ResolveRuntimeItemIconForProof(
		uint32 IconDid, bool& bOutRuntime, bool& bOutPending, bool& bOutBudgetFailure,
		UTexture2D*& OutRuntimeTexture);
#endif
	/** True once the spell-icon runtime corpus is open (the action bar's Reversed-spell fill needs it). */
	bool IsSpellIconRuntimeReady() const;
	/** World-streamer residency for landblock and EnvCell shape contextual meshes. */
	void BeginContextualMeshResidencyFrame();
	void TouchLandblockMeshResidency(uint32 LandblockWord);
	void TouchEnvCellMeshResidency(uint32 ShapeKey);
	void EndContextualMeshResidencyFrame();
	void ClearContextualMeshResidency();
	bool CanResolveLandblockMesh(uint32 LandblockWord) const;
	UMaterialInstanceDynamic* ResolvePalMID(uint32 TexId, const struct AcPalette& Pal, uint32 ContentHash);
	/** Palette master lookups for the object-mirror composition/effects paths (null when absent). */
	class UMaterialInterface* GetPaletteMaster() const;
	class UMaterialInterface* GetPaletteDissolveMaster() const;
	/** ADR 0033 P3 Interface Art: resolve the runtime spell-icon UTexture2D for an icon DID, or null
	 *  if the cache has not built it (pending, typed-failed, or not runtime-eligible). The caller keeps
	 *  its cooked soft-path plan as the transient and retained fallback. Every spell takes the Restored
	 *  icon where the requested rendition has one. Otherwise a Reversed spell (bReversed, #2334) takes the
	 *  Classic red-filled icon (the corpus's variant 1; null while it builds), and a corpus without it the
	 *  plain icon. bOutReversedFill says whether the texture returned carries retail's red fill: where it
	 *  does not, a Reversed spell's surface draws the red rim instead (#7821). */
	UTexture2D* ResolveSpellIconTexture(uint32 IconDid, bool bReversed = false, bool* bOutReversedFill = nullptr);
	/** #2334: a spell icon's level bubble or corner mark by DID, the Classic corpus record, or null while
	 *  it is not resident. UAcActionBarDomain::ResolveSpellChrome shows an authored Remastered bubble or
	 *  mark instead where one is promoted. */
	UTexture2D* ResolveSpellChromeTexture(uint32 Did);
	/** Monotonic residency generation for the runtime spell-icon cache (its commit count). The
	 *  ActionBar polls this to refresh pending icon slots when a runtime icon build lands: the worker
	 *  commit is asynchronous, so without this a slot showing the cooked icon (or nothing, in a
	 *  base-only package) would never upgrade to the resident runtime texture. */
	uint64 GetRuntimeSpellIconResidencyGeneration() const;
	/** ADR 0033 P3 Interface Art: resolve the runtime item-icon UTexture2D for an icon DID, or null if
	 *  the cache has not built it (pending, typed-failed, or not runtime-eligible). Pin-on-resolve
	 *  matches the cooked LoadedIcons residency profile; the caller keeps its cooked soft-path plan as
	 *  the transient and retained fallback. */
	UTexture2D* ResolveItemIconTexture(uint32 IconDid);
	/** The same texture only if it is already built; asks for no build. The inventory's stand-in while
	 *  a higher-rendition icon is still on its way (#3560). */
	UTexture2D* FindResidentItemIconTexture(uint32 IconDid);
	/** Local Restored ACTX identities: particles variant 0, spell 1, item 2. */
	static bool IsRuntimeRestoredTexture(const FMattekarRenditionAssetResolution& Resolution,
		uint32 SourceId, uint32 Variant);
	/** The same identity check for an explicit usage folder (the sky's "Sky" is also variant 0). */
	static bool IsRuntimeRestoredTexture(const FMattekarRenditionAssetResolution& Resolution,
		uint32 SourceId, uint32 Variant, const TCHAR* Usage);
	UTexture2D* ResolveRestoredTexture(uint32 SourceId, uint32 Variant);
	bool IsRestoredTexturePending(uint32 SourceId, uint32 Variant) const;
	/** Issue #1437: resolve the runtime celestial disc UTexture2D for a published sky-body GfxObj DID
	 *  (variant 0, the disc surface; variant 1 is Alb'arel's additive glow surface, #1468), or null
	 *  if the corpus has not built it. The lighting controller keys the moon quads by the AcSky
	 *  gfx_id through here. */
	UTexture2D* ResolveCelestialTexture(uint32 GfxDid, uint32 Variant = 0, bool bForUI = true);
	/** Issue #1832: the texture for a tiled sky layer (the star field) at the requested Environment
	 *  rendition. Restored resolves through the ADR 0028 Environment celestial index to the Local
	 *  pinpoint tile; Classic, or a request with no Restored provider, binds the retail corpus tile.
	 *  Both use world sampling (wrap, filtered, mipped), unlike the moon discs. Null while the
	 *  selected texture is still building; OutEffective reports what the returned texture is. */
	UTexture2D* ResolveSkyLayerTexture(uint32 GfxDid, uint8& OutEffective);
	/** Runtime item-icon route state used by inventory to distinguish a retryable pending null from
	 *  an unavailable archive or a typed per-DID failure. */
	bool IsItemIconRuntimeReady() const;
	bool IsItemIconRuntimeFailed(uint32 IconDid) const;
	/** Residency generation for the runtime item-icon cache (its commit count); the inventory polls it
	 *  to refresh pending icons when a runtime build lands, mirroring the spell-icon path. */
	uint64 GetRuntimeItemIconResidencyGeneration() const;
	/** A runtime build behind that generation (the item-icon or Restored texture cache) is still queued, running or
	 *  prepared, so an item icon asked for may yet land (#3023). */
	bool IsRuntimeItemIconBuilding() const;
	/** A build behind that generation is still pending for this icon: its Classic texture or its Restored one
	 *  (#3560: the inventory re-resolves only the icons whose build settled, not every slot on each commit). */
	bool IsItemIconBuildPending(uint32 IconDid) const;
	/** Those two caches' build queues and residency counters, for a report of what art is still loading. */
	FString DescribeRuntimeItemIconBuild() const;
	/** Runtime particle mesh resolve from the runtime particle cache (keyed by GfxId). There is no
	 *  imported cooked fallback: a typed runtime failure is terminal. Callers authorize the Gfx
	 *  first (FindParticleMeshPath / the typed EffectsAssetV1 resolvers) and then resolve by id. */
	UStaticMesh* ResolveParticleMesh(uint32 GfxId, bool* bOutPending = nullptr, uint32 Variant = 0);
	const FString* FindParticleMeshPath(uint32 GfxId) const;
	const FAcParticleVisual* ResolveParticleVisual(uint32 GfxId, UStaticMesh* Mesh, uint32 Variant = 0,
		uint32 EmitterInfoId = 0);
	/** Rendition commit fence: subsequent particle spawns rebuild their MID from the committed source. */
	void InvalidateParticleRenditionCache();
	const FAcWeatherProfile* FindWeatherProfile(uint32 DayGroupIndex) const
	{
		return WeatherProfiles.Find(static_cast<int32>(DayGroupIndex));
	}
	EAcTerrainClimate FindTerrainClimate(uint8 TerrainType) const
	{
		const EAcTerrainClimate* Climate = TerrainClimates.Find(TerrainType);
		return Climate ? *Climate : EAcTerrainClimate::None;
	}
	EAcTerrainFootingV1 FindTerrainFooting(uint8 TerrainType) const
	{
		const EAcTerrainFootingV1* Footing = TerrainFootings.Find(TerrainType);
		return Footing ? *Footing : EAcTerrainFootingV1::Unknown;
	}

	// --- Portal-space transition (ADR 0012 P2; portalspace_assets.json) ---
	/** Selected portal Effects rendition, including Original View and the diagnostic override. */
	uint8 GetPortalEffectsRendition() const;
	/** Selected portal tunnel, or null. Reports its authored-vs-DAT pose contract atomically. */
	UStaticMesh* GetPortalTunnelMesh(bool& bOutAuthored);
	/** A fresh MID off M_AcPortalBackdrop (unlit opaque black, no params), or null. Applied to the
	 *  camera-enclosing backdrop sphere; a MID isn't strictly needed but mirrors the swirl path. */
	UMaterialInstanceDynamic* MakePortalBackdropMID(UObject* Outer);
	/** Slate UI compositor for PortalRT (params PortalTexture/Warp), or null. */
	UMaterialInstanceDynamic* MakePortalCompositeMID(UObject* Outer);
	/** World post-process radial warp (param Warp), or null. */
	UMaterialInstanceDynamic* MakePortalWarpMID(UObject* Outer);
	/** A fresh MID off M_AcPortalDissolve (purple emissive particle material; params Color/Boost),
	 *  or null. */
	UMaterialInstanceDynamic* MakePortalDissolveMID(UObject* Outer);
	/** The rig's backdrop sphere and Classic dissolve shard, kept resident ahead of any spawn. */
	UStaticMesh* GetPortalBackdropMesh();
	UStaticMesh* GetPortalShardMesh();
	/** A fresh MID off the Remastered exterior-sky master, or null when it is absent. */
	UMaterialInstanceDynamic* MakePortalSkyMID(UObject* Outer);
	UStaticMesh* ResolveLandblockMesh(uint32 LandblockWord, bool* bOutPending = nullptr);
	/** Requested World Art choice currently committed for terrain presentation. This is deliberately
	 *  distinct from AppliedTerrainRendition: Remastered has no terrain array of its own, so it draws
	 *  the highest available array (Restored, else Classic) with authored material treatments on top. */
	uint8 GetRequestedWorldArtTerrainRendition() const { return RequestedTerrainRendition; }
	uint8 GetRequestedEffectsRendition() const;
	/** The requested rendition the resolver holds for a family (0 = Classic before the first status). */
	uint8 GetRequestedFamilyRendition(EMattekarRenditionFamily Family) const;
	bool IsSurfaceShaderTierReady() const { return bSurfaceShaderTierReady; }
	uint8 GetSurfaceShaderTier() const { return SurfaceShaderTier; }
	uint64 GetSurfaceShaderGeneration() const { return SurfaceShaderGeneration; }
	/** Advances on every surface shader tier change and whenever async-loaded authored tier families flush. */
	uint64 GetAuthoredSurfaceMaterialGeneration() const { return SurfaceShaderGeneration + AuthoredSurfaceTierGeneration; }
	/** Publish only an effective tier change. Invalid metadata forces tier zero and never loads here. */
	bool SetSurfaceShaderTier(uint8 Tier);
	/** Compile in the background, for the tier the world will use, the pipelines of the common ground and the clouds.
	 *  Some take seconds with a cold driver cache, and the game cannot close while one compiles: call it once the player has signed in. */
	void RequestEntryPipelines(uint8 Tier);
	/** The first of them, the common ground: it stands in for every region's own while that compiles (FAcGroundStandIns),
	 *  so it is asked for before there is a server, let alone a place. Asked every frame; cheap once it is ready. */
	void RequestPlainGround(uint8 Tier);
	/** The ground outside every region's treatment, at the current tier; null until its pipelines are ready. */
	UMaterialInterface* GetReadyPlainGround() const
	{
		return RequestedPlainGroundTier == SurfaceShaderTier && PlainGroundAskedSeconds == 0.0
			? CommonTerrainVariants[SurfaceShaderTier].Get() : nullptr;
	}
	/** Compile in the background the shared Aluvian town-interior material (M_Interior) when Holtburg is shown or
	 *  entered, or when any landblock demands a town decoration set that draws with it. */
	void RequestTownInteriorPipelines();
	/** Resolve an eligible stable source to its already-preloaded tier MIC; ineligible sources pass through.
	 *  Terrain only: neither flag selects the Common ground, bNeedsObsidianTerrain alone the NoVolcanic one. */
	UMaterialInterface* ResolveSurfaceShaderVariant(UMaterialInterface* Source,
		bool bAllowVolcanicTerrain = true, bool bNeedsObsidianTerrain = true) const;
	/** The material a raw authored slot shows at the current tier: a master's tier MIC, one shared MID
	 *  carrying a child instance's parameters over its tier MIC, or Authored itself. Cached per tier. */
	UMaterialInterface* ResolveSurfaceShaderMaterial(UMaterialInterface* Authored);
	FAcSurfaceShaderTierChanged OnSurfaceShaderTierChanged;
	FAcAuthoredSurfaceTierFamiliesReady OnAuthoredSurfaceTierFamiliesReady;
	bool HasPendingAsyncAuthoredSurfaceTiers() const
	{
		return !LoadingAuthoredSurfaceTiers.IsEmpty() || !ReadyAsyncAuthoredTierBases.IsEmpty();
	}
	void SetAsyncAuthoredSurfaceTiersEnabled(bool bEnable) { bAsyncAuthoredSurfaceTiers = bEnable; }
	void FlushReadyAsyncAuthoredSurfaceTiers(bool bForce = false);

	/** ADR 0027 P3-A: fired after ApplyWorldArtRenditionToTerrain swaps the active terrain array
	 *  (a World Art rendition commit). The world streamer subscribes to rebind TerrainArray on
	 *  already-resident per-landblock terrain MIDs; blocks streamed afterwards read the current
	 *  SplatArray at spawn. Public so the streamer (not a friend) can subscribe. */
	FSimpleMulticastDelegate OnTerrainSplatArrayChanged;
	UStaticMesh* ResolveEnvCellMesh(uint32 ShapeKey, bool* bOutPending = nullptr);
	/** The EnvCell shape corpus, for readers off the game thread (terrain carving, #4021); null when
	 *  the runtime shape route did not open. */
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> GetRuntimeEnvCellArchive() const;
	// Per-cell retexture: shape meshes are baked with one representative surface per material slot;
	// each spawned cell overrides slot j with the shared MIC for surfaces[slotMap[shape][j]].
	UMaterialInterface* ResolveSurfaceMIC(uint32 SurfaceId, bool bPreferStandardDetail = false,
		bool bRequireOriginalViewTexture = false);
	bool ShouldWrapEnvCellTexture(uint32 ShapeKey, int32 SurfaceIndex) const;
	/** Layered physical identity resolver. Slot override > valid client MaterialType >
	 * Surface DID > audited Neutral. The slot identity comes from the runtime mesh's canonical
	 * "surface_0x<SurfaceDid>" material-slot name; any other slot text carries no identity. */
	const FAcSurfaceWeatherProfile& ResolveSurfaceWeatherProfile(
		const FString& MaterialSlot, uint32 ContextGfxDid,
		uint32 MaterialType, uint32 MaterialFlags) const;

	// Loaded manifest data: read-only outside this class by convention (ADR 0010). The terrain
	// masters (SplatMaterial/SplatArray) sit here too because the subsystem's Spawn* paths still
	// gate on / instantiate from them during the migration. (Per-object texture overrides are
	// applied from the runtime compose by the character-presentation domain; the imported Classic
	// override tables and master are retired.)

	/** setup_id -> its DefaultScript particle emitters (raw AC parameters). */
	TMap<uint32, TArray<FAcEmitterSpec>> SetupParticleSpecs;
	/** Wait for the async particle manifests if still loading on the thread pool (no-op once ready). */
	void EnsureParticleManifestsLoaded() const;
	/** Wait for the async surface identity registry if still loading on the thread pool (no-op once ready). */
	void EnsureSurfaceIdentityRegistryLoaded() const;
	/** SetupId's DefaultScript particle emitters; null when it has none. */
	const TArray<FAcEmitterSpec>* FindSetupParticleSpecs(uint32 SetupId) const;
	/** Exact source programs for uncaptured static placements; never replayed for native owners. */
	const TSharedPtr<const FAcParticleProgramLibrary>& GetParticlePrograms() const;

	/** PhysicsScript id (0x33) -> its bounded particle emitters, from script_particles.json
	 *  (protocol v20 play_script events: spell cast/impact VFX, torch flickers). */
	TMap<uint32, TArray<FAcEmitterSpec>> ScriptParticleSpecs;
	const TArray<FAcEmitterSpec>* FindScriptParticleSpecs(uint32 ScriptId) const;

	/** A mesh-transparency ramp from a script's TransparentHook: fade the target actor's mesh from
	 *  Start to End opacity-complement over Time seconds (AC transparency: 0 = opaque, 1 = invisible).
	 *  Part = -1 for the whole object. This is how hide/unhide fades the mesh -- the recall dissolve
	 *  fades the player out (Start 0 -> End 1) and the reform fades it back (1 -> 0). */
	struct FAcTransparentRamp { float Start = 0.f; float End = 0.f; float Time = 0.f; int32 Part = -1; };

	/** PhysicsScript id (0x33) -> its TransparentHook ramps (script_particles.json "transparent"). */
	TMap<uint32, TArray<FAcTransparentRamp>> ScriptTransparentRamps;
	const TArray<FAcTransparentRamp>* FindScriptTransparentRamps(uint32 ScriptId) const;

	/** PhysicsScript id (0x33) -> emitter instance ids its StopParticleHooks end (script_particles.json
	 *  "stops"). The reform script stops the persistent per-part dissolve emitters keyed by these ids. */
	TMap<uint32, TArray<uint32>> ScriptStopEmitters;
	const TArray<uint32>* FindScriptStopEmitters(uint32 ScriptId) const;

	/** The texture scroll rate (UV repeats per second) SetupId's DefaultScript sets on its parts: retail's
	 *  TextureVelocity hook (CPhysicsObj::SetTextureVelocity), e.g. the Mag-Ma! floor's 0.03/0.03. Zero when
	 *  it sets none. */
	FVector2f FindSetupTextureVelocity(uint32 SetupId) const;

	/** Authored GfxObj facing/degrade data shared by setup, script, and animation emitters. */
	const FAcParticleDrawPolicy& GetParticleDrawPolicy(uint32 GfxId) const;
	const FAcParticleDrawPolicy* FindParticleDrawPolicy(uint32 GfxId) const;
	/** True when an authored emitter of this ParticleEmitterInfo (0x32) keeps its particles on the parent's
	 *  live origin (is_parent_local); false for world-space emitters and unknown infos. */
	bool IsParentLocalEmitter(uint32 EmitterInfoId) const;
	/** Native rows require an accepted mesh fact; unknown Gfx never defaults to fixed facing. */
	const FAcParticleVisual* ResolveNativeParticleVisual(uint32 GfxId, bool& bOutPending,
		uint32 SelectedGfxId = 0, uint32 EmitterInfoId = 0);

	/** setup_id -> complete authored LIGHTINFO descriptors. */
	TMap<uint32, TArray<FAcLight>> SetupLightDefs;

	/** selected SkyDesc day-group index -> modern semantic profile (ADR 0015). */
	TMap<int32, FAcWeatherProfile> WeatherProfiles;
	TMap<uint8, EAcTerrainClimate> TerrainClimates;
	TMap<uint8, EAcTerrainFootingV1> TerrainFootings;

	/** Registry profile definitions and accepted precedence layers. */
	TMap<FName, FAcSurfaceWeatherProfile> SurfaceWeatherProfiles;
	TMap<uint32, FAcSurfaceWeatherProfile> MaterialTypeWeatherProfiles;
	TMap<uint32, FAcSurfaceWeatherProfile> SurfaceDidWeatherProfiles;
	TMap<uint64, FAcSurfaceWeatherProfile> SlotWeatherProfiles;

	/** shape key -> { material slot name ("surface_0x{repId:X8}") -> representative surface index }
	 *  (envcell_shapes.json). The mesh slot found by that name retextures to the shared MIC for
	 *  cell.Surfaces[index]. Keyed by NAME, not slot position: UE Interchange orders the imported
	 *  StaticMaterials array alphabetically by material name, NOT by glTF primitive order, so a
	 *  positional slot map silently mistextures every shape whose rep-ids are not already ascending. */
	TMap<uint32, TMap<FName, int32>> EnvCellShapeSlots;

	/** Terrain splat material (M_AcTerrainSplat); per landblock we make a MID off this. Null if the
	 *  manifest is absent -- terrain then keeps the imported mesh's plain default material. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SplatMaterial;
	/** The world centimetres the splat's finest authored ground layer repeats over: that material
	 *  projects its textures by world position, so terrain streams them at this density, not at its
	 *  mesh UVs' (#3671). Zero when the manifest lists no authored layer. */
	float GetTerrainRepeatCentimeters() const { return TerrainRepeatCentimeters; }
	/** Strict P4-B manifest payload: family-major, four tiers per eligible family. The curated
	 *  families come first; authored masters (authored_surface_tiers.json) follow as more families. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> SurfaceShaderVariants;
	/** Optional regional terrain specialization; missing assets fall back to the full master. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> NonVolcanicTerrainVariants;
	/** Outside both regional treatments; fallback is the non-volcanic set, then full. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> CommonTerrainVariants;
	/** Kept loaded for AcQuietVolcanicGround, which finds them by name. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> QuietTerrainVariants;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> SurfaceShaderFamilyBases;
	TMap<TWeakObjectPtr<UMaterialInterface>, int32> SurfaceShaderFamilyByBase;
	/** ResolveSurfaceShaderMaterial results for the current tier; cleared on every tier change. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInterface>> SurfaceShaderMaterials;
	uint64 SurfaceShaderGeneration = 1;
	uint8 SurfaceShaderTier = 0;
	int32 RequestedEntryTier = INDEX_NONE;
	int32 RequestedPlainGroundTier = INDEX_NONE;
	/** 0 once it is ready. */
	double PlainGroundAskedSeconds = 0.0;
	bool bTownInteriorPipelinesRequested = false;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> EntryRoomMaterial = nullptr;
	bool bSurfaceShaderTierReady = false;

	/** Global terrain Texture2DArray (slice = terrain type value); shared by all terrain. This is
	 *  the ACTIVE array -- it points at ClassicSplatArray or, when World Art effective is Restored
	 *  or Remastered and the Restored array is built, RestoredSplatArray (ADR 0027 P3-A). */
	UPROPERTY(Transient)
	TObjectPtr<UTexture> SplatArray;

	/** Classic terrain array, built at runtime from the cookless terrain archive
	 *  (AcAssetLibraryTerrain.cpp). The baseline SplatArray points at on load. Null while the Restored
	 *  array draws; a switch to Classic reads it again (PollClassicTerrainArray). */
	UPROPERTY(Transient)
	TObjectPtr<UTexture> ClassicSplatArray;

	/** ADR 0027 P3-A Restored terrain array, built from the accepted Local set's
	 *  runtime-terrain-array-restored.acta (DAT-derived, generated on the player's machine by
	 *  datpipe; issue #1682) the first time a World Art commit can use it (effective Restored or
	 *  Remastered). The file is read and validated off the game thread, so a Classic session never
	 *  reads or uploads it. Null until then, or when the artifact is missing or malformed (terrain
	 *  stays Classic). */
	UPROPERTY(Transient)
	TObjectPtr<UTexture> RestoredSplatArray;
	/** In-flight read of the Restored terrain archive, polled by PollRestoredTerrainArray. */
	TSharedPtr<FAcRestoredTerrainArrayLoad> RestoredTerrainArrayLoad;
	/** In-flight read of the Classic terrain archive, polled by PollClassicTerrainArray. */
	TSharedPtr<FAcClassicTerrainArrayLoad> ClassicTerrainArrayLoad;
	/** The Classic archive could not be read again: do not retry this session. */
	bool bClassicTerrainArrayFailed = false;
	/** The Restored archive was missing or malformed: do not retry this session. */
	bool bRestoredTerrainArrayFailed = false;
	/** RestoredSplatArray was flushed for Status-only hibernation and should reload on resume. */
	bool bRestoredSplatArrayFlushed = false;
	/** Latest committed World Art effective, so a Restored array that finishes loading after the
	 *  commit is applied then. */
	uint8 CommittedWorldArtEffective = 0;

	/** The World Art effective (EMattekarRenditionChoiceV1 value) whose array is currently applied
	 *  to SplatArray; makes ApplyWorldArtRenditionToTerrain idempotent. Classic (0) on load. */
	uint8 AppliedTerrainRendition = 0;
	/** Committed request that owns built-in terrain overlays even when their underlying array falls
	 *  back to Classic. Kept separately so a Classic-array Remastered request still refreshes MIDs. */
	uint8 RequestedTerrainRendition = 0;

	/** World-origin MPC (MPC_AcWorld, built by import_assets.py). Holds WorldOriginCm, which
	 *  M_AcTerrainSplat adds back to the shader's origin-RELATIVE world position to recover absolute
	 *  AC world cm for its control/tile UVs -- otherwise every world-origin rebase (dynamic-shadow
	 *  fix) slides the splat mapping (misaligned landblock textures, missing roads). Kept current by
	 *  UAcBridgeSubsystem::MaybeRebaseWorldOrigin. Null if the manifest predates the MPC. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> WorldOriginMPC;

	/** Weather surface-response MPC (MPC_AcWeather, built by import_assets.py; ADR 0016). Holds the
	 *  global drivers (Wetness, RainIntensity, SnowfallRate, Wind; SnowCover reserved for P5) that
	 *  MF_AcSurfaceWeather samples on every response surface. UAcSurfaceResponseDomain writes it each
	 *  frame from the ADR 0015 weather seam. Null if the manifest predates surface response. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> WeatherMPC;
	/** ADR 0030 P3 wind/contact field. Missing content leaves biome motion neutral. */
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> BiomeMotionMPC;

	/** Full-screen update material for the P4 ping-pong snow-depth render targets. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SnowAccumulationMaterial;

	/** How many of that material's pipelines still compile: a canvas draws it, so no component knows of them. */
	uint32 CountSnowPipelines();

private:
	FGraphEventArray SnowPipelines;
	friend class FAcStaticMeshRenditionParticipant;
	friend class FAcContextualMeshRenditionParticipant;
	friend class FAcStaticMeshRenditionOwnerPolicyTest;
	friend class FAcStaticMeshRenditionParticipantStateTest;
	friend class FAcRestoredTerrainArraySelectionTest;
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcAuthoredSurfaceTierAsyncTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcSharedStaticWeatherTest;
	friend class FAcActorWeatherOwnershipTest;
	friend class FAcActorSnowShelterTest;
	friend class FAcTranslucentActorWeatherTest;
	friend class FAcTerrainTierRefreshTest;
	friend class FAcGroundTestBlock;
	friend class FAcWorldMaterialWeatherSweepTest;
	friend class FAcPresentationSurfaceTierTest;
	friend class UAcSetupMeshResolver;
	friend class UAcContextualMeshResolver;
	friend class UAcParticleAssetResolver;
	friend class FAcTextureScrollTest;

	/** PhysicsScript id (0x33) -> the whole-object texture scroll rate its TextureVelocity hooks set
	 *  (script_particles.json "texture_velocity"). */
	TMap<uint32, FVector2f> ScriptTextureVelocities;
	/** FindSetupTextureVelocity over a given program library and rate table. */
	static FVector2f SetupTextureVelocity(const FAcParticleProgramLibrary* Programs, const TMap<uint32, FVector2f>& Rates,
		uint32 SetupId);

	uint8 GetEffectiveFamilyRendition(EMattekarRenditionFamily Family) const;
	uint8 GetEffectiveWorldArtRendition() const;
	/** ADR 0027 P3-A: apply the committed World Art effective rendition to the terrain splat
	 *  array. Points SplatArray at the Restored array when the effective is Restored and a
	 *  Restored array is loaded, else the Classic array; idempotent (a no-op when the array is
	 *  already applied). Broadcasts OnTerrainSplatArrayChanged so the world streamer refreshes
	 *  resident terrain MIDs. WorldArtEffective is an EMattekarRenditionChoiceV1 value (uint8 to
	 *  keep the rendition enum out of this header, matching GetEffectiveWorldArtRendition). */
	void ApplyWorldArtRenditionToTerrain(uint8 WorldArtEffective, uint8 WorldArtRequested);
	/** Start the off-game-thread read of the Restored terrain archive (no-op once started, built,
	 *  or failed), and install the array once that read completes. */
	void StartRestoredTerrainArrayLoad();
	void StartRestoredTerrainArrayRead(const FString& Path);
	void PollRestoredTerrainArray();
	/** The same for the Classic array, read again after it was let go. The ground keeps the Restored array until then. */
	void StartClassicTerrainArrayRead(const FString& Path);
	void PollClassicTerrainArray();
	// Setup-mesh participant lifecycle: thin delegators to the owned UAcSetupMeshResolver, called
	// from Initialize / Deinitialize (the resolver owns the participant + its registration state).
	void RegisterStaticMeshRenditionParticipant();
	void UnregisterStaticMeshRenditionParticipant();
	// Contextual-mesh participant lifecycle: thin delegators to the owned UAcContextualMeshResolver,
	// called from Initialize / Deinitialize (the resolver owns the participant + its registration state).
	void RegisterContextualMeshRenditionParticipant();
	void UnregisterContextualMeshRenditionParticipant();

	// Async asset loads (ADR 0014 P2) live on the owned resolvers, each with its own
	// FStreamableManager; nothing on this class streams directly any more.

	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeContentCache = nullptr;
	bool bRuntimeContentReady = false;

	/** ADR 0033 P3 envcells: the second static-content cache, configured with the EnvCell shape
	 *  corpus archive and keyed by shapeKey. The contextual-mesh route drives this one (not the
	 *  setup-mesh RuntimeContentCache) for its runtime branch. */
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RuntimeEnvCellCache = nullptr;
	bool bEnvCellRuntimeReady = false;
	/** Milestone C: the opened corpus was resolved from an accepted Local set that admits it, rather
	 *  than a command-line override or project-content fallback (installed-set provenance signal). */
	bool bEnvCellRuntimeProvenanceLocalSet = false;
	// RuntimeEnvCellPins and FailedEnvCellRuntimeShapes moved to UAcContextualMeshResolver (the
	// contextual route owns the runtime shape pins + per-session failed shape set).

	/** ADR 0033 P3 effects/particles runtime subsystem: owns the particle GfxObj mesh corpus cache,
	 *  the per-(variant,gfx) resolved-mesh + composed-surface caches, session pins + sticky failure
	 *  set, and the authored draw-policy / mesh-path / program lookup maps. ResolveParticle* /
	 *  GetParticle* / FindParticle* and LoadParticleManifests delegate here; the authored setup/script
	 *  emitter spec maps above stay on this class (read directly by the object mirror + presentation),
	 *  and the resolver's LoadManifests fills them through the friend back-pointer. */
	UPROPERTY(Transient)
	TObjectPtr<UAcParticleAssetResolver> ParticleResolver = nullptr;

	/** ADR 0033 P3 Interface Art: the runtime UI-icon resolvers (fourth + fifth static-content caches).
	 *  Each owns its dedicated by-key texture cache, pins, and failed set; the spell/item resolve paths,
	 *  formerly duplicated on this class, live in UAcIconResolver. The public Resolve*IconTexture /
	 *  GetRuntime*IconResidencyGeneration / Is*Icon* methods delegate to these. */
	UPROPERTY(Transient)
	TObjectPtr<UAcIconResolver> SpellIconResolver = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcIconResolver> ItemIconResolver = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRuntimeContentCacheDomain> RestoredTextureCache = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcIconResolver> RestoredTextureResolver = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcIconResolver> CelestialResolver = nullptr; // issue #1437 sun/moon disc corpus

	/** Composed-palette material service (ADR 0012): owns the palette manifest maps + LUT masters and
	 *  builds the per-(index-map, composed-palette) recolor MID; ResolvePalMID / GetPaletteMaster /
	 *  GetPaletteDissolveMaster delegate here. */
	UPROPERTY(Transient)
	TObjectPtr<UAcPaletteResolver> PaletteResolver = nullptr;

	/** Portal-space transition asset service (ADR 0012 P2): pins the DAT setup/textures and owns the
	 *  authored composite/warp/dissolve layer masters from portalspace_assets.json. GetPortalTunnelMesh /
	 *  MakePortal*MID delegate here. */
	UPROPERTY(Transient)
	TObjectPtr<UAcPortalAssetResolver> PortalResolver = nullptr;

	/** Setup-mesh runtime subsystem: owns the rendition-aware Setup StaticMesh cache, its residency +
	 *  reconcile machinery, and the static-mesh rendition participant. The resolve + residency methods
	 *  delegate here. (Migration in progress -- see UAcSetupMeshResolver.) */
	UPROPERTY(Transient)
	TObjectPtr<UAcSetupMeshResolver> SetupMeshResolver = nullptr;

	/** Contextual-mesh runtime subsystem: owns the bundle-aware context-selected terrain/EnvCell cache,
	 *  its residency + reconcile machinery, and the contextual-mesh rendition participant. The resolve
	 *  + residency methods delegate here. (Migration in progress -- see UAcContextualMeshResolver.) */
	UPROPERTY(Transient)
	TObjectPtr<UAcContextualMeshResolver> ContextualMeshResolver = nullptr;

	/** See GetTerrainRepeatCentimeters. */
	float TerrainRepeatCentimeters = 0.0f;

	// The contextual cache, its sidecar maps, residency/failed sets, generation, observed epoch, and
	// the contextual rendition participant all moved to UAcContextualMeshResolver.

	void LoadSetupLights();
	void LoadWeatherProfiles();
	void LoadTerrainSplatManifest();
	void LoadNonVolcanicTerrainVariants();
	// Weather surface response (ADR 0016): loads MPC_AcWeather from surface_assets.json.
	void LoadSurfaceResponseAssets();
	void LoadSurfaceShaderVariants();
	/** Indexes each authored master's four tier MIC paths (authored_surface_tiers.json) for on-demand load. */
	void LoadAuthoredSurfaceTierVariants();
	/** Load and validate every pending authored surface tier set (used by the surface-tier content gate). */
	void PreloadAllAuthoredSurfaceTierVariants();
	/** Load and bind Base's tier set on demand when listed in authored_surface_tiers.json. */
	int32 TryLoadAuthoredSurfaceTierFamily(UMaterialInterface* Base);
	// DAT particle emitters (portal swirls, campfire flames -- the script-driven visuals the mesh
	// pipeline can't see; datpipe export-particles). Objects whose setup has emitters get an
	// UAcParticleComponent per emitter attached on spawn, replaying the client's particle math.
	void LoadParticleManifests();
	void LoadEnvCellShapeSlots();

private:
	struct FAuthoredSurfaceTierSpec
	{
		FString SourcePath;
		FString VariantPaths[4];
	};
	struct FAsyncAuthoredSurfaceTierLoad
	{
		TWeakObjectPtr<UMaterialInterface> Base;
		FAuthoredSurfaceTierSpec Spec;
		TSharedPtr<FStreamableHandle> Handle;
	};
	TMap<FTopLevelAssetPath, FAuthoredSurfaceTierSpec> PendingAuthoredSurfaceTiers;
	TMap<FTopLevelAssetPath, FAsyncAuthoredSurfaceTierLoad> LoadingAuthoredSurfaceTiers;
	TSet<TWeakObjectPtr<UMaterialInterface>> ReadyAsyncAuthoredTierBases;
	uint64 AuthoredSurfaceTierGeneration = 0;
	double LastAsyncTierRefreshSeconds = 0.0;
	bool bAsyncAuthoredSurfaceTiers = false;
	void CompleteAsyncAuthoredSurfaceTierFamily(FTopLevelAssetPath Key);
	bool IsAuthoredSurfaceTierLoading(const UMaterialInterface* Source) const;
	void ResetAsyncAuthoredSurfaceTiers();
	TMap<uint32, TSet<int32>> EnvCellWrappedTextureSlots;
	mutable TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe> SurfaceIdentityRegistry;
	mutable TSharedFuture<TSharedPtr<const AcAssetLibraryPrivate::FAcSurfaceIdentityRegistry, ESPMode::ThreadSafe>> SurfaceIdentityLoadFuture;
	void PollAsyncManifestLoads(bool bRequireReady);
	bool bWorldPresentationHibernated = false;
};
