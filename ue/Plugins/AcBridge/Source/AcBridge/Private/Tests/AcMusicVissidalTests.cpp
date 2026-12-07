#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicVissidal(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVissidalTest,
	"Mattekar.Audio.Music.VissidalPlaysItsOwnScoreInC",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVissidalTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::Vissidal;
	TestEqual(TEXT("Vissidal plays its own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in C, as its clip"), GetAcMusicScoreRootOffset(Score), -2);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> RegionRender = RenderAcMusicVissidal(Score, Frames);
	TestTrue(TEXT("It sounds different from the grassland under it"), RegionRender != RenderAcMusicVissidal(Plain, Frames));
	// Were this region's dispatch missing, the named-region fallback would play the Obsidian
	// Plains' score in this key; the render must differ from that too.
	FAcMusicParameters Fallback = Score;
	Fallback.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Fallback.RootMidi = Score.RootMidi + GetAcMusicScoreRootOffset(Score);
	TestTrue(TEXT("and from the Obsidian Plains' score in its key (the dispatch fallback)"), RegionRender != RenderAcMusicVissidal(Fallback, Frames));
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
	TestEqual(TEXT("The whole mix sounds in C there"), Renderer.GetDiagnostics().RootMidi, 48);
	return true;
}


// Checks every sparkle the score could play under theme Theme against the harp: the harp's notes
// in seconds over a statement and its answer (96 eighths), each ringing 0.4 s past its written
// length, at the piece's tempo and at the drive's fastest push, calm and dark. Returns how many
// sparkle tones were approved.
static int32 CheckAcVissidalSparkles(FAutomationTestBase& Test, int32 Theme)
{
	struct FSounding
	{
		double Start = 0.0;
		double End = 0.0;
		int32 Tone = 0;
	};
	int32 Approved = 0;
	for (const double EighthSeconds : {60.0 / 240.0, 60.0 / (240.0 * 1.15)})
	{
		for (const bool bDark : {false, true})
		{
			TArray<FSounding> Harp;
			for (int32 Step = 0; Step < 96; ++Step)
			{
				int32 Tone = 0;
				int32 Eighths = 0;
				if (GetAcVissidalHarpNote(Theme, Step % 48, Step >= 48, Tone, Eighths))
				{
					Harp.Add(FSounding{Step * EighthSeconds, (Step + Eighths) * EighthSeconds + 0.4, AcLandscapeDarkPitch(Tone, bDark)});
				}
			}
			// Every sparkle the score could play (the off eighths, any tone in the kalimba's
			// range), approved only where no ringing harp note is a semitone from it.
			for (int32 Step = 0; Step < 96; ++Step)
			{
				if (Step % 6 == 0 || Step % 6 == 3)
				{
					continue;
				}
				for (int32 Tone = 14; Tone <= 31; ++Tone)
				{
					if (!IsAcVissidalSparkleClear(Theme, Step % 48, Step >= 48, bDark, Tone))
					{
						continue;
					}
					++Approved;
					const double When = Step * EighthSeconds;
					for (const FSounding& Note : Harp)
					{
						const int32 Interval = FMath::Abs(Tone - Note.Tone) % 12;
						if (Note.Start <= When && When < Note.End && (Interval == 1 || Interval == 11))
						{
							Test.AddError(FString::Printf(TEXT("Theme %d: a sparkle on %d at eighth %d rubs the harp's %d (sounding %.2f-%.2f s)"),
								Theme, Tone, Step, Note.Tone, Note.Start, Note.End));
						}
					}
				}
			}
		}
	}
	return Approved;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVissidalSparkleTest,
	"Mattekar.Audio.Music.VissidalSparkleStaysClearOfTheRingingHarp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVissidalSparkleTest::RunTest(const FString&)
{
	// The approved theme and its two alternates (Music card 83).
	for (int32 Theme = 0; Theme < AcRegionThemes; ++Theme)
	{
		TestTrue(FString::Printf(TEXT("Theme %d: most sparkle tones still pass"), Theme),
			CheckAcVissidalSparkles(*this, Theme) > 4 * 64 * 18 / 3);
	}
	return true;
}

#endif