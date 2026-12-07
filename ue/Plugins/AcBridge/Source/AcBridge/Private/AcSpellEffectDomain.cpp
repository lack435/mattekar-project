#include "AcSpellEffectDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCreatureEffectTable.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcPresentationFrame.h"
#include "AcLegacyViewDomain.h"
#include "AcNativeParticleState.h"
#include "AcObjectMirror.h"
#include "AcSpellAuraAnchors.h"
#include "AcSpellAuraSheen.h"
#include "AcSpellAuraTable.h"
#include "AcSpellCastingTable.h"
#include "AcSpellProjectileTable.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

static TAutoConsoleVariable<int32> CVarSpellEffects(
	TEXT("ac.SpellEffects"), 1,
	TEXT("1 draws the Remastered spell effects (#4742) while Effects is Remastered; 0 keeps the retail emitters."));
static TAutoConsoleVariable<int32> CVarCreatureEffects(
	TEXT("ac.CreatureEffects"), 1,
	TEXT("1 draws the Remastered creature effects (creature_effects_v1.json: the Virindi's idle looks) while Effects ")
	TEXT("is Remastered; 0 keeps the retail emitters."));

static const FName AcSpellLevelParameter(TEXT("User.Level"));
static const FName AcSpellVelocityParameter(TEXT("User.Velocity"));
static const FName AcSpellGroundDropParameter(TEXT("User.GroundDrop"));
static const FName AcSpellTintParameter(TEXT("User.Tint"));
static const FName AcSpellTint2Parameter(TEXT("User.Tint2"));
static const FName AcSpellAccentParameter(TEXT("User.Accent"));
static const FName AcSpellHueDriftParameter(TEXT("User.HueDrift"));
static const FName AcSpellLaidOverParameter(TEXT("User.LaidOver"));
static const FName AcSpellHeightParameter(TEXT("User.Height"));
static const FName AcSpellRadiusParameter(TEXT("User.Radius"));
static const FName AcSpellStageParameter(TEXT("User.Stage"));
static const FName AcSpellEdgeTintParameter(TEXT("User.EdgeTint"));
static const FName AcSpellHandAParameter(TEXT("User.HandA"));
static const FName AcSpellHandBParameter(TEXT("User.HandB"));
static const FName AcSpellOrbOffsetParameter(TEXT("User.OrbOffset"));
static const FName AcSpellHandAFeedParameter(TEXT("User.HandAFeed"));
static const FName AcSpellHandBFeedParameter(TEXT("User.HandBFeed"));
static const FName AcSpellStarsOnlyParameter(TEXT("User.StarsOnly"));
static const FName AcSpellFadeParameter(TEXT("User.Fade"));
static const FName AcSpellCompressParameter(TEXT("User.Compress"));
static const FName AcSpellReleaseAgeParameter(TEXT("User.ReleaseAge"));
static const FName AcSpellReleaseTintParameter(TEXT("User.ReleaseTint"));
// The release (its flash, pressure ring and colour flush) plays this long before the windup's component goes (s).
static constexpr double AcSpellWindupReleaseSeconds = 0.9;
// Two hand-trail instances closer than this ride the same hand (cm).
// The windup orb fades in over this as the windup starts, and out over this from its release (seconds).
static constexpr float AcSpellWindupFadeInSeconds = 0.35f;
static constexpr float AcSpellWindupFadeOutSeconds = 0.3f;
// The windup holds until its bolt launches within this of the orb (cm), handing over to it then; without a bolt (a
// broken cast, a spell with none) it is released this long after its last new stage emitter (seconds).
static constexpr double AcSpellWindupLaunchCm = 250.0;
// A projectile whose Launch script has played is looked for this long (seconds: it may not be placed yet), and may
// have flown this fast since (cm/s), which widens how far from an orb it can be and still be that orb's bolt.
static constexpr double AcSpellPendingLaunchSeconds = 1.0;
static constexpr double AcSpellLaunchReachCmPerSecond = 4000.0;
static constexpr double AcSpellWindupHoldSeconds = 1.5;
// How fast the orb eases between its hook and the hands as the cast gesture takes it up (per second; VInterpTo's
// speed).
static constexpr float AcSpellWindupCarrySpeed = 12.0f;
// A hand feeds the orb in full until it is this far behind where the caster stands (cm), and not at all once it is
// this much further back.
static constexpr double AcSpellHandBehindCm = 25.0;
static constexpr double AcSpellHandBehindFadeCm = 20.0;
// A cast with no windup (a level I spell, or a higher one cast at once: its gesture is all there is) draws the
// look's stars about the point between the hands; the look's compression, which only its unseen orb reads, runs
// loose for this long from the gesture's start, then tightens over this long (seconds).
static constexpr double AcSpellGestureGatherSeconds = 0.4;
static constexpr double AcSpellGestureTightenSeconds = 0.6;
// The orb's quick hand-over to its bolt (seconds).
static constexpr float AcSpellWindupLaunchFadeSeconds = 0.12f;
// How fast the shown stage eases toward the stage reached (per second; FInterpTo's speed).
static constexpr float AcSpellWindupStageEase = 2.5f;
// A new emitter of a playing aura's script restarts it once the aura has run this long (seconds): a recast. Sooner is
// the same cast's later emitters.
static constexpr double AcSpellAuraReplaySeconds = 1.0;
// An aura is as wide as its body within these (cm); without a usable bound, a person's. Its height is
// AcSpellAuraSheen::GetBodyHeightCm's.
static constexpr double AcSpellAuraMinRadiusCm = 25.0;
static constexpr double AcSpellAuraMaxRadiusCm = 400.0;
static constexpr double AcSpellAuraDefaultRadiusCm = 45.0;
// A projectile that moves less than this in a frame keeps the way it was flying (cm).
static constexpr double AcSpellStillCm = 0.5;
// How long an impact plays before it is destroyed (seconds); nothing in an impact system may live longer.
static constexpr double AcSpellImpactSeconds = 3.0;
// How far below a strike its ground is looked for (cm): a bolt strikes high on the tallest creatures.
static constexpr double AcSpellGroundReachCm = 450.0;
// How many things that can move (the struck creature's own body) the look down for the ground passes through.
static constexpr int32 AcSpellGroundTraceCount = 4;
// A move faster than this is a teleport or a first placement, not flight (cm/s).
static constexpr double AcSpellTeleportCmPerSecond = 20000.0;
// A projectile's Launch and Explode scripts (PScriptType): their speed is the spell's level.
static constexpr uint32 AcSpellLaunchScriptType = 4;
static constexpr uint32 AcSpellExplodeScriptType = 5;
// How long a script's speed is kept for an object the census has not shown as a projectile (seconds).
static constexpr double AcSpellScriptSpeedSeconds = 10.0;

void UAcSpellEffectDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	ResetLookAssetState();
}

void UAcSpellEffectDomain::Deinitialize()
{
	CancelLookAssetPrewarm();
	ReleaseAll();
}

void UAcSpellEffectDomain::OnBridgeLost()
{
	ReleaseAll();
	// A new bridge's ring starts over: baseline it again rather than replay what played before.
	ScriptTypeLastSeq = ~0u;
	ScriptSpeeds.Reset();
	PendingLaunches.Reset();
}

bool UAcSpellEffectDomain::IsRemasteredView() const
{
	return Assets && Assets->GetRequestedEffectsRendition() == 2 &&
		(!LegacyView || LegacyView->GetNativePresentationMode() == EAcLegacyViewMode::Remastered);
}

bool UAcSpellEffectDomain::AreSpellEffectsOn() const
{
	return CVarSpellEffects.GetValueOnGameThread() != 0 && IsRemasteredView();
}

bool UAcSpellEffectDomain::AreCreatureEffectsOn() const
{
	return CVarCreatureEffects.GetValueOnGameThread() != 0 && IsRemasteredView();
}

bool UAcSpellEffectDomain::IsActive() const
{
	return AreSpellEffectsOn() || AreCreatureEffectsOn();
}

