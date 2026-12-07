#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicInteriorTable.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

static FAcMusicParameters AcMusicAcademyParameters(EAcMusicInterior Interior = EAcMusicInterior::Academy)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Interior;
	Score.Interior = Interior;
	return Score;
}

// Renders Seconds of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicAcademy(const FAcMusicParameters& Parameters, int32 Seconds)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAcademyTest,
	"Mattekar.Audio.Music.AcademyPlaysItsOwnHopefulScore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAcademyTest::RunTest(const FString&)
{
	// The shipped table knows the academies: a starting cell of each starting town's copies.
	FAcMusicInteriorTable Table;
	FString Error;
	if (TestTrue(TEXT("The shipped table loads"), Table.LoadShipped(Error)))
	{
		for (const uint32 Start : {0x860201ADu, 0x7F0301ADu, 0x8C0401ADu, 0x720201ADu})
		{
			EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
			TestTrue(FString::Printf(TEXT("The start %08X is listed"), Start), ResolveAcMusicInterior(Table, true, true, Start, Interior));
			TestEqual(TEXT("as the academy"), Interior, EAcMusicInterior::Academy);
		}
		// Its Olthoi nest plays the hive, in every copy; the wasp room by the start stays the academy.
		for (const uint32 Nest : {0x8C04012Fu, 0x86020162u, 0x720201A1u})
		{
			EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
			TestTrue(FString::Printf(TEXT("The nest cell %08X is listed"), Nest), ResolveAcMusicInterior(Table, true, true, Nest, Interior));
			TestEqual(TEXT("as the hive"), Interior, EAcMusicInterior::Hive);
		}
		EAcMusicInterior Wasps = EAcMusicInterior::Dungeon;
		ResolveAcMusicInterior(Table, true, true, 0x8C0401ACu, Wasps);
		TestEqual(TEXT("The wasp room is the academy"), Wasps, EAcMusicInterior::Academy);
	}
	else
	{
		AddError(Error);
	}

	// Its own score in 4/4 at 96, not the friendly one nor the dungeon's.
	constexpr int32 Seconds = 8;
	const TArray<float> Academy = RenderAcMusicAcademy(AcMusicAcademyParameters(), Seconds);
	TestTrue(TEXT("The academy is no friendly score"), Academy != RenderAcMusicAcademy(AcMusicAcademyParameters(EAcMusicInterior::Friendly), Seconds));
	TestTrue(TEXT("nor the delve it used to be"), Academy != RenderAcMusicAcademy(AcMusicAcademyParameters(EAcMusicInterior::Delve), Seconds));
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(AcMusicAcademyParameters());
	float Buffer[1600]{};
	for (int32 Chunk = 0; Chunk < 30; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestEqual(TEXT("in 4/4"), Renderer.GetDiagnostics().MeterNumerator, 4);
	TestEqual(TEXT("at 96"), Renderer.GetDiagnostics().BeatsPerMinute, 96);
	TestFalse(TEXT("and calm, it is not dark"), Renderer.GetDiagnostics().bDarkMode);

	// A real threat darkens it, as in the friendly interiors; the academy's resident (its
	// practice creatures) never plays a hint.
	FAcMusicParameters Threat = AcMusicAcademyParameters();
	Threat.Danger = 1.0f;
	FAcMusicRenderer Threatened(8000);
	Threatened.SetParameters(Threat);
	bool bDark = false;
	for (int32 Chunk = 0; Chunk < 60 && !bDark; ++Chunk)
	{
		Threatened.Render(Buffer, 800);
		bDark = Threatened.GetDiagnostics().bDarkMode;
	}
	TestTrue(TEXT("A threat darkens the academy"), bDark);
	FAcMusicParameters Resident = AcMusicAcademyParameters();
	Resident.ResidentCreature = EAcMusicCreature::Drudge;
	FAcMusicRenderer Quiet(8000);
	Quiet.SetParameters(Resident);
	int32 ResidentVoices = 0;
	for (int32 Chunk = 0; Chunk < 400; ++Chunk)
	{
		Quiet.Render(Buffer, 800);
		ResidentVoices += Quiet.GetDiagnostics().ResidentVoices;
	}
	TestEqual(TEXT("The academy plays no resident hint"), ResidentVoices, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAcademyCoverageTest,
	"Mattekar.Audio.Music.Samples.AcademyHasCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAcademyCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// A whole piece (every statement's role) at quarter = 96, calm and under threat (where the
	// mode turns Phrygian).
	for (const float Danger : {0.0f, 1.0f})
	{
		FAcMusicParameters Parameters = AcMusicAcademyParameters();
		Parameters.bSamplesOnly = true;
		Parameters.Danger = Danger;
		FAcMusicRenderer Renderer(8000, Bank);
		Renderer.SetParameters(Parameters);
		float Buffer[4000]{};
		const int32 Seconds = AcAcademyMusicBars * 5 / 2;
		for (int32 Frame = 0; Frame < 8000 * Seconds; Frame += 2000)
		{
			Renderer.Render(Buffer, 2000);
		}
		TestEqual(FString::Printf(TEXT("Danger %.0f: every note has a recording"), Danger), Renderer.GetDiagnostics().MissingSamples,
			uint64(0));
	}
	return true;
}

#endif
