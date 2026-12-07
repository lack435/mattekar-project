#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "AcParticleFacing.h"
#include "AcParticlePresentation.h"
#include "AcParticles.generated.h"

struct FAcNativeParticleEmitter;
struct AcObject;

class UAcAssetLibrary;
class UAcEffectsDomain;

/**
 * One DAT particle emitter definition (client_portal.dat ParticleEmitterInfo, 0x32), plus the
 * CreateParticle hook's attach info -- exported by datpipe export-particles into
 * setup_particles.json. All values are RAW AC data: meters, right-handed Z-up axes, quaternion
 * (w,x,y,z); the component converts to UE space only when writing presentation transforms, with the
 * same C=(x,-y,z) x100 convention the object mirror uses.
 *
 * These drive the runtime visuals the mesh pipeline cannot see: a portal's swirl, a campfire's
 * flame. The per-type formulas and draw modes are checked against the retail executable;
 * reconstructed source is a reference, not proof of equivalence. Lifecycle, material,
 * live-part attachment and distance behavior still have gaps in docs/particle-fidelity.md.
 */
struct FAcEmitterSpec
{
	uint32 GfxId = 0;               // particle mesh (0x01 GfxObj) this emitter spawns
	uint32 EmitterInfoId = 0;       // the ParticleEmitterInfo (0x32) the CreateParticle hook names
	FVector AcOffset = FVector::ZeroVector; // hook offset origin, AC setup-space meters
	FQuat AcRot = FQuat::Identity;          // hook offset orientation, AC (x,y,z,w)
	// DefaultScript records also preserve the RAW part-relative hook frame. AcOffset/AcRot
	// are the root-baked fallback; with both records we can recover the parent part's frame
	// separately. Particle initialization uses hook translation, not hook orientation.
	FVector AcPartOffset = FVector::ZeroVector;
	FQuat AcPartRot = FQuat::Identity;
	bool bHasPartOffset = false;
	// The CreateParticle hook's attach part. DefaultScript emitters (setup_particles.json)
	// carry both frames. Script-event emitters (script_particles.json, v20) already carry the
	// raw part-relative offset in AcOffset. -1 (the DAT's uint -1 "no part", the common case
	// for scripted effects) or a static actor means mount at the object origin (root).
	int32 PartIndex = -1;

	int32 EmitterType = 0;          // 1 = BirthratePerSec, 2 = BirthratePerMeter
	int32 ParticleType = 0;         // ACE ParticleType enum value
	double Birthrate = 0.0;         // PerSec: seconds BETWEEN emissions; PerMeter: meters between
	int32 MaxParticles = 0;
	int32 InitialParticles = 0;
	int32 TotalParticles = 0;       // 0 = unlimited
	double TotalSeconds = 0.0;      // 0 = forever
	double Lifespan = 0.0;
	double LifespanRand = 0.0;
	FVector OffsetDir = FVector::ZeroVector;
	float MinOffset = 0.0f, MaxOffset = 0.0f;
	FVector A = FVector::ZeroVector; float MinA = 1.0f, MaxA = 1.0f;
	FVector B = FVector::ZeroVector; float MinB = 1.0f, MaxB = 1.0f;
	FVector C = FVector::ZeroVector; float MinC = 1.0f, MaxC = 1.0f;
	float StartScale = 1.0f, FinalScale = 1.0f, ScaleRand = 0.0f;
	float StartTrans = 0.0f, FinalTrans = 0.0f, TransRand = 0.0f;
	bool bParentLocal = false;

	// Per-object emitter INSTANCE id from the script hook (0 = none). A persistent emitter (see
	// IsPersistent) registers under (object_id, EmitterId) so a StopParticleHook in a later script
	// -- the reform half of a hide/unhide pair, e.g. the recall dissolve -- can end it.
	int32 EmitterId = 0;

	// Persistent = unbounded in BOTH particle count and duration: the emitter runs until
	// its owner stops/destroys it. Canonical static programs retain unbounded definitions.
	bool IsPersistent() const { return TotalSeconds <= 0.0 && TotalParticles <= 0; }
};

/** AC ParticleType values (ACE.Entity.Enum.ParticleType) the update math switches on. */
enum class EAcParticleType : int32
{
	Still            = 1,
	LocalVelocity    = 2,
	ParabolicLVGA    = 3,
	ParabolicLVGAGR  = 4,
	Swarm            = 5,
	Explode          = 6,
	Implode          = 7,
	ParabolicLVLA    = 8,
	ParabolicLVLALR  = 9,
	ParabolicGVGA    = 10,
	ParabolicGVGAGR  = 11,
	GlobalVelocity   = 12,
};