bool UAcSpellEffectDomain::ClaimsCreatureEmitter(const AcParticleEmitterState& Emitter) const
{
	const FAcCreatureEffectTable& Table = FAcCreatureEffectTable::Shipped();
	const int32 Look = Table.Classify(Emitter.pose.setup_id, Emitter.info_id);
	if (Look == INDEX_NONE)
	{
		return false;
	}
	// A look whose system did not load leaves its emitters retail; a hide-only look has none by design.
	if (Table.GetLook(Look)->IsHideOnly())
	{
		return true;
	}
	if (CreatureLoaded.IsValidIndex(Look) && !CreatureLoaded[Look])
	{
		const_cast<UAcSpellEffectDomain*>(this)->EnsureCreatureLookLoaded(Look);
	}
	return CreatureSystems.IsValidIndex(Look) && CreatureSystems[Look];
}

bool UAcSpellEffectDomain::HasProjectileSystem(const FAcSpellProjectileClaim& Claim) const
{
	if (!Claim.IsClaimed())
	{
		return false;
	}
	const bool bImpact = Claim.Phase == EAcSpellProjectilePhase::Impact;
	const TArray<bool>& Loaded = bImpact ? ImpactLoaded : FlightLoaded;
	if (Loaded.IsValidIndex(Claim.Look) && !Loaded[Claim.Look])
	{
		const_cast<UAcSpellEffectDomain*>(this)->EnsureProjectileLookLoaded(Claim.Look, bImpact);
	}
	const TArray<TObjectPtr<UNiagaraSystem>>& Systems =
		bImpact ? ImpactSystems : FlightSystems;
	return Systems.IsValidIndex(Claim.Look) && Systems[Claim.Look] != nullptr;
}

bool UAcSpellEffectDomain::ReplacesEmitter(const FAcNativeParticleEmitter& Emitter) const
{
	if (HasProjectileSystem(FAcSpellProjectileTable::Shipped().Classify(Emitter.Census.pose.setup_id,
		Emitter.Census.info_id)))
	{
		return AreSpellEffectsOn();
	}
	if (ClaimsCreatureEmitter(Emitter.Census))
	{
		return AreCreatureEffectsOn();
	}
	if (FAcSpellAuraTable::Shipped().Classify(Emitter.ScriptId).IsClaimed())
	{
		return ClaimsAuraEmitter(Emitter) && AreSpellEffectsOn();
	}
	// The windup's own emitters (animation hooks) and the hand trail every cast gesture draws: the windup look is
	// their remaster.
	return ClaimsWindupEmitter(Emitter.Census) && AreSpellEffectsOn();
}

bool UAcSpellEffectDomain::ClaimsAuraEmitter(const FAcNativeParticleEmitter& Emitter) const
{
	const FAcSpellAuraClaim Aura = FAcSpellAuraTable::Shipped().Classify(Emitter.ScriptId);
	if (!Aura.IsClaimed())
	{
		return false;
	}
	if (AuraLoaded.IsValidIndex(Aura.Look) && !AuraLoaded[Aura.Look])
	{
		const_cast<UAcSpellEffectDomain*>(this)->EnsureAuraLookLoaded(Aura.Look);
	}
	return AuraSystems.IsValidIndex(Aura.Look) && AuraSystems[Aura.Look] != nullptr;
}

bool UAcSpellEffectDomain::ClaimsWindupEmitter(const AcParticleEmitterState& Emitter) const
{
	const FAcSpellCastingClaim Claim = FAcSpellCastingTable::Shipped().Classify(Emitter.info_id);
	if (!Claim.IsStage() && !Claim.IsHand())
	{
		return false;
	}
	if (!bWindupLoaded)
	{
		const_cast<UAcSpellEffectDomain*>(this)->EnsureWindupLoaded();
	}
	return WindupSystem != nullptr;
}

bool UAcSpellEffectDomain::ReplacesLights(uint32 ObjectId) const
{
	const FProjectile* Projectile = Projectiles.Find(ObjectId);
	return Projectile && Projectile->Rules.ReplacesLights() && AreSpellEffectsOn();
}

bool UAcSpellEffectDomain::GetProjectileTransform(uint32 ObjectId, const AcParticleEmitterState& Emitter,
	const FAcFrameContextV2& Ctx, FTransform& OutTransform) const
{
	// The mirrored actor is where the projectile is drawn; without one, the client's own pose of its root.
	if (const AActor* Actor = Mirror->FindMirroredActor(ObjectId))
	{
		OutTransform = FTransform(Actor->GetActorQuat(), Actor->GetActorLocation());
		return true;
	}
	FTransform Root;
	if (!FAcNativeParticleState::TryGetRootTransform(Emitter.pose, Ctx.World->OriginLocation, Root))
	{
		return false;
	}
	OutTransform = FTransform(Root.GetRotation(), Root.GetLocation());
	return true;
}

void UAcSpellEffectDomain::PresentFlight(FFlight& Flight, int32 Look, float Level, const FTransform& Transform,
	const FAcFrameContextV2& Ctx, float Dt)
{
	const FVector Location = Transform.GetLocation();
	if (Flight.bHasLast && Dt > 0.0f)
	{
		const FVector Moved = Location - Flight.LastLocation;
		const double Speed = Moved.Size() / Dt;
		if (Moved.Size() > AcSpellStillCm && Speed < AcSpellTeleportCmPerSecond)
		{
			Flight.Direction = Moved.GetSafeNormal();
			Flight.Velocity = Moved / Dt;
		}
	}
	else
	{
		// Until it has moved, it flies the way its root faces.
		Flight.Direction = Transform.GetRotation().GetForwardVector();
	}
	Flight.LastLocation = Location;
	Flight.bHasLast = true;

	UNiagaraComponent* Component = Flight.Component.Get();
	const bool bNew = !Component || Flight.Look != Look;
	if (bNew)
	{
		RetireFlight(Flight);
		Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Ctx.World, FlightSystems[Look], Location,
			Flight.Direction.Rotation(), FVector::OneVector, /*bAutoDestroy=*/false, /*bAutoActivate=*/false,
			ENCPoolMethod::None, /*bPreCullCheck=*/false);
		if (!Component)
		{
			return;
		}
		// Placed here after the bridge's frame pump moved the projectile; ticking last simulates at that pose.
		Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
		Flight.Component = Component;
		Flight.Look = Look;
	}
	Component->SetWorldLocationAndRotation(Location, Flight.Direction.Rotation());
	Flight.Level = Level;
	Component->SetVariableFloat(AcSpellLevelParameter, Level);
	Component->SetVariableVec3(AcSpellVelocityParameter, Flight.Velocity);
	if (bNew)
	{
		Component->Activate(true);
	}
}

// How far below Location the ground is (cm), or -1 with none in reach, for what a strike leaves at its target's feet.
// Only what cannot move is ground (the camera channel, as the weapon effects' ground trace: streamed terrain, building
// shells and floors block it); the struck creature's own body is passed through.
static float AcFindGroundDrop(const UWorld& World, const FVector& Location)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcSpellImpactGround), false);
	const FVector End = Location - FVector(0.0, 0.0, AcSpellGroundReachCm);
	for (int32 Trace = 0; Trace < AcSpellGroundTraceCount; ++Trace)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, Location, End, ECC_Camera, Params))
		{
			break;
		}
		const UPrimitiveComponent* Surface = Hit.GetComponent();
		if (!Surface)
		{
			break;
		}
		if (Surface->Mobility != EComponentMobility::Movable && !Hit.bStartPenetrating)
		{
			return static_cast<float>(Location.Z - Hit.ImpactPoint.Z);
		}
		Params.AddIgnoredComponent(Surface);
	}
	return -1.0f;
}

