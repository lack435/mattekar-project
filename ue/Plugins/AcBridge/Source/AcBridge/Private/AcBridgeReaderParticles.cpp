#include "AcBridgeReader.h"

#include "AcLobbyDomain.h"
#include "AcNativeOriginalViewFrame.h"

TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> FAcBridgeReader::GetNativePresentationAudit() const
{
	return NativeLobby ? NativeLobby->GetNativePresentationAudit() : nullptr;
}

bool FAcBridgeReader::ReadNativeParticleEvents(uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
	uint32& OutDropped) const
{
	return NativeLobby && NativeOriginalView &&
		NativeLobby->ReadNativeParticleEvents(NativeOriginalView->ParticleSequence, InOutSequence, Out, OutDropped);
}

uint64 FAcBridgeReader::GetNativeTeleportParticleSequence() const
{
	return NativeOriginalView ? NativeOriginalView->TeleportParticleSequence : 0;
}

bool FAcBridgeReader::IsNativeParticleInstance(uint32 ObjectId, uint16 Instance) const
{
	const uint16* Current = NativeOriginalView ? NativeOriginalView->ObjectInstances.Find(ObjectId) : nullptr;
	return Current && *Current == Instance;
}

#include "HAL/PlatformMisc.h"

namespace AcParticleEventReaderPrivate
{
	static bool IsFinite(const AcVec3& Value)
	{
		return FMath::IsFinite(Value.x) && FMath::IsFinite(Value.y) && FMath::IsFinite(Value.z);
	}

	static bool IsFinite(const AcQuat& Value)
	{
		return FMath::IsFinite(Value.w) && FMath::IsFinite(Value.x) &&
			FMath::IsFinite(Value.y) && FMath::IsFinite(Value.z);
	}

	static bool IsValidEvent(const AcParticleEvent& Event)
	{
		if (Event.operation < AC_PARTICLE_CREATE || Event.operation > AC_PARTICLE_OWNER_RETIRE ||
			Event.owner_serial == 0 || Event.pose.object_id == 0)
		{
			return false;
		}
		if ((Event.flags & AC_PARTICLE_EVENT_CLOCK_VALID) != 0 &&
			(!FMath::IsFinite(Event.timer_time) || !FMath::IsFinite(Event.physics_time)))
		{
			return false;
		}
		if ((Event.flags & AC_PARTICLE_EVENT_HOOK_VALID) != 0 &&
			(!IsFinite(Event.hook_origin) || !IsFinite(Event.hook_rotation)))
		{
			return false;
		}
		if ((Event.pose.flags & AC_PARTICLE_POSE_ROOT_VALID) != 0 &&
			(!IsFinite(Event.pose.origin) || !IsFinite(Event.pose.rotation) ||
			 !FMath::IsFinite(Event.pose.scale) || Event.pose.scale <= 0.0f))
		{
			return false;
		}
		return (Event.pose.flags & AC_PARTICLE_POSE_PART_VALID) == 0 ||
			(IsFinite(Event.pose.part_origin) && IsFinite(Event.pose.part_rotation));
	}

	static void Baseline(const AcParticleFrame& Frame, const FAcParticleEventBatch& Batch,
		FAcParticleEventCursor& Cursor)
	{
		Cursor.Epoch = Batch.Epoch;
		Cursor.NextSequence = Frame.event_sequence;
		Cursor.Dropped = Batch.Dropped;
		Cursor.Faults = Batch.Faults;
		Cursor.RegistryOverflow = Batch.RegistryOverflow;
		Cursor.ThreadMismatch = Batch.ThreadMismatch;
		Cursor.bInitialized = true;
	}
}

