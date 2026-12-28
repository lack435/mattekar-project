#include "AcStaticParticles.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatAnimation.h"
#include "AcNativeParticleState.h"
#include "AcNativeParticleEvents.h"
#include "AcNativePresentationAudit.h"
#include "Engine/World.h"

void UAcStaticParticleComponent::SetSessionDriven()
{
	bSessionDriven = true;
	// Registration would otherwise switch the tick on.
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetComponentTickEnabled(false);
	for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
	{
		if (UAcParticleComponent* Emitter = Entry.Value.Component.Get(); IsValid(Emitter))
		{
			Emitter->bIgnoreOwnerHidden = true;
			Emitter->SetScenePresentationEnabled(false);
		}
	}
}

bool UAcStaticParticleComponent::PlayScript(uint32 ScriptId)
{
	if (!Programs || !Queue.Enqueue(ScriptId, Clock, Programs->Scripts))
	{
		return false;
	}
	AdvanceProgram(0.0f);
	return true;
}

bool UAcStaticParticleComponent::ApplySessionEvent(const FAcNativeParticleEvent& Event,
	const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe>& Audit, double Now)
{
	if (Event.ScriptId && Event.ScriptId == SessionDefaultScriptId &&
		Event.Hook.Type == AcCore::EAnimationHookType::DefaultScriptPart)
	{
		if (Audit)
		{
			Audit->Complete(Event.PresentationTicket, EAcNativePresentationResult::Skipped, Now,
				TEXT("wield mount already started the child default"));
		}
		return true;
	}
	if (Event.ScriptId && Audit && Programs && Queue.Enqueue(Event.ScriptId, Clock, Programs->Scripts, Event.PresentationTicket))
	{
		PresentationAudit = Audit;
		AdvanceProgram(0.0f);
		return true;
	}
	const uint64 Before = Creates;
	bool bApplied = Event.ScriptId ? PlayScript(Event.ScriptId) : ApplyAnimationHook(Event.Hook);
	if (bApplied && !Event.ScriptId && (Event.Hook.Type == AcCore::EAnimationHookType::CreateParticle ||
		Event.Hook.Type == AcCore::EAnimationHookType::CreateBlockingParticle))
	{
		// ApplyAnimationHook accepts a well-formed operation even if its emitter info or mount is absent.
		// A create acknowledgement requires a real emitter, including a retained blocking predecessor.
		AcCore::FByteReader Payload(Event.Hook.Payload.data(), Event.Hook.PayloadSize);
		uint32 Id = 0;
		const uint8* Prefix = nullptr;
		Payload.ReadBytes(36, Prefix);
		Payload.ReadU32(Id);
		bApplied = Creates != Before || (Event.Hook.Type == AcCore::EAnimationHookType::CreateBlockingParticle &&
			Emitters.Contains(Id) && IsValid(Emitters.FindChecked(Id).Component));
	}
	if (Audit)
	{
		Audit->Complete(Event.PresentationTicket, bApplied ? EAcNativePresentationResult::Started :
			EAcNativePresentationResult::Failed, Now, TEXT("particle program rejected request"));
	}
	return bApplied;
}

bool UAcStaticParticleComponent::ApplyAnimationHook(const AcCore::FDatAnimationHook& Hook)
{
	if (!Programs)
	{
		return false;
	}
	AcCore::FByteReader Reader(Hook.Payload.data(), Hook.PayloadSize);
	FAcParticleOperation Operation;
	switch (Hook.Type)
	{
	case AcCore::EAnimationHookType::CreateParticle:
	case AcCore::EAnimationHookType::CreateBlockingParticle:
	{
		Operation.Kind = Hook.Type == AcCore::EAnimationHookType::CreateParticle
			? EAcParticleOperation::Create : EAcParticleOperation::CreateBlocking;
		Reader.ReadU32(Operation.EmitterInfo);
		Reader.ReadU32(Operation.PartIndex);
		float Frame[7]{};
		for (float& Value : Frame)
		{
			if (!Reader.ReadF32(Value) || !FMath::IsFinite(Value))
			{
				return false;
			}
		}
		Operation.Offset = FVector(Frame[0], Frame[1], Frame[2]);
		Operation.Orientation = FQuat(Frame[4], Frame[5], Frame[6], Frame[3]);
		if (!Operation.Orientation.IsNormalized())
		{
			return false;
		}
		Reader.ReadU32(Operation.EmitterId);
		break;
	}
	case AcCore::EAnimationHookType::StopParticle:
	case AcCore::EAnimationHookType::DestroyParticle:
		Operation.Kind = Hook.Type == AcCore::EAnimationHookType::StopParticle
			? EAcParticleOperation::Stop : EAcParticleOperation::Destroy;
		Reader.ReadU32(Operation.EmitterId);
		break;
	case AcCore::EAnimationHookType::CallPES:
	{
		uint32 ScriptId = 0;
		float Pause = 0.0f;
		Reader.ReadU32(ScriptId);
		Reader.ReadF32(Pause);
		if (Reader.HasFailed() || Reader.GetRemaining() || !FMath::IsFinite(Pause) || Pause < 0.0f)
		{
			return false;
		}
		// Use the same delayed-call phase as a PhysicsScript's CallPES, not a second timer.
		return Queue.Call(ScriptId, Pause, Clock, Programs->Scripts, Random);
	}
	default:
		return false;
	}
	if (Reader.HasFailed() || Reader.GetRemaining())
	{
		return false;
	}
	ExecuteOperation(Operation);
	AdvanceProgram(0.0f);
	return true;
}

void UAcStaticParticleComponent::SetHooksTurnWithParts(bool bTurn)
{
	for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
	{
		if (UAcParticleComponent* Component = Entry.Value.Component.Get(); IsValid(Component))
		{
			Component->SetHookTurnsWithPart(bTurn);
		}
	}
}

void UAcStaticParticleComponent::SampleNativeOwner(const AcObject& Object, uint32 OwnerSerial,
	FAcNativeParticleOwner& Out) const
{
	Out.Serial = OwnerSerial;
	Out.bPresent = true;
	for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Emitters)
	{
		if (const UAcParticleComponent* Component = Entry.Value.Component.Get(); IsValid(Component))
		{
			FAcNativeParticleEmitter& Emitter = Out.Emitters.Add(Entry.Key);
			Emitter.Census.owner_serial = OwnerSerial;
			Emitter.Census.instance_serial = Entry.Value.InstanceSerial;
			Emitter.Census.emitter_id = Entry.Key;
			Emitter.Census.info_id = Entry.Value.InfoId;
			Emitter.ScriptId = Entry.Value.ScriptId;
			Component->SampleNativeEmitter(Object, GetComponentTransform(), Emitter);
			if (!IsCellEligible())
			{
				Emitter.Census.flags &= ~AC_PARTICLE_EMITTER_ELIGIBLE;
				for (AcParticleVisualState& State : Emitter.States)
				{
					State.flags |= AC_PARTICLE_VISUAL_NODRAW;
				}
			}
		}
	}
}