bool UAcSpellEffectDomain::PlayImpact(int32 Look, float Level, const FTransform& Transform, const FFlight& Flight,
	const FAcFrameContextV2& Ctx)
{
	// Struck facing the way it flew: the impact's +X points along the flight, into what it hit.
	const FRotator Facing = Flight.bHasLast ? Flight.Direction.Rotation() : Transform.Rotator();
	if (UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Ctx.World, ImpactSystems[Look],
		Transform.GetLocation(), Facing, FVector::OneVector, /*bAutoDestroy=*/false, /*bAutoActivate=*/false,
		ENCPoolMethod::None, /*bPreCullCheck=*/false))
	{
		Component->SetVariableFloat(AcSpellLevelParameter, Level);
		Component->SetVariableVec3(AcSpellVelocityParameter, Flight.Velocity);
		Component->SetVariableFloat(AcSpellGroundDropParameter, AcFindGroundDrop(*Ctx.World, Transform.GetLocation()));
		Component->Activate(true);
		Impacts.Add({Component, Ctx.World->GetTimeSeconds()});
		return true;
	}
	return false;
}

void UAcSpellEffectDomain::RetireFlight(FFlight& Flight)
{
	// What is already in the air (the trail) finishes on its own.
	if (UNiagaraComponent* Component = Flight.Component.Get())
	{
		if (Component->IsActive())
		{
			Component->SetAutoDestroy(true);
			Component->Deactivate();
		}
		else
		{
			Component->DestroyComponent();
		}
	}
	Flight.Component.Reset();
	Flight.Look = INDEX_NONE;
}

void UAcSpellEffectDomain::HideBody(uint32 ObjectId, FProjectile& Projectile, bool bHide) const
{
	if (!bHide && !Projectile.Rules.IsBodyHidden())
	{
		return;
	}
	// A retiring actor has already left the mirror's map, so showing one again never brings a retired body back.
	AActor* Actor = Mirror ? Mirror->FindMirroredActor(ObjectId) : nullptr;
	if (Actor)
	{
		Actor->SetActorHiddenInGame(bHide);
	}
	Projectile.Rules.SetBodyHidden(bHide);
	Projectile.HiddenBody = bHide ? Actor : nullptr;
}

void UAcSpellEffectDomain::RetireImpacts(double Now, bool bAll)
{
	Impacts.RemoveAll([Now, bAll](const TPair<TWeakObjectPtr<UNiagaraComponent>, double>& Impact)
	{
		UNiagaraComponent* Component = Impact.Key.Get();
		if (!Component)
		{
			return true;
		}
		if (!bAll && Now - Impact.Value < AcSpellImpactSeconds)
		{
			return false;
		}
		Component->DestroyComponent();
		return true;
	});
}

UNiagaraComponent* UAcSpellEffectDomain::SpawnAura(AActor& Actor, UNiagaraSystem& System, float Level,
	const FLinearColor& Tint, const FVector2f* SizeCm) const
{
	USceneComponent* Root = Actor.GetRootComponent();
	if (!Root)
	{
		return nullptr;
	}
	// Sized to what is drawn: the body's height above its feet (the actor's origin) and its widest half-extent. The
	// body only: the actor's whole box takes in an aura already playing on it, and a second spell cast before the
	// first had faded was sized to the first one's swarm.
	const FBox Bounds = AcSpellAuraSheen::GetBodyBounds(Actor);
	const FVector Feet = Actor.GetActorLocation();
	const double Height = AcSpellAuraSheen::GetBodyHeightCm(Actor);
	const double Radius = Bounds.IsValid ? FMath::Clamp(FMath::Max(Bounds.GetExtent().X, Bounds.GetExtent().Y),
		AcSpellAuraMinRadiusCm, AcSpellAuraMaxRadiusCm) : AcSpellAuraDefaultRadiusCm;
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(&Actor);
	Component->SetupAttachment(Root);
	Component->SetAutoActivate(false);
	Component->SetAutoDestroy(false);
	// The bridge's frame pump moves the body after the tick groups; ticking last simulates at this frame's pose.
	Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
	Component->RegisterComponent();
	Component->SetAsset(&System);
	Component->SetWorldLocation(Feet);
	// The system draws in its component's space, which carries the actor's scale; the bounds already include it.
	const FVector Scale = Component->GetComponentScale().GetAbs();
	const double HeightScale = FMath::Max(Scale.Z, UE_KINDA_SMALL_NUMBER);
	const double RadiusScale = FMath::Max(FMath::Max(Scale.X, Scale.Y), UE_KINDA_SMALL_NUMBER);
	Component->SetVariableFloat(AcSpellLevelParameter, Level);
	Component->SetVariableLinearColor(AcSpellTintParameter, Tint);
	// A given size is the creature's at scale 1, which the component's space then scales like the body it plays on.
	Component->SetVariableFloat(AcSpellHeightParameter, SizeCm ? SizeCm->X : static_cast<float>(Height / HeightScale));
	Component->SetVariableFloat(AcSpellRadiusParameter, SizeCm ? SizeCm->Y : static_cast<float>(Radius / RadiusScale));
	Component->Activate(true);
	return Component;
}

/** Let a looping look go: what is already in the air finishes on its own, then the component goes. */
static void AcRetireLook(TWeakObjectPtr<UNiagaraComponent>& Look)
{
	if (UNiagaraComponent* Component = Look.Get())
	{
		if (Component->IsActive())
		{
			Component->SetAutoDestroy(true);
			Component->Deactivate();
		}
		else
		{
			Component->DestroyComponent();
		}
	}
	Look.Reset();
}

void UAcSpellEffectDomain::RetireAura(FAura& Aura)
{
	AcRetireLook(Aura.Component);
	ClearAuraSheen(Aura);
}

