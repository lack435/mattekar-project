#include "AcNativeSessionWorker.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcByteReader.h"
#include "AcCore/AcPhysicsMessages.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

// The server's visual scripts on the native session (#5818). Retail's CM_Physics::DispatchSB_PlayScriptID and
// DispatchSB_PlayScriptType play a PhysicsScript on an object; the bridge publishes what played in its script ring
// (object and script) and the typed ones in its script-type ring (object, type and speed). The native session keeps
// the same two rings, so the UE consumers that play script particles and read spell levels see the same events.

// Teleport stamps wrap at 16 bits; a candidate is newer within half the range, as the player movement compares them.
static bool IsNewerTeleportStamp(uint16 Candidate, uint16 Current)
{
	const int32 Difference = static_cast<int32>(Candidate) - static_cast<int32>(Current);
	return FMath::Abs(Difference) < 32768 ? Difference > 0 : Difference < 0;
}

// UpdateMutex; the transport thread. A new accepted teleport stamp is the presentation world edge UE sees. Its
// PlayerTeleport, which arrives first, marked its boundary; a stamp without one starts the new world here (#7244).
void FAcNativeSessionWorker::ObserveTeleportStampLocked(uint16 TeleportStamp)
{
	if (Phase != EAcNativeSessionPhase::InWorld)
	{
		// World entry is its own edge and reads from the start; tracking begins once in the world.
		TeleportParticleStamp.Reset();
		NearbySnapshot.Reset();
		bNearbyValid = false;
		return;
	}
	if (TeleportParticleStamp == TeleportStamp)
	{
		return;
	}
	if (TeleportParticleStamp.IsSet())
	{
		// Drop any pre-portal nearby snapshot so a caller that clears on portal never reads old-place objects (#10580).
		NearbySnapshot.Reset();
		bNearbyValid = false;
		// Only this teleport's own PlayerTeleport marks its boundary; a rejected or repeated one does not. GDLE's
		// carries the stamp the player still had, not the arrival's (#9637).
		TeleportParticleSequence = TeleportParticleMark && (TeleportParticleMark->Stamp == TeleportStamp ||
			TeleportParticleMark->Stamp == TeleportParticleStamp)
			? TeleportParticleMark->Sequence : ParticleEvents.GetSequence();
	}
	TeleportParticleStamp = TeleportStamp;
	TeleportParticleMark.Reset();
}

static uint32 GetHiddenScriptType(uint32 StateFlags)
{
	constexpr uint32 HiddenScriptType = 0x76u;
	constexpr uint32 UnhideScriptType = 0x75u;
	return StateFlags & AcCore::PhysicsStateFlags::Hidden ? HiddenScriptType : UnhideScriptType;
}

void FAcNativeSessionWorker::PrepareScripts(const uint8* Data, size_t Size)
{
	const auto Prepare = [this](uint32 ScriptId)
	{
		if (ScriptId)
		{
			DoesScriptPlaySound(ScriptId);
			RemoteMovement.PrepareScript(ScriptId);
		}
	};
	if (AcCore::FPlayScriptId Direct; AcCore::DecodePlayScriptId(Data, Size, Direct))
	{
		Prepare(Direct.ScriptDataId);
	}
	else if (AcCore::FPlayScriptType Typed; AcCore::DecodePlayScriptType(Data, Size, Typed))
	{
		Prepare(PlayerMovement.ResolveScript(WorldState, Typed.ObjectId, Typed.ScriptType, Typed.Intensity));
	}
	else if (AcCore::FSetState Changed; AcCore::DecodeSetState(Data, Size, Changed))
	{
		Prepare(PlayerMovement.ResolveScript(WorldState, Changed.ObjectId, GetHiddenScriptType(Changed.StateFlags), 1.0f));
	}
}

