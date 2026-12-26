#pragma once

#include "AcDomain.h"
#include "AcUiModel.h"
#include "Misc/Optional.h"
#include "AcWeaponElementDomain.generated.h"

struct AcParticleEmitterState;
struct FAcWeaponElementClaim;
struct FStreamableHandle;
class AActor;
class UAcAssetLibrary;
class UAcBridgeSubsystem;
class UAcEffectsDomain;
class UAcLegacyViewDomain;
class UAcObjectMirror;
class UAcSurfaceResponseDomain;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
namespace AcWindWake { struct FState; }

/**
 * Remastered elemental weapon effects (issue #3244; docs/weapon-element-effects.md). A Flaming / Frost / Acid /
 * Lightning weapon's retail emitters stay the authoritative on/off signal; with Effects Remastered this domain draws
 * one authored Niagara system per element along the weapon's blade instead, attached to the mirrored weapon actor so
 * it follows the drawn weapon (including a wielder's re-seating of a held item). The Effects domain skips the native
 * emitters this replaces (ReplacesEmitter). Registered after the Effects domain, whose native census it reads.
 * Each effect also gets the air's velocity at the weapon (User.Wind, #3308) from the wind Weather wrote to
 * MPC_AcWeather and the shelter SurfaceResponse published, both last frame: they tick after this domain and change
 * over seconds. A spell's wake passing the weapon (#4951) stirs it the same way, a frame behind.
 * A system that asks for them is also handed a surface near the tip an arc could land on (User.ArcTarget), where the
 * blade touches a surface (User.Contact) and its wielder's last strike (User.Hit) from the player's own outgoing combat
 * hits (#3276); in missile stance a blow plays on its own where the arrow struck: presentation only.
 */
UCLASS()
class ACBRIDGE_API UAcWeaponElementDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** True while anything may be replaced: ac.WeaponElementEffects on, Effects requested Remastered, and the
	 *  Remastered (not Original) view. */
	bool IsActive() const;

	/** ac.WeaponElementEffects: 0 keeps every retail weapon emitter, static placements' too (A/B review). */
	static bool IsEnabledByConsole();

	/** True when the native emitter (a census row of ObjectId, drawn through OwnerActor) is drawn by this domain
	 *  instead. It reads this frame's settings, state fixed at Initialize and whether the emitter's part already
	 *  has a placed effect, so the Effects domain, ticking first, and this domain agree on the same frame; an
	 *  emitter is claimed only once its part can be placed (its pose names the part, or an effect is already there). */
	bool ReplacesEmitter(uint32 ObjectId, const AcParticleEmitterState& Emitter, const AActor* OwnerActor) const;

	/** A placed effect as review tooling sees it (ac_weapon_fx_shot, ac_weapon_fx_probe). */
	struct FEffectView
	{
		uint32 ObjectId = 0;
		uint32 PartIndex = 0;
		uint8 Element = 0;
		float Strength = 0.0f;
		float Intensity = 0.0f;
		float BladeLengthCm = 0.0f;
		float Roundness = 0.0f;
		/** User.Wind as last set, cm/s in world space. */
		FVector WindCmPerSecond{FVector::ZeroVector};
		TWeakObjectPtr<UNiagaraComponent> Component;
		/** The element's world system beside it (FAcWeaponElementEntry::WorldSystemPath), if it has one. */
		TWeakObjectPtr<UNiagaraComponent> WorldComponent;
		/** The sources in the effect frame (cm), with each one's radius in W (AcWeaponElement::GetOverlayHooks). */
		TArray<FVector4f> Hooks;
		/** The gaps between the weapon's pieces in the effect frame (cm): each gap's start, its end, then its landing
		 *  span's two sides. */
		TArray<FVector3f> Bridges;
	};
	/** The colour ObjectId's effect gives the weapon's own retail lights: its set's tint (the Assault weapons' red
	 *  where retail lights every set blue, #3366), or transparent when it has none and they keep their own. */
	FLinearColor GetLightTint(uint32 ObjectId) const;

	/** True while ObjectId's effect draws the weapon's light itself (AcWeaponElement::ReplacesWeaponLights: hollow's
	 *  crossfading pool), so the weapon's own retail lights stay dark until it goes. */
	bool ReplacesLights(uint32 ObjectId) const;

	/** Raise InOutTranslucency (object id to AC translucency, the client's own) to what each presenting effect's
	 *  element draws its weapon at least (AcWeaponElement::GetWeaponTranslucency: the Hollow weapons' ghost). */
	void RaiseWeaponTranslucency(TMap<uint32, float>& InOutTranslucency) const;

	/** How much fire HolderId holds (#8687): each held fire weapon's showing effect (fire, fireorb) as its intensity times
	 *  its strength, summed over the weapons. 1 for one fire weapon, 2 for two; 0 with none or out of Remastered. */
	float GetHeldFireHeat(uint32 HolderId) const;

	/** Every placed effect, for review tooling. */
	TArray<FEffectView> GetEffectsForTooling() const;

	/** Play the hero moment (User.HeroAt) of ObjectId's effects now, or of every effect for 0, for review and capture:
	 *  fire's and frost's breath at the farthest source. Returns how many effects were asked. */
	int32 PlayHeroMoment(uint32 ObjectId);

	/** Play a strike (User.Hit) on ObjectId's effects now, or on every effect for 0, for review and capture: as if
	 *  the wielder struck a creature an arm's length ahead of them, a critical hit when bCritical. Returns how many
	 *  effects were asked. */
	int32 PlayHit(uint32 ObjectId, bool bCritical);

	/** Load every element's system and overlay again and drop every placed effect, so the next frame classifies each
	 *  weapon anew and places it again: after the element registry and table are reloaded
	 *  (ac.WeaponElementTableReload). */
	void ReplaceAll();

