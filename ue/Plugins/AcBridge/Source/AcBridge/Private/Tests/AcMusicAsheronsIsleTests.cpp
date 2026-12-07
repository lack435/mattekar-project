#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// Renders Frames of a renderer set to Parameters at 8 kHz.
static TArray<float> RenderAcMusicAsheronsIsle(const FAcMusicParameters& Parameters, int32 Frames)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAsheronsIsleTest,
	"Mattekar.Audio.Music.AsheronsIslePlaysItsOwnScoreInG",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAsheronsIsleTest::RunTest(const FString&)
{
	FAcMusicParameters Score{};
	Score.bActive = true;
	Score.Biome = EAcMusicBiome::Grassland;
	Score.NamedRegion = EAcMusicNamedRegion::AsheronsIsle;
	TestEqual(TEXT("Asheron's Isle plays its own score"), ResolveAcMusicScoreSource(Score), EAcMusicScoreSource::NamedRegion);
	TestEqual(TEXT("in G, as its clip"), GetAcMusicScoreRootOffset(Score), 5);

	constexpr int32 Frames = 8000 * 12;
	FAcMusicParameters Plain = Score;
	Plain.NamedRegion = EAcMusicNamedRegion::None;
	const TArray<float> RegionRender = RenderAcMusicAsheronsIsle(Score, Frames);
	TestTrue(TEXT("It sounds different from the grassland under it"), RegionRender != RenderAcMusicAsheronsIsle(Plain, Frames));
	// Were this region's dispatch missing, the named-region fallback would play the Obsidian
	// Plains' score in this key; the render must differ from that too.
	FAcMusicParameters Fallback = Score;
	Fallback.NamedRegion = EAcMusicNamedRegion::ObsidianPlains;
	Fallback.RootMidi = Score.RootMidi + GetAcMusicScoreRootOffset(Score);
	TestTrue(TEXT("and from the Obsidian Plains' score in its key (the dispatch fallback)"), RegionRender != RenderAcMusicAsheronsIsle(Fallback, Frames));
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
	TestEqual(TEXT("The whole mix sounds in G there"), Renderer.GetDiagnostics().RootMidi, 55);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAsheronReturnTest,
	"Mattekar.Audio.Music.AsheronsIsleHarpsichordFindsTheReturnInEitherOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAsheronReturnTest::RunTest(const FString&)
{
	// An even piece plays the interlude third and the return fourth; an odd one swaps them. In
	// both the harpsichord leads the return's first half and never the interlude.
	for (const uint32 PieceVariation : {0u, 1u})
	{
		const int32 ReturnStatement = PieceVariation == 0u ? 3 : 2;
		const int32 InterludeStatement = 5 - ReturnStatement;
		for (int32 Statement = 0; Statement < AcLandscapeStatements; ++Statement)
		{
			const FAcLandscapePosition First = GetAcLandscapePosition(static_cast<uint64>(Statement * AcLandscapeStatementBars));
			const FAcLandscapePosition Second = GetAcLandscapePosition(static_cast<uint64>(Statement * AcLandscapeStatementBars + 8));
			const FString Where = FString::Printf(TEXT("piece variation %u, statement %d"), PieceVariation, Statement);
			TestEqual(Where + TEXT(": the plan has the interlude where the piece puts it"),
				GetAcLandscapeStatement(First, PieceVariation).bInterlude, Statement == InterludeStatement);
			TestEqual(Where + TEXT(": IsAcLandscapeReturn names the return"), IsAcLandscapeReturn(First, PieceVariation),
				Statement == ReturnStatement);
			TestEqual(Where + TEXT(": the harpsichord leads the first half of the opening and the return"),
				IsAcAsheronHarpsichordHalf(First, PieceVariation), Statement == 0 || Statement == ReturnStatement);
			TestEqual(Where + TEXT(": and the second half only in the closing"),
				IsAcAsheronHarpsichordHalf(Second, PieceVariation), Statement == AcLandscapeStatements - 1);
		}
	}
	return true;
}

#endif
