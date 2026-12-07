#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicLandscapePiece.h"
#include "AcMusicSampleBank.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicTunedTomTest,
	"Mattekar.Audio.Music.TunedTomPlaysTheChordToneNearestItsPitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicTunedTomTest::RunTest(const FString&)
{
	// The tuned tom is pitched: its playback follows the note asked for, corrected by its
	// tuning, while the unpitched mallet tom plays as recorded whatever note is asked.
	FAcMusicSample Tuned{};
	Tuned.Instrument = EAcMusicSampleInstrument::TomMalletTuned;
	Tuned.RootMidi = 41;
	Tuned.TuneCents = 30.0f;
	FAcMusicSample Plain = Tuned;
	Plain.Instrument = EAcMusicSampleInstrument::TomMallet;
	TestFalse(TEXT("The tuned tom is not percussion"), IsAcMusicPercussion(EAcMusicSampleInstrument::TomMalletTuned));
	TestEqual(TEXT("It plays two semitones up when asked"), GetAcMusicPlaybackRatio(Tuned, 43),
		FMath::Pow(2.0, 2.0 / 12.0 - 30.0 / 1200.0), 1e-9);
	TestEqual(TEXT("The plain mallet tom does not move"), GetAcMusicPlaybackRatio(Plain, 43), 1.0, 1e-12);

	// The triads: D Dorian's on D, G, C and A, and their tones nearest the tom's pitch (F2).
	static constexpr int32 Dorian[7] = {0, 2, 3, 5, 7, 9, 10};
	int32 Triad[3]{};
	GetAcLandscapeTriad(Dorian, 0, Triad);
	TestTrue(TEXT("D minor on the tonic"), Triad[0] == 0 && Triad[1] == 3 && Triad[2] == 7);
	GetAcLandscapeTriad(Dorian, -5, Triad);
	TestTrue(TEXT("A minor on the low fifth"), Triad[0] == -5 && Triad[1] == -2 && Triad[2] == 2);
	GetAcLandscapeTriad(Dorian, 5, Triad);
	TestTrue(TEXT("G major on the fourth, its fifth over the octave"), Triad[0] == 5 && Triad[1] == 9 && Triad[2] == 12);

	constexpr int32 RootMidi = 50;
	const int32 DMinor[3] = {0, 3, 7};
	TestEqual(TEXT("Over D minor the tom plays F2"), RootMidi + GetAcMusicTunedDrumTone(RootMidi, DMinor, AcMusicTunedTomMidi), 41);
	const int32 GMajor[3] = {5, 9, 12};
	TestEqual(TEXT("Over G major, G2"), RootMidi + GetAcMusicTunedDrumTone(RootMidi, GMajor, AcMusicTunedTomMidi), 43);
	const int32 AMinor[3] = {-5, -2, 2};
	TestEqual(TEXT("Over A minor, E2"), RootMidi + GetAcMusicTunedDrumTone(RootMidi, AMinor, AcMusicTunedTomMidi), 40);

	// Every triad of every key leaves the tom within a few semitones of its own pitch, and on a
	// tone of the chord.
	static constexpr int32 Major[7] = {0, 2, 4, 5, 7, 9, 11};
	for (int32 Root = 40; Root <= 60; ++Root)
	{
		for (int32 Bass = -7; Bass <= 7; ++Bass)
		{
			GetAcLandscapeTriad(Major, Bass, Triad);
			const int32 Tone = GetAcMusicTunedDrumTone(Root, Triad, AcMusicTunedTomMidi);
			const bool bChordTone = ((Tone - Triad[0]) % 12 + 12) % 12 == 0 || ((Tone - Triad[1]) % 12 + 12) % 12 == 0
				|| ((Tone - Triad[2]) % 12 + 12) % 12 == 0;
			if (!bChordTone || FMath::Abs(Root + Tone - AcMusicTunedTomMidi) > 3.5f)
			{
				AddError(FString::Printf(TEXT("root %d, bass %d: tone %d"), Root, Bass, Tone));
			}
		}
	}
	return true;
}

#endif
