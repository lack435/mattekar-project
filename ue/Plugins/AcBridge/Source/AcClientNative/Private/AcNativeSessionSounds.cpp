#include "AcNativeSessionWorker.h"

#include "AcCore/AcEnvironmentOverride.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcServerSound.h"
#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

#include <atomic>

// The server's sounds on the native session (#5819). Retail's CM_Physics::DispatchSB_SoundEvent plays a sound type on
// an object through its SoundTable (SmartBox::HandleSoundEvent -> CPhysicsObj::play_sound -> SoundManager::PlaySound):
// the table's set picks a wave, its probability may skip it, and the listener's distance and heading give its level and
// pan. The bridge publishes each admitted play in its sound ring; the native session keeps the same ring, so the audio
// domain renders the same events.

static constexpr uint16 MaximumSoundDraw = 0x7FFF;
static constexpr int32 DecibelsToDirectSound = 100;

AcSoundEvents FAcNativeSessionWorker::MakeSoundRing()
{
	// A nonzero epoch per session, so a reader re-baselines on a new session and never replays the last one's ring.
	static std::atomic<uint32> NextEpoch{0};
	AcSoundEvents Ring{};
	do
	{
		Ring.epoch = ++NextEpoch;
	}
	while (!Ring.epoch);
	return Ring;
}

// Transport thread, under UpdateMutex. Where ObjectId is (a sound's source, a ranged speaker): the player's own predicted
// pose (else its last server pose), a placed object's, or for an object held by another (a wielded weapon) its
// holder's, as retail moves a child with its parent.
bool FAcNativeSessionWorker::FindObjectPositionLocked(uint32 ObjectId, AcCore::FObjectPosition& OutPosition) const
{
	for (int32 Depth = 0; Depth < 2 && ObjectId; ++Depth)
	{
		if (ObjectId == PlayerId)
		{
			OutPosition = PlayerMovement.GetSnapshot().Position;
			if (OutPosition.CellId)
			{
				return true;
			}
		}
		const auto Found = WorldState.GetObjects().find(ObjectId);
		if (Found == WorldState.GetObjects().end())
		{
			return false;
		}
		const AcCore::FPhysicsDesc& Physics = Found->second.Description.Physics;
		if (Physics.Position.CellId)
		{
			OutPosition = Physics.Position;
			return true;
		}
		ObjectId = Physics.Parent.ObjectId;
	}
	return false;
}

// UpdateMutex; the transport thread.
void FAcNativeSessionWorker::ObserveSoundLocked(const AcCore::FInboundMessage& Message)
{
	const AcCore::FSoundEvent* Sound = std::get_if<AcCore::FSoundEvent>(&Message.Payload);
	if (!Sound || !Sound->ObjectId)
	{
		return;
	}
	AcCore::FDatSound Chosen;
	const double Now = FPlatformTime::Seconds();
	const uint64 Ticket = PresentationAudit->Expect(EAcNativePresentationKind::Sound, Sound->ObjectId, Sound->SoundType, Now);
	if (!PlayerMovement.ResolveSound(WorldState, Sound->ObjectId, Sound->SoundType, SoundRandom.GetFraction(), Chosen) ||
		!PassesSoundProbability(Chosen.Probability))
	{
		PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Skipped, Now, TEXT("sound table/probability"));
	}
	else
	{
		// The server's volume, not the entry's, is the level retail attenuates (PlaySoundA with a volume).
		PlaySoundLocked(Sound->ObjectId, Chosen.WaveId, Sound->SoundType, Chosen.Priority, Chosen.Priority,
			Sound->Volume, Ticket);
	}
}

// UpdateMutex; the transport thread. The server's AdminEnvirons (#9654, re/wire/admin-environs.md): a fog mode for the
// landscape, or a sound of the interface table played at the listener.
void FAcNativeSessionWorker::ObserveEnvironmentLocked(const AcCore::FInboundMessage& Message)
{
	const AcCore::FAdminEnvirons* Environs = std::get_if<AcCore::FAdminEnvirons>(&Message.Payload);
	if (!Environs)
	{
		return;
	}
	EnvironmentOverride.Observe(Environs->Mode);
	AdminFogColor.store(EnvironmentOverride.GetFogColor());
	constexpr uint32 InterfaceSoundTableId = 0x2000004B;
	const uint32 SoundType = AcCore::FindEnvironmentSoundType(Environs->Mode);
	AcCore::FDatSound Chosen;
	if (!SoundType || !PlayerId || WorldState.GetObjects().count(PlayerId) == 0 ||
		!PlayerMovement.SelectSound(InterfaceSoundTableId, SoundType, SoundRandom.GetFraction(), Chosen) ||
		!PassesSoundProbability(Chosen.Probability))
	{
		return;
	}
	AcSoundEvent Event{};
	Event.sound_id = Chosen.WaveId;
	Event.sound_type = SoundType;
	Event.volume = Chosen.Volume;
	Event.priority = Chosen.Priority;
	Event.ring_priority = Chosen.Priority;
	Event.flags = AC_SOUND_TYPED | AC_SOUND_FROM_CENTER;
	PublishSoundLocked(Event, AcCore::PlaceSound({}, {}, Chosen.Volume));
}