/** An occupied hardware slot before the view applies facing or degrade. */
struct FAcParticleCard
{
	uint32 GfxId = 0;
	FTransform Transform = FTransform::Identity;
	FVector EmitterOrigin = FVector::ZeroVector;
	float Opacity = 0.0f;
};

/**
 * Replays one DAT emitter into lazily pooled, independently sortable particle primitives.
 * Positions/rotations/scales follow the client's particle math; shared per-surface materials
 * consume each primitive's opacity through custom primitive data float 2.
 *
 * Each particle's displacement and selectively local A/B/C parameters are converted into
 * AC world axes at birth. is_parent_local chooses the live or birth parent ORIGIN; turning
 * a parent does not rotate an already-born trajectory again. Only rotating particle types
 * inherit the selected parent rotation before their axis-angle spin and draw-facing policy.
 * The component represents the parent part BEFORE the hook offset, with unit world scale.
 * Every instance is submitted in world space, independent of the component's later motion.
 */
UCLASS()
class ACBRIDGE_API UAcParticleComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UAcParticleComponent();

	/** Configure and start. Mesh/material resolved by the subsystem (manifest-driven). */
	void InitEmitter(const FAcEmitterSpec& Spec, const FAcParticleVisual& InVisual,
		const FTransform& ParentPartRelativeToMount = FTransform::Identity, bool bManaged = false,
		uint32 ParentCellId = 0);
	/** Program-owned emitters advance exactly once, between script and delayed-call phases. */
	void AdvanceManaged(float DeltaTime, bool bCellEligible, bool bExamination);
	/** True while a hidden update only shifts retained ages (retail's immortal-stamp path):
	 *  persistent and still occupied or emitting. Such an update is additive in elapsed time,
	 *  so an owner may defer it and apply the whole hidden interval at once. A finite or
	 *  drained emitter still ages, admits, or retires per update and cannot be deferred. */
	bool SuspendsAgeWhileHidden() const { return Spec.IsPersistent() && (!bStopped || NumAlive > 0); }
	/** True when the presentation distance cap hides this emitter from InCamPos. OutSlackCm receives
	 *  how far the camera can move before the emitter could come back into range (negative while in
	 *  range). Owners sleep on this and the domain wakes them once the camera has moved that far. */
	bool IsBeyondViewDistance(const FVector& InCamPos, float* OutSlackCm = nullptr) const;
	/** The particle view camera: the simulating editor viewport, else the first local player camera.
	 *  The effects domain samples it once per frame for every emitter and sleeping owner; an emitter
	 *  without a domain (isolated worlds) falls back to sampling it itself. */
	static bool SampleViewCamera(const UWorld* World, FVector& OutCamPos);
	/** The live ac.ParticleCullDistanceM value (0 = no extra cap); a change re-evaluates distance sleepers. */
	static float ParticleCullDistanceM();
	/** Expected overlapping quads for the additive gamma-space add: 1 + (alive - 1) * Overlap * share,
	 *  where alive is a per-second emitter's steady population (lifespan / birth interval, capped at
	 *  MaxParticles) or the up-front InitialParticles burst, whichever is larger. Per-meter
	 *  emitters otherwise lay quads along a path, so they count as one. share is how much of that
	 *  population can cover one quad: 1 when quads are born at one point (a flame), falling as
	 *  (r / (r + MaxOffset))^2 when births scatter wider than a quad, with QuadRadiusM = r the
	 *  quad's half-size where its opacity peaks (see PeakOpacityScale). */
	static float AdditiveStackDepth(const FAcEmitterSpec& InSpec, float Overlap, float QuadRadiusM);
	/** The scale a particle has where it is most opaque: its start scale when it fades out, its
	 *  final scale when it fades in, their mean when its translucency is constant. */
	static float PeakOpacityScale(float StartScale, float FinalScale, float StartTrans, float FinalTrans);
	void InvalidateVisual();
	/** A private viewer (a character preview stage's scene capture): an emitter seen only through it faces,
	 *  culls and picks its detail against that view, at full detail, never against the world's camera,
	 *  which stands a kilometre from the stage. Null (or a destroyed viewer) returns it to the world's camera. */
	void SetPrivateViewer(const USceneComponent* InViewer) { PrivateViewer = InViewer; }
    /** Authored static fixtures replace drawing while the source program still simulates. */
    void SetPresentationReplaced(bool bReplaced) { bPresentationReplaced = bReplaced; }
	void SetScenePresentationEnabled(bool bEnabled) { bScenePresentationEnabled = bEnabled; }
	/** A retail glow card or a fixture's halo (AcParticleGlowCard.h), or a haze card (AcParticleHazeCard.h),
	 *  draws as its toggle and rendition decide, whatever the fixture's own presentation asks of its other emitters. */
	void SetRetailCardReplaced(bool bReplaced) { bRetailCard = true; bRetailCardReplaced = bReplaced; }
    bool IsEmitting() const { return !bStopped; }
	/** An exterior fixture dark by day (#3010) hides its flame while the program still simulates,
	 *  so it relights at dusk mid-cycle instead of restarting. */
	void SetScheduleDark(bool bDark) { bScheduleDark = bDark; }
	/** Emitting and not dark by day: what an authored flame replacing this emitter should follow. */
	bool IsLit() const { return !bStopped && !bScheduleDark; }
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	/** Stable simulation-slot diagnostics, independent of the pooled rendering representation. */
	int32 GetParticleSlotCount() const { return Particles.Num(); }
	/** Particles alive now, drawn or not. */
	int32 GetLiveParticleCount() const { return NumAlive; }
	/** The live particles weighed by WeightOfAge (their life so far, 0..1), summed: how much of a burst still burns. */
	float SumLiveParticles(TFunctionRef<float(float Age)> WeightOfAge) const;
	const UAcParticlePrimitive* GetParticlePrimitive(int32 Index) const;
	bool GetParticleTransform(int32 Index, FTransform& OutTransform) const;
	/** The live cards within view distance; bAnyDistance (an examination program, such as a sky root) skips that cap. */
	void VisitDrawableCards(const FVector& Camera, bool bAnyDistance, TFunctionRef<void(const FAcParticleCard&)> Visit) const;
	/** The actually executed slot state, used by the in-process native backend's existing census consumers. */
	void SampleNativeEmitter(const AcObject& Object, const FTransform& Root, FAcNativeParticleEmitter& Out) const;

	/** Destroy once stopped and empty. Program-managed emitters also use this so their
	 *  owner table releases completed instances. An unbounded emitter still requires Stop
	 *  or owner destruction; this flag does not impose a lifetime. Set BEFORE InitEmitter. */
	bool bDestroyWhenDone = false;
	/** Source geyser role: 0=ordinary effect, 1=jet, 2=base mist (the steam geyser mound),
	 *  FireBurstRole (the fire geyser's burst, #3708). Remastered Effects only; visual only. */
	uint8 GeyserRole = 0;
	static constexpr uint8 FireBurstRole = 3;
	/** A fire burst out of a dungeon's rock, not a chimney or an open-air vent: superheated gas, hotter and
	 *  nearly smokeless (AcFireBurst's Vent). Set with GeyserRole. */
	bool bVentBurst = false;

	/** Apply the GfxObj's authored draw policy before InitEmitter. Geometry alone does not
	 *  determine facing: fixed, full-facing, and local-axis-facing meshes all exist. */
	void SetDrawPolicy(const FAcParticleDrawPolicy& InPolicy, UAcAssetLibrary* InAssets = nullptr);

	/** Safety cap for PERSISTENT (unbounded) emitters that run until a StopParticle event: if that
	 *  event is never delivered (object despawned mid-effect, dropped event) the emitter would emit
	 *  forever. When > 0, the emitter auto-Stops after this many seconds. 0 = no cap (bounded
	 *  emitters, which finish on their own). Set BEFORE InitEmitter. */
	float MaxLifetimeSeconds = 0.0f;

	/** Stop EMITTING new particles; the already-spawned ones live out their lifespan and fade
	 *  (the StartTrans->FinalTrans ramp), then the component self-destructs if bDestroyWhenDone.
	 *  This is the graceful teardown the client uses -- an anim's StopParticle hook or the
	 *  owning clip ending should FADE the effect out, NOT cut it mid-flight (which is what a
	 *  hard DestroyComponent did: the cast's sparkle vanished instantly at cast end instead of
	 *  trailing off). Idempotent. */
	void Stop();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	friend class FAcParticleVisibilityLifecycleTest;
	friend class FAcParticleDegradeComponentTest;
	friend class FAcStaticParticleProgramTest;
	friend class FAcStaticParticleSchedulingTest;
	friend class FAcStaticParticleDistanceTest;
	friend class FAcFireplaceFireTest;
	friend class FAcCoalBrazierGameFireTest;
	friend class FAcPropFireTest;
	friend class FAcFlameFixtureTest;
	friend class FAcStaticWeaponElementTest;
	friend class FAcLooseFireTest;
	friend class FAcFixtureFireTest;
	friend class FAcHearthHeldFireTest;
	friend class FAcFireBurstTest;
	friend class FAcContainedWaterTest;
	void AdvanceForView(float DeltaTime, bool bCellEligible = true, bool bExamination = false);
	friend class UAcStaticParticleComponent;
	bool bIgnoreOwnerHidden = false;
	/** The authored degrade cap (or the Remastered geyser fade end), tightened by ac.ParticleCullDistanceM. */
	float MaximumViewDistanceM() const;
	void AdvanceParticles(float DeltaTime, bool bDraw, const FVector& AirVelocity = FVector::ZeroVector);
	void RecordEmission();
	struct FParticle
	{
		bool bAlive = false;
		double Birth = 0.0;      // emitter-clock seconds
		double Lifespan = 0.0;
		FVector Offset = FVector::ZeroVector; // hook + randomized offset, born in AC world axes
		FVector A = FVector::ZeroVector;      // randomized, selectively rotated at birth
		FVector B = FVector::ZeroVector;
		FVector C = FVector::ZeroVector;
		// Per-particle scale/translucency endpoints, ROLLED ONCE at emit (the client's
		// Particle::Init stores GetRandomStartScale/FinalScale/StartTrans/FinalTrans on the
		// particle; UpdateInstance ramps between the frozen endpoints over life). Rolling per
		// particle -- not reading Spec every frame -- is what gives scale_rand/trans_rand their
		// per-particle variance (ground truth CParticleEmitterInfo::GetRandom* @ 0x517C00+).
		float StartScale = 1.0f, FinalScale = 1.0f;
		float StartTrans = 0.0f, FinalTrans = 0.0f;
		// Parent part frame before the hook, unit scale. World-frozen particles retain this
		// origin/rotation; parent-local particles use the current parent frame at update time.
		FTransform StartParentFrame = FTransform::Identity;
	};

	/** Emission gate: PerSec = Birthrate seconds elapsed; PerMeter = Birthrate meters moved. */
	bool ShouldEmit();
	FVector GetEmitterOriginUe() const;
	void EmitOne();
	static float GetParticleLifeFraction(const FParticle& Particle, float Age);
	FTransform EvaluateSimulationTransform(const FParticle& Particle, float Age, float Scale) const;
	void UpdateInstance(int32 Index, const FParticle& P, const FVector& AirVelocity = FVector::ZeroVector);
	/** Hide a dead slot; retain its primitive for the next birth. */
	void HideInstance(int32 Index);

	FAcEmitterSpec Spec;
	FAcParticleDrawPolicy DrawPolicy;
	TWeakObjectPtr<UAcAssetLibrary> Assets;
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	FAcParticleViewSettings ViewSettings;
	TArray<uint32> SelectedGfxIds;
	TArray<FParticle> Particles;
	UPROPERTY(Transient)
	FAcParticleVisual Visual;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> GeyserMaterial;
	bool bGeyserVisualActive = false;
	float GeyserViewOpacity = 1.0f;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcParticlePrimitive>> Primitives;
	double Clock = 0.0;          // emitter-local time (seconds since InitEmitter)
	double LastEmit = 0.0;
	FVector LastEmitLoc = FVector::ZeroVector; // world loc (UE cm) at last emit -- BirthratePerMeter gate
	bool bHasLastEmitLoc = false;              // false until the first sample (no delta yet)
	// Camera position sampled once per tick, so UpdateInstance faces each billboard sprite at the
	// camera without a per-particle controller lookup. (Spherical billboard needs only the point.)
	FVector CamPos = FVector::ZeroVector;
	bool bCamValid = false;
	TWeakObjectPtr<const USceneComponent> PrivateViewer;
	int32 TotalEmitted = 0;
	int32 NumAlive = 0;
	// Retail admission can count a hidden finite emission without occupying a slot.
	int32 NumAdmitted = 0;
	bool bStopped = false;
	bool bScenePresentationEnabled = true;
    bool bPresentationReplaced = false;
	bool bRetailCard = false;
	bool bRetailCardReplaced = false;
	bool bScheduleDark = false;
	bool bManagedByProgram = false;
	bool bReceivesAirborneWind = false;
	FRandomStream Rand;
};