// UpdateMutex; the transport thread (the player movement resolves a type through the object's script table).
void FAcNativeSessionWorker::ObservePlayScriptLocked(const AcCore::FInboundMessage& Message, double ScriptTime)
{
	if (Message.Type.Opcode == AcCore::CreateObjectMessageType || Message.Type.Opcode == AcCore::UpdateObjectMessageType)
	{
		NewPlacedScriptOwners.Add(Message.ObjectId);
		return;
	}
	if (Message.Type.Opcode == AcCore::PlayerTeleportMessageType)
	{
		// A teleport starts a new presentation world in UE; it replays this teleport's events, never older ones (#7244).
		// A stale or repeated one, which the player movement rejects, leaves the current and any pending mark alone.
		const auto* Teleport = std::get_if<AcCore::FPlayerTeleport>(&Message.Payload);
		if (Teleport && ((TeleportParticleStamp && IsNewerTeleportStamp(*TeleportParticleStamp, Teleport->TeleportTimestamp)) ||
			(TeleportParticleMark && !IsNewerTeleportStamp(Teleport->TeleportTimestamp, TeleportParticleMark->Stamp))))
		{
			return;
		}
		TeleportParticleSequence = ParticleEvents.GetSequence();
		if (Teleport)
		{
			TeleportParticleMark = FTeleportParticleMark{Teleport->TeleportTimestamp, TeleportParticleSequence};
		}
		return;
	}
	if (const auto* Typed = std::get_if<AcCore::FPlayScriptType>(&Message.Payload))
	{
		PlayTypedScriptLocked(*Typed, ScriptTime);
		return;
	}
	uint32 ObjectId = 0;
	uint32 ScriptId = 0;
	uint64 Ticket = 0;
	const double Now = FPlatformTime::Seconds();
	if (const auto* Direct = std::get_if<AcCore::FPlayScriptId>(&Message.Payload))
	{
		ObjectId = Direct->ObjectId;
		ScriptId = Direct->ScriptDataId;
		Ticket = PresentationAudit->Expect(EAcNativePresentationKind::Script, ObjectId, ScriptId, Now);
	}
	else if (const AcCore::FSetState* StateUpdate = std::get_if<AcCore::FSetState>(&Message.Payload);
		StateUpdate && (StateUpdate->ChangedFlags & AcCore::PhysicsStateFlags::Hidden))
	{
		// Retail CPhysicsObj::set_hidden plays Hidden on entry and UnHide on exit.
		// UnHide stops the persistent portal emitters by ID on this same object.
		ObjectId = StateUpdate->ObjectId;
		ScriptId = PlayerMovement.ResolveScript(WorldState, ObjectId, GetHiddenScriptType(StateUpdate->StateFlags), 1.0f);
	}
	else if (const AcCore::FCommunicationEvent* Notice = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
		Notice && (Notice->Type == AcCore::ECommunicationEventType::PortalStormBrewing ||
			Notice->Type == AcCore::ECommunicationEventType::PortalStormImminent) &&
		PlayerId && WorldState.GetObjects().count(PlayerId))
	{
		// Retail plays this local cue without dispatching a server PlayScriptType.
		constexpr uint32 PortalStormScriptType = 0x73u;
		const float Intensity = Notice->Type == AcCore::ECommunicationEventType::PortalStormImminent ? 1.0f : 0.0f;
		ObjectId = PlayerId;
		ScriptId = PlayerMovement.ResolveScript(WorldState, ObjectId, PortalStormScriptType, Intensity);
	}
	PublishPlayedScriptLocked(ObjectId, ScriptId, Ticket, Now, ScriptTime);
}

void FAcNativeSessionWorker::PlayTypedScriptLocked(const AcCore::FPlayScriptType& Script, double ScriptTime)
{
	const double Now = FPlatformTime::Seconds();
	const uint32 ObjectId = Script.ObjectId;
	const uint64 Ticket = PresentationAudit->Expect(EAcNativePresentationKind::Effect, ObjectId, Script.ScriptType, Now);
	const uint32 ScriptId = PlayerMovement.ResolveScript(WorldState, ObjectId, Script.ScriptType, Script.Intensity);
	if (ObjectId)
	{
		AcScriptTypeEvent& Event = ScriptTypeEvents.events[ScriptTypeEvents.seq % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS];
		Event = {};
		Event.object_id = ObjectId;
		Event.script_type = Script.ScriptType;
		Event.speed = Script.Intensity;
		Event.client_ms = static_cast<uint32_t>(FPlatformTime::Seconds() * 1000.0);
		++ScriptTypeEvents.seq;
	}
	PublishPlayedScriptLocked(ObjectId, ScriptId, Ticket, Now, ScriptTime);
}

