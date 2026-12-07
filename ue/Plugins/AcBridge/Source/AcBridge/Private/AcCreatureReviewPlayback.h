#pragma once

#include "AcPresentationFrame.h"

/** In-memory presentation samples only; deliberately has no archive/export API. */
struct FAcCreatureReviewSample
{
	TArray<FTransform> Pose;
	FTransform World = FTransform::Identity;
	TArray<FAcObjectAttachmentV1> Attachments;
	double Time = 0;
};

class FAcCreatureReviewPlayback final
{
public:
	static constexpr int32 Capacity = 600;
	void Reset();
	void Record(FAcCreatureReviewSample Sample);
	bool Seek(int32 Index);
	void Play();
	void Advance(double DeltaSeconds);
	void Live();
	const FAcCreatureReviewSample* Selected() const;
	int32 Num() const { return Samples.Num(); }
	int32 Index() const { return Cursor; }
	bool IsPlaying() const { return bPlaying; }
	bool IsLive() const { return Cursor == INDEX_NONE; }

private:
	TArray<FAcCreatureReviewSample> Samples;
	int32 Cursor = INDEX_NONE;
	bool bPlaying = false;
	double PlaybackTime = 0;
};
