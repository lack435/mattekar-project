#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicVesayen(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVesayenTest,
	"Mattekar.Audio.Music.VesayenIslesPlayTheirOwnScoreInD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVesayenTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::VesayenIsles;
	TestEqual(TEXT("The Vesayen Isles play their own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in D, as its clip"), GetAcMusicScoreRootOffset(Score), 0);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> VesayenRender = RenderAcMusicVesayen(Score, Frames);
	TestTrue(TEXT("The isles sound different from the grassland under them"), VesayenRender != RenderAcMusicVesayen(Plain, Frames));
	// Were this region's dispatch missing, the named-region fallback would play the Obsidian
	// Plains' score in this key; the render must differ from that too.
	FAcMusicParameters Fallback = Score;
	Fallback.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Fallback.RootMidi = Score.RootMidi + GetAcMusicScoreRootOffset(Score);
	TestTrue(TEXT("and from the Obsidian Plains' score in its key (the dispatch fallback)"), VesayenRender != RenderAcMusicVesayen(Fallback, Frames));
	float Peak = 0.0f;
	for (const float Sample : VesayenRender)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
	}
	TestTrue(TEXT("and plays from the first bars"), Peak > 0.0f);
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	Renderer.SetParameters(Score);
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("The whole mix stays in D there"), Renderer.GetDiagnostics().RootMidi, 50);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicVesayenGraceTest,
	"Mattekar.Audio.Music.VesayenGracesLeadIntoTheBeat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicVesayenGraceTest::RunTest(const FString&)
{
	// Every fiddle note of the 48-step jig, as (start in eighths, length, grace).
	struct FPlaced
	{
		float Start = 0.0f;
		float End = 0.0f;
		bool bGrace = false;
	};
	const auto PlaceJig = [](int32 Theme, bool bGraces, bool bInterlude)
	{
		TArray<FPlaced> Placed;
		for (int32 Step = 0; Step < 48; ++Step)
		{
			FAcVesayenFiddleNote Notes[2]{};
			const int32 Count = GetAcVesayenFiddleNotes(Theme, Step, bGraces, bInterlude, Notes);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const float Start = Step + Notes[Index].DelayEighths;
				Placed.Add(FPlaced{Start, Start + Notes[Index].LengthEighths, Notes[Index].bGrace});
			}
		}
		return Placed;
	};

	// The approved jig and its two alternates (Music card 83).
	for (int32 Theme = 0; Theme < AcRegionThemes; ++Theme)
	{
		const FString Jig = FString::Printf(TEXT("Jig %d: "), Theme);
		const TArray<FPlaced> Graced = PlaceJig(Theme, true, false);
		int32 Graces = 0;
		for (const FPlaced& Grace : Graced)
		{
			if (!Grace.bGrace)
			{
				continue;
			}
			++Graces;
			// The note it leads into lands on the beat right after it, not a sixteenth late.
			const float Beat = FMath::CeilToFloat(Grace.Start);
			TestEqual(Jig + TEXT("A grace sounds a sixteenth before its note"), Beat - Grace.Start, 0.5f);
			TestTrue(Jig + TEXT("and has ended when the note lands"), Grace.End <= Beat);
			bool bNoteOnBeat = false;
			for (const FPlaced& Note : Graced)
			{
				bNoteOnBeat |= !Note.bGrace && Note.Start == Beat;
				if (!Note.bGrace && Note.Start < Grace.Start)
				{
					TestTrue(Jig + TEXT("The note before a grace has ended when the grace begins"), Note.End <= Grace.Start);
				}
			}
			TestTrue(Jig + TEXT("The graced note starts exactly on its step"), bNoteOnBeat);
		}
		// The long notes after the first: in the approved jig the downbeats of bars 2, 4, 6 and 8
		// and the second beat of bar 4; each alternate has five too.
		TestEqual(Jig + TEXT("A grace statement graces each long note"), Graces, 5);
		for (const FPlaced& Note : Graced)
		{
			TestTrue(Jig + TEXT("Every theme note keeps its step"), Note.bGrace || Note.Start == FMath::FloorToFloat(Note.Start));
		}

		for (const FPlaced& Note : PlaceJig(Theme, false, false))
		{
			TestFalse(Jig + TEXT("Other statements play no graces"), Note.bGrace);
		}
		for (const FPlaced& Note : PlaceJig(Theme, true, true))
		{
			TestFalse(Jig + TEXT("nor does the smooth interlude"), Note.bGrace);
		}
	}
	return true;
}

#endif
