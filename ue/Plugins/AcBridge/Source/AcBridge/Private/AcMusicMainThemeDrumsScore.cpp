#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The second main theme, "Drums of the Games": the arena's drum corps (Music card 87) grown into a
// full piece for character select, from the listener-approved main-track clip
// (out/handoffs/music-2026-10-08-scratch/arena_c_main.py). The arena piece's wait and bout, note for
// note, become the piece's quiet and full statements; over them a timpani heartbeat in the waits, and
// in the bouts a horn theme in D Phrygian, a cello and viola spiccato ostinato and timpani on the
// drums' strokes. It plays drier than the venues: the listener heard the hall muddying the tight
// drums and horns. Written against the default root (D3) like every score; it answers no danger.

namespace
{
	// A wait is the arena's quiet groove; a rise is the same with the timpani heartbeat, ending on
	// the snare roll that opens the bout; a bout is the full corps under the horn theme; a climax
	// is a bout with trombones doubling the theme an octave down.
	enum class EAcMainDrumsPart : uint8
	{
		Wait, Rise, Bout, Climax
	};

	// The horn theme's four-bar phrases: the statement, its answer, and the statement landing high.
	enum class EAcMainDrumsPhrase : uint8
	{
		First, Answer, High
	};

	struct FAcMainDrumsStatement
	{
		EAcMainDrumsPart Part = EAcMainDrumsPart::Wait;
		EAcMainDrumsPhrase Phrases[2] = {EAcMainDrumsPhrase::First, EAcMainDrumsPhrase::Answer};
	};
}

static constexpr FAcMainDrumsStatement AcMainDrumsPlan[8] =
{
	{EAcMainDrumsPart::Wait},
	{EAcMainDrumsPart::Rise},
	{EAcMainDrumsPart::Bout, {EAcMainDrumsPhrase::First, EAcMainDrumsPhrase::Answer}},
	{EAcMainDrumsPart::Bout, {EAcMainDrumsPhrase::First, EAcMainDrumsPhrase::High}},
	{EAcMainDrumsPart::Rise},
	{EAcMainDrumsPart::Bout, {EAcMainDrumsPhrase::First, EAcMainDrumsPhrase::Answer}},
	{EAcMainDrumsPart::Climax, {EAcMainDrumsPhrase::Answer, EAcMainDrumsPhrase::First}},
	{EAcMainDrumsPart::Climax, {EAcMainDrumsPhrase::Answer, EAcMainDrumsPhrase::High}}
};

