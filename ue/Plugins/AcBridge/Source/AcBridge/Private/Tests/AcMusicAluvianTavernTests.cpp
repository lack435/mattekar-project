#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Seconds of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicTavern(const FAcMusicParameters& Parameters, int32 Seconds)
{
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	TArray<float> Samples;
	Samples.SetNumZeroed(8000 * Seconds * 2);
	for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 800)
	{
		Renderer.Render(Samples.GetData() + Frame * 2, 800);
	}
	return Samples;
}

static FAcMusicParameters AcMusicTavern(EAcMusicRegion Region, EAcMusicInterior Interior = EAcMusicInterior::Tavern)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Interior;
	Score.Interior = Interior;
	Score.Region = Region;
	return Score;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAluvianTavernRoutingTest,
	"Mattekar.Audio.Music.AluvianTavernPlaysInAluvianAndUnculturedTaverns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAluvianTavernRoutingTest::RunTest(const FString&)
{
	TestTrue(TEXT("An Aluvian town's tavern plays it"), IsAcMusicAluvianTavern(AcMusicTavern(EAcMusicRegion::Aluvian)));
	TestTrue(TEXT("and so does a tavern of no town culture"), IsAcMusicAluvianTavern(AcMusicTavern(EAcMusicRegion::Biome)));
	TestFalse(TEXT("A Gharu'ndim tavern does not"), IsAcMusicAluvianTavern(AcMusicTavern(EAcMusicRegion::Gharundim)));
	TestFalse(TEXT("nor a Sho one"), IsAcMusicAluvianTavern(AcMusicTavern(EAcMusicRegion::Sho)));
	TestFalse(TEXT("nor an Aluvian casino"), IsAcMusicAluvianTavern(AcMusicTavern(EAcMusicRegion::Aluvian, EAcMusicInterior::Casino)));
	FAcMusicParameters Outdoors = AcMusicTavern(EAcMusicRegion::Aluvian);
	Outdoors.Biome = EAcMusicBiome::Grassland;
	TestFalse(TEXT("nor the Aluvian town outside"), IsAcMusicAluvianTavern(Outdoors));

	// The renderer follows: the Aluvian tavern sounds unlike the friendly score.
	constexpr int32 Seconds = 8;
	TestTrue(TEXT("The Aluvian tavern has a score of its own"),
		RenderAcMusicTavern(AcMusicTavern(EAcMusicRegion::Aluvian), Seconds)
			!= RenderAcMusicTavern(AcMusicTavern(EAcMusicRegion::Aluvian, EAcMusicInterior::Housing), Seconds));

	// 6/8 at dotted-quarter = 120, and walking in from outdoors starts the tune from the top.
	FAcMusicRenderer Renderer(8000);
	float Buffer[1600]{};
	Renderer.SetParameters(Outdoors);
	for (int32 Chunk = 0; Chunk < 100; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestTrue(TEXT("Outdoors the score is some bars in"), Renderer.GetDiagnostics().ScoreBar > 3);
	// The tavern takes over on the town's next bar line (a 4/4 bar lasts 2.5 s there).
	Renderer.SetParameters(AcMusicTavern(EAcMusicRegion::Aluvian));
	bool bInside = false;
	for (int32 Chunk = 0; Chunk < 40 && !bInside; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
		bInside = Renderer.GetDiagnostics().BeatsPerMinute == 120;
	}
	TestTrue(TEXT("The tavern takes over"), bInside);
	TestEqual(TEXT("and its tune starts from the top"), Renderer.GetDiagnostics().ScoreBar, uint64(0));
	TestEqual(TEXT("in 6/8"), Renderer.GetDiagnostics().MeterNumerator, 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAluvianTavernDynamicsTest,
	"Mattekar.Audio.Music.AluvianTavernStartsTheOneLouderAndSlidesDown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAluvianTavernDynamicsTest::RunTest(const FString&)
{
	for (int32 Bar = 0; Bar < AcLandscapeStatementBars; ++Bar)
	{
		for (int32 Eighth = 1; Eighth < 6; ++Eighth)
		{
			TestTrue(FString::Printf(TEXT("Bar %d slides down from the 1 (eighth %d)"), Bar, Eighth),
				GetAcTavernLevelDb(Bar, Eighth) <= GetAcTavernLevelDb(Bar, Eighth - 1));
		}
	}
	for (int32 Bar = 0; Bar < AcLandscapeStatementBars; Bar += 2)
	{
		if (Bar + 1 < 12)
		{
			TestTrue(FString::Printf(TEXT("The phrase at bar %d opens stronger than it ends"), Bar),
				GetAcTavernLevelDb(Bar, 0) > GetAcTavernLevelDb(Bar + 1, 0));
		}
	}
	TestTrue(TEXT("The B part lifts above the A part"), GetAcTavernLevelDb(8, 0) > GetAcTavernLevelDb(0, 0));
	TestTrue(TEXT("and builds through its last bars"),
		GetAcTavernLevelDb(15, 0) > GetAcTavernLevelDb(13, 0) && GetAcTavernLevelDb(14, 0) > GetAcTavernLevelDb(12, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAluvianTavernNoDangerTest,
	"Mattekar.Audio.Music.AluvianTavernAnswersNoDanger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAluvianTavernNoDangerTest::RunTest(const FString&)
{
	// The band plays on: under full danger, even with a creature present, the tavern renders
	// exactly as it does at peace, in an Aluvian tavern and in one of no town culture (where a
	// landscape's drive would otherwise be allowed).
	constexpr int32 Seconds = 30;
	for (const EAcMusicRegion Region : {EAcMusicRegion::Aluvian, EAcMusicRegion::Biome})
	{
		const FAcMusicParameters Calm = AcMusicTavern(Region);
		FAcMusicParameters Threat = Calm;
		Threat.Danger = 1.0f;
		Threat.Creature = EAcMusicCreature::Lugian;
		Threat.bHostilePresent = true;
		const FString Context = Region == EAcMusicRegion::Aluvian ? TEXT("Aluvian tavern") : TEXT("Uncultured tavern");
		TestTrue(Context + TEXT(": danger changes nothing audible"), RenderAcMusicTavern(Calm, Seconds) == RenderAcMusicTavern(Threat, Seconds));
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(Threat);
		float Buffer[1600]{};
		bool bDark = false;
		int32 DangerVoices = 0;
		bool bDrive = false;
		for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 800)
		{
			Renderer.Render(Buffer, 800);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			bDark |= State.bDarkMode;
			DangerVoices += State.DangerVoices;
			bDrive |= State.DangerDrive != EAcMusicDangerDrive::None;
		}
		TestFalse(Context + TEXT(": never dark"), bDark);
		TestEqual(Context + TEXT(": no danger voices"), DangerVoices, 0);
		TestFalse(Context + TEXT(": no drive"), bDrive);
	}

	// Walking in from a landscape whose drive is pushing the tempo, the tavern still starts at
	// its own dotted-quarter = 120: an uncultured tavern shares the landscapes' region, so the
	// town's reset alone would let the push linger.
	FAcMusicParameters Fight{};
	Fight.bActive = true;
	Fight.Biome = EAcMusicBiome::Grassland;
	Fight.Danger = 1.0f;
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Fight);
	float Buffer[1600]{};
	// Walk in while the push is up (it rises toward each climax of the drive's arc).
	bool bPushed = false;
	for (int32 Chunk = 0; Chunk < 900 && !bPushed; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
		bPushed = Renderer.GetDiagnostics().BeatsPerMinute > 85;
	}
	TestTrue(TEXT("The landscape's drive pushes the tempo"), bPushed);
	Renderer.SetParameters(AcMusicTavern(EAcMusicRegion::Biome));
	bool bInside = false;
	for (int32 Chunk = 0; Chunk < 40 && !bInside; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
		bInside = Renderer.GetDiagnostics().MeterNumerator == 6 && Renderer.GetDiagnostics().BeatsPerMinute >= 108;
	}
	TestTrue(TEXT("The uncultured tavern takes over"), bInside);
	TestEqual(TEXT("at its own tempo, the push dropped"), Renderer.GetDiagnostics().BeatsPerMinute, 120);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAluvianTavernCoverageTest,
	"Mattekar.Audio.Music.Samples.AluvianTavernHasCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAluvianTavernCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// A whole piece (every statement's role) at dotted-quarter = 120: one bar a second.
	FAcMusicParameters Parameters = AcMusicTavern(EAcMusicRegion::Aluvian);
	Parameters.bSamplesOnly = true;
	FAcMusicRenderer Renderer(8000, Bank);
	Renderer.SetParameters(Parameters);
	float Buffer[4000]{};
	bool bOnlySamples = true;
	for (int32 Frame = 0; Frame < 8000 * AcFriendlyPieceBars; Frame += 2000)
	{
		Renderer.Render(Buffer, 2000);
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		bOnlySamples &= State.ActiveVoices == State.SampleVoices;
	}
	TestEqual(TEXT("Every note of the tavern has a recording"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
	TestTrue(TEXT("and plays only recordings"), bOnlySamples);
	return true;
}

#endif
