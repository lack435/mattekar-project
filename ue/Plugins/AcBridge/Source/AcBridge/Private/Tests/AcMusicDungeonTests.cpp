#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicDungeonPiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "Misc/AutomationTest.h"

static void RenderAcDungeonSeconds(FAcMusicRenderer& Renderer, float Seconds)
{
	float Buffer[512]{};
	for (int32 Remaining = FMath::RoundToInt(Seconds * 8000); Remaining > 0;)
	{
		const int32 Count = FMath::Min(Remaining, 256);
		Renderer.Render(Buffer, Count);
		Remaining -= Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonClassPlaybackTest,
	"Mattekar.Audio.Music.DungeonClassesUseTheirRecordedPalettesAndTempos",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonClassPlaybackTest::RunTest(const FString&)
{
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::LoadShipped(Error);
	if (!TestTrue(Error, Bank.IsValid()))
	{
		return false;
	}
	TArray<double> Fingerprints;
	for (const EAcMusicInterior Interior : {EAcMusicInterior::Citadel, EAcMusicInterior::Cavern,
		EAcMusicInterior::Delve, EAcMusicInterior::Ancient, EAcMusicInterior::Sewer, EAcMusicInterior::Forge})
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.bSamplesOnly = true;
		Parameters.Biome = EAcMusicBiome::Interior;
		Parameters.Interior = Interior;
		FAcMusicRenderer Renderer(8000, Bank);
		Renderer.SetParameters(Parameters);
		float Buffer[512]{};
		double Energy = 0.0;
		bool bFinite = true;
		for (int32 Frame = 0; Frame < 30 * 8000; Frame += 256)
		{
			Renderer.Render(Buffer, 256);
			for (const float Sample : Buffer)
			{
				Energy += Sample * Sample;
				bFinite &= FMath::IsFinite(Sample) && FMath::Abs(Sample) < 1.0f;
			}
		}
		const FString Context = FString::Printf(TEXT("Interior %d"), static_cast<int32>(Interior));
		TestTrue(Context + TEXT(" has finite recorded music"), bFinite && Energy > 0.01);
		TestEqual(Context + TEXT(" keeps its approved tempo"), Renderer.GetDiagnostics().BeatsPerMinute,
			Interior == EAcMusicInterior::Sewer ? 84 : 96);
		TestEqual(Context + TEXT(" has sample coverage"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
		for (const double Previous : Fingerprints)
		{
			TestTrue(Context + TEXT(" renders differently from prior classes"), FMath::Abs(Energy - Previous) > 0.00001);
		}
		Fingerprints.Add(Energy);
		Parameters.Creature = EAcMusicCreature::Golem;
		Parameters.Danger = 0.9f;
		Renderer.SetParameters(Parameters);
		RenderAcDungeonSeconds(Renderer, 20.0f);
		TestEqual(Context + TEXT(" retains coverage under threat"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonClassTransportTest,
	"Mattekar.Audio.Music.DungeonClassChangesRestartOnTheBarAndKeepTheRest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonClassTransportTest::RunTest(const FString&)
{
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Interior = EAcMusicInterior::Citadel;
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	RenderAcDungeonSeconds(Renderer, 0.5f);
	Parameters.Interior = EAcMusicInterior::Sewer;
	Renderer.SetParameters(Parameters);
	RenderAcDungeonSeconds(Renderer, 0.5f);
	TestEqual(TEXT("Citadel completes its bar"), Renderer.GetDiagnostics().BeatsPerMinute, 96);
	RenderAcDungeonSeconds(Renderer, 0.3f);
	TestEqual(TEXT("Sewer takes its own slower tempo"), Renderer.GetDiagnostics().BeatsPerMinute, 84);
	TestEqual(TEXT("A class change restarts the score"), Renderer.GetDiagnostics().ScoreBar, uint64(0));
	RenderAcDungeonSeconds(Renderer, 174.0f);
	TestEqual(TEXT("Sewer rests after its full piece"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);
	RenderAcDungeonSeconds(Renderer, 1.0f);
	TestEqual(TEXT("The rest leaves dry silence"), Renderer.GetDiagnostics().DryPeak, 0.0f);
	// A leftover interior selection must never replace character-select music.
	Parameters.bMainTheme = true;
	Renderer.SetParameters(Parameters);
	RenderAcDungeonSeconds(Renderer, 2.0f);
	TestTrue(TEXT("Main theme supersedes the dungeon tempo"), Renderer.GetDiagnostics().BeatsPerMinute != 84);
	return true;
}
#endif