bool FAcBridgeReader::DecodeParticleEvents(const AcParticleEvents& Copy, const AcParticleFrame& Frame,
	FAcParticleEventCursor& Cursor, FAcParticleEventBatch& Out)
{
	Out = FAcParticleEventBatch();
	Out.Epoch = Copy.epoch;
	Out.NextSequence = Frame.event_sequence;
	// A fault may not append an event. Acknowledge only the loss state paired
	// with this census, never a newer ring fault against an older owner snapshot.
	Out.Dropped = Frame.dropped;
	Out.Faults = Frame.faults;
	Out.RegistryOverflow = Frame.registry_overflow;
	Out.ThreadMismatch = Frame.thread_mismatch;
	const uint32 PublishedNext = Copy.next_sequence;
	const uint32 PublishedFlags = Copy.flags;
	if (Out.Epoch == 0 || Out.Epoch != Frame.epoch ||
		(PublishedFlags & AC_PARTICLE_EVENTS_READY) == 0 ||
		(Frame.flags & AC_PARTICLE_FRAME_READY) == 0)
	{
		Cursor = FAcParticleEventCursor();
		Out.bReset = true;
		return true;
	}
	// The writer publishes operations before the paired world frame. A ring older
	// than that frame is not a usable combination; keep the previous cursor intact.
	if (static_cast<int32>(PublishedNext - Frame.event_sequence) < 0)
	{
		return false;
	}
	if (Cursor.bInitialized && Cursor.Epoch == Out.Epoch &&
		(static_cast<int32>(Frame.event_sequence - Cursor.NextSequence) < 0 ||
		 static_cast<int32>(Out.Dropped - Cursor.Dropped) < 0 ||
		 static_cast<int32>(Out.Faults - Cursor.Faults) < 0 ||
		 static_cast<int32>(Out.RegistryOverflow - Cursor.RegistryOverflow) < 0 ||
		 static_cast<int32>(Out.ThreadMismatch - Cursor.ThreadMismatch) < 0))
	{
		return false;
	}
	Out.bReady = true;
	if (!Cursor.bInitialized || Cursor.Epoch != Out.Epoch || Cursor.Dropped != Out.Dropped ||
		Cursor.Faults != Out.Faults || Cursor.RegistryOverflow != Out.RegistryOverflow ||
		Cursor.ThreadMismatch != Out.ThreadMismatch)
	{
		Out.bReset = true;
		AcParticleEventReaderPrivate::Baseline(Frame, Out, Cursor);
		return true;
	}
	const uint32 Pending = Frame.event_sequence - Cursor.NextSequence;
	if (Pending == 0)
	{
		return true;
	}
	// Use the newest ring position, not just the older frame cutoff: future events
	// can overwrite a slot we still need. Exact capacity is safe under the seqlock.
	if (Pending > AC_BRIDGE_MAX_PARTICLE_EVENTS ||
		PublishedNext - Cursor.NextSequence > AC_BRIDGE_MAX_PARTICLE_EVENTS)
	{
		Out.ReaderDropped = Pending;
		Out.bReset = true;
		AcParticleEventReaderPrivate::Baseline(Frame, Out, Cursor);
		return true;
	}
	Out.Events.Reserve(static_cast<int32>(Pending));
	for (uint32 Sequence = Cursor.NextSequence; Sequence != Frame.event_sequence; ++Sequence)
	{
		const AcParticleEvent& Event = Copy.events[Sequence % AC_BRIDGE_MAX_PARTICLE_EVENTS];
		if (Event.sequence != Sequence || !AcParticleEventReaderPrivate::IsValidEvent(Event))
		{
			Out.Events.Reset();
			Out.ReaderDropped = Pending;
			Out.bReset = true;
			AcParticleEventReaderPrivate::Baseline(Frame, Out, Cursor);
			return true;
		}
		Out.Events.Add(Event);
	}
	Cursor.NextSequence = Frame.event_sequence;
	return true;
}

bool FAcBridgeReader::ReadParticleEvents(const AcParticleFrame& Frame, FAcParticleEventCursor& Cursor,
	FAcParticleEventBatch& Out) const
{
	Out = FAcParticleEventBatch();
	if (Shared == nullptr)
	{
		Cursor = FAcParticleEventCursor();
		Out.bReset = true;
		return true;
	}
	const AcParticleEvents& Ring = Shared->particle_events;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Before = Ring.guard;
		if ((Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		FAcParticleEventCursor NextCursor = Cursor;
		FAcParticleEventBatch Batch;
		const bool bDecoded = DecodeParticleEvents(Ring, Frame, NextCursor, Batch);
		FPlatformMisc::MemoryBarrier();
		if (Before == Ring.guard)
		{
			if (bDecoded)
			{
				Cursor = NextCursor;
				Out = MoveTemp(Batch);
			}
			return bDecoded;
		}
	}
	return false;
}
