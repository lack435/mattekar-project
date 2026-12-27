// ============================================================================
// UAcEffectsDomain retail script-event consumer.
// ============================================================================

#include "AcEffectsDomain.h"
#include "AcSetupLightService.h"
#include "Engine/World.h"
#include "AcStaticParticles.h"
#include "Util/AcParticleMotionMath.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcSurfaceResponseDomain.h"          // ADR 0029 environment-state seam publisher
#include "AcEnvironmentInteractionDomain.h"   // ADR 0029 contact-frame seam publisher
#include "MattekarRenditionSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"    // v20 script-event ring (ReadScriptEvents)
#include "AcAssetLibrary.h"
#include "AcFrameContext.h"
#include "AcDomainProfile.h"
#include "AcObjectMirrorEffectsInternal.h"
#include "Util/AcFrameMath.h"
#include "HAL/IConsoleManager.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/LightComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "AcBridgeLog.h"

namespace
{
	using AcEffectsDomainPrivate::MaxTrackedEffectEmitters;
	using AcEffectsDomainPrivate::ResolvePartAttachmentBone;
}

// Drain the play_script event ring (protocol v20) and replay each script's bounded emitters on
// the target's mirrored actor -- the spell cast flash / projectile trail / impact burst /
// torch flicker effects the client fires via CPhysicsObj::play_script. Mount at the actor
// root + the record's raw hook offset when no live part socket is available. Each component
// self-destroys when its bounded emitter finishes (datpipe exports bounded scripts only).
void UAcEffectsDomain::ConsumeScriptEvents(const FAcFrameContextV2& Ctx)
{
	const bool bSourceEpochChanged = ScriptSourceEpoch.IsValid() &&
		!(ScriptSourceEpoch == Ctx.PresentationFrame().SourceEpoch);
	if (bSourceEpochChanged)
	{
		++ScriptRingGeneration;
		ScriptEventsLastSeq = ~0u;
		ScriptEventsExtendedSeq = 0;
		ConfirmedScriptLifetimes.Reset();
	}
	ScriptSourceEpoch = Ctx.PresentationFrame().SourceEpoch;
	ScriptEventFrame.SourceEpoch = Ctx.PresentationFrame().SourceEpoch;
	ScriptEventFrame.RingGeneration = ScriptRingGeneration;
	ScriptEventFrame.SequenceBefore = ScriptEventsExtendedSeq;
	ScriptEventFrame.SequenceAfter = ScriptEventsExtendedSeq;
	ScriptEventFrame.SourceFrameIndex = Ctx.PresentationFrame().SourceFrameIndex;
	ScriptEventFrame.Dropped = 0;
	ScriptEventFrame.bDiscontinuity = false;
	ScriptEventFrame.Events.Reset();
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (Reader == nullptr)
	{
		return;
	}
	TArray<AcScriptEvent> Events;
	FAcBridgeReader::FScriptEventReadResult ReadResult;
	Reader->ReadScriptEvents(ScriptEventsLastSeq, Events, ReadResult);
	if (ReadResult.bDiscontinuity || bSourceEpochChanged)
	{
		if (!bSourceEpochChanged) { ++ScriptRingGeneration; }
		ScriptEventsExtendedSeq = 0;
		ScriptEventFrame.RingGeneration = ScriptRingGeneration;
		ScriptEventFrame.SequenceBefore = 0;
		ScriptEventFrame.SequenceAfter = 0;
		ScriptEventFrame.Dropped = ReadResult.Dropped + Events.Num();
		ScriptEventFrame.bDiscontinuity = true;
		Events.Reset();
	}
	const bool bCompleteFrame = Ctx.PresentationFrame().bCoherent &&
		Ctx.PresentationFrame().bObjectTableComplete;
	if (!bCompleteFrame)
	{
		ScriptEventFrame.Dropped += Events.Num();
		ScriptEventFrame.bDiscontinuity = true;
		Events.Reset();
	}
	const uint64 BatchSequenceBefore = ScriptEventsExtendedSeq;
	ScriptEventsExtendedSeq += Events.Num();
	ScriptEventFrame.SequenceAfter = ScriptEventsExtendedSeq;
	for (const AcScriptEvent& Ev : Events)
	{
		AActor* Actor = FindMirroredActor(Ev.object_id);
		if (Actor == nullptr)
		{
			++ScriptEventFrame.Dropped;
			continue; // effect on an unmirrored object (e.g. despawned same frame)
		}
		const FAcAnimatedObjectPresentationFrameV1* Published =
			Ctx.PresentationFrame().Objects.FindByPredicate(
				[&Ev](const FAcAnimatedObjectPresentationFrameV1& Item)
				{
					return Item.Object.object_id == Ev.object_id;
				});
		const uint64 HostGeneration = Mirror->GetActorHostGeneration(Ev.object_id);
		const FScriptObjectLifetime* Confirmed = ConfirmedScriptLifetimes.Find(Ev.object_id);
		if (Published == nullptr || HostGeneration == 0 || Confirmed == nullptr ||
			Confirmed->ObjectEpoch != Published->ObjectEpoch ||
			Confirmed->ActorHostGeneration != HostGeneration ||
			ScriptTransitionedObjectIds.Contains(Ev.object_id))
		{
			++ScriptEventFrame.Dropped;
			continue;
		}
		FScriptEffectEventV1& PublishedEvent =
			ScriptEventFrame.Events.AddDefaulted_GetRef();
		PublishedEvent.SourceEpoch = ScriptEventFrame.SourceEpoch;
		PublishedEvent.ObjectEpoch = Published->ObjectEpoch;
		PublishedEvent.ActorHostGeneration = HostGeneration;
		PublishedEvent.ScriptEventSequence = BatchSequenceBefore +
			static_cast<uint64>(&Ev - Events.GetData());
		PublishedEvent.SourceFrameIndex = ScriptEventFrame.SourceFrameIndex;
		PublishedEvent.ObjectId = Ev.object_id;
		PublishedEvent.ScriptId = Ev.script_id;

		// (1) Spawn this script's particle emitters (many scripts -- e.g. the reform half of the
		//     recall hide/unhide -- have none and only stop emitters + fade the mesh below).
		// Native requests wait for their executed program, including a same-frame new actor; never replay a
		// flattened script while that program is pending (or play the two implementations together).
		const TArray<FAcEmitterSpec>* Specs = (Ctx.Reader && Ctx.Reader->IsNative()) || NativeParticles.Owns(Ev.object_id)
			? nullptr : Assets->FindScriptParticleSpecs(Ev.script_id);
		if (Specs)
		{
			UE_LOG(LogAcObjectMirror, Verbose, TEXT("play_script 0x%08X on 0x%08X: %d emitter(s)"),
				Ev.script_id, Ev.object_id, Specs->Num());
			for (const FAcEmitterSpec& Spec : *Specs)
			{
				if (Spec.MaxParticles <= 0)
				{
					continue; // could never finish -> bDestroyWhenDone would leak (see anim hooks)
				}
				FString AuthorizedMeshPath;
				UStaticMesh* Mesh =
					CharacterPresentation != nullptr &&
					CharacterPresentation->GetAuthorizedScriptEffectMeshPath(
						Spec.GfxId, AuthorizedMeshPath)
					? Assets->ResolveParticleMesh(Spec.GfxId)
					: nullptr;
				if (Mesh == nullptr)
				{
					continue;
				}
				const FAcParticleVisual* Visual = Assets->ResolveParticleVisual(Spec.GfxId, Mesh, 0, Spec.EmitterInfoId);
				if (!Visual) { continue; }
				// Persistent (unbounded) emitters run until a StopParticle event ends them (the
				// recall dissolve's per-part particles): don't self-destruct, register by
				// (object,emitter_id), and cap as a fail-safe. Bounded ones self-destruct as before.
				const bool bPersistent = Spec.IsPersistent();
				if (TransientEmitters.Num() >= MaxTrackedEffectEmitters)
				{
					++EmitterCapacityDrops;
					continue;
				}
				UAcParticleComponent* Emitter = NewObject<UAcParticleComponent>(Actor);
				TransientEmitters.Add(Emitter);
				Emitter->bDestroyWhenDone = !bPersistent;
				Emitter->MaxLifetimeSeconds = bPersistent ? 20.0f : 0.0f;
				Emitter->SetDrawPolicy(Assets->GetParticleDrawPolicy(Spec.GfxId), Assets);
				// A record with a REAL part index carries a part-relative offset (no setup to bake
				// frames against at export time), so on a skeletal actor mount at that part's bone
				// socket -- the same "bone_NN" sockets the anim-hook emitters and part-swap
				// followers use. Unlike persistent setup emitters, these event-bound effects are
				// short-lived and must follow the live part; the component survives runtime-rig mesh
				// swaps and resolves the same stable PartNN socket name on the replacement rig. The
				// DAT's uint -1 "no part" (most scripted effects; normalized to PartIndex -1 by the
				// parser) and static mirrors mount at the object origin.
				USceneComponent* Mount = Actor->GetRootComponent();
				FName Socket = NAME_None;
				if (Spec.PartIndex >= 0)
				{
					if (const ASkeletalMeshActor* SkA = Cast<ASkeletalMeshActor>(Actor))
					{
						if (USkeletalMeshComponent* SMC = SkA->GetSkeletalMeshComponent())
						{
							Mount = SMC;
							Socket = ResolvePartAttachmentBone(SMC, Spec.PartIndex);
						}
					}
				}
				Emitter->AttachToComponent(Mount, FAttachmentTransformRules::KeepRelativeTransform, Socket);
				Emitter->RegisterComponent();
				Emitter->InitEmitter(Spec, *Visual);
				if (bPersistent && Spec.EmitterId != 0)
				{
					const uint64 Key = ((uint64)Ev.object_id << 32) | (uint32)Spec.EmitterId;
					// The client's emitter-instance table holds ONE emitter per id per object, so a
					// re-create of the same id supersedes the previous. The recall plays its per-part
					// dissolve TWICE with the same ids (0x...332 then 0x...331); without stopping the
					// old set here it would be orphaned -- the reform stops only the newest -- and
					// linger to the safety cap (~10s past acclient). Stop the superseded one now.
					TWeakObjectPtr<UAcParticleComponent> Prev;
					if (ScriptPersistentEmitters.RemoveAndCopyValue(Key, Prev))
					{
						if (UAcParticleComponent* PrevComp = Prev.Get())
						{
							PrevComp->bDestroyWhenDone = true;
							PrevComp->Stop();
						}
					}
					ScriptPersistentEmitters.Add(Key, Emitter);
				}
			}
		}

		// (2) StopParticleHooks: gracefully end the persistent emitters this script targets by
		//     emitter_id -- the reform stopping the held per-part dissolve particles. They fade over
		//     their remaining lifespan, then self-destruct.
		if (const TArray<uint32>* StopIds = Assets->FindScriptStopEmitters(Ev.script_id))
		{
			for (uint32 Eid : *StopIds)
			{
				TWeakObjectPtr<UAcParticleComponent> Found;
				if (ScriptPersistentEmitters.RemoveAndCopyValue(((uint64)Ev.object_id << 32) | Eid, Found))
				{
					if (UAcParticleComponent* Comp = Found.Get())
					{
						Comp->bDestroyWhenDone = true;
						Comp->Stop();
					}
				}
			}
		}

		// (3) TransparentHooks: crossfade the object's MESH -- the recall dissolve fades the player
		//     out (Start 0 -> End 1) and the reform fades it back (1 -> 0). Time 0 = snap.
		//     SCOPED to skeletal actors: hide/unhide is a creature/player effect, and the dissolve
		//     material swap is only meaningful for the character meshes -- guarding here keeps a
		//     stray transparent script on a world/static object from swapping its material.
		if (Cast<ASkeletalMeshActor>(Actor))
		{
			if (const TArray<UAcAssetLibrary::FAcTransparentRamp>* Ramps = Assets->FindScriptTransparentRamps(Ev.script_id))
			{
				for (const UAcAssetLibrary::FAcTransparentRamp& R : *Ramps)
				{
					// One crossfade per object at a time: a new ramp supersedes any in flight. The value
					// is HELD in ActorDissolveHold and re-applied every frame by TickDissolves. NOTE:
					// only whole-object ramps exist in the retail dat (verified); per-part / multi-ramp
					// transparency collapses to whole-object here and is warned about at manifest load.
					ActiveDissolves.RemoveAll([&Ev](const FAcActiveDissolve& D) { return D.ObjectId == Ev.object_id; });
					if (R.Time <= 0.0f)
					{
						ActorDissolveHold.Add(Ev.object_id, R.End);
					}
					else
					{
						FAcActiveDissolve D; D.ObjectId = Ev.object_id; D.From = R.Start; D.To = R.End; D.Duration = R.Time; D.Elapsed = 0.0f;
						ActiveDissolves.Add(D);
						ActorDissolveHold.Add(Ev.object_id, R.Start);
					}
				}
			}
		}
	}
	if (bCompleteFrame)
	{
		ConfirmedScriptLifetimes.Reset();
		for (const FAcAnimatedObjectPresentationFrameV1& Published :
			Ctx.PresentationFrame().Objects)
		{
			const uint64 HostGeneration =
				Mirror->GetActorHostGeneration(Published.Object.object_id);
			if (HostGeneration == 0) { continue; }
			FScriptObjectLifetime& Lifetime =
				ConfirmedScriptLifetimes.FindOrAdd(Published.Object.object_id);
			Lifetime.ObjectEpoch = Published.ObjectEpoch;
			Lifetime.ActorHostGeneration = HostGeneration;
		}
	}
}
