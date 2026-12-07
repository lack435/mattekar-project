#pragma once

#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"

/**
 * A bounded game-thread diagnostic ring: the newest InCapacity events, numbered from 1 in append order.
 * EventType carries a uint64 Sequence member the ring stamps. Reading never consumes; Reset starts a new
 * generation so a reader holding an old sequence can tell its baseline no longer applies.
 */
template <typename EventType, int32 InCapacity>
class TAcDiagnosticHistory final
{
public:
	static constexpr int32 Capacity = InCapacity;

	void Reset()
	{
		Events.Reset();
		Sequence = 0;
		++Generation;
	}

	void Append(EventType Event)
	{
		const int32 Slot = static_cast<int32>(Sequence % Capacity);
		Event.Sequence = ++Sequence;
		if (Events.Num() < Capacity)
		{
			Events.Add(Event);
		}
		else
		{
			Events[Slot] = Event;
		}
	}

	TArray<EventType> ReadRecent(int32 Limit) const
	{
		TArray<EventType> Result;
		const int32 Count = FMath::Clamp(Limit, 0, Events.Num());
		Result.Reserve(Count);
		for (uint64 Index = Sequence - Count; Index < Sequence; ++Index)
		{
			Result.Add(Events[static_cast<int32>(Index % Capacity)]);
		}
		return Result;
	}

	int32 Num() const { return Events.Num(); }
	uint64 GetOverwrittenCount() const { return Sequence - Events.Num(); }
	uint64 GetGeneration() const { return Generation; }

private:
	TArray<EventType> Events;
	uint64 Sequence = 0;
	uint64 Generation = 1;
};
