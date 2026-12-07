#include "AcSpellWakeDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcNativeParticleState.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcSpellCastingTable.h"
#include "AcSpellWakeFlights.h"
#include "AcSpellWakeTable.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcWindWake.h"

static TAutoConsoleVariable<int32> CVarSpellWakes(
	TEXT("ac.SpellWakes"), 1,
	TEXT("1: passing spell projectiles stir the wind along their paths (grass, foliage, fire, water, weapon smoke, ")
	TEXT("hanging fixtures). 0: only the weather moves them."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarSpellWakeScale(
	TEXT("ac.SpellWakeScale"), 1.0f,
	TEXT("Scales every spell wake's strength (spell_wakes_v1.json sets each element's)."),
	ECVF_Default);

// Edit spell_wakes_v1.json and see it on the next cast.
static FAutoConsoleCommand GAcSpellWakesTableReloadCommand(
	TEXT("ac.SpellWakesTableReload"),
	TEXT("Read Resources/Effects/spell_wakes_v1.json again. A malformed table is refused and the one in use kept."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FString Error;
		if (!FAcSpellWakeTable::ReloadShipped(Error))
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.SpellWakesTableReload: kept the wake table in use: %s"), *Error);
			return;
		}
		UE_LOG(LogAcBridge, Log, TEXT("ac.SpellWakesTableReload: %d projectile weenies"),
			FAcSpellWakeTable::Shipped().Num());
	}));

// A casting windup's burst at its first stage and at its tenth: about a strong front's push at the orb (a level I bolt's
// wake is 1), felt this far out (cm), straight out from the orb.
static constexpr float AcWindupBurstFirstStrength = 0.5f;
static constexpr float AcWindupBurstLastStrength = 1.5f;
static constexpr float AcWindupBurstFirstReachCm = 300.0f;
static constexpr float AcWindupBurstLastReachCm = 600.0f;

void UAcSpellWakeDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	Flights = MakeShared<FAcSpellWakeFlights>();
	WindupBursts = MakeShared<FAcSpellWindupBursts>();
}

void UAcSpellWakeDomain::ObserveWindups(const FAcFrameContextV2& Ctx, double Now)
{
	if (!Effects || !WindupBursts || !Ctx.World)
	{
		return;
	}
	const FIntVector WorldOrigin = Ctx.World->OriginLocation;
	// Where each caster is in its animation: a windup's, or past it (the cast gesture, its recovery).
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Presentation =
		Ctx.PresentationProvider.GetPresentationFrame();
	const FAcNativeParticleState& Census = Effects->GetNativeParticles();
	// A new census epoch numbers its owners and emitters afresh.
	if (Census.GetBridgeEpoch() != WindupCensusBridgeEpoch || Census.GetParticleEpoch() != WindupCensusParticleEpoch)
	{
		WindupBursts->Reset();
		WindupCensusBridgeEpoch = Census.GetBridgeEpoch();
		WindupCensusParticleEpoch = Census.GetParticleEpoch();
	}
	const FAcSpellCastingTable& Table = FAcSpellCastingTable::Shipped();
	const FVector Origin(WorldOrigin);
	TArray<FAcSpellWindupBursts::FStageEmitter, TInlineAllocator<16>> Stages;
	for (const TPair<uint32, FAcNativeParticleOwner>& Owner : Census.GetOwners())
	{
		// Missing from this census (not retired): its windup keeps its place until it shows again or is forgotten.
		if (!Owner.Value.bPresent)
		{
			continue;
		}
		Stages.Reset();
		FVector Orb{FVector::ZeroVector};
		for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner.Value.Emitters)
		{
			const FAcNativeParticleEmitter& Emitter = EmitterPair.Value;
			if (!(Emitter.Census.flags & AC_PARTICLE_EMITTER_VALID) || !Emitter.Range.child_cell_id)
			{
				continue;
			}
			const FAcSpellCastingClaim Claim = Table.Classify(Emitter.Census.info_id);
			if (!Claim.IsStage())
			{
				continue;
			}
			// Every stage hangs off the caster's root at one hook, in front of the chest: the orb.
			if (Stages.IsEmpty())
			{
				Orb = FAcNativeParticleState::ChildOrigin(Emitter.Range, WorldOrigin);
			}
			Stages.Add({Emitter.Census.instance_serial, Claim.Stage});
		}
		// An incoherent frame republishes the last observations, so its playback may be stale: unknown.
		const FAcAnimatedObjectPresentationFrameV1* Animated = Presentation && Presentation->bCoherent
			? Presentation->FindObject(Owner.Key) : nullptr;
		// Unknown counts as still winding up: only a playback seen past the windup ends it early.
		const bool bWindupAnimation = !Animated || !(Animated->Object.playback_flags & AC_PLAYBACK_VALID) ||
			Table.GetWindupFrames(Animated->Object.playback_anim_id) > 0.0f;
		float Stage = 0.0f;
		if (!WindupBursts->Observe(FAcSpellWindupBursts::CasterKey(Owner.Key, Owner.Value.Serial), Stages, bWindupAnimation,
			Now, Stage))
		{
			continue;
		}
		// Out from the orb the caster is drawn with (a moving caster is drawn a little behind the census, #4742).
		const FVector Drawn = Mirror ? Mirror->GetNewestToDrawn(Owner.Key).TransformPosition(Orb) : Orb;
		FAcSpellWake Burst;
		Burst.Strength = FMath::Lerp(AcWindupBurstFirstStrength, AcWindupBurstLastStrength, Stage);
		Burst.ReachCm = FMath::Lerp(AcWindupBurstFirstReachCm, AcWindupBurstLastReachCm, Stage);
		Burst.Spread = 1.0f;
		Flights->Burst(Drawn + Origin, Now, Burst);
	}
	WindupBursts->Forget(Now);
}

