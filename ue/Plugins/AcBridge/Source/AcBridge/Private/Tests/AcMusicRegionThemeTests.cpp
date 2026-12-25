#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "AcMusicScoreRouting.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Every named region's score rotates its themes.
static constexpr EAcMusicNamedRegion AcRotatingRegions[] =
{
	EAcMusicNamedRegion::ObsidianPlains, EAcMusicNamedRegion::Aerlinthe, EAcMusicNamedRegion::MaraeLassel,
	EAcMusicNamedRegion::AsheronsIsle, EAcMusicNamedRegion::DarkIsle, EAcMusicNamedRegion::AphusLassel,
	EAcMusicNamedRegion::HalaetanIsles, EAcMusicNamedRegion::SingularityCaul, EAcMusicNamedRegion::VesayenIsles,
	EAcMusicNamedRegion::Vissidal, EAcMusicNamedRegion::NorthernDirelands
};
static_assert(UE_ARRAY_COUNT(AcRotatingRegions) == AcMusicNamedRegionCount - 1);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicRegionThemeRotationTest,
	"Mattekar.Audio.Music.RegionThemesRotateWithoutRepeats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicRegionThemeRotationTest::RunTest(const FString&)
{
	for (const uint32 Seed : {1u, 7u, 123456789u})
	{
		int32 Repeats = 0;
		int32 IncompleteRounds = 0;
		int32 Last = -1;
		constexpr uint64 Pieces = 3000;
		for (uint64 Piece = 0; Piece < Pieces; Piece += AcRegionThemes)
		{
			bool bSeen[AcRegionThemes]{};
			for (uint64 Turn = Piece; Turn < Piece + AcRegionThemes; ++Turn)
			{
				const int32 Theme = GetAcRegionTheme(Turn, Seed);
				if (!TestTrue(TEXT("A theme is one of the three"), Theme >= 0 && Theme < AcRegionThemes))
				{
					return false;
				}
				Repeats += Theme == Last ? 1 : 0;
				bSeen[Theme] = true;
				Last = Theme;
			}
			IncompleteRounds += bSeen[0] && bSeen[1] && bSeen[2] ? 0 : 1;
		}
		const FString Context = FString::Printf(TEXT("Seed %u"), Seed);
		TestEqual(Context + TEXT(" never plays a theme twice in a row"), Repeats, 0);
		// Every round complete also means the themes play equally often.
		TestEqual(Context + TEXT(" plays every theme in each round of three pieces"), IncompleteRounds, 0);
	}
	bool bDiffers = false;
	for (uint64 Piece = 0; Piece < 30; ++Piece)
	{
		bDiffers |= GetAcRegionTheme(Piece, 3) != GetAcRegionTheme(Piece, 4);
	}
	TestTrue(TEXT("Another seed orders the themes differently"), bDiffers);
	return true;
}