void UAcSpellEffectDomain::PresentWindup(uint32 ObjectId, const FAcNativeParticleOwner& Owner,
	const FAcFrameContextV2& Ctx, TSet<uint32>& OutSeen)
{
	const FAcSpellCastingTable& Table = FAcSpellCastingTable::Shipped();
	float Stage = -1.0f;
	bool bPurple = false;
	bool bOrb = false;
	uint32 NewestInstance = 0;
	// The newest hand trail still running: a cast gesture (or a windup's own rise) in progress.
	uint32 NewestLiveHand = 0;
	FVector Orb{FVector::ZeroVector};
	// Where the caster stands (its root), when a stage emitter's pose gives it.
	FVector CasterRoot{FVector::ZeroVector};
	bool bCasterRoot = false;
	// Each hand by the part it rides, so a hand stays HandA or HandB from frame to frame whatever order the census
	// lists its emitters in (the windup's feed follows each hand's path).
	TArray<TPair<uint32, FVector>, TInlineAllocator<4>> Hands;
	// The census places the hook and hands at the caster's newest pose; the caster is drawn a little behind it, so they
	// move onto the drawn body (a caster sliding through a cast would otherwise leave its body behind the orb).
	const FTransform NewestToDrawn = Ctx.Reader && Ctx.Reader->IsNative()
		? FTransform::Identity : Mirror->GetNewestToDrawn(ObjectId);
	const auto ClientPoint = [&NewestToDrawn](const FVector& Client) { return NewestToDrawn.TransformPosition(Client); };
	for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner.Emitters)
	{
		const FAcNativeParticleEmitter& Emitter = EmitterPair.Value;
		if (!(Emitter.Census.flags & AC_PARTICLE_EMITTER_VALID) || !Emitter.Range.child_cell_id)
		{
			continue;
		}
		const FAcSpellCastingClaim Claim = Table.Classify(Emitter.Census.info_id);
		if (Claim.IsStage() || Claim.IsHand())
		{
			EnsureWindupLoaded();
		}
		if (Claim.IsStage() && WindupSystem)
		{
			Stage = FMath::Max(Stage, Claim.Stage);
			bPurple |= Claim.bPurple;
			NewestInstance = FMath::Max(NewestInstance, Emitter.Census.instance_serial);
			if (!bOrb)
			{
				// Every stage hangs off the caster's root at one hook, in front of the chest: the orb.
				Orb = ClientPoint(FAcNativeParticleState::ChildOrigin(Emitter.Range, Ctx.World->OriginLocation));
				bOrb = true;
				FTransform Root;
				if (FAcNativeParticleState::TryGetRootTransform(Emitter.Census.pose, Ctx.World->OriginLocation, Root))
				{
					CasterRoot = ClientPoint(Root.GetLocation());
					bCasterRoot = true;
				}
			}
		}
		else if (Claim.IsHand())
		{
			if (!(Emitter.Census.flags & AC_PARTICLE_EMITTER_STOPPED))
			{
				NewestLiveHand = FMath::Max(NewestLiveHand, Emitter.Census.instance_serial);
			}
			// The hand trail rides each hand, more than one instance a hand: one place per hand.
			const uint32 Part = Emitter.Census.part_index;
			if (!Hands.ContainsByPredicate([Part](const TPair<uint32, FVector>& Known)
			{
				return Known.Key == Part;
			}))
			{
				Hands.Emplace(Part, ClientPoint(FAcNativeParticleState::ChildOrigin(Emitter.Range, Ctx.World->OriginLocation)));
			}
		}
	}
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Ctx.PresentationProvider.GetPresentationFrame();
	const FAcAnimatedObjectPresentationFrameV1* Animated = Frame ? Frame->FindObject(ObjectId) : nullptr;
	const AcObject* Caster = Animated ? &Animated->Object : nullptr;
	bool bGesture = false;
	if (!bOrb)
	{
		// No windup stage hangs on the caster. A level I spell has no windup, nor has a self spell cast at once at
		// any level: the cast gesture is all there is, and only the hand trail marks it, so the look is placed between
		// the hands and draws its stars alone.
		if (!WindupSystem || !NewestLiveHand || Hands.IsEmpty())
		{
			return;
		}
		FWindup* Existing = Windups.Find(ObjectId);
		if (Existing && Existing->OwnerSerial != Owner.Serial)
		{
			Existing = nullptr;
		}
		const bool bNewTrail = NewestLiveHand > (Existing ? Existing->NewestHand : 0u);
		const bool bWindupAnimation = Caster && (Caster->playback_flags & AC_PLAYBACK_VALID) &&
			Table.GetWindupFrames(Caster->playback_anim_id) > 0.0f;
		if (Existing && Existing->bGesture && !bNewTrail)
		{
			// The gesture it is already gathering for.
			bGesture = true;
		}
		else if (bNewTrail && Caster && !bWindupAnimation)
		{
			bGesture = true;
		}
		else
		{
			// A windup's own trails: its rise, a moment before its first stage shows, or its gesture still running after
			// its stage emitters have gone. Its entry is kept while they run, so they never start a gesture of their own.
			if (Existing)
			{
				Existing->bRunning = false;
				Existing->NewestHand = FMath::Max(Existing->NewestHand, NewestLiveHand);
				OutSeen.Add(ObjectId);
			}
			return;
		}
		// Between the hands, at its smallest.
		for (const TPair<uint32, FVector>& Hand : Hands)
		{
			Orb += Hand.Value;
		}
		Orb /= static_cast<double>(Hands.Num());
		Stage = 0.0f;
	}
	OutSeen.Add(ObjectId);
	FWindup& Windup = Windups.FindOrAdd(ObjectId);
	if (Windup.OwnerSerial != Owner.Serial)
	{
		AcRetireLook(Windup.Component);
		Windup = FWindup{};
		Windup.OwnerSerial = Owner.Serial;
	}
	// Each stage's hooks burst and stop at once, and what they emitted lingers a second or two after the cast gesture
	// takes over: the windup runs while new stage emitters keep coming, and is released once they stop. The entry
	// outlives its faded orb while those linger, so they never start it again.
	const double Now = Ctx.World->GetTimeSeconds();
	if (bGesture)
	{
		if (NewestLiveHand > Windup.NewestHand)
		{
			// A new gesture.
			Windup.bGesture = true;
			Windup.LastNewSeconds = Now;
			Windup.bLaunched = false;
			Windup.bReleased = false;
			Windup.bLanded = false;
			Windup.CastAnim = 0;
		}
		// It runs while its trails do (with none running it is not presented, and so is released), until its bolt
		// leaves.
		Windup.bRunning = !Windup.bLaunched;
	}
	else
	{
		if (NewestInstance > Windup.NewestInstance)
		{
			// A new stage, or a new windup after the last one's bolt went.
			Windup.NewestInstance = NewestInstance;
			Windup.LastNewSeconds = Now;
			Windup.bLaunched = false;
			Windup.bReleased = false;
			Windup.bGesture = false;
			Windup.bLanded = false;
			Windup.CastAnim = 0;
		}
		Windup.bRunning = !Windup.bLaunched && Now - Windup.LastNewSeconds < AcSpellWindupHoldSeconds;
	}
	// The cast gesture is one animation played in two parts: the cast, as whose last frame passes the spell lands (its
	// projectile sets off, or it takes effect on its target), and the recovery. The orb lets go as the first part
	// ends, so a spell with nothing in flight releases when it lands, at any level, not when the hold runs out. The
	// part is told by its animation and its high frame; the Ready the caster stands in before the gesture is cyclic.
	if (Caster && (Caster->playback_flags & AC_PLAYBACK_VALID) && (Windup.bGesture || Windup.bAnimated) &&
		!Windup.bLanded)
	{
		const bool bCasting = !(Caster->playback_flags & AC_PLAYBACK_CYCLIC) &&
			Table.GetWindupFrames(Caster->playback_anim_id) <= 0.0f;
		if (!Windup.CastAnim)
		{
			if (bCasting)
			{
				Windup.CastAnim = Caster->playback_anim_id;
				Windup.CastHighFrame = Caster->playback_high_frame;
			}
		}
		else if (!bCasting || Caster->playback_anim_id != Windup.CastAnim ||
			Caster->playback_high_frame != Windup.CastHighFrame)
		{
			Windup.bLanded = true;
		}
	}
	Windup.bRunning = Windup.bRunning && !Windup.bLanded;
	Windup.NewestHand = FMath::Max(Windup.NewestHand, NewestLiveHand);
	Windup.TargetStage = Stage;
	Windup.Orb = Orb;
	if (!Windup.Component.IsValid() && Windup.bRunning)
	{
		// A new windup: its charge starts over.
		Windup.bAnimated = false;
		Windup.Charge = 0.0f;
		Windup.MaxCharge = 0.0f;
		Windup.Compress = 0.0f;
	}
	if (Windup.bGesture)
	{
		// No windup animation to follow: it tightens over the gesture.
		Windup.bAnimated = false;
		Windup.Compress = static_cast<float>(FMath::Clamp(
			(Now - Windup.LastNewSeconds - AcSpellGestureGatherSeconds) / AcSpellGestureTightenSeconds, 0.0, 1.0));
	}
	else if (Caster)
	{
		FollowWindupAnimation(*Caster, Windup);
	}
	UNiagaraComponent* Component = Windup.Component.Get();
	const bool bNew = !Component;
	if (bNew)
	{
		if (!Windup.bRunning)
		{
			return;
		}
		Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(Ctx.World, WindupSystem, Orb, FRotator::ZeroRotator,
			FVector::OneVector, /*bAutoDestroy=*/false, /*bAutoActivate=*/false, ENCPoolMethod::None,
			/*bPreCullCheck=*/false);
		if (!Component)
		{
			return;
		}
		// Placed here after the bridge's frame pump moved the caster; ticking last simulates at that pose.
		Component->SetTickBehavior(ENiagaraTickBehavior::ForceTickLast);
		Windup.Component = Component;
		Windup.ShownStage = Windup.bAnimated ? Windup.Charge : Stage;
		Windup.Fade = 0.0f;
	}
	Component->SetWorldLocationAndRotation(Orb, FRotator::ZeroRotator);
	// The hands as offsets from the orb (world axes, cm), the lower part first. A hand whose trail is missing this
	// frame stays where it was; one never seen sits on the other hand, or both at the orb.
	Hands.Sort([](const TPair<uint32, FVector>& Left, const TPair<uint32, FVector>& Right)
	{
		return Left.Key < Right.Key;
	});
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		FWindupHand& Hand = Windup.Hands[Slot];
		const FWindupHand& Other = Windup.Hands[1 - Slot];
		// Its own part; a slot not yet claimed takes the first part the other slot does not ride.
		const TPair<uint32, FVector>* Seen = Hands.FindByPredicate([&Hand, &Other](const TPair<uint32, FVector>& Known)
		{
			return Hand.bKnown ? Known.Key == Hand.Part : !(Other.bKnown && Known.Key == Other.Part);
		});
		if (Seen)
		{
			Hand.Part = Seen->Key;
			Hand.Offset = Seen->Value - Orb;
			Hand.bKnown = true;
		}
	}
	const FWindupHand& First = Windup.Hands[0];
	const FWindupHand& Second = Windup.Hands[1];
	const FVector HandA = First.bKnown ? First.Offset : (Second.bKnown ? Second.Offset : FVector::ZeroVector);
	const FVector HandB = Second.bKnown ? Second.Offset : HandA;
	Windup.EdgeTint = Table.GetEdgeTint(bPurple);
	Component->SetVariableLinearColor(AcSpellEdgeTintParameter, Windup.EdgeTint);
	// A cast with no windup may be a level I spell or a level VII one cast at once (a self spell), and nothing says
	// which before it lands: it draws only the look's stars, which are one colour at every level (as retail's hand
	// trail is), never the orb in a colour that would name the wrong level.
	Component->SetVariableFloat(AcSpellStarsOnlyParameter, Windup.bGesture ? 1.0f : 0.0f);
	Component->SetVariableVec3(AcSpellHandAParameter, HandA);
	Component->SetVariableVec3(AcSpellHandBParameter, HandB);
	// The caster's front: the way from where it stands to the hook, level.
	FVector Front = Orb - CasterRoot;
	Front.Z = 0.0;
	const double HookReach = Front.Size();
	const bool bFront = bCasterRoot && HookReach > UE_KINDA_SMALL_NUMBER;
	if (bFront)
	{
		Front /= HookReach;
	}
	// A hand held behind the body does not feed the orb: its strands would run through the torso (a debuff's gesture
	// points one hand forward and one back). Eased, so the strands fade and never pop.
	const float DeltaSeconds = Ctx.World->GetDeltaSeconds();
	for (FWindupHand& Hand : Windup.Hands)
	{
		float Feed = 1.0f;
		if (bFront && Hand.bKnown)
		{
			const double Ahead = HookReach + FVector::DotProduct(Hand.Offset, Front);
			Feed = static_cast<float>(FMath::Clamp((Ahead + AcSpellHandBehindCm) / AcSpellHandBehindFadeCm, 0.0, 1.0));
		}
		Hand.Feed = bNew ? Feed : FMath::FInterpTo(Hand.Feed, Feed, DeltaSeconds, AcSpellWindupCarrySpeed);
	}
	const float FeedA = First.bKnown ? First.Feed : Second.Feed;
	Component->SetVariableFloat(AcSpellHandAFeedParameter, FeedA);
	Component->SetVariableFloat(AcSpellHandBFeedParameter, Second.bKnown ? Second.Feed : FeedA);
	// The windup hangs at a hook on the caster's root, which stays put while a cast gesture bends or thrusts the body
	// (a buff's gesture stoops and sweeps upward, and the head went through the orb). Through the gesture the orb
	// leaves the hook and rides the hands that feed it, between them when both do, eased so it never jumps; the
	// system stays at the hook, so the stars it left in the air stay where they hang.
	const bool bCastGesture = !Windup.bGesture && Windup.bAnimated && NewestLiveHand != 0 && Caster &&
		(Caster->playback_flags & AC_PLAYBACK_VALID) && Table.GetWindupFrames(Caster->playback_anim_id) <= 0.0f &&
		First.bKnown && Second.bKnown;
	FVector Carried{FVector::ZeroVector};
	const double Feeding = First.Feed + Second.Feed;
	if (bCastGesture && Feeding > 0.05)
	{
		Carried = (First.Offset * First.Feed + Second.Offset * Second.Feed) / Feeding;
		// Hands spread to either side have the body between them: the orb keeps their height and side, but stays at
		// least as far in front of the caster as its hook is.
		const double Short = bFront ? -FVector::DotProduct(Carried, Front) : 0.0;
		if (Short > 0.0)
		{
			Carried += Front * Short;
		}
	}
	Windup.OrbOffset = bNew ? FVector{FVector::ZeroVector} :
		FMath::VInterpTo(Windup.OrbOffset, Carried, DeltaSeconds, AcSpellWindupCarrySpeed);
	Windup.Orb = Orb + Windup.OrbOffset;
	Component->SetVariableVec3(AcSpellOrbOffsetParameter, Windup.OrbOffset);
	if (bNew)
	{
		Component->Activate(true);
	}
}