void UAcSpellWakeDomain::Clear(UWorld* World)
{
	if (Flights)
	{
		Flights->Reset();
	}
	if (WindupBursts)
	{
		WindupBursts->Reset();
	}
	if (!bPublished || !World || !Assets || !Assets->BiomeMotionMPC)
	{
		return;
	}
	if (UMaterialParameterCollectionInstance* Weather = World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
	{
		AcWindWake::Write(*Weather, AcWindWake::FState{});
	}
	bPublished = false;
}

void UAcSpellWakeDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Ctx.bInWorld || !Ctx.Frame || !Ctx.World || !Mirror || !Flights || CVarSpellWakes.GetValueOnGameThread() == 0)
	{
		Clear(Ctx.World);
		return;
	}
	const double Now = Ctx.World->GetTimeSeconds();
	const FVector Origin(Ctx.World->OriginLocation);
	const FAcSpellWakeTable& Table = FAcSpellWakeTable::Shipped();
	const uint32 Count = FMath::Min<uint32>(Ctx.Frame->header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcObject& Object = Ctx.Frame->objects[Index];
		// A spent missile the client holds still (static placement: blades and bolts lying where they struck) stirs
		// nothing; its flight, if any, ends there.
		if (!(Object.flags & AC_OBJ_IS_MISSILE) || (Object.flags & AC_OBJ_STATIC_PLACEMENT) ||
			Object.weenie_class_id == 0)
		{
			continue;
		}
		const FAcSpellWake* Wake = Table.Find(Object.weenie_class_id);
		// The mirrored actor is where the projectile is drawn (hidden or not: a Remastered look draws in its place).
		const AActor* Actor = Wake ? Mirror->FindMirroredActor(Object.object_id) : nullptr;
		if (Actor)
		{
			Flights->Observe(Object.object_id, Actor->GetActorLocation() + Origin, Now, *Wake);
		}
	}
	ObserveWindups(Ctx, Now);
	if (Flights->IsEmpty() && !bPublished)
	{
		return;
	}
	AcWindWake::FState State;
	Flights->Build(Now, Origin, CVarSpellWakeScale.GetValueOnGameThread(), State);
	if (!Assets || !Assets->BiomeMotionMPC)
	{
		return;
	}
	if (UMaterialParameterCollectionInstance* Weather = Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
	{
		AcWindWake::Write(*Weather, State);
		bPublished = !State.Slots.IsEmpty();
	}
}

void UAcSpellWakeDomain::OnBridgeLost()
{
	Clear(GetWorld());
}
