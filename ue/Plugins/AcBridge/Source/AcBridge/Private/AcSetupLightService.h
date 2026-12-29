#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "AcSetupLightService.generated.h"

class AActor;
class ULightComponent;
class UAcAssetLibrary;
namespace AcFixtureLight { struct FProfile; }

/**
 * AcObjectMirror setup-light spawning and live ac.Light* CVar re-application,
 * extracted from UAcEffectsDomain as an owned implementation detail. It owns the
 * spawned-light registry and the per-CVar latches: it spawns point/spot/directional
 * light components from an actor's setup light defs, applies the fixture-housing
 * treatment, and re-applies intensity/radius/falloff/flicker on live CVar or
 * exposure changes. The owning domain supplies the asset library and still manages
 * the per-object setup-light components (SetLightHook visibility toggles, teardown),
 * routing their fixture treatment through this service.
 */
UCLASS()
class UAcSetupLightService final : public UObject
{
	GENERATED_BODY()

public:
	/** Bind the asset library the service reads setup light defs from. */
	void Initialize(UAcAssetLibrary* InAssets) { Assets = InAssets; }
	/** Bind the streamer whose cells a placed light's SourceCellId names. A whole-room Olthoi remaster
	 *  shown in that cell owns its lighting, so the light goes dark unless a remastered owner claims it
	 *  (AcOlthoiWholeRoom, #4225). Unbound, no light is retired. */
	void BindStreamer(const class UAcWorldStreamer* InStreamer);

	// bOutdoor selects ac.LightIntensityScaleOutdoor (outdoor landcell objects and landscape
	// building/scenery setups, except statics standing inside a building cell) over
	// ac.LightIntensityScale; interior lights take the
	// ac.DungeonLight* overrides while the player is in a dungeon. See the cvar comments.
	// An outdoor fixture light follows the exterior night schedule (#3010); a light a creature
	// carries (bCreatureLight) never does. SourceCellId is the interior cell a static placement
	// stands in (0: outdoors, or not a static placement), which a cell's presentation reads (#4225).
	// PlacementModelId is the model the actor places when it is not SetupId: a bare part lit as its
	// setup (AcAuthoredProp::EffectsSetup, #4427). Its lights then stand where that setup's origin
	// would (UAcAuthoredPropComponent::RestingMount), and its remastered replacement is looked up
	// under the part. 0: the actor places SetupId.
	void AttachSetupLights(AActor* Actor, uint32 SetupId, bool bActive,
		TArray<TWeakObjectPtr<ULightComponent>>* OutComponents, bool bOutdoor,
		bool bFixtureHousing, bool bCreatureLight = false, uint32 SourceCellId = 0,
		uint32 PlacementModelId = 0);

	/** Diagnostics (ac.OlthoiLights): one line per registered light standing in each of Cells,
	 *  with its setup, place, colour, current intensity and reach, and what claims it. */
	void DescribeCellLights(const TSet<uint32>& Cells, TMap<uint32, TArray<FString>>& OutLines) const;

	/** The rules for a flying object's lights, once per attachment: an object can have its lights before it first reads as
	 *  a missile. They take part in LimitMissileShadows, and they lose their mirror highlight: on water and wet ground
	 *  each showed as a blown-out ball beside the projectile (#10266). They light their surroundings as before. */
	void ApplyMissileRules(bool bMissile, const TArray<TWeakObjectPtr<ULightComponent>>& Lights, bool& bInOutApplied);
	/** Hold the shadows of a flying object's lights to ac.MissileLightShadows: a volley or ring of
	 *  projectiles would otherwise redraw every light's shadows, in all directions, every frame (#10199). */
	void LimitMissileShadows(const TArray<TWeakObjectPtr<ULightComponent>>& Lights);

	/** Re-apply the ac.Light* CVars to already-spawned lights; prune despawned. */
	void UpdateSpawnedLights();

