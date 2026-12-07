#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

// A small hall for the music bus: eight damped delay lines mixed by a Householder matrix and
// fed through a short predelay, giving dry recorded instruments a shared room. Buffers are
// allocated once at construction; Process neither allocates nor locks.
class FAcMusicReverb final
{
public:
	explicit FAcMusicReverb(int32 SampleRate);
	// Feeds one frame's mono send and returns that frame's wet stereo output.
	void Process(float Send, float& OutLeft, float& OutRight);

private:
	static constexpr int32 Lines = 8;
	TArray<float> Delay[Lines];
	int32 Position[Lines]{};
	float Feedback[Lines]{};
	float Damped[Lines]{};
	TArray<float> Predelay;
	int32 PredelayPosition = 0;
};
