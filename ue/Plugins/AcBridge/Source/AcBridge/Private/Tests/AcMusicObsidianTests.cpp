#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicObsidian(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicObsidianRoutingTest,
	"Mattekar.Audio.Music.ObsidianPlainsPlayTheirOwnScore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicObsidianRoutingTest::RunTest(const FString&)
{
	// The order: interior > town > named region > coast > terrain biome.
	FAcMusicParameters Score{};
	Score.Biome = EAcMusicBiome::Desert;
	Score.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	TestEqual(TEXT("The Obsidian Plains play their own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	Score.Biome = EAcMusicBiome::Coast;
	TestEqual(TEXT("over the coast too"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	Score.NamedRegion = EAcMusicNamedRegion::None;
	TestEqual(TEXT("Outside the named regions the coast or biome plays"), ResolveAcMusicScoreSource(Score),
		EAcMusicScoreSource::Biome);
	Score.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Score.Region = EAcMusicRegion::Aluvian;
	TestEqual(TEXT("A town wins over a named region"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::Town);
	Score.Biome = EAcMusicBiome::Interior;
	TestEqual(TEXT("An interior wins over all"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::Interior);

	// The renderer follows it: the region changes what plays over the same biome, and an
	// interior's score still plays inside.
	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain{};
	Plain.bActive = true;
	Plain.Biome = EAcMusicBiome::Grassland;
	FAcMusicParameters Obsidian = Plain;
	Obsidian.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	const TArray<float> PlainRender = RenderAcMusicObsidian(Plain, Frames);
	TestTrue(TEXT("The Obsidian Plains sound different from the grassland under them"),
		RenderAcMusicObsidian(Obsidian, Frames) != PlainRender);
	FAcMusicParameters Inside = Plain;
	Inside.Biome = EAcMusicBiome::Interior;
	FAcMusicParameters InsideObsidian = Inside;
	InsideObsidian.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	TestTrue(TEXT("Inside, the interior's score plays"), RenderAcMusicObsidian(InsideObsidian, Frames) == RenderAcMusicObsidian(Inside, Frames));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicObsidianMeterTest,
	"Mattekar.Audio.Music.ObsidianPlainsShareTheSixEightPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicObsidianMeterTest::RunTest(const FString&)
{
	// The shared landscape piece at 6/8 and dotted-quarter = 80, even over the marsh, whose own
	// score is in 9/8.
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Marsh;
	Parameters.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Renderer.SetParameters(Parameters);
	float Buffer[1600]{};
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("The Obsidian Plains are in 6/8"), Renderer.GetDiagnostics().MeterNumerator, 6);
	TestEqual(TEXT("at dotted-quarter = 80"), Renderer.GetDiagnostics().BeatsPerMinute, 80);
	return true;
}

#endif
