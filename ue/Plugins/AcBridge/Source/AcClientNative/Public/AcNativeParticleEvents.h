#pragma once

#include "AcCore/AcDatAnimation.h"
#include "Containers/Array.h"

/** An executed animation hook or a resolved server script, scoped to one world entry and object instance. */
struct FAcNativeParticleEvent
{
	uint64 Sequence = 0;
	uint64 WorldEntrySequence = 0;
	uint32 ObjectId = 0;
	uint32 SetupId = 0;
	uint16 Instance = 0;
	uint32 ScriptId = 0;
	AcCore::FDatAnimationHook Hook;
	uint64 PresentationTicket = 0;
};

/** UpdateMutex owns this bounded stream. Readers never consume another reader's events. */
class FAcNativeParticleEvents final
{
public:
	void Reset() { Events.Reset(); Sequence = 0; }
	void Append(FAcNativeParticleEvent Event)
	{
		Event.Sequence = ++Sequence;
		if (Events.Num() == Capacity)
		{
			Events.RemoveAt(0);
		}
		Events.Add(MoveTemp(Event));
	}
	uint64 GetSequence() const { return Sequence; }
	void Read(uint64 WorldEntrySequence, uint64 ThroughSequence, uint64& InOutSequence, TArray<FAcNativeParticleEvent>& Out,
		uint32& OutDropped) const
	{
		Out.Reset();
		const uint64 End = Sequence < ThroughSequence ? Sequence : ThroughSequence;
		const uint64 First = Events.IsEmpty() ? Sequence + 1 : Events[0].Sequence;
		const uint64 Oldest = First < End + 1 ? First : End + 1;
		OutDropped = InOutSequence + 1 < Oldest ? static_cast<uint32>(Oldest - InOutSequence - 1) : 0;
		for (const FAcNativeParticleEvent& Event : Events)
		{
			if (Event.Sequence > InOutSequence && Event.Sequence <= ThroughSequence && Event.WorldEntrySequence == WorldEntrySequence)
			{
				Out.Add(Event);
			}
		}
		InOutSequence = End;
	}

private:
	static constexpr int32 Capacity = 512;
	uint64 Sequence = 0;
	TArray<FAcNativeParticleEvent> Events;
};
