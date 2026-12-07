#include "AcMusicReverb.h"

#include "Math/UnrealMathUtility.h"

// Mutually prime line lengths (milliseconds) keep the echoes from lining up into a pitch.
static constexpr float AcReverbLineMilliseconds[8] = {31.7f, 37.9f, 41.3f, 47.1f, 53.9f, 59.3f, 67.1f, 73.7f};
static constexpr float AcReverbDecaySeconds = 1.9f;
static constexpr float AcReverbPredelaySeconds = 0.022f;
// One-pole damping in every line: high frequencies die faster, as in a real room.
static constexpr float AcReverbDamping = 0.35f;

FAcMusicReverb::FAcMusicReverb(int32 SampleRate)
{
	const int32 Rate = FMath::Max(8000, SampleRate);
	for (int32 Line = 0; Line < Lines; ++Line)
	{
		const int32 Length = FMath::Max(1, FMath::RoundToInt(AcReverbLineMilliseconds[Line] * Rate / 1000.0f));
		Delay[Line].SetNumZeroed(Length);
		// Each pass loses enough to fall 60 dB over the decay time.
		Feedback[Line] = FMath::Pow(10.0f, -3.0f * Length / (AcReverbDecaySeconds * Rate));
	}
	Predelay.SetNumZeroed(FMath::Max(1, FMath::RoundToInt(AcReverbPredelaySeconds * Rate)));
}

void FAcMusicReverb::Process(float Send, float& OutLeft, float& OutRight)
{
	const float Input = Predelay[PredelayPosition];
	Predelay[PredelayPosition] = Send;
	PredelayPosition = (PredelayPosition + 1) % Predelay.Num();
	float Out[Lines];
	float Sum = 0.0f;
	for (int32 Line = 0; Line < Lines; ++Line)
	{
		Out[Line] = Delay[Line][Position[Line]];
		Sum += Out[Line];
	}
	const float Reflect = 2.0f / Lines * Sum;
	for (int32 Line = 0; Line < Lines; ++Line)
	{
		const float Mixed = (Out[Line] - Reflect) * Feedback[Line];
		const float Fed = Mixed + Input * (Line % 2 == 0 ? 0.35f : -0.35f);
		Damped[Line] = Fed * (1.0f - AcReverbDamping) + Damped[Line] * AcReverbDamping;
		Delay[Line][Position[Line]] = Damped[Line];
		Position[Line] = (Position[Line] + 1) % Delay[Line].Num();
	}
	// Alternate lines feed each side, so the two channels are decorrelated.
	OutLeft = 0.5f * (Out[0] - Out[2] + Out[4] - Out[6]);
	OutRight = 0.5f * (Out[1] - Out[3] + Out[5] - Out[7]);
}