void FAcNativeSessionWorker::PublishPlayedScriptLocked(uint32 ObjectId, uint32 ScriptId, uint64 Ticket,
	double Now, double ScriptTime)
{
	if (!ObjectId || !ScriptId)
	{
		PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Skipped, Now, TEXT("no script-table entry"));
		return;
	}
	AcScriptEvent& Event = ScriptEvents.events[ScriptEvents.seq % AC_BRIDGE_MAX_SCRIPT_EVENTS];
	Event.object_id = ObjectId;
	Event.script_id = ScriptId;
	++ScriptEvents.seq;
	AppendScriptPresentationLocked(ObjectId, ScriptId, {}, Ticket, ScriptTime);
}

void FAcNativeSessionWorker::AppendScriptPresentationLocked(uint32 ObjectId, uint32 ScriptId,
	const AcCore::FDatAnimationHook& Hook, uint64 Ticket, double ScriptTime)
{
	const auto Found = WorldState.GetObjects().find(ObjectId);
	if (Found == WorldState.GetObjects().end())
	{
		return;
	}
	const AcCore::FPhysicsDesc& Physics = Found->second.Description.Physics;
	const auto Item = WorldState.GetItems().find(ObjectId);
	constexpr uint32 ClothingItemType = 0x4u;
	if ((Found->second.Description.Weenie.ItemType & ClothingItemType) &&
		Item != WorldState.GetItems().end() && Item->second.ParentId &&
		!Physics.Position.CellId && !Physics.Parent.ObjectId)
	{
		PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Skipped,
			FPlatformTime::Seconds(), TEXT("contained clothing has no world placement"));
		return;
	}
	if (ScriptId)
	{
		QueueScriptSoundsLocked(ObjectId, Physics.Timestamps[8], ScriptId, ScriptTime);
	}
	ParticleEvents.Append({0, Update.WorldEntrySequence, ObjectId, Physics.SetupId, Physics.Timestamps[8], ScriptId, Hook, Ticket});
}

void FAcNativeSessionWorker::ReadParticleEvents(uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
	uint32& OutDropped) const
{
	FScopeLock Lock(&UpdateMutex);
	ParticleEvents.Read(Update.WorldEntrySequence, ThroughSequence, InOutSequence, Out, OutDropped);
}

void FAcNativeSessionWorker::ObserveAnimationParticleLocked(const AcCore::FHookParticle& Particle)
{
	const AcCore::FDatAnimationHook& Hook = Particle.Hook;
	const double Now = FPlatformTime::Seconds();
	const uint64 Ticket = PresentationAudit->Expect(EAcNativePresentationKind::ParticleHook, Particle.ObjectId,
		static_cast<uint32>(Hook.Type), Now);
	if (Hook.Type != AcCore::EAnimationHookType::DefaultScript && Hook.Type != AcCore::EAnimationHookType::DefaultScriptPart)
	{
		AppendScriptPresentationLocked(Particle.ObjectId, 0, Hook, Ticket, Now);
		return;
	}
	uint32 ObjectId = Particle.ObjectId;
	if (Hook.Type == AcCore::EAnimationHookType::DefaultScriptPart)
	{
		// Retail 0x513E00: the attached child's default script, not the parent's Setup default.
		uint32 Part = 0;
		AcCore::FByteReader Payload(Hook.Payload.data(), Hook.PayloadSize);
		if (!Payload.ReadU32(Part))
		{
			return;
		}
		ObjectId = 0;
		for (const AcCore::FRemoteObjectAttachment& Attachment : AttachmentSnapshot)
		{
			if (Attachment.ParentId == Particle.ObjectId && Attachment.ParentPart == Part)
			{
				ObjectId = Attachment.ObjectId;
				break;
			}
		}
	}
	const auto Found = WorldState.GetObjects().find(ObjectId);
	if (Found != WorldState.GetObjects().end())
	{
		const AcCore::FPhysicsDesc& Physics = Found->second.Description.Physics;
		const uint32 ScriptId = PlayerMovement.ResolveScript(WorldState, ObjectId, Physics.DefaultScript,
			Physics.DefaultScriptIntensity);
		if (ScriptId)
		{
			AppendScriptPresentationLocked(ObjectId, ScriptId, Hook, Ticket, Now);
			return;
		}
	}
	PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Skipped, FPlatformTime::Seconds(),
		TEXT("no attached default script"));
}

void FAcNativeSessionWorker::CopyScriptEvents(AcScriptEvents& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	Out = ScriptEvents;
}

void FAcNativeSessionWorker::CopyScriptTypeEvents(AcScriptTypeEvents& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	Out = ScriptTypeEvents;
}
