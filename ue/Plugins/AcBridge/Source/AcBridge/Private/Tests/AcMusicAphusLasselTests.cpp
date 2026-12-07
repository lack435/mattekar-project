#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicAphusLassel(const FAcMusicParameters& Parameters, int32 Frames)
{
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	TArray<float> Samples;
	Samples.SetNumZeroed(Frames * 2);
	constexpr int32 Chunk = 800;
	for (int32 Frame = 0; Frame < Frames; Frame += Chunk)
	{
		Renderer.Render(Samples.GetData() + Frame * 2, FMath::Min(Chunk, Frames - Frame));
	}
	return Samples;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAphusLasselTest,
	"Mattekar.Audio.Music.AphusLasselPlaysItsOwnScoreInA",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAphusLasselTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::AphusLassel;
	TestEqual(TEXT("Aphus Lassel plays its own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in A, as its clip"), GetAcMusicScoreRootOffset(Score), -5);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> RegionRender = RenderAcMusicAphusLassel(Score, Frames);
	TestTrue(TEXT("It sounds different from the grassland under it"), RegionRender != RenderAcMusicAphusLassel(Plain, Frames));
	// Were this region's dispatch missing, the named-region fallback would play the Obsidian
	// Plains' score in this key; the render must differ from that too.
	FAcMusicParameters Fallback = Score;
	Fallback.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Fallback.RootMidi = Score.RootMidi + GetAcMusicScoreRootOffset(Score);
	TestTrue(TEXT("and from the Obsidian Plains' score in its key (the dispatch fallback)"), RegionRender != RenderAcMusicAphusLassel(Fallback, Frames));
	float Peak = 0.0f;
	for (const float Sample : RegionRender)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
	}
	TestTrue(TEXT("and plays from the first bars"), Peak > 0.0f);
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	Renderer.SetParameters(Score);
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("The whole mix sounds in A there"), Renderer.GetDiagnostics().RootMidi, 45);
	return true;
}

// The energy of Frequency in the mono mix of interleaved stereo Samples over [StartSeconds, EndSeconds) at 8 kHz.
static double AphusToneEnergy(const TArray<float>& Samples, double Frequency, double StartSeconds, double EndSeconds)
{
	const int32 First = static_cast<int32>(StartSeconds * 8000.0);
	const int32 Last = static_cast<int32>(EndSeconds * 8000.0);
	double Real = 0.0;
	double Imaginary = 0.0;
	for (int32 Frame = First; Frame < Last; ++Frame)
	{
		const double Mono = 0.5 * (Samples[Frame * 2] + Samples[Frame * 2 + 1]);
		const double Phase = 2.0 * UE_DOUBLE_PI * Frequency * Frame / 8000.0;
		Real += Mono * FMath::Cos(Phase);
		Imaginary += Mono * FMath::Sin(Phase);
	}
	return (Real * Real + Imaginary * Imaginary) / FMath::Square(static_cast<double>(Last - First));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAphusHeavyLiftTest,
	"Mattekar.Audio.Music.AphusLiftsItsDroneWhenAHeavyCreatureArrives",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAphusHeavyLiftTest::RunTest(const FString&)
{
	// The drone opens on A1 and holds three bars (to 4.2 s). A heavy creature (a Mukkir, whose
	// cue is only a timpani roll, nothing near A1) arriving in the second bar lifts it to A2 on
	// the next bar line (3 s), mid-bow, rather than when the drone would next re-bow.
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::AphusLassel;
	const auto Render = [&Score](bool bArrives)
	{
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Score);
		constexpr int32 Frames = 8000 * 5;
		constexpr int32 Chunk = 400;
		TArray<float> Samples;
		Samples.SetNumZeroed(Frames * 2);
		for (int32 Frame = 0; Frame < Frames; Frame += Chunk)
		{
			if (bArrives && Frame == 8000 * 2)
			{
				FAcMusicParameters Heavy = Score;
				Heavy.Creature = EAcMusicCreature::Mukkir;
				Renderer.SetParameters(Heavy);
			}
			Renderer.Render(Samples.GetData() + Frame * 2, Chunk);
		}
		return Samples;
	};
	const TArray<float> Calm = Render(false);
	const TArray<float> Arrival = Render(true);
	constexpr double LowA = 55.0;
	const double Before = AphusToneEnergy(Arrival, LowA, 1.0, 2.0);
	TestTrue(TEXT("The drone sounds A1 before the creature arrives"), Before > 0.0 && Before == AphusToneEnergy(Calm, LowA, 1.0, 2.0));
	const double CalmLow = AphusToneEnergy(Calm, LowA, 3.6, 4.2);
	const double LiftedLow = AphusToneEnergy(Arrival, LowA, 3.6, 4.2);
	TestTrue(FString::Printf(TEXT("Within the bar it arrives, A1 falls by at least 12 dB (%.1f dB)"),
		10.0 * FMath::LogX(10.0, (LiftedLow + 1e-20) / (CalmLow + 1e-20))), LiftedLow * 15.85 < CalmLow);
	TestTrue(TEXT("and the lifted drone sounds A2 in its place"),
		AphusToneEnergy(Arrival, 2.0 * LowA, 3.6, 4.2) > AphusToneEnergy(Calm, 2.0 * LowA, 3.6, 4.2));
	return true;
}

#endif