// The horn theme, four bars of eighths, D3 = 0, over the bout's E-flat / D minor pair; each phrase
// holds its last note through the break bar.
static constexpr FAcLandscapeNote AcMainDrumsFirst[] =
{
	{0, 1, 3}, {3, 5, 1}, {4, 8, 4},
	{8, 7, 2}, {10, 3, 2}, {12, 0, 4},
	{16, 1, 2}, {18, 5, 2}, {20, 8, 4},
	{24, 7, 2}, {26, 0, 6}
};
static constexpr FAcLandscapeNote AcMainDrumsAnswer[] =
{
	{0, 5, 2}, {2, 8, 4}, {6, 5, 2},
	{8, 7, 3}, {11, 12, 1}, {12, 10, 2}, {14, 7, 2},
	{16, 8, 3}, {19, 5, 1}, {20, 1, 4},
	{24, 0, 8}
};
static constexpr FAcLandscapeNote AcMainDrumsHigh[] =
{
	{0, 1, 3}, {3, 5, 1}, {4, 8, 4},
	{8, 7, 2}, {10, 3, 2}, {12, 0, 4},
	{16, 1, 2}, {18, 5, 2}, {20, 8, 4},
	{24, 7, 2}, {26, 12, 6}
};
// The arena piece's drums, stabs and riff (AcMusicArenaScore.cpp's drums of the games).
static constexpr float AcMainDrumsTomUnit[7] = {0.0f, 1.5f, 3.0f, 4.0f, 5.5f, 6.0f, 7.0f};
static constexpr float AcMainDrumsTomWeight[7] = {1.0f, 0.45f, 0.7f, 0.6f, 0.45f, 0.8f, 0.5f};
static constexpr float AcMainDrumsFrame[8] = {0.0f, 0.5f, 0.7f, 0.0f, 0.0f, 0.5f, 0.0f, 0.6f};
static constexpr float AcMainDrumsStick[8] = {1.0f, 0.0f, 0.7f, 0.0f, 0.9f, 0.0f, 0.7f, 0.0f};
static constexpr float AcMainDrumsMallet[8] = {0.0f, 0.0f, 0.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.9f};
static constexpr float AcMainDrumsStab[8] = {0.0f, 0.8f, 0.0f, 0.6f, 0.0f, 0.8f, 0.0f, 0.6f};
static constexpr float AcMainDrumsSnare[8] = {0.0f, 0.5f, 0.0f, 0.6f, 0.0f, 0.5f, 0.4f, 0.7f};
static constexpr int32 AcMainDrumsMinor[3] = {0, 3, 7};
static constexpr int32 AcMainDrumsFlatTwo[3] = {1, 5, 8};
static constexpr int32 AcMainDrumsRiffUnit[6] = {0, 1, 3, 4, 6, 7};
static constexpr int32 AcMainDrumsRiffTone[6] = {0, 0, 1, 0, 3, 1};
static constexpr float AcMainDrumsRiffWeight[6] = {1.0f, 0.5f, 0.7f, 0.9f, 0.6f, 0.6f};
static constexpr int32 AcMainDrumsTomTone = -9;
// The strings' ostinato on the bar's chord root: (interval, weight) an eighth each, root and fifth.
static constexpr int32 AcMainDrumsOstinatoTone[8] = {0, 0, 7, 0, 0, 0, 7, 0};
static constexpr float AcMainDrumsOstinatoWeight[8] = {1.0f, 0.55f, 0.8f, 0.55f, 0.9f, 0.55f, 0.8f, 0.7f};
static constexpr float AcMainDrumsUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float AcMainDrumsPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The waits sit under the bouts by their lighter scoring alone (about 4 dB), so the piece grows when
// the corps comes in without opening character select too faintly.
static constexpr float AcMainDrumsWaitScale = 1.0f;
// The whole piece's loudness: matched to The Long Road's audible level.
static constexpr float AcMainDrumsMakeUp = 4.07f;
// Its shares of the shared hall: the drums a quarter of the arena piece's, the tonal voices under
// half the default, so the hall rings behind the corps instead of blurring it.
static constexpr float AcMainDrumsDrumSend = 0.5f;
static constexpr float AcMainDrumsTonalSend = 0.4f;

static float AcMainDrumsNoteSeconds(int32 Units, float UnitSeconds, float Legato, float Cap)
{
	return FMath::Min(Units * UnitSeconds * Legato, Cap * (Units >= 6 ? 2.0f : 1.0f));
}

static TConstArrayView<FAcLandscapeNote> GetAcMainDrumsPhrase(EAcMainDrumsPhrase Phrase)
{
	switch (Phrase)
	{
	case EAcMainDrumsPhrase::Answer: return AcMainDrumsAnswer;
	case EAcMainDrumsPhrase::High: return AcMainDrumsHigh;
	default: return AcMainDrumsFirst;
	}
}

