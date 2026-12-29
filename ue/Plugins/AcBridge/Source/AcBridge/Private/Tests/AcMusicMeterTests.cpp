#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

static void RenderMeterUntil(FAcMusicRenderer& Renderer, uint64 Target)
{
	float Buffer[512]{};
	while (Renderer.GetDiagnostics().RenderedFrames < Target)
	{
		const int32 Frames = static_cast<int32>(FMath::Min(uint64(256), Target - Renderer.GetDiagnostics().RenderedFrames));
		Renderer.Render(Buffer, Frames);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicCutNoteTest,
	"Mattekar.Audio.Music.CutNoteNeverGetsLouder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicCutNoteTest::RunTest(const FString&)
{
	const auto Level = [](int32 Remaining, int32 ReleaseFrames)
	{
		return FMath::Min(1.0f, static_cast<float>(Remaining) / ReleaseFrames);
	};
	// 1.2 s of release at 48 kHz, cut to 40 ms at different points of the note.
	for (const bool bFadeThroughout : {false, true})
	{
		for (const int32 Left : {96000, 57600, 28800, 5760, 1921, 1920, 300, 1})
		{
			int32 Remaining = Left;
			int32 ReleaseFrames = 57600;
			const float Before = Level(Remaining, ReleaseFrames);
			EndAcMusicNoteWithin(Remaining, ReleaseFrames, 1920, bFadeThroughout);
			TestEqual(TEXT("The note ends in time"), Remaining, FMath::Min(Left, 1920));
			TestTrue(FString::Printf(TEXT("With %d frames left it goes on from its level"), Left),
				FMath::IsNearlyEqual(Level(Remaining, ReleaseFrames), Before, 0.001f));
		}
	}
	int32 Remaining = 96000;
	int32 ReleaseFrames = 480;
	EndAcMusicNoteWithin(Remaining, ReleaseFrames, 1920);
	TestEqual(TEXT("A sounding note keeps its own short release"), ReleaseFrames, 480);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicMeterTransitionTest,
	"Mattekar.Audio.Music.MeterChangesOnBarAndKeepsTransport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicMeterTransitionTest::RunTest(const FString&)
{
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Region = EAcMusicRegion::Sho;
	Parameters.TownActivity = 1.0f;
	// The towns' approved themes, whose meters differ (6/8 and 4/4): a town re-entered mid-piece
	// would otherwise start its next track, in a meter of its own (Music card 109).
	Parameters.ForcedTheme = 0;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 1000);
	Parameters.Region = EAcMusicRegion::Aluvian;
	Parameters.Danger = 0.8f;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 6100);
	TestTrue(TEXT("A new region is pending"), Renderer.GetDiagnostics().bTransitionPending);
	TestTrue(TEXT("Danger percussion responds before the region handover"), Renderer.GetDiagnostics().DangerVoices > 0);
	RenderMeterUntil(Renderer, 12000);
	TestEqual(TEXT("Outgoing meter lasts until its downbeat"), Renderer.GetDiagnostics().MeterNumerator, 6);
	RenderMeterUntil(Renderer, 12001);
	TestEqual(TEXT("Holtburg starts in 4/4"), Renderer.GetDiagnostics().MeterNumerator, 4);
	TestEqual(TEXT("Holtburg quarter tempo is 96"), Renderer.GetDiagnostics().BeatsPerMinute, 96);
	TestEqual(TEXT("The incoming phrase begins at its first bar"), Renderer.GetDiagnostics().ScoreBar, uint64(0));
	TestEqual(TEXT("The continuous transport has completed the outgoing bar"), Renderer.GetDiagnostics().Bar, uint64(1));
	TestTrue(TEXT("Danger mode joins the new downbeat"), Renderer.GetDiagnostics().bDarkMode);
	Parameters.Region = EAcMusicRegion::Sho;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 20000);
	Parameters.Region = EAcMusicRegion::Aluvian;
	Renderer.SetParameters(Parameters);
	TestFalse(TEXT("Returning before the handover cancels the queued region"), Renderer.GetDiagnostics().bTransitionPending);
	RenderMeterUntil(Renderer, 32001);
	TestEqual(TEXT("The canceled transition keeps 4/4"), Renderer.GetDiagnostics().Region, EAcMusicRegion::Aluvian);
	TestEqual(TEXT("The first 4/4 bar lasts 2.5 seconds"), Renderer.GetDiagnostics().Bar, uint64(2));
	Parameters.Region = EAcMusicRegion::Sho;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 52000);
	TestEqual(TEXT("Returning to 6/8 waits for the complete 4/4 bar"), Renderer.GetDiagnostics().MeterDenominator, 4);
	RenderMeterUntil(Renderer, 52001);
	TestEqual(TEXT("Sho resumes 6/8 on a fresh phrase"), Renderer.GetDiagnostics().MeterDenominator, 8);
	TestEqual(TEXT("Meter changes never reset rendered frames"), Renderer.GetDiagnostics().RenderedFrames, uint64(52001));
	TestEqual(TEXT("Both meters share one continuous bar count"), Renderer.GetDiagnostics().Bar, uint64(3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicMeterChunksTest,
	"Mattekar.Audio.Music.FractionalTempoAndTransitionIgnoreCallbackSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicMeterChunksTest::RunTest(const FString&)
{
	// At 44.1 kHz each 96-BPM eighth lasts 13781.25 frames. Quantization must
	// not drift or depend on callback boundaries, including a mid-bar switch.
	constexpr int32 Rate = 44100;
	FAcMusicRenderer Whole(Rate);
	FAcMusicRenderer Chunked(Rate);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Region = EAcMusicRegion::Aluvian;
	Parameters.Instrument = EAcMusicInstrument::Lute;
	Parameters.Melody = 9;
	Parameters.TownActivity = 1.0f;
	bool bIdentical = true;
	bool bFinite = true;
	for (int32 Segment = 0; Segment < 3; ++Segment)
	{
		Parameters.Region = Segment == 1 ? EAcMusicRegion::Sho : EAcMusicRegion::Aluvian;
		Whole.SetParameters(Parameters);
		Chunked.SetParameters(Parameters);
		const int32 Frames = Segment == 0 ? 5 * Rate : Rate + 117;
		TArray<float> Expected;
		TArray<float> Actual;
		Expected.SetNumZeroed(Frames * 2);
		Actual.SetNumZeroed(Frames * 2);
		Whole.Render(Expected.GetData(), Frames);
		for (int32 Offset = 0; Offset < Frames;)
		{
			const int32 Count = FMath::Min(113, Frames - Offset);
			Chunked.Render(Actual.GetData() + Offset * 2, Count);
			Offset += Count;
		}
		for (int32 Index = 0; Index < Actual.Num(); ++Index)
		{
			bIdentical &= Actual[Index] == Expected[Index];
			bFinite &= FMath::IsFinite(Actual[Index]) && FMath::Abs(Actual[Index]) < 1.0f;
		}
		if (Segment == 0)
		{
			TestEqual(TEXT("Two 4/4 bars take exactly five seconds without drift"), Whole.GetDiagnostics().Bar, uint64(2));
		}
	}
	TestTrue(TEXT("Fractional tempo and both meter changes are callback-independent"), bIdentical);
	TestTrue(TEXT("Layered output stays finite and bounded through transitions"), bFinite);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicAluvianRestTest,
	"Mattekar.Audio.Music.AluvianTownKeepsItsWalkingPulseAndBreath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicAluvianRestTest::RunTest(const FString&)
{
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Region = EAcMusicRegion::Aluvian;
	FAcMusicRenderer Outskirts(8000);
	Outskirts.SetParameters(Parameters);
	Parameters.TownActivity = 1.0f;
	FAcMusicRenderer Town(8000);
	Town.SetParameters(Parameters);
	RenderMeterUntil(Outskirts, 33 * 8000);
	RenderMeterUntil(Town, 33 * 8000);
	float Buffer[8000]{};
	Outskirts.Render(Buffer, 4000);
	TestEqual(TEXT("The outskirts have a quiet passage"), Outskirts.GetDiagnostics().DryPeak, 0.0f);
	Town.Render(Buffer, 4000);
	TestTrue(TEXT("The safe town continues its walking pulse"), Town.GetDiagnostics().Peak > 0.001f);
	TestEqual(TEXT("Activity does not enable danger percussion"), Town.GetDiagnostics().DangerVoices, 0);
	RenderMeterUntil(Town, 38 * 8000);
	Town.Render(Buffer, 4000);
	TestEqual(TEXT("Town accompaniment takes a short breath"), Town.GetDiagnostics().DryPeak, 0.0f);
	RenderMeterUntil(Town, 40 * 8000);
	Town.Render(Buffer, 4000);
	TestTrue(TEXT("The sixteen-bar theme returns after forty seconds"), Town.GetDiagnostics().Peak > 0.001f);
	TestEqual(TEXT("The new cycle begins with a statement"), Town.GetDiagnostics().Phrase, EAcMusicPhrase::Passage);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicGharundimTownTest,
	"Mattekar.Audio.Music.GharundimTownWalksAt88AndBreathes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicGharundimTownTest::RunTest(const FString&)
{
	// Sixteen 4/4 bars at quarter = 88 last 43.64 seconds; the rest begins at 32.73.
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Region = EAcMusicRegion::Gharundim;
	FAcMusicRenderer Outskirts(8000);
	Outskirts.SetParameters(Parameters);
	Parameters.TownActivity = 1.0f;
	FAcMusicRenderer Town(8000);
	Town.SetParameters(Parameters);
	RenderMeterUntil(Town, 8000);
	TestEqual(TEXT("Gharu'ndim towns are in 4/4"), Town.GetDiagnostics().MeterNumerator, 4);
	TestEqual(TEXT("Gharu'ndim towns walk at quarter = 88"), Town.GetDiagnostics().BeatsPerMinute, 88);
	RenderMeterUntil(Outskirts, 34 * 8000);
	RenderMeterUntil(Town, 34 * 8000);
	float Buffer[8000]{};
	Outskirts.Render(Buffer, 4000);
	TestEqual(TEXT("Outside town the rest is quiet"), Outskirts.GetDiagnostics().DryPeak, 0.0f);
	Town.Render(Buffer, 4000);
	TestTrue(TEXT("A busy town keeps its groove into the rest"), Town.GetDiagnostics().Peak > 0.001f);
	TestEqual(TEXT("Activity does not enable danger percussion"), Town.GetDiagnostics().DangerVoices, 0);
	RenderMeterUntil(Town, 41 * 8000 + 4000);
	// Each render writes interleaved stereo, so 4000 frames fill the buffer.
	float BreathPeak = 0.0f;
	for (int32 Half = 0; Half < 2; ++Half)
	{
		Town.Render(Buffer, 4000);
		BreathPeak = FMath::Max(BreathPeak, Town.GetDiagnostics().Peak);
	}
	TestEqual(TEXT("The town takes a one-bar breath"), BreathPeak, 0.0f);
	RenderMeterUntil(Town, 44 * 8000);
	Town.Render(Buffer, 4000);
	TestTrue(TEXT("The theme returns on the next cycle"), Town.GetDiagnostics().Peak > 0.001f);
	TestEqual(TEXT("The new cycle begins with a statement"), Town.GetDiagnostics().Phrase, EAcMusicPhrase::Passage);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicFriendlyMeterTest,
	"Mattekar.Audio.Music.FriendlyBustlesAt108ThroughALongerPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicFriendlyMeterTest::RunTest(const FString&)
{
	// At dotted-quarter = 108 a 6/8 bar lasts 10/9 s: 8000 * 10 / 9 frames at 8 kHz, which is
	// not whole, so bars are found by the score's own bar count.
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Interior = EAcMusicInterior::Friendly;
	Renderer.SetParameters(Parameters);
	float Buffer[400]{};
	Renderer.Render(Buffer, 1);
	TestEqual(TEXT("The friendly score is in 6/8"), Renderer.GetDiagnostics().MeterNumerator, 6);
	TestEqual(TEXT("It bustles at dotted-quarter = 108"), Renderer.GetDiagnostics().BeatsPerMinute, 108);
	uint64 Frames = 1;
	uint64 FirstRestFrame = 0;
	uint64 NextPieceFrame = 0;
	while (Frames < 8000ull * 240 && NextPieceFrame == 0)
	{
		Renderer.Render(Buffer, 200);
		Frames += 200;
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		if (FirstRestFrame == 0 && State.Phrase == EAcMusicPhrase::Rest)
		{
			FirstRestFrame = Frames;
		}
		else if (FirstRestFrame != 0 && State.Phrase != EAcMusicPhrase::Rest)
		{
			NextPieceFrame = Frames;
		}
	}
	const double MusicSeconds = FirstRestFrame / 8000.0;
	const double RestSeconds = (NextPieceFrame - FirstRestFrame) / 8000.0;
	TestTrue(FString::Printf(TEXT("The piece still plays about three minutes (%.1f s)"), MusicSeconds),
		MusicSeconds >= 165.0 && MusicSeconds <= 195.0);
	TestTrue(FString::Printf(TEXT("then rests eight to ten seconds (%.1f s)"), RestSeconds), RestSeconds >= 8.0 && RestSeconds <= 10.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicMarshMeterTest,
	"Mattekar.Audio.Music.MarshRocksInNineEightAndStartsItsOwnCycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicMarshMeterTest::RunTest(const FString&)
{
	// A 6/8 bar at dotted-quarter = 80 lasts 1.5 s; a 9/8 marsh bar at 50 lasts 3.6 s.
	constexpr uint64 Rate = 8000;
	constexpr uint64 MarshBar = 28800;
	FAcMusicRenderer Renderer(static_cast<int32>(Rate));
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 1000);
	Parameters.Biome = EAcMusicBiome::Marsh;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 12000);
	TestEqual(TEXT("The outgoing 6/8 bar completes first"), Renderer.GetDiagnostics().MeterNumerator, 6);
	RenderMeterUntil(Renderer, 12001);
	TestEqual(TEXT("Marsh is in 9/8"), Renderer.GetDiagnostics().MeterNumerator, 9);
	TestEqual(TEXT("Marsh rocks at dotted-quarter = 50"), Renderer.GetDiagnostics().BeatsPerMinute, 50);
	TestEqual(TEXT("A new meter starts its own first bar"), Renderer.GetDiagnostics().ScoreBar, uint64(0));
	RenderMeterUntil(Renderer, 12001 + AcMarshMusicBars * MarshBar);
	TestEqual(TEXT("The piece's last three bars rest"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);
	RenderMeterUntil(Renderer, 12001 + AcMarshPieceBars * MarshBar);
	TestEqual(TEXT("The next piece returns to a statement"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Passage);
	TestEqual(TEXT("Both meters share one continuous bar count"), Renderer.GetDiagnostics().Bar, uint64(AcMarshPieceBars + 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicCoastMeterTest,
	"Mattekar.Audio.Music.CoastSharesTheSixEightPiece",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicCoastMeterTest::RunTest(const FString&)
{
	// The coast plays the shared landscape piece: 6/8 at dotted-quarter = 80, a 6/8 bar of
	// 12000 frames at 8 kHz, seven sixteen-bar statements and then the rest.
	constexpr uint64 Bar = 12000;
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Coast;
	Renderer.SetParameters(Parameters);
	RenderMeterUntil(Renderer, 1);
	TestEqual(TEXT("The coast is in 6/8"), Renderer.GetDiagnostics().MeterNumerator, 6);
	TestEqual(TEXT("The coast moves at dotted-quarter = 80"), Renderer.GetDiagnostics().BeatsPerMinute, 80);
	RenderMeterUntil(Renderer, 1 + (AcLandscapeMusicBars - 1) * Bar);
	TestEqual(TEXT("The closing statement is the last before the rest"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Release);
	RenderMeterUntil(Renderer, 1 + AcLandscapeMusicBars * Bar);
	TestEqual(TEXT("Then the piece rests"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLandscapePieceTest,
	"Mattekar.Audio.Music.LandscapesPlayAThreeMinutePieceThenRest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLandscapePieceTest::RunTest(const FString&)
{
	// Seven statements follow one another without a silent bar, then about ten seconds of
	// rest before the next piece: sixteen-bar statements (168 s) and seven rest bars (10.5 s)
	// in 6/8, where a bar is 12000 frames at 8 kHz; seven-bar statements (176.4 s) and three
	// rest bars (10.8 s) in Marsh's 9/8, where a bar is 28800 frames. The chunk divides both
	// bar lengths, so every bar's phrase is read at its first frame.
	constexpr int32 Chunk = 800;
	// The Obsidian Plains and the Halaetan Isles are named regions over whatever biome lies under
	// them: their own pieces play, here over a desert and a snowfield.
	struct FAcLandscapeCase
	{
		const TCHAR* Name;
		EAcMusicBiome Biome;
		EAcMusicNamedRegion NamedRegion;
	};
	static constexpr FAcLandscapeCase Landscapes[] = {
		FAcLandscapeCase{TEXT("Grassland"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Forest"), EAcMusicBiome::Forest, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Highlands"), EAcMusicBiome::Highlands, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Desert"), EAcMusicBiome::Desert, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Snow"), EAcMusicBiome::Snow, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Marsh"), EAcMusicBiome::Marsh, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Coast"), EAcMusicBiome::Coast, EAcMusicNamedRegion::None},
		FAcLandscapeCase{TEXT("Obsidian Plains"), EAcMusicBiome::Desert, EAcMusicNamedRegion::ObsidianPlains},
		FAcLandscapeCase{TEXT("Halaetan Isles"), EAcMusicBiome::Snow, EAcMusicNamedRegion::HalaetanIsles},
		FAcLandscapeCase{TEXT("Aerlinthe"), EAcMusicBiome::Highlands, EAcMusicNamedRegion::Aerlinthe},
		FAcLandscapeCase{TEXT("Singularity Caul"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::SingularityCaul},
		FAcLandscapeCase{TEXT("Vesayen Isles"), EAcMusicBiome::Coast, EAcMusicNamedRegion::VesayenIsles},
		FAcLandscapeCase{TEXT("Marae Lassel"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::MaraeLassel},
		FAcLandscapeCase{TEXT("Asheron\'s Isle"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::AsheronsIsle},
		FAcLandscapeCase{TEXT("the Dark Isle"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::DarkIsle},
		FAcLandscapeCase{TEXT("Aphus Lassel"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::AphusLassel},
		FAcLandscapeCase{TEXT("Vissidal"), EAcMusicBiome::Grassland, EAcMusicNamedRegion::Vissidal}};
	struct FPiece
	{
		TArray<float> BarPeaks;
		TArray<EAcMusicPhrase> BarPhrases;
	};
	FPiece Pieces[UE_ARRAY_COUNT(Landscapes)];
	const auto IsMarsh = [](const FAcLandscapeCase& Landscape)
	{
		return Landscape.Biome == EAcMusicBiome::Marsh && Landscape.NamedRegion == EAcMusicNamedRegion::None;
	};
	ParallelFor(UE_ARRAY_COUNT(Landscapes), [&](int32 Index)
	{
		const FAcLandscapeCase& Landscape = Landscapes[Index];
		const EAcMusicBiome Biome = Landscape.Biome;
		const bool bMarsh = IsMarsh(Landscape);
		const int32 BarFrames = bMarsh ? 28800 : 12000;
		const int32 PieceBars = bMarsh ? AcMarshPieceBars : AcLandscapePieceBars;
		FAcMusicRenderer Renderer(8000);
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.Biome = Biome;
		Parameters.NamedRegion = Landscape.NamedRegion;
		Renderer.SetParameters(Parameters);
		float Buffer[Chunk * 2]{};
		TArray<float>& BarPeaks = Pieces[Index].BarPeaks;
		BarPeaks.SetNumZeroed(PieceBars + 1);
		TArray<EAcMusicPhrase>& BarPhrases = Pieces[Index].BarPhrases;
		BarPhrases.SetNum(PieceBars + 1);
		for (int32 Frame = 0; Frame < (PieceBars + 1) * BarFrames; Frame += Chunk)
		{
			Renderer.Render(Buffer, Chunk);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			BarPeaks[Frame / BarFrames] = FMath::Max(BarPeaks[Frame / BarFrames], State.DryPeak);
			// At a bar's last frame the diagnostics already name the next bar's phrase.
			if (Frame % BarFrames == 0)
			{
				BarPhrases[Frame / BarFrames] = State.Phrase;
			}
		}
	}, EParallelForFlags::Unbalanced);
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Landscapes); ++Index)
	{
		const FString Name = Landscapes[Index].Name;
		const bool bMarsh = IsMarsh(Landscapes[Index]);
		const float BarSeconds = bMarsh ? 3.6f : 1.5f;
		const int32 PieceBars = bMarsh ? AcMarshPieceBars : AcLandscapePieceBars;
		const TArray<float>& BarPeaks = Pieces[Index].BarPeaks;
		const TArray<EAcMusicPhrase>& BarPhrases = Pieces[Index].BarPhrases;
		int32 FirstRestBar = 0;
		while (FirstRestBar < PieceBars && BarPhrases[FirstRestBar] != EAcMusicPhrase::Rest)
		{
			++FirstRestBar;
		}
		int32 NextPieceBar = FirstRestBar;
		while (NextPieceBar <= PieceBars && BarPhrases[NextPieceBar] == EAcMusicPhrase::Rest)
		{
			++NextPieceBar;
		}
		TestTrue(Name + TEXT(": The piece plays about three minutes before it rests"), FirstRestBar * BarSeconds >= 160.0f && FirstRestBar * BarSeconds <= 200.0f);
		TestTrue(Name + TEXT(": The rest lasts about ten seconds"), (NextPieceBar - FirstRestBar) * BarSeconds >= 9.0f && (NextPieceBar - FirstRestBar) * BarSeconds <= 12.0f);
		int32 SilentMusicBars = 0;
		for (int32 Bar = 0; Bar < FirstRestBar; ++Bar)
		{
			SilentMusicBars += BarPeaks[Bar] > 0.0f ? 0 : 1;
		}
		TestEqual(Name + TEXT(": Every bar of the piece sounds"), SilentMusicBars, 0);
		// The first rest bar still carries the closing chord's release.
		for (int32 Bar = FirstRestBar + 1; Bar < NextPieceBar; ++Bar)
		{
			TestEqual(FString::Printf(TEXT("%s: Rest bar %d is quiet"), *Name, Bar), BarPeaks[Bar], 0.0f);
		}
		if (TestTrue(Name + TEXT(": The next piece follows within the render"), NextPieceBar <= PieceBars))
		{
			TestEqual(Name + TEXT(": The next piece begins with a statement"), BarPhrases[NextPieceBar], EAcMusicPhrase::Passage);
			TestTrue(Name + TEXT(": The next piece sounds"), BarPeaks[NextPieceBar] > 0.0f);
		}
	}
	return true;
}
#endif
