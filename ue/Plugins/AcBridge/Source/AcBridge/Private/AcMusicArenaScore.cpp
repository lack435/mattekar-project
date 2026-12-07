#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The arenas (Music card 87): the PK and PKL arenas, the Colosseum, the two "Arena" landblocks and
// the Arena of the Tusker Hero. Three pieces take turns, each the listener-approved clip
// (out/handoffs/music-2026-10-07-scratch/arena_clips.py: arena_a with the staccato-brass opening,
// arena_b and arena_c), written against the default root (D3). Unlike the other venues an arena is a
// fighting place: its statements are the wait before a bout, calm in D with a natural second, and
// while the score is dark (danger, with the renderer's hysteresis) it plays its own bout instead,
// lowering the second on the bar line, louder and driven. The bout holds its piece; the wait picks
// up where the piece has got to when the fight ends.

static constexpr float ArenaClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};
// Each wait sits under its bout (by its scale and its own lighter scoring), so the score grows when
// the fight starts; each piece's make-up matches its bout to the approved clip's audible level.
static constexpr float ArenaFanfareWaitScale = 1.0f;
static constexpr float ArenaPitWaitScale = 0.91f;
static constexpr float ArenaDrumsWaitScale = 0.81f;
static constexpr float ArenaFanfareMakeUp = 1.43f;
static constexpr float ArenaPitMakeUp = 1.60f;
static constexpr float ArenaDrumsMakeUp = 2.0f;
static constexpr float ArenaFourFourUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float ArenaSixEightUnitDb[6] = {0.0f, -3.5f, -2.5f, -1.2f, -3.5f, -3.0f};
static constexpr float ArenaPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};

// A note's sounding length: Legato of its written units, but a long note still ends early (Cap
// seconds, twice that from six units up), as the clips play them.
static float ArenaNoteSeconds(int32 Units, float UnitSeconds, float Legato, float Cap)
{
	return FMath::Min(Units * UnitSeconds * Legato, Cap * (Units >= 6 ? 2.0f : 1.0f));
}

void FAcMusicRenderer::AddArenaScore(uint64 Bar, int32 Unit)
{
	if (Unit == 0)
	{
		ArenaBoutBar = bDarkMode ? ArenaBoutBar + 1 : -1;
	}
	switch (GetForcedVenuePiece())
	{
	case 0: AddArenaFanfare(Bar, Unit, ArenaBoutBar); break;
	case 1: AddArenaPit(Bar, Unit, ArenaBoutBar); break;
	default: AddArenaDrums(Bar, Unit, ArenaBoutBar); break;
	}
}

// ---- Champions' fanfare ------------------------------------------------------------------------

// The fanfare, four bars of eighths in 4/4, D4 = 12: the wait's in D Mixolydian, the bout's the
// same shape in D Phrygian.
static constexpr FAcLandscapeNote ArenaFanfareCall[] =
{
	{0, 12, 1}, {1, 12, 1}, {2, 19, 2}, {4, 19, 1}, {5, 21, 1}, {6, 19, 2},
	{8, 17, 2}, {10, 16, 1}, {11, 14, 1}, {12, 16, 4},
	{16, 19, 1}, {17, 19, 1}, {18, 24, 2}, {20, 22, 2}, {22, 21, 2}, {24, 19, 6}
};
static constexpr FAcLandscapeNote ArenaFanfareFight[] =
{
	{0, 12, 1}, {1, 12, 1}, {2, 19, 2}, {4, 19, 1}, {5, 20, 1}, {6, 19, 2},
	{8, 17, 2}, {10, 15, 1}, {11, 13, 1}, {12, 15, 4},
	{16, 19, 1}, {17, 19, 1}, {18, 24, 2}, {20, 22, 2}, {22, 20, 2}, {24, 19, 6}
};
// The tuba's ostinato in the bout, on the beats: D, D, its lowered second, D.
static constexpr int32 ArenaFanfareOstinato[4] = {0, 0, 1, 0};
static constexpr float ArenaFanfareOstinatoWeight[4] = {1.0f, 0.7f, 0.85f, 0.7f};
static constexpr float ArenaFanfareRope[8] = {0.9f, 0.0f, 0.0f, 0.5f, 0.7f, 0.0f, 0.5f, 0.5f};
static constexpr float ArenaFanfareStick[8] = {1.0f, 0.0f, 0.0f, 0.6f, 0.9f, 0.0f, 0.6f, 0.0f};

