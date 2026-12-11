#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicDangerDrives.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicTestBank.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

static TArray<float> RenderAcMusicNorthernDirelands(const FAcMusicParameters& Parameters, int32 Frames,
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Bank = nullptr)
{
	FAcMusicRenderer Renderer(8000, Bank);
	Renderer.SetParameters(Parameters);
	TArray<float> Samples;
	Samples.SetNumZeroed(Frames * 2);
	for (int32 Frame = 0; Frame < Frames; Frame += 800)
	{
		Renderer.Render(Samples.GetData() + Frame * 2, FMath::Min(800, Frames - Frame));
	}
	return Samples;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicNorthernDirelandsTest,
	"Mattekar.Audio.Music.NorthernDirelandsTracksAndDanger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicNorthernDirelandsTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Highlands;
	Score.NamedRegion = EAcMusicNamedRegion::NorthernDirelands;
	TestTrue(TEXT("Northern Direlands has a named-region score"), HasAcMusicNamedRegionScore(Score.NamedRegion));
	TestEqual(TEXT("It resolves ahead of Highlands"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("It plays in D (root offset 0)"), GetAcMusicScoreRootOffset(Score), 0);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> Track0 = RenderAcMusicNorthernDirelands(Score, Frames);
	TestTrue(TEXT("Redrock Arroyo differs from the Highlands under it"),
		Track0 != RenderAcMusicNorthernDirelands(Plain, Frames));

	FAcMusicParameters Track1Score = Score;
	Track1Score.ForcedTheme = 1;
	FAcMusicParameters Track2Score = Score;
	Track2Score.ForcedTheme = 2;
	const TArray<float> Track1 = RenderAcMusicNorthernDirelands(Track1Score, Frames);
	const TArray<float> Track2 = RenderAcMusicNorthernDirelands(Track2Score, Frames);
	TestTrue(TEXT("Tethana Trail differs from Redrock Arroyo"), Track1 != Track0);
	TestTrue(TEXT("Sunbaked Wash differs from both"), Track2 != Track0 && Track2 != Track1);

	// Check each track's meter and tempo diagnostics.
	const struct FExpectedMeter
	{
		int32 Track;
		int32 Numerator;
		int32 Denominator;
		int32 BeatsPerMinute;
	} ExpectedMeters[] =
	{
		{0, 4, 4, 118},
		{1, 6, 8, 104},
		{2, 4, 4, 104}
	};
	for (const FExpectedMeter& Expected : ExpectedMeters)
	{
		FAcMusicParameters Parameters = Score;
		Parameters.ForcedTheme = Expected.Track;
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Parameters);
		float Buffer[1600]{};
		Renderer.Render(Buffer, 800);
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		const FString Context = FString::Printf(TEXT("Track %d"), Expected.Track);
		TestEqual(Context + TEXT(" theme"), State.Theme, Expected.Track);
		TestEqual(Context + TEXT(" meter numerator"), State.MeterNumerator, Expected.Numerator);
		TestEqual(Context + TEXT(" meter denominator"), State.MeterDenominator, Expected.Denominator);
		TestEqual(Context + TEXT(" tempo"), State.BeatsPerMinute, Expected.BeatsPerMinute);
	}

	// Verify 40 s calm -> combat stinger/drive -> calm transitions and shipped-bank coverage on all 3 tracks
	// (full three-minute coverage is exercised by FAcMusicShippedCoverageTest).
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	for (int32 Track = 0; Track < AcRegionThemes; ++Track)
	{
		FAcMusicParameters Parameters = Score;
		Parameters.bSamplesOnly = true;
		Parameters.ForcedTheme = Track;
		FAcMusicRenderer Renderer(8000, Bank);
		float Buffer[4000]{};
		bool bHeardDrive = false;
		bool bOnlySpanishDrive = true;
		bool bHeardDark = false;
		// 10 s calm -> 20 s danger with Tusker (heavy creature) -> 10 s calm.
		for (int32 Step = 0; Step < 160; ++Step)
		{
			const bool bDanger = Step >= 40 && Step < 120;
			Parameters.Danger = bDanger ? 0.85f : 0.0f;
			Parameters.Creature = bDanger ? EAcMusicCreature::Tusker : EAcMusicCreature::None;
			Renderer.SetParameters(Parameters);
			Renderer.Render(Buffer, 2000);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			if (State.DangerDrive != EAcMusicDangerDrive::None)
			{
				bOnlySpanishDrive &= State.DangerDrive == EAcMusicDangerDrive::SpanishCompas;
			}
			bHeardDrive |= State.DangerDrive == EAcMusicDangerDrive::SpanishCompas && State.DangerVoices > 0;
			bHeardDark |= State.bDarkMode;
		}
		const FString Context = FString::Printf(TEXT("Track %d transition"), Track);
		TestEqual(Context + TEXT(" has zero missing samples"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
		TestTrue(Context + TEXT(" enters dark mode under threat"), bHeardDark);
		TestTrue(Context + TEXT(" engages the Spanish compas drive under threat"), bHeardDrive);
		TestTrue(Context + TEXT(" never falls back to the orchestral global drives"), bOnlySpanishDrive);
	}
	// Verify GetAcSpanishCallTones and FoldAcSpanishGuitarTone stay inside recorded bands across roots 36..60.
	{
		static constexpr int32 SampleChords[4][3] = {{0, 7, 15}, {-4, 3, 12}, {-5, 11, 17}, {-7, 0, 8}};
		for (const int32 RootMidi : {36, 50, 60})
		{
			for (const int32 (&Chord)[3] : SampleChords)
			{
				int32 Low = 0;
				int32 High = 0;
				GetAcSpanishCallTones(RootMidi, Chord, Low, High);
				const FString Context = FString::Printf(TEXT("RootMidi %d"), RootMidi);
				TestTrue(Context + TEXT(" low tone stays inside MIDI 60..71"), RootMidi + Low >= 60 && RootMidi + Low <= 71);
				TestTrue(Context + TEXT(" high tone stays inside MIDI 60..71"), RootMidi + High >= 60 && RootMidi + High <= 71);
				TestTrue(Context + TEXT(" high tone is above low tone"), High > Low);
				for (const int32 Raw : Chord)
				{
					const int32 Folded = FoldAcSpanishGuitarTone(RootMidi, Raw);
					TestTrue(Context + TEXT(" guitar tone stays inside MIDI 40..77"),
						RootMidi + Folded >= 40 && RootMidi + Folded <= 77);
					TestEqual(Context + TEXT(" guitar tone preserves pitch class"),
						((Folded % 12) + 12) % 12, ((Raw % 12) + 12) % 12);
				}
			}
		}
	}
	return true;
}

#endif