// The transport thread, after a movement frame: the sounds the player's and the other objects' animation hooks
// played (#5848), as retail's SoundHook, SoundTableHook and SoundTweakedHook Execute do.
void FAcNativeSessionWorker::PlayHookSounds()
{
	std::vector<AcCore::FHookSound> Sounds = PlayerMovement.TakeHookSounds();
	std::vector<AcCore::FHookSound> RemoteSounds = RemoteMovement.TakeHookSounds();
	Sounds.insert(Sounds.end(), RemoteSounds.begin(), RemoteSounds.end());
	std::vector<AcCore::FHookParticle> Particles = PlayerMovement.TakeHookParticles();
	const std::vector<AcCore::FHookParticle> RemoteParticles = RemoteMovement.TakeHookParticles();
	Particles.insert(Particles.end(), RemoteParticles.begin(), RemoteParticles.end());
	if (!Sounds.empty() || !Particles.empty())
	{
		FScopeLock Lock(&UpdateMutex);
		PlayHookSoundsLocked(Sounds);
		for (const AcCore::FHookParticle& Particle : Particles)
		{
			const auto Found = WorldState.GetObjects().find(Particle.ObjectId);
			if (Found != WorldState.GetObjects().end() && Found->second.Description.Physics.Timestamps[8] == Particle.Instance)
			{
				ObserveAnimationParticleLocked(Particle);
			}
		}
	}
}

// UpdateMutex.
void FAcNativeSessionWorker::PlayHookSoundsLocked(const std::vector<AcCore::FHookSound>& Sounds)
{
	for (const AcCore::FHookSound& Sound : Sounds)
	{
		PlayHookSoundLocked(Sound);
	}
}

void FAcNativeSessionWorker::PlayHookSoundLocked(const AcCore::FHookSound& Sound, const AcCore::FDatPlacedSound* LocalPlacement)
{
	const AcCore::FObjectPosition* Source = LocalPlacement ? &LocalPlacement->Position : nullptr;
	if (Sound.SoundType)
	{
		// The object's table picks it, at the entry's probability and volume.
		AcCore::FDatSound Chosen{};
		const float Roll = SoundRandom.GetFraction();
		const bool bResolved = LocalPlacement
			? PlayerMovement.SelectSound(LocalPlacement->SoundTableId, Sound.SoundType, Roll, Chosen)
			: PlayerMovement.ResolveSound(WorldState, Sound.ObjectId, Sound.SoundType, Roll, Chosen);
		if (bResolved && PassesSoundProbability(Chosen.Probability))
		{
			PlaySoundLocked(Sound.ObjectId, Chosen.WaveId, Sound.SoundType, Chosen.Priority, Chosen.Priority,
				Chosen.Volume, 0, Source);
		}
	}
	else if (!Sound.bRollsProbability || PassesSoundProbability(Sound.Probability))
	{
		// A wave by its id plays at the cached sound's own priority, which a hook does not set; the tweaked hook's
		// priority is the caller's, which retail drops.
		PlaySoundLocked(Sound.ObjectId, Sound.WaveId, 0, Sound.Priority, 0.0f, Sound.Volume, 0, Source);
	}
}

bool FAcNativeSessionWorker::PassesSoundProbability(float Probability)
{
	return AcCore::PassesSoundProbability(Probability, static_cast<uint16>(SoundRandom.RandRange(0, MaximumSoundDraw)));
}

void FAcNativeSession::SetOriginalViewSoundListener(const AcCore::FObjectPosition& Listener)
{
	if (Worker)
	{
		Worker->SetOriginalViewSoundListener(Listener);
	}
}

