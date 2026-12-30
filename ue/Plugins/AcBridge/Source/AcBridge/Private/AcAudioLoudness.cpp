#include "AcAudioLoudness.h"

#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Greater.h"

static float MeanSquareToDb(double MeanSquare)
{
	return MeanSquare > 0.0
		? FMath::Max(AcAudioLoudness::SilenceDb, static_cast<float>(10.0 * FMath::LogX(10.0, MeanSquare)))
		: AcAudioLoudness::SilenceDb;
}

float AcAudioLoudness::MeasureActiveLevelDb(
	TArrayView<const int16> InterleavedPcm, int32 NumChannels, int32 SampleRate)
{
	if (NumChannels <= 0 || SampleRate <= 0)
	{
		return SilenceDb;
	}
	const int32 FrameCount = InterleavedPcm.Num() / NumChannels;
	if (FrameCount <= 0)
	{
		return SilenceDb;
	}
	const int32 WindowFrames = FMath::Max(1, SampleRate / 20);
	// The last window may be partial (a wave shorter than one window is that one window): a loud ending counts.
	const int32 WindowCount = FMath::DivideAndRoundUp(FrameCount, WindowFrames);
	TArray<double> WindowMeanSquares;
	WindowMeanSquares.Reserve(WindowCount);
	for (int32 Window = 0; Window < WindowCount; ++Window)
	{
		const int32 First = Window * WindowFrames;
		const int32 Last = FMath::Min(First + WindowFrames, FrameCount);
		double Sum = 0.0;
		for (int32 Frame = First; Frame < Last; ++Frame)
		{
			double Mono = 0.0;
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				Mono += InterleavedPcm[Frame * NumChannels + Channel];
			}
			Mono /= NumChannels * 32768.0;
			Sum += Mono * Mono;
		}
		WindowMeanSquares.Add(Sum / (Last - First));
	}
	Algo::Sort(WindowMeanSquares, TGreater<double>());
	const int32 LoudCount = FMath::Max(1, WindowCount / 10);
	double LoudSum = 0.0;
	for (int32 Index = 0; Index < LoudCount; ++Index)
	{
		LoudSum += WindowMeanSquares[Index];
	}
	return MeanSquareToDb(LoudSum / LoudCount);
}

float AcAudioLoudness::ComputeTrimGain(float ActiveLevelDb, float ThresholdDb, float MaxCutDb)
{
	if (!FMath::IsFinite(ActiveLevelDb) || !FMath::IsFinite(ThresholdDb) || !FMath::IsFinite(MaxCutDb))
	{
		return 1.0f;
	}
	const float CutDb = FMath::Clamp(ActiveLevelDb - ThresholdDb, 0.0f, FMath::Max(0.0f, MaxCutDb));
	return FMath::Pow(10.0f, -CutDb / 20.0f);
}
