#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Async/ParallelFor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicCreatureRangeTest, "Mattekar.Audio.Music.Creatures.CuesStayInRangeInTheOuterKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicCreatureRangeTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// A cue picks its figure by seed, so a family is held long enough to play them all (#9636: one
	// of the acid elemental's four shapes left the bagpipe's range only in the higher keys). The
	// scores' lowest key and the two highest, A, E and G: a note in reach at both ends is in reach
	// between them, and E is where some cues drop an octave.
	static constexpr EAcMusicNamedRegion Keys[] = {EAcMusicNamedRegion::AphusLassel, EAcMusicNamedRegion::HalaetanIsles,
		EAcMusicNamedRegion::AsheronsIsle};
	constexpr int32 KeyCount = UE_ARRAY_COUNT(Keys);
	constexpr int32 Seconds = 240;
	constexpr int32 SampleRate = 8000;
	const int32 Families = AcMusicCreatureCount - 1;
	TArray<uint64> Missing;
	TArray<bool> Heard;
	Missing.SetNumZeroed(Families * KeyCount);
	Heard.SetNumZeroed(Families * KeyCount);
	ParallelFor(Missing.Num(), [&](int32 Index)
	{
		FAcMusicRenderer Renderer(SampleRate, Bank);
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.bSamplesOnly = true;
		Parameters.NamedRegion = Keys[Index % KeyCount];
		Parameters.Creature = static_cast<EAcMusicCreature>(Index / KeyCount + 1);
		TArray<float> Buffer;
		Buffer.SetNumZeroed(SampleRate * 2);
		for (int32 Second = 0; Second < Seconds; ++Second)
		{
			// Calm, then threatened, which adds the danger-only notes and plays through the rests.
			Parameters.Danger = Second < Seconds / 3 ? 0.0f : 0.8f;
			Renderer.SetParameters(Parameters);
			Renderer.Render(Buffer.GetData(), SampleRate);
			Heard[Index] |= Renderer.GetDiagnostics().CreatureVoices > 0;
		}
		Missing[Index] = Renderer.GetDiagnostics().MissingSamples;
	}, EParallelForFlags::Unbalanced);
	for (int32 Index = 0; Index < Missing.Num(); ++Index)
	{
		const FString Context = FString::Printf(TEXT("Creature %d in region %d"), Index / KeyCount + 1,
			static_cast<int32>(Keys[Index % KeyCount]));
		TestEqual(Context + TEXT(" has every note recorded"), Missing[Index], uint64(0));
		TestTrue(Context + TEXT(" is heard"), Heard[Index]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicMissingNotesTest, "Mattekar.Audio.Music.Samples.MissingNotesAreKeptOnceEach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicMissingNotesTest::RunTest(const FString&)
{
	// A bank with no recordings misses every note.
	FAcMusicRenderer Renderer(8000, MakeShared<FAcMusicSampleBank, ESPMode::ThreadSafe>());
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bSamplesOnly = true;
	Parameters.Danger = 0.8f;
	Renderer.SetParameters(Parameters);
	TArray<float> Buffer;
	Buffer.SetNumZeroed(8000 * 20 * 2);
	Renderer.Render(Buffer.GetData(), 8000 * 20);
	const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
	TestEqual(TEXT("The first misses are kept, up to the limit"), State.MissingNoteCount, FAcMusicDiagnostics::MaxMissingNotes);
	TestTrue(TEXT("Every miss is counted"), State.MissingSamples > static_cast<uint64>(State.MissingNoteCount));
	for (int32 Index = 0; Index < State.MissingNoteCount; ++Index)
	{
		for (int32 Other = 0; Other < Index; ++Other)
		{
			TestFalse(TEXT("An instrument and pitch is kept once"),
				State.MissingNotes[Index].Instrument == State.MissingNotes[Other].Instrument
				&& State.MissingNotes[Index].MidiNote == State.MissingNotes[Other].MidiNote);
		}
	}
	return true;
}
#endif
