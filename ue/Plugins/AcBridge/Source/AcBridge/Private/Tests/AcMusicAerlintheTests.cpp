#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicAerlinthe(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAerlintheTest,
	"Mattekar.Audio.Music.AerlinthePlaysItsOwnScoreInE",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAerlintheTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Highlands;
	Score.NamedRegion = EAcMusicNamedRegion::Aerlinthe;
	TestEqual(TEXT("Aerlinthe plays its own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in E, as its clip"), GetAcMusicScoreRootOffset(Score), 2);
	FAcMusicParameters Town = Score;
	Town.Region = EAcMusicRegion::Aluvian;
	TestEqual(TEXT("A town on Aerlinthe plays its own score in D"), GetAcMusicScoreRootOffset(Town), 0);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> AerlintheRender = RenderAcMusicAerlinthe(Score, Frames);
	TestTrue(TEXT("Aerlinthe sounds different from the highlands under it"), AerlintheRender != RenderAcMusicAerlinthe(Plain, Frames));
	FAcMusicParameters Halaetan = Score;
	Halaetan.NamedRegion = EAcMusicNamedRegion::HalaetanIsles;
	TestTrue(TEXT("and from the Halaetan Isles, also in E"), AerlintheRender != RenderAcMusicAerlinthe(Halaetan, Frames));
	float Peak = 0.0f;
	for (const float Sample : AerlintheRender)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
	}
	TestTrue(TEXT("and plays from the first bars"), Peak > 0.0f);
	return true;
}

#endif