	/**
	 * Enroll an authored flame fixture's light in the shared lighting/flicker policy for its
	 * placement: the outdoor policy when bOutdoor, else the interior one (#3768). SetupId, when given,
	 * is the fixture whose remastered light look (AcFire::FindLightLook) it takes while its fire burns.
	 * Look, when given, is the light's own look (a static AcFixtureLight profile), which it keeps
	 * whenever no fire or lamp look applies. Place the light first: a look that moves the emitter
	 * returns it to the relative location it had when enrolled.
	 */
	void RegisterAuthoredLight(class UPointLightComponent& Light, const FLinearColor& Color, bool bOutdoor,
		float RangeMeters = 7.5f, uint32 SetupId = 0, const AcFixtureLight::FProfile* Look = nullptr);

	/**
	 * Apply (or, when bActive is false, restore) the fixture-housing treatment on one
	 * owner actor. Routed here by the domain's SetLightHook transition path so the
	 * treatment tracks a lamp lit/extinguished at runtime. An exterior lamp's glow also
	 * follows its night schedule (#3010).
	 */
	void ApplyFixtureHousingTreatment(AActor* Actor, bool bActive);
	/** The same for an actor whose own setup lights are enrolled as a fixture's, by whether they are lit now. */
	void RefreshFixtureHousing(AActor& Actor);

	/** Whether AttachSetupLights saw this actor as an outdoor placement (its bOutdoor). */
	static bool IsOutdoorPlacement(const AActor& Actor);
	/** Whether trees hold still in the shadows of a world portal's lights (ac.LightStillTreeShadows). */
	static bool HoldsPortalTreeShadows();
	/** Re-mark a mirrored object that moved between an env cell and the outdoors (#4596). */
	static void SetOutdoorPlacement(AActor& Actor, bool bOutdoor);
	/** Whether AttachSetupLights saw this actor as a placement at all: a static or a mirrored object, not an
	 *  env cell's room geometry. */
	static bool IsPlacement(const AActor& Actor);
	/** A fire, authored replacement or world portal joined or left an actor: the owner parts the lights read are
	 *  gathered again on the next update. Those three components call it when created and when destroyed. */
	static void NoteOwnerPartsChanged();

	/** Whether a fixture's own light (not a bare light marker) stands within RadiusCm of Location. */
	bool HasFixtureLightNear(const FVector& Location, float RadiusCm) const;

	/** Clear the spawned-light registry and re-seed the CVar latches (bridge loss). */
	void Reset();

