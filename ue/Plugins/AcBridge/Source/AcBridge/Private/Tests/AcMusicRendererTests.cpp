#include "AcMusicLandscapePiece.h"
#include "AcMusicRenderer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Containers/Array.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

static void RenderMusicUntil(FAcMusicRenderer& Renderer, uint64 TargetFrames)
{
	float Scratch[1024]{};
	uint64 Current = Renderer.GetDiagnostics().RenderedFrames;
	while (Current < TargetFrames)
	{
		const int32 Count = static_cast<int32>(FMath::Min(uint64(512), TargetFrames - Current));
		Renderer.Render(Scratch, Count);
		Current += Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicClockTest,
	"Mattekar.Audio.Music.SampleClockAndBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicClockTest::RunTest(const FString&)
{
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Renderer.SetParameters(Parameters);
	TArray<float> Buffer;
	Buffer.SetNumZeroed(12000);
	Renderer.Render(Buffer.GetData(), 6000);
	Parameters.Danger = 1.0f;
	Parameters.Biome = EAcMusicBiome::Interior;
	Renderer.SetParameters(Parameters);
	Renderer.Render(Buffer.GetData(), 6000);
	TestEqual(TEXT("A 6/8 bar at dotted-quarter 80 lasts 1.5 seconds"), Renderer.GetDiagnostics().Bar, uint64(1));
	TestFalse(TEXT("Harmony waits for the next bar onset"), Renderer.GetDiagnostics().bDarkMode);
	TestEqual(TEXT("Biome waits for the next bar onset"), Renderer.GetDiagnostics().Biome, EAcMusicBiome::Grassland);
	Renderer.Render(Buffer.GetData(), 1);
	TestTrue(TEXT("Danger switches mode on the next bar"), Renderer.GetDiagnostics().bDarkMode);
	TestTrue(TEXT("Danger in a dungeon threatens"), Renderer.GetDiagnostics().bThreatened);
	TestEqual(TEXT("Biome switches on the next bar"), Renderer.GetDiagnostics().Biome, EAcMusicBiome::Interior);
	TestEqual(TEXT("Parameter changes preserve the clock"), Renderer.GetDiagnostics().RenderedFrames, uint64(12001));
	Parameters.Danger = 0.0f;
	Renderer.SetParameters(Parameters);
	// Past the next bar onset (a 6/8 bar is 12000 frames here).
	Renderer.Render(Buffer.GetData(), 6000);
	Renderer.Render(Buffer.GetData(), 6000);
	TestTrue(TEXT("A quiet dungeon keeps its dark palette"), Renderer.GetDiagnostics().bDarkMode);
	TestFalse(TEXT("A quiet dungeon is not a threat, so creature cues hold back their danger voices"),
		Renderer.GetDiagnostics().bThreatened);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicChunkTest,
	"Mattekar.Audio.Music.ChunkIndependentAndBounded",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicChunkTest::RunTest(const FString&)
{
	// Cross every phrase boundary and the return from rest, not just one cell.
	constexpr int32 Frames = 288007;
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Danger = 1.0f;
	Parameters.Creature = EAcMusicCreature::Drudge;
	Parameters.Instrument = EAcMusicInstrument::Lute;
	Parameters.Melody = 9;
	FAcMusicRenderer Whole(8000);
	FAcMusicRenderer Chunked(8000);
	Whole.SetParameters(Parameters);
	Chunked.SetParameters(Parameters);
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
	bool bIdentical = true;
	bool bFiniteAndBounded = true;
	double Energy = 0.0;
	for (int32 Sample = 0; Sample < Actual.Num(); ++Sample)
	{
		bIdentical &= Actual[Sample] == Expected[Sample];
		bFiniteAndBounded &= FMath::IsFinite(Actual[Sample]) && FMath::Abs(Actual[Sample]) < 1.0f;
		Energy += Actual[Sample] * Actual[Sample];
	}
	TestTrue(TEXT("The same sample timeline is independent of callback size"), bIdentical);
	TestTrue(TEXT("All samples are finite and leave clipping headroom"), bFiniteAndBounded);
	TestTrue(TEXT("Score produces audible energy"), Energy > 1.0);
	TestTrue(TEXT("Voice pool remains bounded"), Whole.GetDiagnostics().ActiveVoices <= 32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLayersTest,
	"Mattekar.Audio.Music.SilenceAndLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLayersTest::RunTest(const FString&)
{
	constexpr int32 Frames = 24000;
	TArray<float> Baseline;
	TArray<float> Layer;
	Baseline.SetNumZeroed(Frames * 2);
	Layer.SetNumZeroed(Frames * 2);
	FAcMusicRenderer Inactive(8000);
	Inactive.Render(Layer.GetData(), Frames);
	TestEqual(TEXT("Inactive renderer is silent"), Inactive.GetDiagnostics().Peak, 0.0f);

	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	FAcMusicRenderer Background(8000);
	Background.SetParameters(Parameters);
	Background.Render(Baseline.GetData(), Frames);
	// Exercise each independent additional section against the identical base score.
	for (int32 LayerIndex = 0; LayerIndex < 5; ++LayerIndex)
	{
		FAcMusicParameters LayerParameters = Parameters;
		if (LayerIndex == 0)
		{
			LayerParameters.Creature = EAcMusicCreature::Insect;
		}
		else if (LayerIndex == 1)
		{
			LayerParameters.Danger = 0.5f;
		}
		else
		{
			LayerParameters.Instrument = static_cast<EAcMusicInstrument>(LayerIndex - 1);
		}
		FAcMusicRenderer Renderer(8000);
		Renderer.SetParameters(LayerParameters);
		Renderer.Render(Layer.GetData(), Frames);
		double DifferenceEnergy = 0.0;
		for (int32 Sample = 0; Sample < Layer.Num(); ++Sample)
		{
			const double Difference = Layer[Sample] - Baseline[Sample];
			DifferenceEnergy += Difference * Difference;
		}
		TestTrue(FString::Printf(TEXT("Layer %d adds audible signal"), LayerIndex), DifferenceEnergy > 0.01);
	}
	Parameters.bActive = false;
	Background.SetParameters(Parameters);
	Background.Render(Layer.GetData(), Frames);
	Background.Render(Layer.GetData(), Frames);
	TestEqual(TEXT("Disabled score releases all voices"), Background.GetDiagnostics().ActiveVoices, 0);
	TestEqual(TEXT("Disabled score settles to silence"), Background.GetDiagnostics().Peak, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicPhrasingTest,
	"Mattekar.Audio.Music.PassageReleaseRestAndReturn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicPhrasingTest::RunTest(const FString&)
{
	// The dungeon plays the shared three-minute piece: a sixteen-bar opening statement, the
	// development, the release and seven bars of rest. At 8 kHz a 6/8 bar is 12000 frames.
	constexpr uint64 BarFrames = 12000;
	FAcMusicRenderer Renderer(8000);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Danger = 0.187f;
	Parameters.Creature = EAcMusicCreature::Undead;
	Renderer.SetParameters(Parameters);
	RenderMusicUntil(Renderer, AcLandscapeStatementBars * BarFrames + 1);
	TestEqual(TEXT("The piece develops after its opening statement"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Development);
	TestEqual(TEXT("Development begins at local bar zero"), Renderer.GetDiagnostics().PhraseBar, 0);
	TestEqual(TEXT("Development runs four statements"), Renderer.GetDiagnostics().PhraseBarsRemaining, 4 * AcLandscapeStatementBars);
	RenderMusicUntil(Renderer, 5 * AcLandscapeStatementBars * BarFrames + 1);
	TestEqual(TEXT("Development leads into a release"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Release);
	RenderMusicUntil(Renderer, (AcLandscapeMusicBars + 1) * BarFrames);
	float Quiet[8000]{};
	Renderer.Render(Quiet, 4000);
	TestEqual(TEXT("The ambient rest lasts across multiple bars"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);
	TestEqual(TEXT("Ambient and passive creature tails actually settle"), Renderer.GetDiagnostics().ActiveVoices, 0);
	TestEqual(TEXT("Low tension does not fill the ambient rest"), Renderer.GetDiagnostics().DryPeak, 0.0f);
	// Only the hall still rings in the rest, and it is dying away.
	double Head = 0.0;
	double Tail = 0.0;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Quiet); ++Index)
	{
		(Index < UE_ARRAY_COUNT(Quiet) / 2 ? Head : Tail) += Quiet[Index] * Quiet[Index];
	}
	TestTrue(TEXT("A complete rest buffer only carries the decaying hall"), Tail <= Head);
	RenderMusicUntil(Renderer, AcLandscapePieceBars * BarFrames);
	Renderer.Render(Quiet, 4000);
	TestEqual(TEXT("A new statement follows the rest"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Passage);
	TestTrue(TEXT("The score recovers without restarting the transport"), Renderer.GetDiagnostics().Peak > 0.001f);
	TestEqual(TEXT("The sample clock includes the silent passage"), Renderer.GetDiagnostics().RenderedFrames,
		AcLandscapePieceBars * BarFrames + 4000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicRestLayersTest,
	"Mattekar.Audio.Music.RestAllowsInstrumentAndSubstantialDanger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicRestLayersTest::RunTest(const FString&)
{
	// The second bar of the dungeon's rest (the first carries the closing chord's release).
	constexpr uint64 RestBar = (AcLandscapeMusicBars + 1) * 12000;
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	FAcMusicRenderer Player(8000);
	Player.SetParameters(Parameters);
	RenderMusicUntil(Player, RestBar);
	Parameters.Instrument = EAcMusicInstrument::Lute;
	Player.SetParameters(Parameters);
	float Buffer[8000]{};
	Player.Render(Buffer, 4000);
	TestTrue(TEXT("Local instruments remain audible during ambient rest"), Player.GetDiagnostics().Peak > 0.001f);
	TestTrue(TEXT("The local instrument owns active voices"), Player.GetDiagnostics().InstrumentVoices > 0);
	TestEqual(TEXT("Playing does not restart the ambient section"), Player.GetDiagnostics().AmbientVoices, 0);
	TestEqual(TEXT("Playing does not exit the rest"), Player.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);

	FAcMusicRenderer Danger(8000);
	Parameters.Instrument = EAcMusicInstrument::Off;
	Parameters.Danger = 0.187f;
	Parameters.Creature = EAcMusicCreature::Drudge;
	Danger.SetParameters(Parameters);
	RenderMusicUntil(Danger, RestBar);
	Parameters.Danger = 0.8f;
	Danger.SetParameters(Parameters);
	RenderMusicUntil(Danger, RestBar + 12000);
	Danger.Render(Buffer, 2000);
	TestTrue(TEXT("Substantial danger interrupts quiet with an audible groove"), Danger.GetDiagnostics().Peak > 0.001f);
	TestTrue(TEXT("The danger section owns active voices"), Danger.GetDiagnostics().DangerVoices > 0);
	TestTrue(TEXT("A threatening creature can call during rest"), Danger.GetDiagnostics().CreatureVoices > 0);
	TestEqual(TEXT("Danger does not restart the ambient section"), Danger.GetDiagnostics().AmbientVoices, 0);
	Parameters.Danger = 0.187f;
	Danger.SetParameters(Parameters);
	RenderMusicUntil(Danger, RestBar + 3 * 12000);
	Danger.Render(Buffer, 4000);
	TestEqual(TEXT("Returning to low tension restores actual silence"), Danger.GetDiagnostics().Peak, 0.0f);
	TestEqual(TEXT("Environmental tails finish after danger passes"), Danger.GetDiagnostics().ActiveVoices, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicRestPresenceTest,
	"Mattekar.Audio.Music.WatchfulCreatureLayersThroughTheRest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicRestPresenceTest::RunTest(const FString&)
{
	// A Lugian close enough to watch keeps its strokes through the dungeon's rest
	// (the piece's last seven bars) without restarting the theme or starting the danger groove.
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Danger = 0.3f;
	Parameters.Creature = EAcMusicCreature::Lugian;
	FAcMusicRenderer Renderer(8000);
	Renderer.SetParameters(Parameters);
	RenderMusicUntil(Renderer, (AcLandscapeMusicBars + 1) * 12000);
	float Buffer[4000]{};
	int32 CreatureVoices = 0;
	int32 AmbientVoices = 0;
	int32 DangerVoices = 0;
	for (int32 Chunk = 0; Chunk < 12; ++Chunk)
	{
		Renderer.Render(Buffer, 2000);
		const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
		CreatureVoices = FMath::Max(CreatureVoices, State.CreatureVoices);
		AmbientVoices = FMath::Max(AmbientVoices, State.AmbientVoices);
		DangerVoices = FMath::Max(DangerVoices, State.DangerVoices);
	}
	TestEqual(TEXT("The score is resting"), Renderer.GetDiagnostics().Phrase, EAcMusicPhrase::Rest);
	TestTrue(TEXT("A watchful creature keeps its cue through the rest"), CreatureVoices > 0);
	TestEqual(TEXT("The theme stays in its rest"), AmbientVoices, 0);
	TestEqual(TEXT("Watchful presence does not start the danger groove"), DangerVoices, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicTimbreRateTest,
	"Mattekar.Audio.Music.PercussionPitchAndEnvelopeUseSeconds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicTimbreRateTest::RunTest(const FString&)
{
	double Energies[2]{};
	int32 Crossings[2]{};
	for (int32 RateIndex = 0; RateIndex < 2; ++RateIndex)
	{
		const int32 SampleRate = RateIndex == 0 ? 8000 : 16000;
		FAcMusicRenderer Renderer(SampleRate);
		// Play the dungeon's first piece well into its rest (its fifth bar, 174 s, once the hall
		// has died away) to isolate the local drum voice. A dungeon visit starts its own piece, so
		// the dungeon itself must play there.
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.Biome = EAcMusicBiome::Interior;
		Renderer.SetParameters(Parameters);
		RenderMusicUntil(Renderer, static_cast<uint64>(SampleRate) * (AcLandscapeMusicBars + 4) * 3 / 2);
		Parameters.Instrument = EAcMusicInstrument::Drum;
		Renderer.SetParameters(Parameters);
		TArray<float> Buffer;
		Buffer.SetNumZeroed(SampleRate);
		Renderer.Render(Buffer.GetData(), SampleRate / 2);
		// Skip the noisy initial strike; compare equal elapsed time in the body.
		for (int32 Frame = SampleRate / 20; Frame < SampleRate / 5; ++Frame)
		{
			const float Sample = Buffer[Frame * 2];
			Energies[RateIndex] += Sample * Sample / SampleRate;
			Crossings[RateIndex] += Sample > 0.0f && Buffer[(Frame - 1) * 2] <= 0.0f ? 1 : 0;
		}
		TestEqual(TEXT("The first drum envelope ends before the next note"), Renderer.GetDiagnostics().InstrumentVoices, 0);
	}
	TestTrue(TEXT("Both device rates produce an audible drum body"), Energies[0] > 0.000001 && Energies[1] > 0.000001);
	TestTrue(TEXT("Pitch bend follows seconds rather than sample count"), FMath::Abs(Crossings[0] - Crossings[1]) <= 1);
	TestTrue(TEXT("Envelope energy is stable across device sample rates"), FMath::Abs(Energies[0] / Energies[1] - 1.0) < 0.15);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGrasslandMusicAnswerTest,
	"Mattekar.Audio.Music.GrasslandKeepsItsMotifAndDarkensTheAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGrasslandMusicAnswerTest::RunTest(const FString&)
{
	constexpr int32 SampleRate = 16000;
	constexpr int32 Frames = SampleRate / 2;
	constexpr double TwoPi = 6.28318530717958647692;
	// Listen to the exposed last note of the first statement, after the drone
	// tails. Its second hangs above D: E in calm, Eb under threat. Measure the
	// rendered fundamentals, including the new reed/noise and any danger drums.
	const auto FundamentalEnergy = [](const TArray<float>& Buffer, double Frequency)
	{
		double Real = 0.0;
		double Imaginary = 0.0;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			const double Window = 0.5 - 0.5 * FMath::Cos(TwoPi * Frame / (Frames - 1));
			const double Sample = Buffer[Frame * 2 + 1] * Window;
			const double Phase = TwoPi * Frequency * Frame / SampleRate;
			Real += Sample * FMath::Cos(Phase);
			Imaginary += Sample * FMath::Sin(Phase);
		}
		return (Real * Real + Imaginary * Imaginary) / (Frames * Frames);
	};
	TArray<float> Buffer;
	Buffer.SetNumZeroed(Frames * 2);
	for (int32 Take = 0; Take < 3; ++Take)
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.Seed = Take == 1 ? 17u : 1u;
		Parameters.Danger = Take == 2 ? 1.0f : 0.0f;
		FAcMusicRenderer Renderer(SampleRate);
		Renderer.SetParameters(Parameters);
		RenderMusicUntil(Renderer, SampleRate * 51 / 10);
		Renderer.Render(Buffer.GetData(), Frames);
		const double Natural = FundamentalEnergy(Buffer, 164.813778);
		const double Flat = FundamentalEnergy(Buffer, 155.563492);
		const double Expected = Take == 2 ? Flat : Natural;
		const double Other = Take == 2 ? Natural : Flat;
		TestTrue(TEXT("the composed answer is audible"), Expected > 0.000001);
		TestTrue(TEXT("seeds preserve the motif; threat flattens its second"), Expected > Other * 4.0);
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDesertMusicTest,
	"Mattekar.Audio.Music.DesertResolvesAndDarkensItsThird",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDesertMusicTest::RunTest(const FString&)
{
	constexpr int32 SampleRate = 16000;
	constexpr int32 Frames = SampleRate / 4;
	TArray<float> Buffer;
	Buffer.SetNumZeroed(Frames * 2);
	for (const bool bThreat : {false, true})
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.Biome = EAcMusicBiome::Desert;
		Parameters.Danger = bThreat ? 0.8f : 0.0f;
		FAcMusicRenderer Renderer(SampleRate);
		Renderer.SetParameters(Parameters);
		// The ney's exposed third (F#4) must become F under threat, without inheriting
		// the generic major/minor pentatonic treatment.
		RenderMusicUntil(Renderer, SampleRate * 94 / 10);
		Renderer.Render(Buffer.GetData(), Frames);
		double Energies[2]{};
		for (int32 Pitch = 0; Pitch < 2; ++Pitch)
		{
			const double Frequency = Pitch == 0 ? 369.994423 : 349.228231;
			double Real = 0.0;
			double Imaginary = 0.0;
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				const double Window = 0.5 - 0.5 * FMath::Cos(6.283185307179586 * Frame / (Frames - 1));
				const double Phase = 6.283185307179586 * Frequency * Frame / SampleRate;
				Real += Buffer[Frame * 2 + 1] * Window * FMath::Cos(Phase);
				Imaginary += Buffer[Frame * 2 + 1] * Window * FMath::Sin(Phase);
			}
			Energies[Pitch] = (Real * Real + Imaginary * Imaginary) / (Frames * Frames);
		}
		const double Expected = Energies[bThreat ? 1 : 0];
		TestTrue(TEXT("The desert reply is audible at the intended pitch"), Expected > 0.000001);
		TestTrue(TEXT("Threat lowers the third by a semitone"), Expected > Energies[bThreat ? 0 : 1] * 4.0);
		// Desert plays three-minute pieces; its rest begins after the seventh statement (the
		// danger drive's tempo push brings it sooner). The closing release may ring through the
		// first rest bar, as in the piece-form test, but no later.
		while (Renderer.GetDiagnostics().Phrase != EAcMusicPhrase::Rest || Renderer.GetDiagnostics().PhraseBar < 1)
		{
			Renderer.Render(Buffer.GetData(), Frames);
		}
		TestEqual(TEXT("Every desert ambient tail ends before the quiet section"), Renderer.GetDiagnostics().AmbientVoices, 0);
		if (!bThreat)
		{
			// The shared hall rings on for a moment after the last voice; then the rest is silent.
			RenderMusicUntil(Renderer, Renderer.GetDiagnostics().RenderedFrames + SampleRate * 3);
			Renderer.Render(Buffer.GetData(), Frames);
			TestEqual(TEXT("Calm desert keeps a real silent rest"), Renderer.GetDiagnostics().Peak, 0.0f);
		}
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicTownArrangementTest,
	"Mattekar.Audio.Music.TownAddsActivityWithoutDanger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicTownArrangementTest::RunTest(const FString&)
{
	for (const EAcMusicRegion Region : {EAcMusicRegion::Biome, EAcMusicRegion::Sho})
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.Region = Region;
		Parameters.Biome = EAcMusicBiome::Desert;
		FAcMusicRenderer Wilderness(8000);
		Wilderness.SetParameters(Parameters);
		Parameters.TownActivity = 1.0f;
		FAcMusicRenderer Town(8000);
		Town.SetParameters(Parameters);
		// Sho cycles every twenty-four bars (the rest is bars 16-23); the desert landscape plays
		// three-minute pieces, resting after the seventh statement. A 6/8 bar is 12000 frames.
		const bool bPiece = Region == EAcMusicRegion::Biome;
		const auto BarFrames = [](double Bars) { return static_cast<uint64>(Bars * 12000.0); };
		const uint64 RestFrame = bPiece ? BarFrames(AcLandscapeMusicBars + 1) : 25 * 8000;
		const uint64 BreathFrame = bPiece ? BarFrames(AcLandscapePieceBars - 1) : 34 * 8000;
		const uint64 QuietFrame = bPiece ? BarFrames(AcLandscapePieceBars + AcLandscapeMusicBars + 3) : 61 * 8000;
		RenderMusicUntil(Wilderness, RestFrame);
		RenderMusicUntil(Town, RestFrame);
		float Buffer[8000]{};
		Wilderness.Render(Buffer, 4000);
		TestEqual(TEXT("Wilderness retains its spacious rest"), Wilderness.GetDiagnostics().DryPeak, 0.0f);
		Town.Render(Buffer, 4000);
		TestTrue(TEXT("Town accompaniment continues into the wilderness rest"), Town.GetDiagnostics().Peak > 0.001f);
		TestFalse(TEXT("A busy town remains harmonically calm"), Town.GetDiagnostics().bDarkMode);
		TestEqual(TEXT("Town percussion is independent of the danger layer"), Town.GetDiagnostics().DangerVoices, 0);
		RenderMusicUntil(Town, BreathFrame);
		Town.Render(Buffer, 4000);
		TestEqual(TEXT("Town still takes a short breath before the theme returns"), Town.GetDiagnostics().DryPeak, 0.0f);
		Parameters.TownActivity = 0.0f;
		Town.SetParameters(Parameters);
		RenderMusicUntil(Town, QuietFrame);
		Town.Render(Buffer, 4000);
		TestEqual(TEXT("Leaving town restores the long quiet passage without restarting the clock"), Town.GetDiagnostics().Peak, 0.0f);
		Parameters.TownActivity = 1.0f;
		Parameters.Danger = 0.8f;
		Town.SetParameters(Parameters);
		RenderMusicUntil(Town, QuietFrame + 3 * 8000);
		TestTrue(TEXT("Town activity does not suppress actual danger coloring"), Town.GetDiagnostics().bDarkMode);
	}
	return true;
}
#endif