// Renders Seconds of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicRegionTheme(const FAcMusicParameters& Parameters, int32 Seconds)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicRegionThemePlaysTest,
	"Mattekar.Audio.Music.RegionThemesEachPlayTheirOwnTune",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicRegionThemePlaysTest::RunTest(const FString&)
{
	for (const EAcMusicNamedRegion Region : AcRotatingRegions)
	{
		FAcMusicParameters Score{};
		Score.bActive = true;
		Score.NamedRegion = Region;
		// The theme starts on the first bar: eight bars (twelve seconds) hold its statement.
		TArray<float> Renders[AcRegionThemes];
		for (int32 Theme = 0; Theme < AcRegionThemes; ++Theme)
		{
			Score.ForcedTheme = Theme;
			Renders[Theme] = RenderAcMusicRegionTheme(Score, 12);
		}
		const FString Context = FString::Printf(TEXT("Region %d"), static_cast<int32>(Region));
		TestTrue(Context + TEXT(" plays its first alternate"), Renders[1] != Renders[0]);
		TestTrue(Context + TEXT(" and its second, each its own"), Renders[2] != Renders[0] && Renders[2] != Renders[1]);
	}

	// The diagnostics name the rotation's theme in a named region and none elsewhere.
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Score);
	float Buffer[1600]{};
	Renderer.Render(Buffer, 800);
	TestEqual(TEXT("The first piece reports its turn in the rotation"), Renderer.GetDiagnostics().Theme,
		GetAcRegionTheme(0, Score.Seed));
	// A theme other than the rotation's.
	const int32 Forced = (GetAcRegionTheme(0, Score.Seed) + 1) % AcRegionThemes;
	Score.ForcedTheme = Forced;
	Renderer.SetParameters(Score);
	// Past the next bar line (a 6/8 bar lasts 1.5 s), where the score takes new parameters.
	for (int32 Chunk = 0; Chunk < 20; ++Chunk)
	{
		Renderer.Render(Buffer, 800);
	}
	TestEqual(TEXT("and an audition's chosen theme from the next bar"), Renderer.GetDiagnostics().Theme, Forced);
	// Coast's pieces don't rotate tracks (Grassland's, Highlands', Forest's, Desert's, Snow's and Marsh's do: AcMusicLandscapeTrackTests.cpp).
	FAcMusicRenderer Plain(8000);
	FAcMusicParameters Coast{};
	Coast.bActive = true;
	Coast.Biome = EAcMusicBiome::Coast;
	Plain.SetParameters(Coast);
	Plain.Render(Buffer, 800);
	TestEqual(TEXT("Outside the named regions and rotating biomes no theme is reported"), Plain.GetDiagnostics().Theme, -1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicRegionThemeCoverageTest,
	"Mattekar.Audio.Music.Samples.RegionAlternateThemesHaveCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicRegionThemeCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// Each alternate through a whole piece (every statement's role, the climax doublings
	// included), calm and then threatened, in its region's key: every note has a recording.
	// The approved themes are covered by the shipped coverage test.
	constexpr int32 PieceFrames = 8000 * 3 * AcLandscapePieceBars / 2;
	struct FPiece
	{
		EAcMusicNamedRegion Region = EAcMusicNamedRegion::None;
		int32 Theme = 0;
		float Danger = 0.0f;
		FAcMusicDiagnostics State{};
	};
	TArray<FPiece> Pieces;
	for (const EAcMusicNamedRegion Region : AcRotatingRegions)
	{
		for (int32 Theme = 1; Theme < AcRegionThemes; ++Theme)
		{
			Pieces.Add({Region, Theme, 0.0f});
			Pieces.Add({Region, Theme, 0.8f});
		}
	}
	ParallelFor(Pieces.Num(), [&Pieces, &Bank](int32 Index)
	{
		FPiece& Piece = Pieces[Index];
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.bSamplesOnly = true;
		Parameters.NamedRegion = Piece.Region;
		Parameters.ForcedTheme = Piece.Theme;
		Parameters.Danger = Piece.Danger;
		FAcMusicRenderer Renderer(8000, Bank);
		Renderer.SetParameters(Parameters);
		float Buffer[4000]{};
		for (int32 Frame = 0; Frame < PieceFrames; Frame += 2000)
		{
			Renderer.Render(Buffer, 2000);
		}
		Piece.State = Renderer.GetDiagnostics();
	}, EParallelForFlags::Unbalanced);
	for (const FPiece& Piece : Pieces)
	{
		const FString Context = FString::Printf(TEXT("Region %d theme %d danger %.1f"),
			static_cast<int32>(Piece.Region), Piece.Theme, Piece.Danger);
		TestEqual(Context + TEXT(" has every note recorded"), Piece.State.MissingSamples, uint64(0));
		TestEqual(Context + TEXT(" plays its chosen theme"), Piece.State.Theme, Piece.Theme);
	}
	return true;
}

#endif
