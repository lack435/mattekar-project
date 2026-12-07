#include "AcAudioLoudness.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static void AppendSquare(TArray<int16>& OutPcm, int32 Frames, int32 NumChannels, int16 Amplitude)
{
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		const int16 Sample = (Frame / 4) % 2 == 0 ? Amplitude : static_cast<int16>(-Amplitude);
		for (int32 Channel = 0; Channel < NumChannels; ++Channel)
		{
			OutPcm.Add(Sample);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioLoudnessMeasureTest,
	"Mattekar.Audio.Loudness.Measure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioLoudnessMeasureTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int32 Rate = 8000;
	constexpr float HalfScaleDb = -6.0206f;

	TArray<int16> Steady;
	AppendSquare(Steady, Rate, 1, 16384);
	TestEqual(TEXT("a steady half-scale square reads -6 dBFS"),
		AcAudioLoudness::MeasureActiveLevelDb(Steady, 1, Rate), HalfScaleDb, 0.05f);

	// A short hit followed by a long tail of silence: the level is the hit's, as heard, not its average.
	TArray<int16> Hit;
	AppendSquare(Hit, Rate / 2, 1, 16384);
	Hit.AddZeroed(Rate * 2);
	TestEqual(TEXT("a hit is not diluted by its silent tail"),
		AcAudioLoudness::MeasureActiveLevelDb(Hit, 1, Rate), HalfScaleDb, 0.05f);

	TArray<int16> Stereo;
	AppendSquare(Stereo, Rate, 2, 16384);
	TestEqual(TEXT("identical stereo channels read as the mono wave"),
		AcAudioLoudness::MeasureActiveLevelDb(Stereo, 2, Rate), HalfScaleDb, 0.05f);

	TArray<int16> Blip;
	AppendSquare(Blip, 100, 1, 16384);
	TestEqual(TEXT("a wave shorter than one window is measured whole"),
		AcAudioLoudness::MeasureActiveLevelDb(Blip, 1, Rate), HalfScaleDb, 0.05f);

	// Two silent 50 ms windows, then a loud 37.5 ms ending: the partial last window is measured.
	TArray<int16> LoudEnding;
	LoudEnding.AddZeroed(Rate / 10);
	AppendSquare(LoudEnding, 300, 1, 16384);
	TestEqual(TEXT("a loud partial last window counts"),
		AcAudioLoudness::MeasureActiveLevelDb(LoudEnding, 1, Rate), HalfScaleDb, 0.05f);

	TArray<int16> Silence;
	Silence.AddZeroed(Rate);
	TestEqual(TEXT("silence reads as the floor"),
		AcAudioLoudness::MeasureActiveLevelDb(Silence, 1, Rate), AcAudioLoudness::SilenceDb);
	TestEqual(TEXT("an empty wave reads as the floor"),
		AcAudioLoudness::MeasureActiveLevelDb(TArray<int16>(), 1, Rate), AcAudioLoudness::SilenceDb);
	TestEqual(TEXT("a malformed format reads as the floor"),
		AcAudioLoudness::MeasureActiveLevelDb(Steady, 0, Rate), AcAudioLoudness::SilenceDb);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioLoudnessTrimTest,
	"Mattekar.Audio.Loudness.Trim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioLoudnessTrimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Gain = [](float LevelDb) { return AcAudioLoudness::ComputeTrimGain(LevelDb, -10.0f, 9.0f); };
	TestEqual(TEXT("a typical wave is untouched"), Gain(-11.4f), 1.0f);
	TestEqual(TEXT("a quiet wave is never raised"), Gain(-30.0f), 1.0f);
	TestEqual(TEXT("silence is untouched"), Gain(AcAudioLoudness::SilenceDb), 1.0f);
	// The Armoredillo attack (0x0A0000C6) measures -1.4 dBFS: cut 8.6 dB to the threshold.
	TestEqual(TEXT("a loud wave is cut to the threshold"), Gain(-1.4f), FMath::Pow(10.0f, -8.6f / 20.0f), 1.0e-4f);
	TestEqual(TEXT("the cut stops at its cap"), Gain(5.0f), FMath::Pow(10.0f, -9.0f / 20.0f), 1.0e-4f);
	TestEqual(TEXT("a negative cap never boosts"), AcAudioLoudness::ComputeTrimGain(0.0f, -10.0f, -3.0f), 1.0f);
	TestEqual(TEXT("a non-finite level is untouched"), Gain(NAN), 1.0f);
	return true;
}

#endif
