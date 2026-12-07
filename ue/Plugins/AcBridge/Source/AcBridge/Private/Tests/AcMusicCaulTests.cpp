#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicCaul(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicCaulTest,
	"Mattekar.Audio.Music.SingularityCaulPlaysItsOwnScoreInBFlat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicCaulTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::SingularityCaul;
	TestEqual(TEXT("The Singularity Caul plays its own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in B-flat, as its clip"), GetAcMusicScoreRootOffset(Score), -4);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> CaulRender = RenderAcMusicCaul(Score, Frames);
	TestTrue(TEXT("The Caul sounds different from the grassland under it"), CaulRender != RenderAcMusicCaul(Plain, Frames));
	// Were the Caul's dispatch missing, the named-region fallback would play the Obsidian Plains'
	// score in the Caul's key; the render must differ from that too.
	FAcMusicParameters Fallback = Score;
	Fallback.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Fallback.RootMidi = Score.RootMidi + GetAcMusicScoreRootOffset(Score);
	TestTrue(TEXT("and from the Obsidian Plains' score in its key (the dispatch fallback)"), CaulRender != RenderAcMusicCaul(Fallback, Frames));
	float Peak = 0.0f;
	for (const float Sample : CaulRender)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
	}
	TestTrue(TEXT("and plays from the first bars"), Peak > 0.0f);
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	Renderer.SetParameters(Score);
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("The whole mix sounds in B-flat there"), Renderer.GetDiagnostics().RootMidi, 46);
	return true;
}

#endif
