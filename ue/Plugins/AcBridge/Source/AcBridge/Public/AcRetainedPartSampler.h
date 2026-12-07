#pragma once

#include "AcAnimationCursorSampler.h"

/** Owned, bounded history of the retail parts omitted by the active animation. */
class ACBRIDGE_API FAcRetainedPartSampler
{
public:
	struct FSample
	{
		FAcAnimationCursorSampler::FObservation Node;
		uint32 SetupId = 0;
		uint32 FirstPart = 0;
		uint32 LiveParts = 0;
		bool bComplete = false;
		bool bHeld = false;
		TArray<AcAnimationPartPose> Poses;
		bool Matches(const FAcAnimationCursorSampler::FObservation& Other) const;
	};

	void Reset() { Entries.Reset(); }
	bool Observe(const FAcAnimationCursorSampler::FObservation& Node, const AcObject& Object,
		const AcAnimationPartFrame* Frame, int32 ObjectIndex);
	FSample Sample(double DisplayTime, double Now) const;

private:
	struct FEntry
	{
		FSample Sample;
		uint64 LastFrame = 0;
		double LastTime = 0.0;
	};
	TArray<FEntry> Entries;
	void Append(FEntry&& Entry);
};