private:
	/** One of a weapon's recent blows, for what is left on a wound (User.RecentHit0..): the creature, the point on its
	 *  bone in that bone's own frame (AcWeaponElementWorld::FStrikeSpot::LocalBone), where that is now (world cm) and
	 *  when it landed (world seconds). */
	struct FRecentBlow
	{
		uint32 TargetId = 0;
		FName Bone;
		FVector LocalBone{FVector::ZeroVector};
		FVector BonePoint{FVector::ZeroVector};
		double Seconds = 0.0;
	};

	struct FPresentation
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		/** The element's world system (#3276), presented beside Component with the same parameters and activated,
		 *  deactivated and retired with it, so the two run one schedule; null when the element has none. */
		TWeakObjectPtr<UNiagaraComponent> WorldComponent;
		/** Whether each component was asleep under scalability at the end of the last tick, so a wake is seen. */
		bool bComponentAsleep = false;
		bool bWorldComponentAsleep = false;
		/** World seconds since which the weapon has shown its element, or negative while it does not: how far a woken
		 *  effect is warmed up (#9748). */
		double ShownSinceSeconds = -1.0;
		/** World seconds before which an effect asleep on screen is not woken again by the domain. */
		double NextWakeSeconds = 0.0;

		/** Call Function on each live component: the element's system, then its world system. */
		template <typename FunctionType>
		void ForEachComponent(FunctionType&& Function) const
		{
			for (const TWeakObjectPtr<UNiagaraComponent>& Each : {Component, WorldComponent})
			{
				if (UNiagaraComponent* Live = Each.Get())
				{
					Function(*Live);
				}
			}
		}
		TWeakObjectPtr<AActor> Actor;
		uint8 Element = 0;
		uint32 SetupId = 0;
		TArray<FVector> SolvedHooksCm;
		float Intensity = 0.0f;
		/** User.Strength: 1 for the full effect, less for a weapon whose retail effect is only the glow card. */
		float Strength = 0.0f;
		/** User.Tint as last set: the row's colour, or transparent for the system's own. */
		FLinearColor Tint{FLinearColor::Transparent};
		bool bTintSet = false;
		float BladeLengthCm = 0.0f;
		/** 0 for a flat blade, 1 for a round head or shaft, from the solved half-extents. */
		float Roundness = 0.0f;
		/** User.Wind as last set (cm/s, world space). */
		FVector Wind{FVector::ZeroVector};
		/** The blade's hooks for the overlay (AcWeaponElement::GetOverlayHooks): effect frame, radius in W. */
		TArray<FVector4f> OverlayHooks;
		/** The blade's profile for the overlay (AcWeaponElement::GetOverlayProfile): effect frame. */
		TArray<FVector4f> OverlayProfile;
		/** The gaps between the weapon's pieces, for tooling: per gap FBlade's BridgeStarts, BridgeEnds, BridgeLefts,
		 *  BridgeRights. */
		TArray<FVector3f> Bridges;
		/** The Remastered payload whose mesh the blade was solved and the gaps found on, or empty for the Classic mesh:
		 *  a weapon whose replacement starts or stops showing is solved again. */
		FString BridgePayload;
		/** The element's overlay on the weapon's own meshes (frost's hoarfrost, acid's wet coat); the meshes' overlay
		 *  slots keep it alive. */
		TWeakObjectPtr<UMaterialInstanceDynamic> Overlay;
		/** The effect's world transform when the overlay was last driven and the contact last found: neither is read
		 *  again until the blade moves AcBladeSettleCm or turns AcBladeSettleDegrees from it, as an idle wielder's
		 *  sway moves it a hair every frame. Unset until read, and again whenever the blade is solved anew. */
		TOptional<FTransform> ReadFrame;
		/** What the overlay was last driven with besides the frame; false until it is driven. */
		bool bOverlayDriven = false;
		float OverlayIntensity = 0.0f;
		float OverlayStrength = 0.0f;
		FLinearColor OverlayTint{FLinearColor::Transparent};
		/** User parameters as last sent to both components; an unchanged one is not sent again. Niagara's SetVariable
		 *  searches the component's override store on every call, and most weapons in a crowd hold still values: a
		 *  blow is only ever reported for the player's own (#4568). */
		TOptional<float> SentIntensity;
		TOptional<FVector> SentWind;
		TOptional<float> SentGround;
		TOptional<FVector> SentGroundNormal;
		TOptional<FVector> SentFacing;
		TOptional<FVector4f> SentArcTarget;
		TOptional<FVector4f> SentContact;
		/** Whether the effect is the player's (scalability off on both components), as last applied. */
		TOptional<bool> SentPlayers;
		/** True once anyone has held the weapon: an unheld one that was held is a dropped weapon, not a projectile. */
		bool bEverHeld = false;
		/** First seen unheld, near the player, while the player was in missile stance: the player's projectile, kept
		 *  full on every quality tier. Only scalability reads it; ranged blows keep bLoosedByPlayer. */
		bool bPlayersProjectile = false;
		FVector SentContactNormal{FVector::UpVector};
		struct FSentHits
		{
			FVector4f Hit{0.0f, 0.0f, 0.0f, 0.0f};
			FVector Bone{FVector::ZeroVector};
			bool bCritical = false;
			TArray<FVector4f, TInlineAllocator<4>> Recent;
			bool operator==(const FSentHits& Other) const
			{
				return Hit == Other.Hit && Bone == Other.Bone && bCritical == Other.bCritical && Recent == Other.Recent;
			}
		};
		TOptional<FSentHits> SentHits;
		/** Where (world cm) and when (world seconds) the ground under the effect was last traced, and what it found:
		 *  traced again once the effect has moved AcGroundRetraceCm across or AcGroundRetraceSeconds have passed. */
		FVector GroundTracedFrom{FVector::ZeroVector};
		double GroundTracedSeconds = -1.0e9;
		float GroundZ = 0.0f;
		FVector GroundNormal{FVector::UpVector};
		/** The way the wielder faces (level, world space), as last read. */
		FVector Facing{FVector::ForwardVector};
		/** User.ArcTarget as last found, and when (world seconds) and which way to look for it next. */
		FVector4f ArcTarget{0.0f, 0.0f, 0.0f, 0.0f};
		double NextArcSeconds = 0.0;
		int32 ArcTurn = 0;
		/** The wielder's last strike: the struck point (world, cm), when it landed (world seconds), the creature and
		 *  where on its skeleton it landed (AcWeaponElementWorld::FStrikeSpot: HitLocal and HitLocalBone in HitBone's
		 *  own frame; followed while it plays), and whether it was critical. */
		FVector HitPoint{FVector::ZeroVector};
		/** The bone under HitPoint (AcWeaponElementWorld::GetStrikeBonePoint), world cm. */
		FVector HitBonePoint{FVector::ZeroVector};
		double HitSeconds = -1.0e9;
		uint32 HitTargetId = 0;
		FName HitBone;
		FVector HitLocal{FVector::ZeroVector};
		FVector HitLocalBone{FVector::ZeroVector};
		bool bHitCritical = false;
		/** The last few blows, newest first (AcWeaponElement::RecentHitCount at most). */
		TArray<FRecentBlow> RecentBlows;
		/** The blade's last few poses, oldest first (world cm: the blade's start and its tip), so a blow reported a
		 *  moment after the swing lands where the blade crossed the creature; and whose hand they were in, as a new
		 *  holder starts them afresh. */
		TArray<FVector> RecentHands;
		TArray<FVector> RecentTips;
		uint32 RecentHolder = 0;
		/** True once a ranged blow has landed where this projectile flew, so it lands no second one. */
		bool bFlightSpent = false;
		/** When, nobody holding it, it last moved as only a projectile does (world seconds; negative when it never has):
		 *  it stays a projectile a moment after it comes to rest, as the client holds an arrow still where it struck for
		 *  a frame or more before it goes. */
		double FlewSeconds = -1.0;
		/** True when the effect was first placed near the player: a projectile the player loosed. Judged then, as the
		 *  player may have moved on by the time it strikes. */
		bool bLoosedByPlayer = false;
	};

	/** A projectile's effect as it flew, an arrow's own element and its last poses (oldest first, world cm: its
	 *  tail and its head), kept a moment after it vanishes: the hit is often reported after the arrow is gone. */
	struct FFlight
	{
		uint8 Element = 0;
		FLinearColor Tint{FLinearColor::Transparent};
		TArray<FVector> Tails;
		TArray<FVector> Heads;
		/** FPresentation::bLoosedByPlayer. */
		bool bLoosedByPlayer = false;
		/** When it was last seen (world seconds). */
		double Seconds = 0.0;
	};

	/** A ranged blow: its element's world system on its own at the struck point, following it while it plays, since
	 *  the arrow that carried it is gone (#3276). */
	struct FImpact
	{
		TWeakObjectPtr<UNiagaraComponent> Component;
		uint32 TargetId = 0;
		FName Bone;
		FVector Local{FVector::ZeroVector};
		FVector LocalBone{FVector::ZeroVector};
		FVector Point{FVector::ZeroVector};
		FVector BonePoint{FVector::ZeroVector};
		double Seconds = 0.0;
		bool bCritical = false;
	};

	/** A creature the player struck from range, waiting a moment for the projectile that struck it. */
	struct FRangedStrike
	{
		uint32 TargetId = 0;
		bool bCritical = false;
		double Seconds = 0.0;
	};

	/** The player's outgoing combat hits (UAcUiModel::OnCombatHit): the struck creatures, handed to the player's own
	 *  effects on the next tick. A killing blow is a line of prose ("Drudge Skulker is reduced to cinders!")
	 *  with no number: it strikes the creature it names, among those struck lately and the selection. */
	UFUNCTION()
	void HandleCombatHit(const FAcUiCombatHit& Hit);
	/** Tell the effects HolderId carries that they struck Target (TargetId) now (User.Hit), critically when bCritical:
	 *  each where its own blade crossed Target's skeleton in its last few poses. */
	void NoteStrike(uint32 HolderId, const AActor& Target, uint32 TargetId, bool bCritical, double Now);
	/** Remember Blow as Presentation's newest, forgetting the oldest past AcWeaponElement::RecentHitCount. */
	static void AddRecentBlow(FPresentation& Presentation, const FRecentBlow& Blow);
	/** Land a ranged blow (the player in missile stance) on Target where the projectile that carried it flew, in that
	 *  projectile's element, or, for a plain one, from the launcher HolderId holds in the launcher's element. False
	 *  while a projectile is still in the air and none has reached Target yet: ask again next frame. */
	bool NoteRangedStrike(uint32 HolderId, const AActor& Target, uint32 TargetId, bool bCritical, double Now,
		bool bWaited);
	/** Start Element's world system at Target, struck along the line Tails to Heads (a projectile's last poses). */
	void PlayImpact(uint8 Element, const FLinearColor& Tint, const AActor& Target, uint32 TargetId, bool bCritical,
		TConstArrayView<FVector> Tails, TConstArrayView<FVector> Heads, double Now);
	/** Move each ranged blow with its creature, and retire the ones that have played out. */
	void TickImpacts(double Now);
	/** Keep Presentation's flight a moment, if it was a projectile in the air that has not struck. */
	void NoteFlight(const FPresentation& Presentation, double Now);

	/** What the native emitter becomes (FAcWeaponElementTable), judged against everything its Setup runs. */
	FAcWeaponElementClaim Claim(const AcParticleEmitterState& Emitter) const;
	/** The emitter infos SetupId's DefaultScript runs, from the particle manifests; empty when they are not loaded. */
	TConstArrayView<uint32> GetSetupEmitters(uint32 SetupId) const;
	void Present(uint64 Key, AActor& Actor, uint32 ObjectId, uint32 SetupId, uint8 Element, float Strength,
		const FLinearColor& Tint, TConstArrayView<FVector> HooksCm, bool bRunning, const FAcFrameContextV2& Ctx,
		float Dt);
	/** Start an effect that slept out of view afresh as it comes back, warmed up to how it would look had it run on. */
	void Wake(FPresentation& Presentation, const AActor& Actor, double Now);
	void Retire(FPresentation& Presentation);
	void ReleaseAll();
	/** Drop every ranged blow, playing or waiting, and every remembered flight. */
	void ReleaseImpacts();
	/** Size the element arrays below by the registry and load each element's system and overlay synchronously. */
	void LoadElementAssets();
	/** Size the element arrays without loading assets yet (populated on demand or via StartAsyncElementAssetPrewarm). */
	void ResetElementAssetState();
	/** Prewarm non-resident shipped weapon-element assets asynchronously once in-world. */
	void StartAsyncElementAssetPrewarm();
	/** Load one element's system, world system, parameter flags and overlay on demand if not yet populated. */
	void EnsureElementLoaded(int32 Index);
	/** Populate every element slot after the background prewarm finishes. */
	void FinalizePrewarmedElementAssets();
	void CancelElementAssetPrewarm();
	/** Drive the element's overlay on Actor's meshes; the blade's values only when bBladeMoved or the look changed. */
	void PresentOverlay(FPresentation& Presentation, AActor& Actor, bool bBladeMoved);
	void ClearOverlay(FPresentation& Presentation) const;
	bool Resolve(FPresentation& Presentation, AActor& Actor, uint32 ObjectId, uint32 SetupId,
		TConstArrayView<FVector> HooksCm, FString DrawnPayload, const FAcFrameContextV2& Ctx) const;
	/** Read this frame's wind into WindFrame. */
	void UpdateWindFrame(const FAcFrameContextV2& Ctx);
	/** The air's velocity at Component (cm/s, world space) from WindFrame: zero in calm, in a surface building or under cover; a dungeon's own breeze reaches it, and a passing spell's wake anywhere. */
	FVector GetWindAt(const UNiagaraComponent& Component, const FAcFrameContextV2& Ctx) const;
	/** The ground's height under Component (world Z, cm), ignoring the weapon Actor and whoever holds it; a held weapon's
	 *  height below it when nothing is found. OutNormal is that ground's world unit normal (straight up when none). */
	float GetGroundBelow(const UNiagaraComponent& Component, const AActor& Actor, FVector& OutNormal) const;

	/** The weather's wind as MPC_AcWeather carries it, and the share of it the effects take (Exposure): 0 indoors or
	 *  under cover, less with reduced environmental motion, times ac.WeaponElementWindScale. */
	struct FWindFrame
	{
		FVector2D Wind = FVector2D::ZeroVector;
		FVector2D PhaseOffset = FVector2D::ZeroVector;
		float SnowBlend = 0.0f;
		float Exposure = 0.0f;
		/** What scales a spell wake's air here: reduced motion and ac.WeaponElementWindScale, not the shelter. */
		float WakeGain = 0.0f;
	};
	FWindFrame WindFrame;
	/** The spell wakes MPC_AcWeather carried this frame (AcWindWake.h). */
	TSharedPtr<AcWindWake::FState> WakeFrame;

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcSurfaceResponseDomain> SurfaceResponse = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	/** The creatures the player struck since the last tick: object id, and whether the blow was critical. */
	TArray<TPair<uint32, bool>> PendingStrikes;
	/** The creatures the player struck lately, newest last: object id and name, so a killing blow's line, which names
	 *  the creature in prose and carries no number, finds the creature it killed. */
	TArray<TPair<uint32, FString>> RecentStruck;
	/** Ranged blows waiting for their projectile. */
	TArray<FRangedStrike> RangedStrikes;
	/** Projectiles that vanished in the last moment and have not struck. */
	TArray<FFlight> RecentFlights;
	/** Ranged blows still playing. */
	TArray<FImpact> Impacts;
	/** Indexed by EAcWeaponElement; null where the element's system did not load (it keeps its Classic effect). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> Systems;
	/** Indexed by EAcWeaponElement: that element's world system, null for none. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UNiagaraSystem>> WorldSystems;
	/** Indexed by EAcWeaponElement: the overlay material for that element's weapon meshes, null for none. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Overlays;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Strength. Until it does, a weapon claimed
	 *  below full strength keeps its retail effect rather than drawing at full strength. */
	TArray<bool> SystemReadsStrength;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Tint. Until it does, a weapon whose row
	 *  names a colour keeps its retail effect rather than drawing in the system's own colour. */
	TArray<bool> SystemReadsTint;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Ground; only those pay for the trace. */
	TArray<bool> SystemReadsGround;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.GroundNormal. */
	TArray<bool> SystemReadsGroundNormal;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Facing. */
	TArray<bool> SystemReadsFacing;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.ArcTarget; only those pay for its traces. */
	TArray<bool> SystemReadsArcTarget;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Hit. */
	TArray<bool> SystemReadsHit;
	/** Indexed by EAcWeaponElement: whether that element's system reads User.Contact; only those pay for its trace. */
	TArray<bool> SystemReadsContact;
	/** Indexed by EAcWeaponElement: whether EnsureElementLoaded has already run for this element. */
	TArray<bool> ElementLoaded;
	bool bElementPrewarmRequested = false;
	TSharedPtr<FStreamableHandle> ElementPrewarmHandle;

	/** Keyed by object id << 32 | part index. */
	TMap<uint64, FPresentation> Presentations;
	/** GetSetupEmitters, filled as Setups are first asked about (the manifests do not change while they are loaded). */
	mutable TMap<uint32, TArray<uint32>> SetupEmitters;

	/** One tick's [weapon-prof] totals (ms) while ac.domains.Profile is on. */
	struct FTickProfile
	{
		bool bEnabled = false;
		int32 Presented = 0;
		int32 Resolves = 0;
		double CensusMs = 0.0;
		double ResolveMs = 0.0;
		double ParametersMs = 0.0;
		double GroundMs = 0.0;
		double ContactMs = 0.0;
		double ArcMs = 0.0;
		double HitMs = 0.0;
		double OverlayMs = 0.0;
	};
	FTickProfile Profile;
	/** Seconds this frame has spent warming up effects that came back into view (#9748). */
	double WarmUpSeconds = 0.0;
};
