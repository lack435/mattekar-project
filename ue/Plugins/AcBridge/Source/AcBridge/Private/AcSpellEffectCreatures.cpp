#include "AcSpellEffectDomain.h"

#include "AcCreatureEffectTable.h"
#include "AcCreaturePilotComponent.h"
#include "AcFrameContext.h"
#include "AcNativeParticleState.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

// ACE corpse weenie class id: corpses inherit their creature's defaultScript, so idle auras retire on death.
static constexpr uint32 AcCorpseWeenieClassId = 21;

FString UAcSpellEffectDomain::ActivePilotNameForObject(uint32 ObjectId) const
{
	if (ObjectId == 0)
	{
		return FString();
	}
	const UWorld* World = GetWorld();
	if (!World && Mirror)
	{
		if (const AActor* Actor = Mirror->FindMirroredActor(ObjectId))
		{
			World = Actor->GetWorld();
		}
	}
	if (!World)
	{
		return FString();
	}
	if (const UAcCreaturePilotComponent* Pilot = UAcCreaturePilotComponent::FindPresenting(*World, ObjectId))
	{
		return Pilot->GetPayloadName();
	}
	return FString();
}

bool UAcSpellEffectDomain::ClaimsCreatureEmitter(const AcParticleEmitterState& Emitter, uint32 OwnerObjectId) const
{
	const FAcCreatureEffectTable& Table = FAcCreatureEffectTable::Shipped();
	const FString PilotName = (OwnerObjectId != 0 && Table.HasPilotScopedLooks(Emitter.pose.setup_id))
		? ActivePilotNameForObject(OwnerObjectId) : FString();
	const int32 Look = Table.Classify(Emitter.pose.setup_id, Emitter.info_id, PilotName);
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

void UAcSpellEffectDomain::RetireCreatureEffect(FCreatureEffect& Effect)
{
	if (UNiagaraComponent* Component = Effect.Component.Get())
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
	Effect.Component.Reset();
}

void UAcSpellEffectDomain::PresentCreatureEffects(uint32 ObjectId, const FAcNativeParticleOwner& Owner,
	const FAcFrameContextV2& Ctx, TSet<uint64>& OutSeen)
{
	// A dead or dying creature's corpse still carries its setup's defaultScript emitters on ACE (class_id 21),
	// so its claimed retail emitters stay hidden while the standing Niagara creature aura retires on death.
	const TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
		Ctx.PresentationProvider.GetPresentationFrame();
	if (Frame)
	{
		if (Frame->DyingCreatures.Contains(ObjectId))
		{
			return;
		}
		if (const FAcAnimatedObjectPresentationFrameV1* Animated = Frame->FindObject(ObjectId);
			Animated && Animated->Object.weenie_class_id == AcCorpseWeenieClassId)
		{
			return;
		}
	}
	const FAcCreatureEffectTable& Table = FAcCreatureEffectTable::Shipped();
	FString CachedPilotName;
	UAcCreaturePilotComponent* ActivePilot = nullptr;
	bool bResolvedPilot = false;
	TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<4>> Looks;
	for (const TPair<uint32, FAcNativeParticleEmitter>& EmitterPair : Owner.Emitters)
	{
		const AcParticleEmitterState& Census = EmitterPair.Value.Census;
		if (!(Census.flags & AC_PARTICLE_EMITTER_VALID))
		{
			continue;
		}
		if (!bResolvedPilot && Table.HasPilotScopedLooks(Census.pose.setup_id))
		{
			ActivePilot = Ctx.World ? UAcCreaturePilotComponent::FindPresenting(*Ctx.World, ObjectId) : nullptr;
			CachedPilotName = ActivePilot ? ActivePilot->GetPayloadName() : ActivePilotNameForObject(ObjectId);
			bResolvedPilot = true;
		}
		if (!ClaimsCreatureEmitter(Census, ObjectId))
		{
			continue;
		}
		const int32 Look = Table.Classify(Census.pose.setup_id, Census.info_id, CachedPilotName);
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
		if (ActivePilot && !Table.GetLook(Look)->PilotName.IsEmpty())
		{
			if (UNiagaraComponent* ActiveComponent = Effect.Component.Get())
			{
				ActivePilot->BindWaterAuraComponent(*ActiveComponent);
			}
		}
	}
}