void FAcNativeSessionWorker::SetOriginalViewSoundListener(const AcCore::FObjectPosition& Listener)
{
	FScopeLock Lock(&UpdateMutex);
	if (!Listener.CellId || Update.Phase != EAcNativeSessionPhase::InWorld || !Update.ActiveCharacterId ||
		TeleportHold.GetState().bActive)
	{
		OriginalViewSoundListener = {};
		return;
	}
	// Match the pose sent to the renderer. The transport can be changing resident physics cells while
	// UpdateMutex is held here, so the game thread must only read the published movement snapshot.
	uint32 PlayerCell = MovementSnapshot.ObjectId == Update.ActiveCharacterId ? MovementSnapshot.Position.CellId : 0;
	if (!PlayerCell)
	{
		const auto& Objects = WorldState.GetObjects();
		if (const auto Player = Objects.find(Update.ActiveCharacterId); Player != Objects.end())
		{
			PlayerCell = Player->second.Description.Physics.Position.CellId;
		}
	}
	OriginalViewSoundListener = PlayerCell == Listener.CellId ? Listener : AcCore::FObjectPosition{};
}

// UpdateMutex. Use the Original View viewer when supplied. Other callers use the player.
void FAcNativeSessionWorker::PlaySoundLocked(uint32 ObjectId, uint32 WaveId, uint32 SoundType, float Priority,
	float RingPriority, float Volume, uint64 Ticket, const AcCore::FObjectPosition* LocalSource)
{
	AcCore::FObjectPosition Listener = OriginalViewSoundListener;
	AcCore::FObjectPosition Source = LocalSource ? *LocalSource : AcCore::FObjectPosition{};
	if (!WaveId || (!Listener.CellId && !FindObjectPositionLocked(PlayerId, Listener)) ||
		(!Source.CellId && !FindObjectPositionLocked(ObjectId, Source)))
	{
		PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Failed, FPlatformTime::Seconds(), TEXT("no sound position/wave"));
		return;
	}
	const AcCore::FSoundPlacement Placement = AcCore::PlaceSound(Listener, Source, Volume);
	AcSoundEvent Event{};
	Event.object_id = ObjectId;
	Event.sound_id = WaveId;
	Event.sound_type = SoundType;
	Event.volume = Volume;
	Event.priority = Priority;
	Event.ring_priority = RingPriority;
	Event.flags = SoundType ? AC_SOUND_TYPED : AC_SOUND_NONE;
	PublishSoundLocked(Event, Placement, Ticket);
}

void FAcNativeSessionWorker::PlayTerrainAmbienceLocked(double Now)
{
	if (!PlayerId || TeleportHold.GetState().bActive || !MovementSnapshot.Position.CellId)
	{
		return;
	}
	const AcCore::FObjectPosition& Listener =
		OriginalViewSoundListener.CellId ? OriginalViewSoundListener : MovementSnapshot.Position;
	const std::vector<AcCore::FTerrainAmbientPlay> Plays =
		PlayerMovement.TickTerrainAmbience(Listener, Now, [this] { return SoundRandom.GetFraction(); });
	for (const AcCore::FTerrainAmbientPlay& Play : Plays)
	{
		AcSoundEvent Event{};
		Event.sound_id = Play.Sound.WaveId;
		Event.sound_type = Play.SoundType;
		Event.volume = Play.Volume;
		Event.ring_priority = Play.Sound.Priority;
		Event.flags = AC_SOUND_AMBIENT | AC_SOUND_TYPED;
		if (Play.bCentered)
		{
			Event.flags |= AC_SOUND_FROM_CENTER;
		}
		PublishSoundLocked(Event, Play.Placement);
	}
}

void FAcNativeSessionWorker::PublishSoundLocked(AcSoundEvent Event, const AcCore::FSoundPlacement& Placement, uint64 Ticket)
{
	if (!Placement.bAudible)
	{
		PresentationAudit->Complete(Ticket, EAcNativePresentationResult::Skipped, FPlatformTime::Seconds(), TEXT("inaudible"));
		return;
	}
	Event.client_pan = Placement.Pan * DecibelsToDirectSound;
	Event.client_gain = Placement.Decibels * DecibelsToDirectSound;
	// frame_index stays 0: the reader stamps each event with the native frame whose copy of this state first held it
	// (CopyWorldFrame reports the ring's sequence under the same lock).
	SoundEvents.events[SoundEvents.seq % AC_BRIDGE_MAX_SOUND_EVENTS] = Event;
	PresentationAudit->BindDelivery(Ticket, (static_cast<uint64>(SoundEvents.epoch) << 32) | SoundEvents.seq);
	++SoundEvents.seq;
}

void FAcNativeSessionWorker::CopySoundEvents(AcSoundEvents& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	Out = SoundEvents;
}