void UAcSpellEffectDomain::FadeWindups(const TSet<uint32>& Seen, float Dt, double Now)
{
	for (auto It = Windups.CreateIterator(); It; ++It)
	{
		FWindup& Windup = It.Value();
		UNiagaraComponent* Component = Windup.Component.Get();
		const bool bOn = Seen.Contains(It.Key()) && Windup.bRunning;
		if (Component && !bOn && !Windup.bReleased)
		{
			// Released without a bolt beside it (its cast gesture ended, its hold ran out, or the caster was gone): it
			// still lets go, in its own colour, which a bolt seen a moment later replaces.
			Windup.bReleased = true;
			Windup.ReleaseSeconds = Now;
			Windup.ReleaseTint = Windup.EdgeTint;
			Windup.bBoltColour = false;
		}
		const float FadeSeconds = bOn ? AcSpellWindupFadeInSeconds :
			(Windup.bReleased ? AcSpellWindupLaunchFadeSeconds : AcSpellWindupFadeOutSeconds);
		Windup.Fade = FMath::FInterpConstantTo(Windup.Fade, bOn ? 1.0f : 0.0f, Dt, 1.0f / FadeSeconds);
		// The caster's animation drives it frame by frame; without one, the stage emitters, eased.
		Windup.ShownStage = Windup.bAnimated ? Windup.Charge :
			FMath::FInterpTo(Windup.ShownStage, Windup.TargetStage, Dt, AcSpellWindupStageEase);
		const double ReleaseAge = Windup.bReleased ? Now - Windup.ReleaseSeconds : -1.0;
		if (Component && !bOn && Windup.Fade <= 0.0f && ReleaseAge >= AcSpellWindupReleaseSeconds)
		{
			// Released, faded out and its release played. The stars it drew in live longer than that and are still in
			// the air: it is retired, not destroyed, so they fade out in their own time (its orb, flash and light go
			// at once: their emitters kill when it goes inactive).
			AcRetireLook(Windup.Component);
			Component = nullptr;
		}
		if (!Component)
		{
			// Kept while its caster's windup emitters linger; dropped with them.
			if (!Seen.Contains(It.Key()))
			{
				It.RemoveCurrent();
			}
			continue;
		}
		Component->SetVariableFloat(AcSpellStageParameter, Windup.ShownStage);
		Component->SetVariableFloat(AcSpellCompressParameter, Windup.Compress);
		Component->SetVariableFloat(AcSpellFadeParameter, Windup.Fade);
		Component->SetVariableFloat(AcSpellReleaseAgeParameter, static_cast<float>(ReleaseAge));
		Component->SetVariableLinearColor(AcSpellReleaseTintParameter, Windup.ReleaseTint);
	}
}

void UAcSpellEffectDomain::FollowWindupAnimation(const AcObject& Caster, FWindup& Windup)
{
	if (!(Caster.playback_flags & AC_PLAYBACK_VALID))
	{
		return;
	}
	const float Frames = FAcSpellCastingTable::Shipped().GetWindupFrames(Caster.playback_anim_id);
	if (Frames > 0.0f && FMath::IsFinite(Caster.playback_frame))
	{
		const float Reach = FMath::Clamp(Caster.playback_frame / Frames, 0.0f, 1.0f);
		Windup.bAnimated = true;
		if (Caster.playback_framerate >= 0.0f)
		{
			// The hands rising: the charge follows the frame.
			Windup.Charge = Reach;
			Windup.MaxCharge = FMath::Max(Windup.MaxCharge, Reach);
			Windup.Compress = 0.0f;
		}
		else
		{
			// The same animation played back: the hands coming down into the orb, which tightens before the throw.
			Windup.Charge = Windup.MaxCharge;
			Windup.Compress = Windup.MaxCharge > 0.0f ? FMath::Clamp(1.0f - Reach / Windup.MaxCharge, 0.0f, 1.0f) : 1.0f;
		}
	}
	else if (Windup.bAnimated)
	{
		// The cast gesture: held tight until the bolt leaves.
		Windup.Charge = Windup.MaxCharge;
		Windup.Compress = 1.0f;
	}
}

