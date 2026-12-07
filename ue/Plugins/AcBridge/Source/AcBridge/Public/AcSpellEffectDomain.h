#pragma once

#include "AcDomain.h"
#include "AcSpellProjectileRules.h"
#include "Math/Vector2D.h"
#include "AcSpellEffectDomain.generated.h"

struct AcObject;
struct AcParticleEmitterState;
struct FAcNativeParticleEmitter;
struct FAcNativeParticleOwner;
struct FAcSpellProjectileClaim;
struct FStreamableHandle;
class AActor;
class FAcNativeParticleState;
class UAcAssetLibrary;
class UAcBridgeSubsystem;
class UAcEffectsDomain;
class UAcLegacyViewDomain;
class UAcObjectMirror;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;

/**
 * Remastered spell effects (#4742; docs/spell-effects.md). The retail emitters stay the authoritative signal, and with
 * Effects Remastered this domain draws a Remastered look in their place:
 * - projectiles (S1): a war bolt's emitters name a look (FAcSpellProjectileTable) by Setup and emitter: the look's
 *   system along the flight, following the projectile, and its impact system once where its Explode emitters appear;
 * - auras (S3): an emitter that a claimed family's script created (FAcSpellAuraTable, by the creating script,
 *   protocol v166) plays the family's system on the object it landed on, sized to its body, at the spell's level and
 *   in its colour;
 * - the casting windup (S4): a caster's windup emitters (FAcSpellCastingTable, animation hooks claimed by emitter)
 *   play the windup look at the orb in front of their chest, fed from their hands, at the stage reached;
 * - creature effects: the emitters a creature's own looping script creates (FAcCreatureEffectTable, by Setup and
 *   emitter: the Virindi's idle looks) play their look's system on it the same way, for as long as they are about, or,
 *   for a hide-only look, nothing (ac.CreatureEffects; docs/creature-workflow-automation.md, step 9).
 * A projectile's level is its scripts' speed (the play-script-type ring), finer than the script tiers.
 * The Effects domain skips the native emitters this replaces (ReplacesEmitter) and darkens a claimed projectile's own
 * light (ReplacesLights); this domain hides the body of a projectile whose flight it draws.
 * Registered after the Effects domain, whose native census it reads. Presentation only.
 */
UCLASS()
class ACBRIDGE_API UAcSpellEffectDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** True while anything may be replaced: ac.SpellEffects or ac.CreatureEffects on, Effects requested Remastered,
	 *  and the Remastered (not Original) view. */
	bool IsActive() const;
	/** Each kind's switch (ac.SpellEffects, ac.CreatureEffects) on in the Remastered view: what ReplacesEmitter
	 *  claims depends on both, so the Effects domain keys its native presentation on each. */
	bool AreSpellEffectsOn() const;
	bool AreCreatureEffectsOn() const;

	/** True when the native emitter is drawn by this domain instead: its Setup and emitter name a projectile look whose
	 *  system for that phase loaded, or a creature effect look whose system loaded (or that hides only), or its
	 *  creating script an aura look whose system loaded. Reads nothing computed per frame, so the Effects domain,
	 *  ticking first, agrees. */
	bool ReplacesEmitter(const FAcNativeParticleEmitter& Emitter) const;

	/** True while a claimed emitter runs on ObjectId, or once its impact has played (the spent bolt lingers with its
	 *  light on where it struck): its own light stays dark, as the look carries its own. Read by the Effects domain a
	 *  frame behind. */
	bool ReplacesLights(uint32 ObjectId) const;

	/** Load every look's systems again and retire what is drawn, so the next frame places each projectile anew: after
	 *  the table is reloaded (ac.SpellEffectsTableReload). */
	void ReloadLooks();