	/** Shift+Pause flips ac.RetailLightShape (A/B review, development builds only). */
	static void PollReviewHotkey(class UWorld* World);

private:
	friend class FAcStandingLanternTest;
	friend class FAcStoneBrazierTest;
	friend class FAcCoalBrazierTest;
	friend class FAcSquareCoalPitLightTest;
	friend class FAcOlthoiAcidBasinTest;
	friend class FAcOlthoiLightOrganTest;
	friend class FAcOlthoiWholeRoomLightTest;
	friend class FAcTorchLightLifecycleTest;
	friend class FAcBareFixtureLightTest;
	friend class FAcRetiredMarkerLightTest;
	friend class FAcMissileLightShadowTest;
	/** Whether World Art is Remastered in Owner's world (a test can pin it: a test world has no rendition subsystem). */
	bool IsWorldArtRemastered(const AActor& Owner) const;
	TOptional<bool> WorldArtRemasteredForTesting;
	enum class EDungeonTreatment : uint8 { Unchanged, Retired, DiffuseFill };
	struct FSpawnedLight
	{
		TWeakObjectPtr<ULightComponent> Light;
		float BaseIntensity = 0.0f;
		float BaseRangeM = 0.0f;
		bool bLocal = false;
		bool bOutdoor = false;
		// Owner is a fixture (world static / non-creature placed object) eligible for the
		// housing treatment; lets UpdateSpawnedLights re-apply/restore it on live cvar flips.
		bool bFixtureHousing = false;
		// Flame-colored (R > G > B) local light with a visible source, eligible for the
		// ac.LightFlicker wobble; cool lights (portals, magic) and mesh-less markers stay
		// steady. Phase decorrelates neighboring flames.
		bool bWarm = false;
		float FlickerPhase = 0.0f;
		// Round-robin slot assigned at spawn (issue #1269): stable across RemoveAtSwap pruning,
		// unlike the registry index, so a light's write cadence never depends on prune order.
		uint32 FlickerSlot = 0;
		// Visibility seen on the previous update; a hidden-to-visible transition (SetLightHook
		// relighting a lamp) forces a write so the light never shows a stale sample.
		bool bLastVisible = false;
		// Owner's setup is an invisible retail light marker (empty by design); ac.LightMarkers
		// governs whether it lights and shadows.
		bool bMarker = false;
		uint32 SetupId = 0;
		FVector NativeLocation = FVector::ZeroVector;
		FLinearColor NativeColor = FLinearColor::White;
		bool bLampTreatment = false;
		// Exterior fixture light that goes dark by day (#3010): its fixture's point in the dusk
		// window and the lit fraction last written into its intensity.
		bool bExteriorSchedule = false;
		float DuskFraction = 0.0f;
		float ScheduleLit = 1.0f;
		// The fire kit's fire burns on this fixture, so its light takes the kit's look
		// (AcFire::FindLightLook, an AcFixtureLight profile).
		bool bFireTreatment = false;
		// A Remastered world portal's swell on its native light (#3654), last written into its
		// intensity; 1 while the light is anything else.
		float PortalPulse = 1.0f;
		float AcidPulse = 1.0f;
		bool bAcidStyle = false;
		bool bOrganStyle = false;
		bool bMovedMushroomMarker = false;
		// A retail light marker hanging in front of a Town Network sign is dimmed so the sign reads
		// (AcTownNetworkScrolls::LampScale); the factor last written into its intensity.
		float SignLamp = 1.0f;
		// A retail setup light placed in a room (AttachSetupLights), which takes ac.RetailLightShape;
		// an authored light (RegisterAuthoredLight) keeps what it was given.
		bool bRetailShape = false;
		// Last seen: the owner draws a remastered replacement or a burning fire kit, which keeps the
		// ac.Light* policy under retail's room lighting.
		bool bDrawnRemastered = false;
		// Last seen: an open fire burns on the owner in a dungeon, so its light colour is deepened.
		bool bOpenFire = false;
		// Last seen: a remastered torch takes the shared amber colour and luminance compensation.
		bool bWarmTorch = false;
		// An authored light's own look (RegisterAuthoredLight), kept whenever no fire or lamp look applies.
		const AcFixtureLight::FProfile* AuthoredLook = nullptr;
		// The interior cell the placement stands in (AttachSetupLights' SourceCellId); 0 for none.
		uint32 SourceCellId = 0;
		// Last treatment written, so a shell or rendition change can restore the original light.
		EDungeonTreatment DungeonTreatment = EDungeonTreatment::Unchanged;
		// The model the owner places when it is not SetupId: the bare part lit as that setup (#4427), under
		// which its remastered replacement is drawn. 0: SetupId.
		uint32 PlacementModelId = 0;
		uint32 ReplacementModelId() const { return PlacementModelId ? PlacementModelId : SetupId; }
		// Where SetupId's origin stands on the owner's root (UAcAuthoredPropComponent::RestingMount of the bare
		// part): a profile's setup-relative emitter is placed through it.
		FTransform SetupOrigin = FTransform::Identity;
		// Time-sliced treatment (#4568): whether the light has derived its treatment once, whether its look
		// moves every frame (a portal swell, an acid basin, the light organ, a mushroom underlight) so it
		// derives every update, and the base intensity its last derivation wrote, which flicker rides on
		// between derivations.
		bool bDerived = false;
		bool bLiveLook = false;
		float Intensity = 0.0f;
		// The owner's placement tags as of PlacementRevision: they are read again only when some actor's changed.
		uint32 PlacementRevision = 0;
		bool bPlacement = false;
		bool bOutdoorPlacement = false;
		// Whether its owner is a world portal, as of the last derivation.
		bool bWorldPortal = false;
		/** Whether the light's owner stands outdoors now; a light on no placement keeps its spawn-time flag. */
		bool StandsOutdoors(const ULightComponent& OwnLight);
		// The exposure compensation and glow gain this light and its housing were last written with.
		float AppliedGlowExposureComp = -1.0f;
		float AppliedGlowGain = -1.0f;
		// The effective fixture-shadow bound (meters) last applied to this light's housing (#9847).
		float AppliedFixtureShadowM = -1.0f;
		/**
		 * Whether to write the light and its housing for the exposure and glow gain now: interior light and housing
		 * glow are exposure-compensated, and the glow is gained at night. Both move a hair every frame through dawn
		 * and dusk (#9691), so a light follows on its own derivation turn, or at once when more than a percent off.
		 */
		bool FollowGlow(float ExposureComp, float Gain, bool bOnTurn);
	};
	/**
	 * A whole-room Olthoi remaster retires unclaimed lights. A dressing can also retire or soften a bare marker
	 * under Remastered World Art. CellOwnsLighting caches the whole-room check per cell for one update.
	 */
	EDungeonTreatment ResolveDungeonTreatment(const FSpawnedLight& Entry, const AActor* Owner, bool bClaimed,
		TMap<uint32, bool>& CellOwnsLighting) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	TWeakObjectPtr<const class UAcWorldStreamer> Streamer;

