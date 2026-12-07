#pragma once

#include "Math/Rotator.h"
#include "Math/Vector.h"

namespace AcLifeStone
{
inline bool Supports(uint32 SetupId) { return SetupId == 0x020002EE; }

struct FMotion
{
	FVector Offset = FVector::ZeroVector;
	FRotator Wobble = FRotator::ZeroRotator;
	float Surge = 0.f;
	float HeartPhase = 0.f;
	float LightLumens = 0.f;
};

inline float Smooth(float Start, float End, float Value)
{
	const float T = FMath::Clamp((Value - Start) / (End - Start), 0.f, 1.f);
	return T * T * (3.f - 2.f * T);
}

inline FMotion Evaluate(double Seconds)
{
	FMotion Result;
	const float Phase = static_cast<float>(FMath::Fmod(Seconds + 12., 29.));
	Result.Surge = Smooth(0.f, .3f, Phase) * (1.f - Smooth(.35f, 2.f, Phase));
	const double S = Result.Surge;
	Result.Offset = FVector(4. * FMath::Sin(Seconds * .41) + S * .35 * FMath::Sin(Seconds * 28.),
		3. * FMath::Sin(Seconds * .53 + .9) + S * .3 * FMath::Sin(Seconds * 35. + .8),
		11. * FMath::Sin(Seconds * .62) + 3. * FMath::Sin(Seconds * .97 + .6) + S * .65 * FMath::Sin(Seconds * 25.));
	Result.Wobble = FRotator(4.7 * FMath::Sin(Seconds * .52) + .8 * FMath::Sin(Seconds * .16) + S * FMath::Sin(Seconds * 21.),
		0., 4.7 * FMath::Cos(Seconds * .52) + .8 * FMath::Cos(Seconds * .16) + S * .7 * FMath::Sin(Seconds * 27. + .4));
	Result.HeartPhase = static_cast<float>(FMath::Fmod(Seconds / 9.6, 1.));
	const float P = Result.HeartPhase;
	const float Gather = Smooth(0.f, .38f, P) * (1.f - Smooth(.38f, .53f, P));
	const float Reveal = Smooth(.36f, .46f, P) * (1.f - Smooth(.56f, .70f, P));
	const float Release = Smooth(.56f, .59f, P) * (1.f - Smooth(.62f, .90f, P));
	Result.LightLumens = 24000.f + 10000.f * Gather - 8000.f * Reveal + 64000.f * Release + 16000.f * Result.Surge;
	return Result;
}

inline float LightFade(float DistanceCm) { return 1.f - Smooth(2000.f, 2500.f, DistanceCm); }
inline float ArcFade(float DistanceCm) { return 1.f - Smooth(3000.f, 4000.f, DistanceCm); }
}
