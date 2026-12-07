#include "AcCreatureReviewPlayback.h"

void FAcCreatureReviewPlayback::Reset()
{
	Samples.Reset();
	Live();
}

void FAcCreatureReviewPlayback::Record(FAcCreatureReviewSample Sample)
{
	if (!IsLive() || Sample.Pose.IsEmpty() || !FMath::IsFinite(Sample.Time)) { return; }
	if (!Samples.IsEmpty() && Sample.Time - Samples.Last().Time < 1.0 / 30.0) { return; }
	if (Samples.Num() == Capacity) { Samples.RemoveAt(0); }
	Samples.Add(MoveTemp(Sample));
}

bool FAcCreatureReviewPlayback::Seek(int32 Index)
{
	if (Samples.IsEmpty()) { return false; }
	Cursor = FMath::Clamp(Index, 0, Samples.Num() - 1);
	PlaybackTime = Samples[Cursor].Time;
	bPlaying = false;
	return true;
}

void FAcCreatureReviewPlayback::Play()
{
	if (Samples.IsEmpty()) { return; }
	if (Cursor == INDEX_NONE || Cursor == Samples.Num() - 1) { Seek(0); }
	bPlaying = true;
}

void FAcCreatureReviewPlayback::Advance(double DeltaSeconds)
{
	if (!bPlaying || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0) { return; }
	PlaybackTime += DeltaSeconds;
	while (Cursor + 1 < Samples.Num() && Samples[Cursor + 1].Time <= PlaybackTime) { ++Cursor; }
	if (Cursor == Samples.Num() - 1) { bPlaying = false; }
}

void FAcCreatureReviewPlayback::Live()
{
	Cursor = INDEX_NONE;
	bPlaying = false;
	PlaybackTime = 0;
}

const FAcCreatureReviewSample* FAcCreatureReviewPlayback::Selected() const
{
	return Samples.IsValidIndex(Cursor) ? &Samples[Cursor] : nullptr;
}