void FAcMusicRenderer::AddArenaFanfare(uint64 Bar, int32 Unit, int32 BoutBar)
{
	// Original fanfare, 4/4 at quarter = 100 on eighths. The wait, a twelve-bar statement: staccato
	// trumpets call a proud D Mixolydian fanfare, the staccato horns answer it an octave down, then
	// both, over a soft rope snare, timpani opening each call and a tuba holding D under the cadences.
	// The bout: a timpani roll and a cymbal open it, then the fanfare in D Phrygian, tongued shorter
	// and louder with the horns doubling, over a tuba ostinato on the beats, a cello tremolo, a
	// war-drum gallop, the full snare and a cymbal every four bars.
	const FAcVenuePiece& Piece = AcArenaFanfarePiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	const bool bBout = BoutBar >= 0;
	if (!bBout && Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const int32 BoutCycle = bBout && BoutBar > 0 ? (BoutBar - 1) % 4 : 0;
	const float Closing = !bBout && Position.bClosing && StatementBar >= 8 ? ArenaClosingFade[StatementBar - 8] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		const float Db = bBout ? ArenaFourFourUnitDb[AtUnit] + ArenaPhraseDb[BoutCycle]
			: GetAcVenueLevelDb(ArenaFourFourUnitDb, ArenaPhraseDb, AtUnit, StatementBar, Piece.StatementBars);
		return FMath::Pow(10.0f, (Db + AccentDb) / 20.0f) * (bBout ? 1.0f : ArenaFanfareWaitScale) * Closing * ArenaFanfareMakeUp;
	};
	constexpr float DrumSend = 2.0f;
	const float UnitSeconds = EighthSeconds();

	if (!bBout)
	{
		// The call (bars 0-3, trumpets), its answer (4-7, horns an octave down), then both (8-11).
		const int32 Step = (StatementBar % 4) * 8 + Unit;
		const bool bTrumpets = StatementBar < 4 || StatementBar >= 8;
		const bool bHorns = StatementBar >= 4;
		for (const FAcLandscapeNote& Note : ArenaFanfareCall)
		{
			if (Note.Step != Step)
			{
				continue;
			}
			const float Seconds = ArenaNoteSeconds(Note.Eighths, UnitSeconds, 0.65f, 0.45f);
			if (bTrumpets)
			{
				const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.08f);
				AddVoice(ETimbre::TrumpetStaccato, Note.Semitones, 0.060f * (StatementBar < 4 ? 0.8f : 0.85f)
					* Level(Unit, Note.Semitones >= 19 ? 1.5f : 0.0f) * Touch.Lift, Seconds, 0.0f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			if (bHorns)
			{
				const FHumanTouch Touch = GetHumanTouch(2, 0.006f, 0.08f);
				AddVoice(ETimbre::HornStaccato, Note.Semitones - 12, 0.060f * (StatementBar < 8 ? 0.75f : 0.6f) * Level(Unit, 0.0f)
					* Touch.Lift, Seconds, -0.30f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			break;
		}
		// The tuba holds D under each cadence.
		if (StatementBar % 4 == 3 && Unit == 0)
		{
			AddVoice(ETimbre::Tuba, -12, 0.040f * 0.56f * Level(0, 0.0f), 7.0f * UnitSeconds, 0.05f, true);
		}
		if (ArenaFanfareRope[Unit] > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.004f, 0.12f);
			AddVoice(ETimbre::RopeSnareOn, 0, 0.080f * 0.35f * ArenaFanfareRope[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.25f,
				false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		if (StatementBar % 4 == 0 && Unit == 0)
		{
			AddVoice(ETimbre::Timpani, 0, 0.080f * 0.8f * Level(0, 0.0f), 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	if (BoutBar == 0)
	{
		// The bout opens: a timpani roll through the bar, a cymbal on its last eighth.
		if (Unit == 0)
		{
			AddVoice(ETimbre::TimpaniRoll, 0, 0.080f * 0.9f * Level(0, 0.0f), 2.3f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		if (Unit == 7)
		{
			AddVoice(ETimbre::ClashCymbal, 0, 0.080f * 0.2f * 0.8f * Level(7, 0.0f), 1.8f, -0.30f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	// The fanfare in Phrygian, every four bars, the horns doubling it an octave down.
	const int32 Step = BoutCycle * 8 + Unit;
	for (const FAcLandscapeNote& Note : ArenaFanfareFight)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const float Seconds = ArenaNoteSeconds(Note.Eighths, UnitSeconds, 0.5f, 0.3f);
		const FHumanTouch Touch = GetHumanTouch(1, 0.005f, 0.08f);
		AddVoice(ETimbre::TrumpetStaccato, Note.Semitones, 0.060f * 1.1f * Level(Unit, Note.Semitones >= 19 ? 1.5f : 0.0f) * Touch.Lift,
			Seconds, 0.0f, true, ELayer::Ambient, Touch.LateSeconds);
		const FHumanTouch HornTouch = GetHumanTouch(2, 0.005f, 0.08f);
		AddVoice(ETimbre::HornStaccato, Note.Semitones - 12, 0.060f * 0.7f * Level(Unit, 0.0f) * HornTouch.Lift, Seconds, -0.30f, true,
			ELayer::Ambient, HornTouch.LateSeconds);
		break;
	}
	if (Unit % 2 == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.005f, 0.08f);
		AddVoice(ETimbre::Tuba, -12 + ArenaFanfareOstinato[Unit / 2], 0.040f * 0.9f * ArenaFanfareOstinatoWeight[Unit / 2]
			* Level(Unit, 0.0f) * Touch.Lift, 1.2f * UnitSeconds, 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0)
	{
		static constexpr int32 Tremolo[2] = {-12, -5};
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			AddVoice(ETimbre::CelloTremolo, Tremolo[Voice], 0.040f * 0.35f * ArenaFanfareMakeUp, 8.0f * UnitSeconds * 0.95f, 0.08f + 0.12f * Voice, true,
				ELayer::Ambient, 0.02f * Voice, 0.3f);
		}
		if (BoutCycle == 0)
		{
			AddVoice(ETimbre::ClashCymbal, 0, 0.080f * 0.2f * Level(0, 0.0f), 1.8f, -0.30f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
			AddVoice(ETimbre::Timpani, 0, 0.080f * 0.9f * Level(0, 0.0f), 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
	}
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.004f, 0.12f);
		AddVoice(ETimbre::SnareDrum, 0, 0.080f * 0.35f * (Unit % 2 == 0 ? 0.9f : 0.5f) * Level(Unit, 0.0f) * Touch.Lift, 0.25f, 0.25f,
			false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (ArenaFanfareStick[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * ArenaFanfareStick[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}

// ---- The pit -----------------------------------------------------------------------------------

// The war tuba's falling line in the wait, D C B A (Dorian) from D3, eighths of 6/8.
static constexpr FAcLandscapeNote ArenaPitGroan[] = {{0, 0, 6}, {6, -2, 3}, {9, -3, 3}, {12, -5, 9}};
// The solo cello's call, three bars: D Dorian in the wait, Phrygian (and urgent) in the bout, D4 = 12.
static constexpr FAcLandscapeNote ArenaPitCall[] =
{
	{0, 19, 2}, {2, 21, 1}, {3, 19, 2}, {5, 15, 1}, {6, 17, 3}, {9, 14, 3}, {12, 12, 6}
};
static constexpr FAcLandscapeNote ArenaPitFightCall[] =
{
	{0, 19, 2}, {2, 20, 1}, {3, 19, 2}, {5, 13, 1}, {6, 15, 3}, {9, 13, 3}, {12, 12, 3}, {15, 13, 1}, {16, 12, 2}
};
// The bout's two-bar spiccato ostinato, one note an eighth: D D Eb D C D | Bb A C D Eb F.
static constexpr int32 ArenaPitOstinato[12] = {0, 0, 1, 0, -2, 0, -4, -5, -2, 0, 1, 3};
static constexpr float ArenaPitStick[6] = {1.0f, 0.0f, 0.5f, 0.85f, 0.0f, 0.5f};

void FAcMusicRenderer::AddArenaPit(uint64 Bar, int32 Unit, int32 BoutBar)
{
	// Original pit music, 6/8 at dotted-quarter = 84. The wait: a cello-section tremolo drone on D
	// and A, a slow heartbeat on the giant hand drum, the war tuba groaning down from D every eight
	// bars and a solo cello calling a D Dorian figure into the space between. The bout: an anvil
	// strike opens it; viola and contrabass spiccato drive a Phrygian ostinato in the 6/8 lilt over a
	// stick-drum gallop, the cello's call returns Phrygian and urgent, the anvil every second bar, a
	// bass drum every fourth and a trombone fall closing each eight-bar phrase.
	const FAcVenuePiece& Piece = AcArenaPitPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	const bool bBout = BoutBar >= 0;
	if (!bBout && Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const float Closing = !bBout && Position.bClosing && StatementBar >= 4 ? ArenaClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		const float Db = bBout ? ArenaSixEightUnitDb[AtUnit] + ArenaPhraseDb[BoutBar % 4]
			: GetAcVenueLevelDb(ArenaSixEightUnitDb, ArenaPhraseDb, AtUnit, StatementBar, Piece.StatementBars);
		return FMath::Pow(10.0f, (Db + AccentDb) / 20.0f) * (bBout ? 1.0f : ArenaPitWaitScale) * Closing * ArenaPitMakeUp;
	};
	constexpr float DrumSend = 2.0f;
	const float UnitSeconds = EighthSeconds();
	const auto PlayCall = [&](TConstArrayView<FAcLandscapeNote> Call, int32 Step, float Gain, float Legato, float Cap, float Swell)
	{
		for (const FAcLandscapeNote& Note : Call)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
				AddVoice(ETimbre::BigCatCello, Note.Semitones, 0.060f * Gain * Level(Unit, 0.0f) * Touch.Lift,
					ArenaNoteSeconds(Note.Eighths, UnitSeconds, Legato, Cap), 0.15f, true, ELayer::Ambient, Touch.LateSeconds, Swell);
				return;
			}
		}
	};

	if (!bBout)
	{
		const int32 CycleBar = Position.PieceBar % 8;
		if (Unit == 0)
		{
			static constexpr int32 Drone[2] = {-12, -5};
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				AddVoice(ETimbre::CelloTremolo, Drone[Voice], 0.034f * 0.55f * Level(0, 0.0f), 6.0f * UnitSeconds * 1.02f,
					0.08f + 0.12f * Voice, true, ELayer::Ambient, 0.02f * Voice, 0.5f);
			}
		}
		// The groan: bars 2-5 of every eight.
		if (CycleBar >= 2 && CycleBar < 6)
		{
			const int32 Step = (CycleBar - 2) * 6 + Unit;
			for (const FAcLandscapeNote& Note : ArenaPitGroan)
			{
				if (Note.Step == Step)
				{
					AddVoice(ETimbre::WarTuba, Note.Semitones, 0.048f * 0.75f * Level(Unit, 0.0f), Note.Eighths * UnitSeconds * 0.95f,
						-0.20f, true, ELayer::Ambient, 0.0f, 0.15f);
					break;
				}
			}
		}
		// The call: bars 6 and 7 and into the next eight's first bar, never begun in the closing
		// statement's last two bars, where the rest would cut it.
		const int32 CallBar = Position.PieceBar >= 6 ? (Position.PieceBar - 6) % 8 : 8;
		const bool bCallStartsTooLate = Position.bClosing && StatementBar >= 6;
		if (CallBar < 3 && !(CallBar < 2 && bCallStartsTooLate))
		{
			PlayCall(ArenaPitCall, CallBar * 6 + Unit, 1.1f, 0.9f, 1.6f, 0.08f);
		}
		if (Unit == 0 || Unit == 3)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.10f);
			AddVoice(ETimbre::GiantHandDrum, 0, 0.080f * 0.65f * (Unit == 0 ? 1.0f : 0.55f) * Level(Unit, 0.0f) * Touch.Lift, 1.0f, 0.0f,
				false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	// The bout: the spiccato ostinato, the viola on every eighth, the contrabass on the lilt.
	const int32 Ostinato = ArenaPitOstinato[(BoutBar % 2) * 6 + Unit];
	const float Accent = Unit == 0 || Unit == 3 ? 1.0f : 0.6f;
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.004f, 0.10f);
		AddVoice(ETimbre::ViolaSpiccato, Ostinato + 12, 0.085f * 0.7f * Accent * Level(Unit, 0.0f) * Touch.Lift, 0.6f * UnitSeconds,
			0.30f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0 || Unit == 3)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.004f, 0.10f);
		AddVoice(ETimbre::ContrabassSpiccato, Ostinato - 12, 0.035f * 0.9f * Level(Unit, 0.0f) * Touch.Lift, 1.2f * UnitSeconds,
			-0.15f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0)
	{
		AddVoice(ETimbre::CelloTremolo, -12, 0.035f * 0.3f * ArenaPitMakeUp, 6.0f * UnitSeconds * 0.95f, 0.08f, true, ELayer::Ambient, 0.0f, 0.2f);
	}
	// The cello's call, bars 4-6 of every eight; a trombone fall closes each eight.
	const int32 CallBar = BoutBar >= 4 ? (BoutBar - 4) % 8 : 8;
	if (CallBar < 3)
	{
		PlayCall(ArenaPitFightCall, CallBar * 6 + Unit, 1.7f, 0.8f, 1.0f, 0.03f);
	}
	if (BoutBar % 8 == 7 && Unit == 0)
	{
		AddVoice(ETimbre::TromboneFall, 0, 0.060f * 0.6f * Level(0, 0.0f), 6.0f * UnitSeconds, -0.30f, true);
	}
	if (BoutBar % 2 == 0 && Unit == 0)
	{
		AddVoice(ETimbre::Anvil, 0, 0.080f * 0.32f * (BoutBar == 0 ? 1.0f : 0.8f) * Level(0, 0.0f), 1.2f, 0.35f, false, ELayer::Ambient,
			0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (ArenaPitStick[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * ArenaPitStick[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (BoutBar % 4 == 0 && Unit == 0)
	{
		AddVoice(ETimbre::BassDrumLarge, 0, 0.080f * 0.55f * Level(0, 0.0f), 2.0f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}

// ---- Drums of the games ------------------------------------------------------------------------

// The tuned mallet toms' restless pattern, in eighths of the bar (halves fall between), and weights.
static constexpr float ArenaDrumsTomUnit[7] = {0.0f, 1.5f, 3.0f, 4.0f, 5.5f, 6.0f, 7.0f};
static constexpr float ArenaDrumsTomWeight[7] = {1.0f, 0.45f, 0.7f, 0.6f, 0.45f, 0.8f, 0.5f};
static constexpr float ArenaDrumsFrame[8] = {0.0f, 0.5f, 0.7f, 0.0f, 0.0f, 0.5f, 0.0f, 0.6f};
static constexpr float ArenaDrumsStick[8] = {1.0f, 0.0f, 0.7f, 0.0f, 0.9f, 0.0f, 0.7f, 0.0f};
static constexpr float ArenaDrumsMallet[8] = {0.0f, 0.0f, 0.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.9f};
static constexpr float ArenaDrumsStab[8] = {0.0f, 0.8f, 0.0f, 0.6f, 0.0f, 0.8f, 0.0f, 0.6f};
// The horns' off-beat stabs: D minor and its lowered-second E-flat major, a bar each.
static constexpr int32 ArenaDrumsMinor[3] = {0, 3, 7};
static constexpr int32 ArenaDrumsFlatTwo[3] = {1, 5, 8};
// The tuba's staccato riff on D: (eighth, interval, weight).
static constexpr int32 ArenaDrumsRiffUnit[6] = {0, 1, 3, 4, 6, 7};
static constexpr int32 ArenaDrumsRiffTone[6] = {0, 0, 1, 0, 3, 1};
static constexpr float ArenaDrumsRiffWeight[6] = {1.0f, 0.5f, 0.7f, 0.9f, 0.6f, 0.6f};
// The tuned toms sound their recorded F2 (nine semitones under the root).
static constexpr int32 ArenaDrumsTomTone = -9;

void FAcMusicRenderer::AddArenaDrums(uint64 Bar, int32 Unit, int32 BoutBar)
{
	// Original drum corps, 4/4 at quarter = 112 on eighths. The wait: two tuned mallet toms and a
	// frame drum interlock quietly; a muted horn calls a falling fifth from the far side every four
	// bars and an old trombone answers with an open D-A fifth. The bout: a snare roll opens it; then
	// giant stick and mallet drums, the large bass drum and the snare join the toms in a war pattern,
	// the horns stab D minor and E-flat on the off-beats over a tuba-staccato riff, and every fourth
	// bar the corps breaks for a beat on one great stroke.
	const FAcVenuePiece& Piece = AcArenaDrumsPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	const bool bBout = BoutBar >= 0;
	if (!bBout && Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const int32 BoutCycle = bBout && BoutBar > 0 ? (BoutBar - 1) % 4 : 0;
	const bool bBreak = bBout && BoutBar > 0 && BoutCycle == 3;
	const float Closing = !bBout && Position.bClosing && StatementBar >= 4 ? ArenaClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		const float Db = bBout ? ArenaFourFourUnitDb[AtUnit] + ArenaPhraseDb[BoutCycle]
			: GetAcVenueLevelDb(ArenaFourFourUnitDb, ArenaPhraseDb, AtUnit, StatementBar, Piece.StatementBars);
		return FMath::Pow(10.0f, (Db + AccentDb) / 20.0f) * (bBout ? 1.0f : ArenaDrumsWaitScale) * Closing * ArenaDrumsMakeUp;
	};
	constexpr float DrumSend = 2.0f;
	const float UnitSeconds = EighthSeconds();
	const auto Toms = [&](float Gain)
	{
		for (int32 Stroke = 0; Stroke < 7; ++Stroke)
		{
			if (FMath::FloorToInt32(ArenaDrumsTomUnit[Stroke]) == Unit)
			{
				const FHumanTouch Touch = GetHumanTouch(10 + Stroke, 0.005f, 0.10f);
				AddVoice(ETimbre::TomMalletTuned, ArenaDrumsTomTone, 0.080f * Gain * ArenaDrumsTomWeight[Stroke] * Level(Unit, 0.0f)
					* Touch.Lift, 0.5f, -0.20f, false, ELayer::Ambient,
					Touch.LateSeconds + (ArenaDrumsTomUnit[Stroke] - Unit) * UnitSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
			}
		}
	};

	if (!bBout)
	{
		const int32 Cycle = StatementBar % 4;
		// The muted horn's call, D4 falling to G3, in the second bar of every four.
		if (Cycle == 1 && (Unit == 0 || Unit == 3))
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::MutedHorn, Unit == 0 ? 12 : 5, 0.060f * 0.7f * Level(Unit, 0.0f) * Touch.Lift,
				ArenaNoteSeconds(Unit == 0 ? 3 : 5, UnitSeconds, 0.9f, 1.4f), 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.08f);
		}
		// The old trombone's open fifth in the third.
		if (Cycle == 2 && Unit == 0)
		{
			static constexpr int32 Fifth[2] = {0, 7};
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				AddVoice(ETimbre::OldTrombone, Fifth[Voice], 0.028f * 0.55f * Level(0, 0.0f), 8.0f * UnitSeconds * 0.9f,
					-0.30f + 0.12f * (Voice - 1), true, ELayer::Ambient, 0.02f * Voice, 0.25f);
			}
		}
		Toms(0.6f);
		if (ArenaDrumsFrame[Unit] > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.005f, 0.10f);
			AddVoice(ETimbre::FrameDrumSmall, 0, 0.080f * 0.5f * ArenaDrumsFrame[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.6f, 0.25f,
				false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	if (BoutBar == 0)
	{
		// The bout opens: a snare roll through the bar, sixteenths swelling.
		for (int32 Stroke = 0; Stroke < 2; ++Stroke)
		{
			const int32 Index = Unit * 2 + Stroke;
			AddVoice(ETimbre::SnareDrum, 0, 0.080f * 0.4f * (0.3f + 0.05f * Index) * Level(Unit, 0.0f), 0.2f, 0.20f, false,
				ELayer::Ambient, Stroke * 0.5f * UnitSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}

	// The horns' stabs, D minor and E-flat a bar each, opening on E-flat; the tuba's riff.
	if (ArenaDrumsStab[Unit] > 0.0f)
	{
		const int32* Chord = BoutCycle % 2 == 1 ? ArenaDrumsMinor : ArenaDrumsFlatTwo;
		const FHumanTouch Touch = GetHumanTouch(4, 0.005f, 0.10f);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			AddVoice(ETimbre::HornStaccato, Chord[Voice], 0.045f * ArenaDrumsStab[Unit] * Level(Unit, 0.0f) * Touch.Lift,
				0.7f * UnitSeconds, -0.20f, true, ELayer::Ambient, Touch.LateSeconds + 0.01f * Voice);
		}
	}
	for (int32 Hit = 0; Hit < 6; ++Hit)
	{
		if (ArenaDrumsRiffUnit[Hit] == Unit)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.005f, 0.08f);
			AddVoice(ETimbre::TubaStaccato, ArenaDrumsRiffTone[Hit], 0.045f * 0.8f * ArenaDrumsRiffWeight[Hit] * Level(Unit, 0.0f)
				* Touch.Lift, 0.8f * UnitSeconds, 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}
	if (BoutCycle == 0 && Unit == 0)
	{
		AddVoice(ETimbre::ClashCymbal, 0, 0.056f * 0.2f * (BoutBar == 1 ? 1.0f : 0.7f) * Level(0, 0.0f), 1.8f, -0.30f, false,
			ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (BoutCycle % 2 == 0 && Unit == 0)
	{
		AddVoice(ETimbre::BassDrumLarge, 0, 0.080f * 0.6f * Level(0, 0.0f), 1.8f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (bBreak)
	{
		if (Unit == 0)
		{
			AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * 1.2f * Level(0, 0.0f), 1.4f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		return;
	}
	Toms(0.7f);
	if (ArenaDrumsStick[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantStickDrum, 0, 0.080f * ArenaDrumsStick[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (ArenaDrumsMallet[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.005f, 0.08f);
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.080f * 0.8f * ArenaDrumsMallet[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.9f, 0.20f,
			false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	// The snare's off-beats, a ghost a sixteenth before the last.
	static constexpr float Snare[8] = {0.0f, 0.5f, 0.0f, 0.6f, 0.0f, 0.5f, 0.4f, 0.7f};
	if (Snare[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.004f, 0.12f);
		AddVoice(ETimbre::SnareDrum, 0, 0.048f * 0.3f * Snare[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.25f, 0.25f, false,
			ELayer::Ambient, Touch.LateSeconds + (Unit == 6 ? 0.5f * UnitSeconds : 0.0f), 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}