	TArray<FSpawnedLight> SpawnedLights;
	/** A flying object's light that would cast shadows, and whether it has been told if it may. */
	struct FMissileLight
	{
		TWeakObjectPtr<ULightComponent> Light;
		bool bDecided = false;
	};
	TArray<FMissileLight> MissileLights;
	/** Give the free shadows to the nearest lights that just lit. A lit light keeps the decision, so its shadow does not
	 *  pop in mid-flight; one that went dark, or whose shadow policy changed, is decided anew. */
	void DecideMissileShadows();
	/** Apply the shadow policy to a light again, after the marker setting or its day schedule changed. */
	void ReapplyLightShadowing(const FSpawnedLight& Entry, ULightComponent& Light);
	float LastLightIntensityScale = -1.0f;
	float LastLightIntensityScaleOutdoor = -2.0f; // -1 is a valid value (follow), so seed below it
	float LastLightRadiusScale = -1.0f;
	float LastLightRadiusMaxM = -1.0f;
	float LastLightFalloffExp = -1.0f;
	float LastLightSourceRadius = -1.0f;
	float LastLightFixtureEmissive = -1.0f;
	float LastLightFixtureShadowMaxBoundsM = -1.0f;
	/** The configured gate, which also bounds the fixture glow; the effective shadow gate above can hide its changes. */
	float LastLightFixtureConfiguredMaxBoundsM = -1.0f;
	float LastLightFlicker = -1.0f;
	// ac.DungeonLight* latches; -1 is a valid value (follow), so seed below it.
	float LastDungeonLightIntensityScale = -2.0f;
	float LastDungeonLightRadiusScale = -2.0f;
	float LastDungeonLightRadiusMaxM = -2.0f;
	float LastLightSourceRadiusInterior = -2.0f;
	float LastDungeonLightSourceRadius = -2.0f;
	float LastDungeonLightFalloffExp = -2.0f;
	bool bLastPlayerInDungeon = false;
	int32 LastLightMarkers = -1;
	float LastSignLampScale = -1.0f;
	bool bLastRetailShapeOn = false;
	float LastRetailLightLevel = -1.0f;
	float LastDungeonRetailLightLevel = -2.0f; // -1 is a valid value (follow), so seed below it
	float LastRetailLightGamma = -1.0f;
	float LastDungeonFlameLightDepth = -1.0f;
	/** Advances once per UpdateSpawnedLights; a warm light is written on the ticks where its
	 *  FlickerSlot matches this modulo ac.LightFlickerStride (issue #1269). */
	uint32 FlickerTick = 0;
	/** The next service's starting DeriveTick, from one counter shared by every service. */
	static uint32 AllocateDerivePhase();
	/** Advances once per UpdateSpawnedLights; a light re-derives its treatment on the ticks where its
	 *  FlickerSlot matches this modulo ac.LightDeriveStride (#4568). Each service starts on its own phase,
	 *  so the many single-light services created together do not all derive on the same update. */
	uint32 DeriveTick = AllocateDerivePhase();
	/** Next FlickerSlot to hand out; consecutive spawns spread evenly across the stride. */
	uint32 NextFlickerSlot = 0;
};