void UAcSpellEffectDomain::LaunchWindupNear(const FVector& Location, int32 Look, double Now, double ReachCm)
{
	const FAcSpellProjectileLook* Bolt =
		Look != INDEX_NONE ? FAcSpellProjectileTable::Shipped().GetLook(Look) : nullptr;
	const bool bColour = Bolt && Bolt->bHasColour;
	for (TPair<uint32, FWindup>& Pair : Windups)
	{
		FWindup& Windup = Pair.Value;
		if (FVector::Dist(Windup.Orb, Location) >= ReachCm)
		{
			continue;
		}
		// Running, or its cast gesture ended this very frame and it has not let go yet.
		if (Windup.bRunning || (Windup.bLanded && !Windup.bReleased))
		{
			Windup.bLaunched = true;
			Windup.bRunning = false;
			Windup.bReleased = true;
			Windup.ReleaseSeconds = Now;
			// The orb's light flushes the spell's colour as it leaves as the bolt.
			Windup.ReleaseTint = bColour ? Bolt->Colour : Windup.EdgeTint;
			Windup.bBoltColour = bColour;
		}
		else if (Windup.bReleased && !Windup.bBoltColour && bColour &&
			Now - Windup.ReleaseSeconds < AcSpellWindupReleaseSeconds)
		{
			// It let go before the bolt's look was known (to its Launch script, or as its cast gesture ended a frame or
			// two before the bolt was seen): it takes the look's colour now.
			Windup.ReleaseTint = Bolt->Colour;
			Windup.bBoltColour = true;
		}
	}
}

void UAcSpellEffectDomain::HandOverToLaunches(const FAcFrameContextV2& Ctx, const FAcNativeParticleState& NativeCensus)
{
	const double Now = Ctx.World->GetTimeSeconds();
	for (auto It = PendingLaunches.CreateIterator(); It; ++It)
	{
		const double Age = Now - It.Value();
		if (Age > AcSpellPendingLaunchSeconds)
		{
			It.RemoveCurrent();
			continue;
		}
		// Where it is: its mirrored actor, else the client's pose of its root from one of its emitters. Until either is
		// known it waits.
		FVector Location{FVector::ZeroVector};
		bool bPlaced = false;
		if (const AActor* Actor = Mirror->FindMirroredActor(It.Key()))
		{
			Location = Actor->GetActorLocation();
			bPlaced = true;
		}
		else if (const FAcNativeParticleOwner* Owner = NativeCensus.GetOwners().Find(It.Key()))
		{
			for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner->Emitters)
			{
				FTransform Root;
				if ((EmitterPair.Value.Census.flags & AC_PARTICLE_EMITTER_VALID) &&
					FAcNativeParticleState::TryGetRootTransform(EmitterPair.Value.Census.pose, Ctx.World->OriginLocation, Root))
				{
					Location = Root.GetLocation();
					bPlaced = true;
					break;
				}
			}
		}
		if (!bPlaced)
		{
			continue;
		}
		// It has flown since its script played, the further the longer ago that was.
		LaunchWindupNear(Location, INDEX_NONE, Now, AcSpellWindupLaunchCm + Age * AcSpellLaunchReachCmPerSecond);
		It.RemoveCurrent();
	}
}

void UAcSpellEffectDomain::PresentAuras(uint32 ObjectId, const FAcNativeParticleOwner& Owner,
	const FAcFrameContextV2& Ctx, TSet<uint64>& OutSeen)
{
	const FAcSpellAuraTable& Table = FAcSpellAuraTable::Shipped();
	TMap<uint32, TArray<uint32, TInlineAllocator<4>>> ByScript;
	for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner.Emitters)
	{
		const FAcNativeParticleEmitter& Emitter = EmitterPair.Value;
		// A projectile's own emitters are the projectile half's, and a creature effect's its own, even should a family
		// name their script.
		if (!(Emitter.Census.flags & AC_PARTICLE_EMITTER_VALID) ||
			HasProjectileSystem(FAcSpellProjectileTable::Shipped().Classify(Emitter.Census.pose.setup_id, Emitter.Census.info_id)) ||
			ClaimsCreatureEmitter(Emitter.Census) || !ClaimsAuraEmitter(Emitter))
		{
			continue;
		}
		ByScript.FindOrAdd(Emitter.ScriptId).Add(Emitter.Census.instance_serial);
	}
	if (ByScript.IsEmpty())
	{
		return;
	}
	AActor* Actor = Mirror->FindMirroredActor(ObjectId);
	if (!Actor)
	{
		// Nothing to play it on yet; the claimed retail emitters stay hidden.
		return;
	}
	const double Now = Ctx.World->GetTimeSeconds();
	for (const TPair<uint32, TArray<uint32, TInlineAllocator<4>>>& Script : ByScript)
	{
		const uint64 Key = (static_cast<uint64>(ObjectId) << 32) | Script.Key;
		const FAcSpellAuraClaim Claim = Table.Classify(Script.Key);
		OutSeen.Add(Key);
		FAura& Aura = Auras.FindOrAdd(Key);
		if (Aura.OwnerSerial != Owner.Serial)
		{
			// A new incarnation of the object id: nothing the old aura did carries over.
			RetireAura(Aura);
			Aura = FAura{};
			Aura.OwnerSerial = Owner.Serial;
		}
		bool bNewInstance = false;
		for (const uint32 Instance : Script.Value)
		{
			bool bAlreadySeen = false;
			Aura.Instances.Add(Instance, &bAlreadySeen);
			bNewInstance |= !bAlreadySeen;
		}
		UNiagaraComponent* Component = Aura.Component.Get();
		if (!Component)
		{
			Aura.Component = SpawnAura(*Actor, *AuraSystems[Claim.Look], Claim.Level, Claim.Tint);
			if (UNiagaraComponent* Spawned = Aura.Component.Get())
			{
				// Its second colour (a ward's stars beside its plates); the first again for a spell of one colour.
				Spawned->SetVariableLinearColor(AcSpellTint2Parameter, Claim.Tint2);
				// And how retail's texture for it varies in hue, for a look that draws its like.
				Spawned->SetVariableLinearColor(AcSpellAccentParameter, Claim.Accent);
				Spawned->SetVariableFloat(AcSpellHueDriftParameter, Claim.HueDrift);
				// And whether its colour is a surface's, laid over the picture, or a light's, added to it.
				Spawned->SetVariableFloat(AcSpellLaidOverParameter, Claim.bLaidOver ? 1.0f : 0.0f);
			}
			Aura.StartedSeconds = Now;
		}
		else if (bNewInstance && Now - Aura.StartedSeconds >= AcSpellAuraReplaySeconds)
		{
			// A recast while the last one's emitters are still about: play it again from the start.
			Component->Activate(true);
			Aura.StartedSeconds = Now;
		}
		if (UNiagaraComponent* Playing = Aura.Component.Get())
		{
			// Where the body's joints are now, for what the look strings to it; chosen anew for a new actor.
			if (Aura.AnchorActor != Actor)
			{
				Aura.AnchorBones = AcSpellAuraAnchors::ChooseBones(*Actor);
				Aura.AnchorActor = Actor;
			}
			AcSpellAuraAnchors::Drive(*Playing, *Actor, Aura.AnchorBones);
		}
	}
	// One sheen to a body: the newest spell's. Buffs are cast one after another, and the last to land is the one the
	// body shows; an earlier one's swarm plays on without it.
	FAura* Newest = nullptr;
	FAcSpellAuraClaim NewestClaim;
	uint32 NewestInstance = 0;
	for (const TPair<uint32, TArray<uint32, TInlineAllocator<4>>>& Script : ByScript)
	{
		const FAcSpellAuraClaim Claim = Table.Classify(Script.Key);
		FAura& Aura = Auras.FindChecked((static_cast<uint64>(ObjectId) << 32) | Script.Key);
		if (!AuraSheens.IsValidIndex(Claim.Look) || !AuraSheens[Claim.Look])
		{
			continue;
		}
		// Two that started in one frame: the one whose emitters the client made last (its instance serials run on).
		uint32 Instance = 0;
		for (const uint32 Serial : Script.Value)
		{
			Instance = FMath::Max(Instance, Serial);
		}
		if (!Newest || Aura.StartedSeconds > Newest->StartedSeconds ||
			(Aura.StartedSeconds == Newest->StartedSeconds && Instance > NewestInstance))
		{
			if (Newest)
			{
				ClearAuraSheen(*Newest);
			}
			Newest = &Aura;
			NewestClaim = Claim;
			NewestInstance = Instance;
		}
		else
		{
			ClearAuraSheen(Aura);
		}
	}
	if (Newest)
	{
		PresentAuraSheen(*Newest, *Actor, *AuraSheens[NewestClaim.Look], NewestClaim.Tint, NewestClaim.Level,
			NewestClaim.bLaidOver, static_cast<float>(Now - Newest->StartedSeconds));
	}
}