void FAcMusicRenderer::AddMainThemeDrums(uint64 Bar, int32 Unit)
{
	// 4/4 at quarter = 112 on eighths, eight eight-bar statements (wait, rise, two bouts, a rise
	// between, a bout and two climaxes), then a closing stroke on D and a rest.
	const FAcVenuePiece& Piece = AcMainThemeDrumsPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	constexpr float DrumSend = AcMainDrumsDrumSend;
	constexpr float TonalSend = AcMainDrumsTonalSend;
	const float UnitSeconds = EighthSeconds();

	if (Position.bResting)
	{
		// The closing stroke: the corps, timpani, gong and the brass on D, then the rest.
		if (Position.PieceBar != Piece.StatementBars * Piece.Statements || Unit != 0)
		{
			return;
		}
		const float Level = AcMainDrumsMakeUp;
		AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * 1.2f * Level, 1.4f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
		AddVoice(ETimbre::BassDrumLarge, 0, 0.080f * 0.6f * Level, 2.0f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
		AddVoice(ETimbre::TimpaniCascade, 0, 0.060f * Level, 3.0f, 0.0f, true, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
		AddVoice(ETimbre::ConcertGong, 0, 0.040f * Level, 5.0f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
		AddVoice(ETimbre::ClashCymbal, 0, 0.016f * Level, 1.8f, -0.30f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
		AddVoice(ETimbre::Horn, 0, 0.060f * Level, 2.5f, 0.10f, true, ELayer::Ambient, 0.0f, 0.03f, FAcMusicPitchWobble{}, TonalSend);
		AddVoice(ETimbre::Trombone, -12, 0.035f * Level, 2.5f, -0.25f, true, ELayer::Ambient, 0.0f, 0.03f, FAcMusicPitchWobble{},
			TonalSend);
		AddVoice(ETimbre::Contrabass, -12, 0.030f * Level, 3.0f, -0.10f, true, ELayer::Ambient, 0.0f, 0.03f, FAcMusicPitchWobble{},
			TonalSend);
		return;
	}

	const int32 StatementBar = Position.StatementBar;
	const int32 Statement = FMath::Clamp(Position.Statement, 0, Piece.Statements - 1);
	const FAcMainDrumsStatement& Plan = AcMainDrumsPlan[Statement];
	const bool bBout = Plan.Part == EAcMainDrumsPart::Bout || Plan.Part == EAcMainDrumsPart::Climax;
	const int32 Cycle = StatementBar % 4;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		const float Db = bBout ? AcMainDrumsUnitDb[AtUnit] + AcMainDrumsPhraseDb[Cycle]
			: GetAcVenueLevelDb(AcMainDrumsUnitDb, AcMainDrumsPhraseDb, AtUnit, StatementBar, Piece.StatementBars);
		return FMath::Pow(10.0f, (Db + AccentDb) / 20.0f) * (bBout ? 1.0f : AcMainDrumsWaitScale) * AcMainDrumsMakeUp;
	};
	const auto Toms = [&](float Gain)
	{
		for (int32 Stroke = 0; Stroke < 7; ++Stroke)
		{
			if (FMath::FloorToInt32(AcMainDrumsTomUnit[Stroke]) == Unit)
			{
				const FHumanTouch Touch = GetHumanTouch(10 + Stroke, 0.005f, 0.10f);
				AddVoice(ETimbre::TomMalletTuned, AcMainDrumsTomTone, 0.080f * Gain * AcMainDrumsTomWeight[Stroke] * Level(Unit, 0.0f)
					* Touch.Lift, 0.5f, -0.20f, false, ELayer::Ambient,
					Touch.LateSeconds + (AcMainDrumsTomUnit[Stroke] - Unit) * UnitSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
			}
		}
	};

	if (!bBout)
	{
		const bool bRise = Plan.Part == EAcMainDrumsPart::Rise;
		if (bRise && StatementBar == 7)
		{
			// The snare roll opening the bout: sixteenths swelling through the bar.
			for (int32 Stroke = 0; Stroke < 2; ++Stroke)
			{
				const int32 Index = Unit * 2 + Stroke;
				AddVoice(ETimbre::SnareDrum, 0, 0.080f * 0.4f * (0.3f + 0.05f * Index) * Level(Unit, 0.0f), 0.2f, 0.20f, false,
					ELayer::Ambient, Stroke * 0.5f * UnitSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
			}
			return;
		}
		// The timpani heartbeat: D on the 1 and A on the seventh eighth, every other bar.
		if (StatementBar % 2 == 0 && (bRise || StatementBar == 6) && (Unit == 0 || Unit == 6))
		{
			AddVoice(ETimbre::TimpaniCascade, Unit == 0 ? 0 : -5, 0.045f * (Unit == 0 ? 0.6f : 0.4f) * Level(Unit, 0.0f),
				4.0f * UnitSeconds, 0.0f, true, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		// The muted horn's call, D4 falling to G3, in the second bar of every four.
		if (Cycle == 1 && (Unit == 0 || Unit == 3))
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::MutedHorn, Unit == 0 ? 12 : 5, 0.060f * 0.7f * Level(Unit, 0.0f) * Touch.Lift,
				AcMainDrumsNoteSeconds(Unit == 0 ? 3 : 5, UnitSeconds, 0.9f, 1.4f), 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.08f,
				FAcMusicPitchWobble{}, TonalSend);
		}
		// The old trombone's open fifth in the third.
		if (Cycle == 2 && Unit == 0)
		{
			static constexpr int32 Fifth[2] = {0, 7};
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				AddVoice(ETimbre::OldTrombone, Fifth[Voice], 0.028f * 0.55f * Level(0, 0.0f), 8.0f * UnitSeconds * 0.9f,
					-0.30f + 0.12f * (Voice - 1), true, ELayer::Ambient, 0.02f * Voice, 0.25f, FAcMusicPitchWobble{}, TonalSend);
			}
		}
		Toms(0.6f);
		if (AcMainDrumsFrame[Unit] > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.005f, 0.10f);
			AddVoice(ETimbre::FrameDrumSmall, 0, 0.080f * 0.5f * AcMainDrumsFrame[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.6f, 0.25f,
				false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	// The bout. Every fourth bar the corps breaks for a beat; the stabs, riff and theme play on.
	const bool bBreak = Cycle == 3;
	const bool bEntry = StatementBar == 0 && Statement > 0 && AcMainDrumsPlan[Statement - 1].Part == EAcMainDrumsPart::Rise;
	const int32 ChordRoot = Cycle % 2 == 0 ? 1 : 0;

	// The horn theme, the trombones doubling it an octave down in the climaxes.
	const int32 Step = Cycle * 8 + Unit;
	for (const FAcLandscapeNote& Note : GetAcMainDrumsPhrase(Plan.Phrases[StatementBar / 4]))
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const float Seconds = Note.Eighths * UnitSeconds * 0.95f;
		const FHumanTouch Touch = GetHumanTouch(20, 0.008f, 0.08f);
		AddVoice(ETimbre::Horn, Note.Semitones, 0.032f * Level(Unit, Note.Semitones >= 8 ? 1.0f : 0.0f) * Touch.Lift, Seconds, 0.10f,
			true, ELayer::Ambient, Touch.LateSeconds, 0.05f, FAcMusicPitchWobble{}, TonalSend);
		if (Plan.Part == EAcMainDrumsPart::Climax)
		{
			AddVoice(ETimbre::Trombone, Note.Semitones - 12, 0.014f * Level(Unit, 0.0f) * Touch.Lift, Seconds, -0.25f, true,
				ELayer::Ambient, Touch.LateSeconds + 0.01f, 0.05f, FAcMusicPitchWobble{}, TonalSend);
		}
		break;
	}
	// The horns' stabs, E-flat and D minor a bar each; the tuba's riff.
	if (AcMainDrumsStab[Unit] > 0.0f)
	{
		const int32* Chord = ChordRoot == 1 ? AcMainDrumsFlatTwo : AcMainDrumsMinor;
		const FHumanTouch Touch = GetHumanTouch(4, 0.005f, 0.10f);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			AddVoice(ETimbre::HornStaccato, Chord[Voice], 0.045f * AcMainDrumsStab[Unit] * Level(Unit, 0.0f) * Touch.Lift,
				0.7f * UnitSeconds, -0.20f, true, ELayer::Ambient, Touch.LateSeconds + 0.01f * Voice, 0.0f, FAcMusicPitchWobble{},
				TonalSend);
		}
	}
	for (int32 Hit = 0; Hit < 6; ++Hit)
	{
		if (AcMainDrumsRiffUnit[Hit] == Unit)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.005f, 0.08f);
			AddVoice(ETimbre::TubaStaccato, AcMainDrumsRiffTone[Hit], 0.045f * 0.8f * AcMainDrumsRiffWeight[Hit] * Level(Unit, 0.0f)
				* Touch.Lift, 0.8f * UnitSeconds, 0.05f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, TonalSend);
		}
	}
	if (Unit == 0)
	{
		if (Cycle == 0)
		{
			AddVoice(ETimbre::ClashCymbal, 0, 0.056f * 0.2f * (bEntry ? 1.0f : 0.7f) * Level(0, 0.0f), 1.8f, -0.30f, false,
				ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		if (bEntry)
		{
			AddVoice(ETimbre::ConcertGong, 0, 0.030f * Level(0, 0.0f), 5.0f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		if (Cycle % 2 == 0)
		{
			AddVoice(ETimbre::BassDrumLarge, 0, 0.080f * 0.6f * Level(0, 0.0f), 1.8f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
	}
	if (bBreak)
	{
		// One great stroke, the timpani's D under it.
		if (Unit == 0)
		{
			AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * 1.2f * Level(0, 0.0f), 1.4f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
			AddVoice(ETimbre::TimpaniCascade, 0, 0.024f * 1.1f * Level(0, 0.0f), 6.0f * UnitSeconds, 0.0f, true, ELayer::Ambient, 0.0f,
				0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}
	// The strings' ostinato in octaves, cello spiccato from D2 and viola spiccato from D3.
	{
		const int32 Tone = ChordRoot + AcMainDrumsOstinatoTone[Unit];
		const float Weight = AcMainDrumsOstinatoWeight[Unit];
		const FHumanTouch Touch = GetHumanTouch(21, 0.004f, 0.10f);
		AddVoice(ETimbre::CelloSpiccato, Tone - 12, 0.020f * Weight * Level(Unit, 0.0f) * Touch.Lift, 0.8f * UnitSeconds, -0.25f, true,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, TonalSend);
		AddVoice(ETimbre::ViolaSpiccato, Tone, 0.024f * Weight * Level(Unit, 0.0f) * Touch.Lift, 0.7f * UnitSeconds, 0.30f, true,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, TonalSend);
	}
	// The timpani on the chord root with the giant drums' 1 and 5, the fifth below into the next bar.
	if (Unit == 0 || Unit == 4 || Unit == 7)
	{
		const FHumanTouch Touch = GetHumanTouch(22, 0.005f, 0.08f);
		AddVoice(ETimbre::TimpaniCascade, ChordRoot + (Unit == 7 ? -5 : 0), 0.024f * (Unit == 0 ? 1.0f : Unit == 4 ? 0.75f : 0.6f)
			* Level(Unit, 0.0f) * Touch.Lift, 3.0f * UnitSeconds, 0.0f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	Toms(0.7f);
	if (AcMainDrumsStick[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * AcMainDrumsStick[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (AcMainDrumsMallet[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.080f * 0.8f * AcMainDrumsMallet[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.20f,
			false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	// The snare's off-beats, a ghost a sixteenth before the last.
	if (AcMainDrumsSnare[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.004f, 0.12f);
		AddVoice(ETimbre::SnareDrum, 0, 0.048f * 0.3f * AcMainDrumsSnare[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.25f, 0.25f, false,
			ELayer::Ambient, Touch.LateSeconds + (Unit == 6 ? 0.5f * UnitSeconds : 0.0f), 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}