private:
	/** A projectile in flight: its look's system, placed on the projectile every frame. */
	struct FFlight
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		int32 Look = INDEX_NONE;
		float Level = 0.0f;
		/** Where it was last frame (world cm) and the way it flies, kept while it holds still. */
		FVector LastLocation{FVector::ZeroVector};
		bool bHasLast = false;
		FVector Direction{FVector::ForwardVector};
		FVector Velocity{FVector::ZeroVector};
	};

	/** A projectile this domain has claimed: what its rules decided (FAcSpellProjectileRules), and the flight and
	 *  hidden actor that carry them out. Kept while its object is in the census, and after that for as long as the
	 *  body it hid is still the mirror's (HiddenBody). */
	struct FProjectile
	{
		FAcSpellProjectileRules Rules;
		FFlight Flight;
		/** The actor that was hidden, once there was one: the body stays hidden until the mirror retires it. */
		TWeakObjectPtr<AActor> HiddenBody;
	};

	/** An aura playing on an object for one of a family's scripts: started with the first of the script's emitters,
	 *  played again by a recast (a new emitter instance once it has run a moment), retired when they are gone. */
	/** A creature effect playing on a creature: one per creature and look, while the look's emitters are about. */
	struct FCreatureEffect
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		uint32 OwnerSerial = 0;
	};

	struct FAura
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		uint32 OwnerSerial = 0;
		/** The script's emitter instances seen so far. */
		TSet<uint32> Instances;
		/** When it last started (world seconds). */
		double StartedSeconds = 0.0;
		/** The look's sheen on the body it plays on (AcSpellAuraSheen), and the actor wearing it; unset without one. */
		TWeakObjectPtr<UMaterialInstanceDynamic> Sheen;
		TWeakObjectPtr<AActor> SheenActor;
		/** The body's bones its system is anchored at (AcSpellAuraAnchors), chosen as it starts on AnchorActor; none
		 *  for a body with no skeleton. */
		TArray<int32, TInlineAllocator<8>> AnchorBones;
		TWeakObjectPtr<AActor> AnchorActor;
	};

	/** A sheen playing out on Actor after its aura went with its retail emitters: driven until it is dark
	 *  (AcSpellAuraSheen::Seconds from when its aura started), then taken off. */
	struct FFinishingSheen
	{
		TWeakObjectPtr<UMaterialInstanceDynamic> Sheen;
		TWeakObjectPtr<AActor> Actor;
		double StartedSeconds = 0.0;
	};

	/** One of a caster's hands: the part its hand trail rides, and where it last was from the orb (world axes, cm). */
	struct FWindupHand
	{
		uint32 Part = 0;
		FVector Offset{FVector::ZeroVector};
		bool bKnown = false;
		/** 0..1: how far it feeds the orb; 0 once it is held behind the body. Eased. */
		float Feed = 1.0f;
	};

	/** A caster's windup: the casting table's look, placed at the orb its stage emitters hang at, fed by its hands. */
	struct FWindup
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		uint32 OwnerSerial = 0;
		/** The stage the caster's emitters have reached, and the stage shown, easing toward it: retail adds a stage's
		 *  emitters at once, which drawn as they come would pop the orb from size to size. */
		float TargetStage = 0.0f;
		float ShownStage = 0.0f;
		/** 0..1: fades in while the windup runs and out from its release (its emitters stop) or its end. */
		float Fade = 0.0f;
		/** The newest stage emitter instance seen, and when it came (world seconds). */
		uint32 NewestInstance = 0;
		double LastNewSeconds = 0.0;
		/** The newest running hand trail seen on the caster: one newer, with no windup stage and no windup animation,
		 *  is a cast with the gesture alone. */
		uint32 NewestHand = 0;
		/** A cast with no windup (a level I spell, or a self spell cast at once at any level): the look is placed
		 *  between the hands for the gesture and draws only its stars, and LastNewSeconds is when the gesture began. */
		bool bGesture = false;
		/** Not yet released: held until its bolt launches beside it, or a while after the last new stage emitter. */
		bool bRunning = false;
		/** Its bolt has launched: the orb hands over to it. */
		bool bLaunched = false;
		/** The first part of its cast gesture (the cast, before the recovery), by its animation and high frame, once the
		 *  caster has been seen in it (CastAnim 0 before); and whether that part has ended: the spell has landed. */
		uint32 CastAnim = 0;
		int32 CastHighFrame = 0;
		bool bLanded = false;
		/** It has let go (its bolt launched, or its hold ran out), when (world seconds), and the colour it flushes to:
		 *  the bolt's, else its own edge colour. */
		bool bReleased = false;
		double ReleaseSeconds = 0.0;
		FLinearColor ReleaseTint{FLinearColor::White};
		/** ReleaseTint is its bolt's own colour (a look the projectile table names), not the edge colour for want of one. */
		bool bBoltColour = false;
		FLinearColor EdgeTint{FLinearColor::White};
		/** The caster's windup animation has been seen: the charge follows its frame, not the stage emitters. */
		bool bAnimated = false;
		/** How far the windup animation has gone (0..1 of its tenth stage's reach), the furthest it went, and how far
		 *  its hands have come back down into the orb since (0..1): the compression before the throw. */
		float Charge = 0.0f;
		float MaxCharge = 0.0f;
		float Compress = 0.0f;
		/** Where the orb is (world cm), for the bolt that launches from it. */
		FVector Orb{FVector::ZeroVector};
		/** Where the orb is from its hook (world axes, cm): zero through the windup, between the hands through the
		 *  cast gesture, eased. */
		FVector OrbOffset{FVector::ZeroVector};
		/** Its hands, each kept to its own part (the lower part first), so each keeps its own path. */
		FWindupHand Hands[2];
	};

	bool HasProjectileSystem(const FAcSpellProjectileClaim& Claim) const;
	/** Its creating script is a family's whose aura system loaded. */
	bool ClaimsAuraEmitter(const FAcNativeParticleEmitter& Emitter) const;
	/** It is one of the windup's own emitters or the hand trail, and the windup system loaded. */
	bool ClaimsWindupEmitter(const AcParticleEmitterState& Emitter) const;
	/** Start or keep ObjectId's windup while its stage emitters run: the stage reached, white or purple, the hands;
	 *  ObjectId goes into OutSeen. A caster with no windup stage whose hand trail runs under a cast gesture (a level I
	 *  spell, or a self spell cast at once) gets the look's stars alone, between the hands, until the spell lands. */
	void PresentWindup(uint32 ObjectId, const FAcNativeParticleOwner& Owner, const FAcFrameContextV2& Ctx,
		TSet<uint32>& OutSeen);
	/** Ease every windup's stage and fade by Dt; one that has faded out after its release or its end goes. */
	void FadeWindups(const TSet<uint32>& Seen, float Dt, double Now);
	/** A bolt set off at Location, of projectile look Look or INDEX_NONE for a spell no look draws: the running windup
	 *  whose orb is within ReachCm hands over to it, flushing the look's colour (its own edge colour without one). One
	 *  that already let go without a colour takes the look's when it comes. */
	void LaunchWindupNear(const FVector& Location, int32 Look, double Now, double ReachCm);
	/** Hand each windup over to a projectile whose Launch script has played beside it, once that projectile can be
	 *  placed: every spell's bolt, whether or not a look draws it. */
	void HandOverToLaunches(const FAcFrameContextV2& Ctx, const FAcNativeParticleState& NativeCensus);
	/** Follow the caster's windup animation (the casting table's) into Windup's charge and compression. */
	static void FollowWindupAnimation(const AcObject& Caster, FWindup& Windup);
	/** Read the play-script-type ring: each projectile's Launch and Explode speed (the server's spell level, 0 for
	 *  level I to 1 for VI and above, in steps of 0.2) by object. */
	void ReadScriptSpeeds(const FAcFrameContextV2& Ctx);
	/** ObjectId's spell level from its scripts' speed, else Fallback (its claim's script tier). */
	float GetProjectileLevel(uint32 ObjectId, float Fallback) const;
	/** The emitter's Setup and emitter name a creature effect look that draws (its system loaded) or hides only. */
	bool ClaimsCreatureEmitter(const AcParticleEmitterState& Emitter) const;
	/** Effects requested Remastered in the Remastered view; each kind's own switch is checked on top. */
	bool IsRemasteredView() const;
	/** Start or keep the creature effects of ObjectId's claimed emitters; their keys go into OutSeen. */
	void PresentCreatureEffects(uint32 ObjectId, const FAcNativeParticleOwner& Owner, TSet<uint64>& OutSeen);
	static void RetireCreatureEffect(FCreatureEffect& Effect);
	/** Start, replay or keep the auras of ObjectId's claimed scripts; their keys go into OutSeen. */
	void PresentAuras(uint32 ObjectId, const FAcNativeParticleOwner& Owner, const FAcFrameContextV2& Ctx,
		TSet<uint64>& OutSeen);
	/** System on Actor, at its feet, sized to its body (its drawn bounds), or to SizeCm (height, radius at scale 1:
	 *  a remastered creature's drawn body is not its actor's); null when it has no root. */
	UNiagaraComponent* SpawnAura(AActor& Actor, UNiagaraSystem& System, float Level, const FLinearColor& Tint,
		const FVector2f* SizeCm = nullptr) const;
	static void RetireAura(FAura& Aura);
	/** Keep Aura's sheen (Material) on Actor's meshes while it plays, AgeSeconds since it started: made in Tint at
	 *  Level on first use (bLaidOver: a surface's colour, not a light's), taken off once it has played out. Called for the newest aura on a body only, which takes
	 *  the body from another aura's sheen. */
	void PresentAuraSheen(FAura& Aura, AActor& Actor, UMaterialInterface& Material, const FLinearColor& Tint,
		float Level, bool bLaidOver, float AgeSeconds) const;
	static void ClearAuraSheen(FAura& Aura);
	/** Aura is going with its retail emitters: its sheen, if it wears one, plays out on its own (FinishingSheens),
	 *  as what its system has in the air does. Retail's emitters end to the frame; a sheen cut with them popped off
	 *  the body mid-fade. */
	void LetAuraSheenFinish(FAura& Aura);
	/** Drive the sheens playing out, and take off those that are done or whose body is gone. */
	void TickFinishingSheens(double Now);
	/** Where ObjectId's projectile is (world transform): its mirrored actor, or the client's pose of Emitter. */
	bool GetProjectileTransform(uint32 ObjectId, const AcParticleEmitterState& Emitter, const FAcFrameContextV2& Ctx,
		FTransform& OutTransform) const;
	void PresentFlight(FFlight& Flight, int32 Look, float Level, const FTransform& Transform,
		const FAcFrameContextV2& Ctx, float Dt);
	/** False when the impact could not be spawned. */
	bool PlayImpact(int32 Look, float Level, const FTransform& Transform, const FFlight& Flight,
		const FAcFrameContextV2& Ctx);
	static void RetireFlight(FFlight& Flight);
	/** Hide ObjectId's mirrored actor, or show it again, as its rules say (FAcSpellProjectileRules::WantsBodyHidden).
	 *  Asked every frame while hidden, as the actor can come after the census names the projectile. */
	void HideBody(uint32 ObjectId, FProjectile& Projectile, bool bHide) const;
	/** Destroy the impacts that have played out, or every one when bAll. */
	void RetireImpacts(double Now, bool bAll);
	void ReleaseAll();
	void LoadLookAssets();
	void ResetLookAssetState();
	void StartAsyncLookAssetPrewarm();
	void FinalizePrewarmedLookAssets();
	void CancelLookAssetPrewarm();
	void EnsureProjectileLookLoaded(int32 Look, bool bImpact);
	void EnsureAuraLookLoaded(int32 Look);
	void EnsureWindupLoaded();
	void EnsureCreatureLookLoaded(int32 Look);

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;
	/** Indexed by look; null where a look's flight system did not load (its projectiles stay retail). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> FlightSystems;
	/** Indexed by look; null where it has no impact system or it did not load (the impact stays retail). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> ImpactSystems;
	/** Indexed by aura look (FAcSpellAuraTable); null where its system did not load (the aura stays retail). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> AuraSystems;
	/** Indexed by aura look; null where it has no sheen or it did not load (the aura plays without one). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> AuraSheens;
	/** The windup look (FAcSpellCastingTable); null when it did not load (every windup stays retail). */
	UPROPERTY(Transient)
	TObjectPtr<UNiagaraSystem> WindupSystem = nullptr;
	/** Keyed by caster object id. */
	TMap<uint32, FWindup> Windups;
	/** The last Launch or Explode speed played on an object (0..1), and when it arrived (world seconds): kept a while
	 *  after, as the event can come before the census sees the projectile. */
	TMap<uint32, TPair<float, double>> ScriptSpeeds;
	/** Objects whose Launch script has played (a spell's projectile setting off) and that no windup has been matched
	 *  to yet, by object: when it played (world seconds). */
	TMap<uint32, double> PendingLaunches;
	/** The play-script-type ring's cursor; ~0 until the first read baselines it. */
	uint32 ScriptTypeLastSeq = ~0u;
	/** Indexed by creature effect look (FAcCreatureEffectTable); null where it hides only or did not load. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> CreatureSystems;
	TArray<bool> FlightLoaded;
	TArray<bool> ImpactLoaded;
	TArray<bool> AuraLoaded;
	TArray<bool> CreatureLoaded;
	bool bWindupLoaded = false;
	bool bLookPrewarmRequested = false;
	TSharedPtr<FStreamableHandle> LookPrewarmHandle;
	/** Keyed by object id << 32 | script; dropped with the projectiles on a census epoch change. */
	TMap<uint64, FAura> Auras;
	TArray<FFinishingSheen> FinishingSheens;
	/** Keyed by object id << 32 | creature effect look; dropped likewise. */
	TMap<uint64, FCreatureEffect> CreatureEffects;
	/** Keyed by object id, within the census epochs below: a change of either drops every projectile. */
	TMap<uint32, FProjectile> Projectiles;
	uint32 CensusBridgeEpoch = 0;
	uint32 CensusParticleEpoch = 0;
	/** Impacts playing, and when each started (world seconds): each is destroyed AcSpellImpactSeconds after, as an
	 *  impact system need not finish on its own. */
	TArray<TPair<TWeakObjectPtr<UNiagaraComponent>, double>> Impacts;
};