void UAcSpellEffectDomain::RetireCreatureEffect(FCreatureEffect& Effect)
{
	AcRetireLook(Effect.Component);
}

void UAcSpellEffectDomain::PresentCreatureEffects(uint32 ObjectId, const FAcNativeParticleOwner& Owner,
	TSet<uint64>& OutSeen)
{
	const FAcCreatureEffectTable& Table = FAcCreatureEffectTable::Shipped();
	TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<4>> Looks;
	for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner.Emitters)
	{
		const AcParticleEmitterState& Census = EmitterPair.Value.Census;
		if (!(Census.flags & AC_PARTICLE_EMITTER_VALID) || !ClaimsCreatureEmitter(Census))
		{
			continue;
		}
		const int32 Look = Table.Classify(Census.pose.setup_id, Census.info_id);
		// A hide-only look draws nothing: its retail emitters just stay hidden.
		if (CreatureSystems.IsValidIndex(Look) && CreatureSystems[Look])
		{
			Looks.Add(Look);
		}
	}
	if (Looks.IsEmpty())
	{
		return;
	}
	AActor* Actor = Mirror->FindMirroredActor(ObjectId);
	if (!Actor)
	{
		// Nothing to play it on yet; the claimed retail emitters stay hidden.
		return;
	}
	for (const int32 Look : Looks)
	{
		const uint64 Key = (static_cast<uint64>(ObjectId) << 32) | static_cast<uint32>(Look);
		OutSeen.Add(Key);
		FCreatureEffect& Effect = CreatureEffects.FindOrAdd(Key);
		if (Effect.OwnerSerial != Owner.Serial)
		{
			// A new incarnation of the object id: nothing the old effect did carries over.
			RetireCreatureEffect(Effect);
			Effect = FCreatureEffect{};
			Effect.OwnerSerial = Owner.Serial;
		}
		if (!Effect.Component.IsValid())
		{
			// Also when its actor was rebuilt (the component went with it): play it again on the new one. Sized to the
			// creature the look was made for: the mirrored actor's bounds are its hidden Local rig's.
			const FAcCreatureEffectLook& Entry = *Table.GetLook(Look);
			const FVector2f SizeCm(Entry.HeightCm, Entry.RadiusCm);
			Effect.Component = SpawnAura(*Actor, *CreatureSystems[Look], 1.0f, Entry.Tint, &SizeCm);
		}
	}
}

void UAcSpellEffectDomain::ReleaseAll()
{
	for (TPair<uint64, FCreatureEffect>& Effect : CreatureEffects)
	{
		RetireCreatureEffect(Effect.Value);
	}
	CreatureEffects.Reset();
	for (TPair<uint64, FAura>& Aura : Auras)
	{
		RetireAura(Aura.Value);
	}
	Auras.Reset();
	// Everything off at once: the sheens playing out too (a time no sheen is younger than).
	TickFinishingSheens(TNumericLimits<double>::Max());
	for (TPair<uint32, FWindup>& Windup : Windups)
	{
		AcRetireLook(Windup.Value.Component);
	}
	Windups.Reset();
	RetireImpacts(0.0, /*bAll=*/true);
	for (TPair<uint32, FProjectile>& Projectile : Projectiles)
	{
		HideBody(Projectile.Key, Projectile.Value, /*bHide=*/false);
		RetireFlight(Projectile.Value.Flight);
	}
	Projectiles.Reset();
}

void UAcSpellEffectDomain::ReadScriptSpeeds(const FAcFrameContextV2& Ctx)
{
	if (!Ctx.Reader)
	{
		return;
	}
	TArray<AcScriptTypeEvent> Events;
	uint32 Dropped = 0;
	Ctx.Reader->ReadScriptTypeEvents(ScriptTypeLastSeq, Events, Dropped);
	const double Now = Ctx.World->GetTimeSeconds();
	for (const AcScriptTypeEvent& Event : Events)
	{
		if ((Event.script_type == AcSpellLaunchScriptType || Event.script_type == AcSpellExplodeScriptType) &&
			FMath::IsFinite(Event.speed))
		{
			ScriptSpeeds.Add(Event.object_id, {FMath::Clamp(Event.speed, 0.0f, 1.0f), Now});
		}
		if (Event.script_type == AcSpellLaunchScriptType)
		{
			// A projectile setting off, of any spell: the windup it leaves hands over to it (HandOverToLaunches).
			PendingLaunches.Add(Event.object_id, Now);
		}
	}
	for (auto It = ScriptSpeeds.CreateIterator(); It; ++It)
	{
		if (!Projectiles.Contains(It.Key()) && Now - It.Value().Value > AcSpellScriptSpeedSeconds)
		{
			It.RemoveCurrent();
		}
	}
}

float UAcSpellEffectDomain::GetProjectileLevel(uint32 ObjectId, float Fallback) const
{
	const TPair<float, double>* Speed = ScriptSpeeds.Find(ObjectId);
	return Speed ? Speed->Key : Fallback;
}

void UAcSpellEffectDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld || !Ctx.Frame || !Ctx.World || !Effects || !Mirror || !IsActive())
	{
		ReleaseAll();
		return;
	}
	if (!bLookPrewarmRequested)
	{
		StartAsyncLookAssetPrewarm();
	}
	RetireImpacts(Ctx.World->GetTimeSeconds(), /*bAll=*/false);
	const FAcNativeParticleState& NativeCensus = Effects->GetNativeParticles();
	if (NativeCensus.GetBridgeEpoch() != CensusBridgeEpoch || NativeCensus.GetParticleEpoch() != CensusParticleEpoch)
	{
		// A new census: owner serials start over, so nothing tracked under the old one carries across, nor what the
		// script ring said of an object id that may now name something else (its speed, a launch still pending).
		ReleaseAll();
		ScriptSpeeds.Reset();
		PendingLaunches.Reset();
		CensusBridgeEpoch = NativeCensus.GetBridgeEpoch();
		CensusParticleEpoch = NativeCensus.GetParticleEpoch();
	}
	ReadScriptSpeeds(Ctx);
	const FAcSpellProjectileTable& Table = FAcSpellProjectileTable::Shipped();
	TSet<uint32> Seen;
	TSet<uint64> SeenAuras;
	TSet<uint32> SeenWindups;
	TSet<uint64> SeenCreatureEffects;
	const bool bSpells = AreSpellEffectsOn();
	const bool bCreatures = AreCreatureEffectsOn();
	for (const TPair<uint32, FAcNativeParticleOwner>& OwnerPair : NativeCensus.GetOwners())
	{
		if (!OwnerPair.Value.bPresent)
		{
			continue;
		}
		if (bCreatures)
		{
			PresentCreatureEffects(OwnerPair.Key, OwnerPair.Value, SeenCreatureEffects);
		}
		if (!bSpells)
		{
			// Creature effects alone: no aura or projectile is claimed, and those tracked retire below.
			continue;
		}
		PresentAuras(OwnerPair.Key, OwnerPair.Value, Ctx, SeenAuras);
		PresentWindup(OwnerPair.Key, OwnerPair.Value, Ctx, SeenWindups);
		const AcParticleEmitterState* FlightEmitter = nullptr;
		FAcSpellProjectileClaim FlightClaim;
		TArray<TPair<const AcParticleEmitterState*, FAcSpellProjectileClaim>, TInlineAllocator<4>> NewImpacts;
		FProjectile* Known = Projectiles.Find(OwnerPair.Key);
		if (Known && Known->Rules.IsNewIncarnation(OwnerPair.Value.Serial))
		{
			HideBody(OwnerPair.Key, *Known, /*bHide=*/false);
			RetireFlight(Known->Flight);
			Projectiles.Remove(OwnerPair.Key);
			Known = nullptr;
		}
		bool bClaimed = false;
		bool bRetailImpact = false;
		for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : OwnerPair.Value.Emitters)
		{
			const AcParticleEmitterState& Census = EmitterPair.Value.Census;
			if (!(Census.flags & AC_PARTICLE_EMITTER_VALID))
			{
				continue;
			}
			const FAcSpellProjectileClaim Claim = Table.Classify(Census.pose.setup_id, Census.info_id);
			if (!HasProjectileSystem(Claim))
			{
				// A retail strike still ends our flight, even while the Launch emitter lingers.
				if (Claim.Phase == EAcSpellProjectilePhase::Impact)
				{
					EnsureProjectileLookLoaded(Claim.Look, false);
					bRetailImpact |= FlightSystems.IsValidIndex(Claim.Look) && FlightSystems[Claim.Look];
				}
				continue;
			}
			bClaimed = true;
			if (Claim.Phase == EAcSpellProjectilePhase::Flight)
			{
				// A stopped flight emitter is the bolt going out; its retail tail stays hidden all the same.
				if (!(Census.flags & AC_PARTICLE_EMITTER_STOPPED) &&
					(!FlightEmitter || Claim.Level > FlightClaim.Level))
				{
					FlightEmitter = &Census;
					FlightClaim = Claim;
				}
			}
			else if (!Known || Known->Rules.WantsImpact(Census.instance_serial))
			{
				NewImpacts.Add({&Census, Claim});
			}
		}
		// A projectile no emitter claims now is kept while it is in the census, for the impacts it played.
		if (!bClaimed && !Known && !bRetailImpact)
		{
			continue;
		}
		Seen.Add(OwnerPair.Key);
		FProjectile& Projectile = Projectiles.FindOrAdd(OwnerPair.Key);
		const bool bDrawFlight = Projectile.Rules.Sight(OwnerPair.Value.Serial, bClaimed, FlightEmitter != nullptr,
			bRetailImpact);
		FTransform Transform;
		if (bDrawFlight && GetProjectileTransform(OwnerPair.Key, *FlightEmitter, Ctx, Transform))
		{
			const bool bFlying = Projectile.Flight.Component.IsValid();
			PresentFlight(Projectile.Flight, FlightClaim.Look, GetProjectileLevel(OwnerPair.Key, FlightClaim.Level),
				Transform, Ctx, Dt);
			if (!bFlying && Projectile.Flight.Component.IsValid())
			{
				LaunchWindupNear(Transform.GetLocation(), FlightClaim.Look, Ctx.World->GetTimeSeconds(),
					AcSpellWindupLaunchCm);
			}
		}
		else
		{
			// No flight running, the bolt has struck, or nowhere to place it this frame: never leave it at a stale
			// place.
			RetireFlight(Projectile.Flight);
		}
		Projectile.Rules.Flew(Projectile.Flight.Component.IsValid());
		for (const TPair<const AcParticleEmitterState*, FAcSpellProjectileClaim>& Impact : NewImpacts)
		{
			// Played once it is placed; until then it is tried again each frame.
			if (GetProjectileTransform(OwnerPair.Key, *Impact.Key, Ctx, Transform) &&
				PlayImpact(Impact.Value.Look, GetProjectileLevel(OwnerPair.Key, Impact.Value.Level), Transform,
					Projectile.Flight, Ctx))
			{
				Projectile.Rules.Struck(Impact.Key->instance_serial);
			}
		}
		HideBody(OwnerPair.Key, Projectile, Projectile.Rules.WantsBodyHidden());
	}
	for (auto It = Projectiles.CreateIterator(); It; ++It)
	{
		if (Seen.Contains(It.Key()))
		{
			continue;
		}
		FProjectile& Gone = It.Value();
		RetireFlight(Gone.Flight);
		Gone.Rules.LeftCensus();
		const AActor* Body = Gone.HiddenBody.Get();
		if (Gone.Rules.KeepsAfterCensus(bSpells, Body && Mirror->FindMirroredActor(It.Key()) == Body))
		{
			continue;
		}
		HideBody(It.Key(), Gone, /*bHide=*/false);
		It.RemoveCurrent();
	}
	for (auto It = Auras.CreateIterator(); It; ++It)
	{
		// The script's emitters are gone, or the object: what is in the air finishes.
		if (!SeenAuras.Contains(It.Key()))
		{
			LetAuraSheenFinish(It.Value());
			RetireAura(It.Value());
			It.RemoveCurrent();
		}
	}
	TickFinishingSheens(Ctx.World->GetTimeSeconds());
	for (auto It = CreatureEffects.CreateIterator(); It; ++It)
	{
		// The look's emitters are gone (the creature died or left), or the object.
		if (!SeenCreatureEffects.Contains(It.Key()))
		{
			RetireCreatureEffect(It.Value());
			It.RemoveCurrent();
		}
	}
	if (bSpells)
	{
		HandOverToLaunches(Ctx, NativeCensus);
	}
	else
	{
		PendingLaunches.Reset();
	}
	FadeWindups(SeenWindups, Dt, Ctx.World->GetTimeSeconds());
}

// Edit spell_projectiles_v1.json, spell_auras_v1.json, spell_casting_v1.json or creature_effects_v1.json and see it
// on the next frame: all are read again, every look's systems loaded again and everything drawn dropped, so each is
// classified anew.
static FAutoConsoleCommandWithWorldAndArgs GAcSpellEffectsTableReloadCommand(
	TEXT("ac.SpellEffectsTableReload"),
	TEXT("Read Resources/Effects/spell_projectiles_v1.json, spell_auras_v1.json, spell_casting_v1.json and ")
	TEXT("creature_effects_v1.json again and re-place the live spell and creature effects. A malformed table is ")
	TEXT("refused and the one in use kept."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		FString Error;
		const bool bProjectiles = FAcSpellProjectileTable::ReloadShipped(Error);
		if (!bProjectiles)
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.SpellEffectsTableReload: kept the projectile table in use: %s"), *Error);
		}
		const bool bAuras = FAcSpellAuraTable::ReloadShipped(Error);
		if (!bAuras)
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.SpellEffectsTableReload: kept the aura table in use: %s"), *Error);
		}
		const bool bCasting = FAcSpellCastingTable::ReloadShipped(Error);
		if (!bCasting)
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.SpellEffectsTableReload: kept the casting table in use: %s"), *Error);
		}
		const bool bCreatures = FAcCreatureEffectTable::ReloadShipped(Error);
		if (!bCreatures)
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.SpellEffectsTableReload: kept the creature effect table in use: %s"),
				*Error);
		}
		if (!bProjectiles && !bAuras && !bCasting && !bCreatures)
		{
			return;
		}
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcSpellEffectDomain* Domain = Bridge ? Bridge->GetDomain<UAcSpellEffectDomain>() : nullptr;
		if (Domain)
		{
			Domain->ReloadLooks();
		}
		UE_LOG(LogAcBridge, Display, TEXT("ac.SpellEffectsTableReload: reloaded%s"),
			Domain ? TEXT(", live spell effects re-placed") : TEXT(" (no bridge in this world)"));
	}));
