#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicAudition.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAuditionTimelineTest,
	"Mattekar.Audio.Music.Audition.TimelineParsesAndInherits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAuditionTimelineTest::RunTest(const FString&)
{
	TArray<FAcMusicAuditionStep> Steps;
	FString Error;
	TestTrue(TEXT("A scripted timeline parses"), ParseAcMusicAuditionTimeline(
		TEXT("0:region=gharundim,town=1; 12.5:creature=Lugian,danger=0.3 ;30:danger=0.8"), Steps, Error));
	if (!TestEqual(TEXT("Three steps"), Steps.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("Region is set"), Steps[0].Parameters.Region, EAcMusicRegion::Gharundim);
	TestEqual(TEXT("Later steps inherit the region"), Steps[2].Parameters.Region, EAcMusicRegion::Gharundim);
	TestEqual(TEXT("Later steps inherit town activity"), Steps[2].Parameters.TownActivity, 1.0f);
	TestEqual(TEXT("Names are case-insensitive"), Steps[1].Parameters.Creature, EAcMusicCreature::Lugian);
	TestEqual(TEXT("Fractional times parse"), Steps[1].StartSeconds, 12.5);
	TestEqual(TEXT("Danger changes on its step"), Steps[2].Parameters.Danger, 0.8f);
	TestTrue(TEXT("A leader takes a servant"), ParseAcMusicAuditionTimeline(
		TEXT("0:creature=virindi,servant=tusker"), Steps, Error) && Steps[0].Parameters.Servant == EAcMusicCreature::Tusker);
	TestTrue(TEXT("A named region is reported"), ParseAcMusicAuditionTimeline(
		TEXT("0:biome=grassland,namedregion=aerlinthe"), Steps, Error) && Steps[0].Parameters.NamedRegion == EAcMusicNamedRegion::Aerlinthe);
	TestFalse(TEXT("A timeline must start at zero"), ParseAcMusicAuditionTimeline(TEXT("5:danger=1"), Steps, Error));
	TestFalse(TEXT("Times must ascend"), ParseAcMusicAuditionTimeline(TEXT("0:danger=0;10:danger=1;10:danger=0"), Steps, Error));
	TestFalse(TEXT("Unknown keys are rejected"), ParseAcMusicAuditionTimeline(TEXT("0:tempo=90"), Steps, Error));
	TestFalse(TEXT("Unknown names are rejected"), ParseAcMusicAuditionTimeline(TEXT("0:biome=moon"), Steps, Error));
	TestFalse(TEXT("Out-of-range values are rejected"), ParseAcMusicAuditionTimeline(TEXT("0:danger=2"), Steps, Error));
	TestTrue(TEXT("The largest seed is exact"), ParseAcMusicAuditionTimeline(TEXT("0:seed=4294967295"), Steps, Error)
		&& Steps[0].Parameters.Seed == MAX_uint32);
	TestFalse(TEXT("Seeds beyond uint32 are rejected"), ParseAcMusicAuditionTimeline(TEXT("0:seed=4294967296"), Steps, Error));
	TestFalse(TEXT("Fractional seeds are rejected"), ParseAcMusicAuditionTimeline(TEXT("0:seed=1.5"), Steps, Error));
	TestTrue(TEXT("Zero padding does not change a seed"), ParseAcMusicAuditionTimeline(TEXT("0:seed=00000000007"), Steps, Error)
		&& Steps[0].Parameters.Seed == 7u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAuditionAnalysisTest,
	"Mattekar.Audio.Music.Audition.FindsGapsAndBrightness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAuditionAnalysisTest::RunTest(const FString&)
{
	// Native recording rate: the two-pole high-pass is calibrated at 44.1-48 kHz.
	constexpr int32 Rate = 48000;
	const auto Tone = [](float Frequency, int32 Frames, TArray<float>& Out)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			const float Sample = 0.2f * FMath::Sin(2.0f * UE_PI * Frequency * Frame / Rate);
			Out.Add(Sample);
			Out.Add(Sample);
		}
	};
	TArray<float> Low;
	Tone(200.0f, Rate, Low);
	TArray<float> High;
	Tone(10000.0f, Rate, High);
	TArray<float> LowMono;
	TArray<float> HighMono;
	for (int32 Index = 0; Index < Low.Num(); Index += 2)
	{
		LowMono.Add(Low[Index]);
		HighMono.Add(High[Index]);
	}
	const float LowShare = MeasureAcMusicHighShareDb(LowMono, Rate);
	const float HighShare = MeasureAcMusicHighShareDb(HighMono, Rate);
	TestTrue(TEXT("A low tone has little energy above 2.5 kHz"), LowShare < -30.0f);
	TestTrue(TEXT("A high tone is mostly above 2.5 kHz"), HighShare > -6.0f);

	// One second of tone, two of silence, one of tone, an exactly one-second silence that
	// does not start on a quarter-second boundary, a third of a second of tone, and a
	// trailing silent second.
	TArray<float> Take = Low;
	Take.AddZeroed(Rate * 2 * 2);
	Take.Append(Low);
	Take.AddZeroed(Rate * 2);
	Take.Append(TArray<float>(Low.GetData(), Rate / 3 * 2));
	Take.AddZeroed(Rate * 2);
	FAcMusicAuditionReport Report{};
	AnalyzeAcMusicAudition(Take, Rate, Report);
	if (!TestEqual(TEXT("Every silence of a second or more is found"), Report.SilenceGaps.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("The inner gap starts after the first tone"), FMath::IsNearlyEqual(Report.SilenceGaps[0].StartSeconds, 1.0, 0.01));
	TestTrue(TEXT("The inner gap lasts two seconds"), FMath::IsNearlyEqual(Report.SilenceGaps[0].Seconds, 2.0, 0.01));
	TestTrue(TEXT("A one-second silence off any window boundary is found"), FMath::IsNearlyEqual(Report.SilenceGaps[1].Seconds, 1.0, 0.01));
	TestTrue(TEXT("A trailing silence is still reported"), FMath::IsNearlyEqual(Report.SilenceGaps[2].Seconds, 1.0, 0.01));
	TestTrue(TEXT("The peak reads the tone level"), FMath::IsNearlyEqual(Report.PeakDb, -14.0f, 0.5f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAuditionBankBrightnessTest,
	"Mattekar.Audio.Music.Audition.ShippedPitchedRecordingsAreNotTooBright",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAuditionBankBrightnessTest::RunTest(const FString&)
{
	// A rejected bowed psaltery measured about -6 dB: bright enough to grate in a loop.
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	for (const FAcMusicSample& Sample : Bank->GetSamples())
	{
		if (IsAcMusicPercussion(Sample.Instrument))
		{
			continue;
		}
		const int32 Frames = FMath::Min(Sample.Frames.Num(), FMath::RoundToInt32(Sample.SampleRate * 2.5f));
		const float Share = MeasureAcMusicHighShareDb(Sample.CopyFloatFrames(Frames), Sample.SampleRate);
		TestTrue(FString::Printf(TEXT("Pitched recording %d at root %d stays under the brightness limit (%.1f dB)"),
			static_cast<int32>(Sample.Instrument), Sample.RootMidi, Share), Share <= AcMusicPitchedBrightnessLimitDb);
	}

	// A short offline render of the shipped score has full coverage and is audible.
	TArray<FAcMusicAuditionStep> Steps;
	TestTrue(TEXT("The render timeline parses"), ParseAcMusicAuditionTimeline(
		TEXT("0:biome=highlands;3:creature=lugian,danger=0.6"), Steps, Error));
	TArray<float> Stereo;
	FAcMusicAuditionReport Report{};
	RenderAcMusicAudition(Steps, 6.0, 16000, Bank, Stereo, Report);
	TestEqual(TEXT("The offline render has no coverage misses"), Report.MissingSamples, uint64(0));
	TestTrue(TEXT("The offline render is audible and bounded"), Report.PeakDb > -60.0f && Report.PeakDb < 0.0f);
	TestEqual(TEXT("Six seconds were rendered"), Stereo.Num(), 6 * 16000 * 2);
	return true;
}
#endif
