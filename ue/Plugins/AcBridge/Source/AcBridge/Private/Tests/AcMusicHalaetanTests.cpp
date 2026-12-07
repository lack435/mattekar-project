#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicHalaetan(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicHalaetanRoutingTest,
	"Mattekar.Audio.Music.HalaetanIslesPlayTheirOwnScore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicHalaetanRoutingTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.Biome = EAcMusicBiome::Snow;
	Score.NamedRegion = EAcMusicNamedRegion::HalaetanIsles;
	TestEqual(TEXT("The Halaetan Isles play their own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	Score.Region = EAcMusicRegion::Aluvian;
	TestEqual(TEXT("A town still wins over the region"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::Town);

	// The renderer plays the court and camp: not the snowfield under the isles, and not the
	// Obsidian Plains' score.
	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain{};
	Plain.bActive = true;
	Plain.Biome = EAcMusicBiome::Snow;
	FAcMusicParameters Halaetan = Plain;
	Halaetan.NamedRegion = EAcMusicNamedRegion::HalaetanIsles;
	FAcMusicParameters Obsidian = Plain;
	Obsidian.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	const TArray<float> HalaetanRender = RenderAcMusicHalaetan(Halaetan, Frames);
	TestTrue(TEXT("The Halaetan Isles sound different from the snow under them"),
		HalaetanRender != RenderAcMusicHalaetan(Plain, Frames));
	TestTrue(TEXT("and from the Obsidian Plains"), HalaetanRender != RenderAcMusicHalaetan(Obsidian, Frames));
	float Peak = 0.0f;
	for (const float Sample : HalaetanRender)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Sample));
	}
	TestTrue(TEXT("and play from the first bars"), Peak > 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicHalaetanKeyTest,
	"Mattekar.Audio.Music.HalaetanIslesPlayInE",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicHalaetanKeyTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Snow;
	Score.NamedRegion = EAcMusicNamedRegion::HalaetanIsles;
	TestEqual(TEXT("The Halaetan Isles' score sounds a tone up"), GetAcMusicScoreRootOffset(Score), 2);
	FAcMusicParameters Obsidian = Score;
	Obsidian.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	TestEqual(TEXT("the Obsidian Plains' does not"), GetAcMusicScoreRootOffset(Obsidian), 0);
	FAcMusicParameters Town = Score;
	Town.Region = EAcMusicRegion::Aluvian;
	TestEqual(TEXT("A town inside the isles plays its own score in D"), GetAcMusicScoreRootOffset(Town), 0);
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	Plain.Region = EAcMusicRegion::Aluvian;
	TestEqual(TEXT("and so does a town in no named region"), GetAcMusicScoreRootOffset(Plain), 0);

	// The renderer's whole mix follows on the bar line, and returns to D on leaving.
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	Renderer.SetParameters(Score);
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("Inside the isles the mix plays in E"), Renderer.GetDiagnostics().RootMidi, 52);
	FAcMusicParameters Snow = Score;
	Snow.NamedRegion = EAcMusicNamedRegion::None;
	Renderer.SetParameters(Snow);
	for (int32 Chunk = 0; Chunk < 20; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestEqual(TEXT("and back in D outside them"), Renderer.GetDiagnostics().RootMidi, 50);
	return true;
}

#endif
