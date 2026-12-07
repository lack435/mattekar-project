#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Math/UnrealMathUtility.h"

// The Wedding Hall (Music card 90): two pieces taking turns, the one score in a major key. The
// voluntary is the church wedding, the organ's tune with handbells an octave above it and
// tubular-bell peals ringing upward; the bell dance is the feast, an oboe's dance tune over
// pizzicato strings with hand chimes ringing its beats. Both are the listener-approved clips
// (out/handoffs/music-2026-10-07-scratch/wedding_clips.py, wedding_a3 with handbells and
// wedding_c), written against the default root (D3). A venue answers no danger, so the wedding
// never darkens.

static constexpr float WeddingClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// A change-ringing run on the tubular bells, one bell an eighth, D4 to D5 (D4 = 12).
static constexpr int32 WeddingPeal[8] = {12, 14, 16, 17, 19, 21, 23, 24};

// ---- The voluntary -----------------------------------------------------------------------------

namespace
{
	// How a voluntary statement plays: the bells (peals, then the handbells answering with the
	// tune's second half), the organ alone, the full texture (the organ with handbells an octave
	// above, a peal over the last bar), or the handbell choir carrying the tune over the organ.
	enum class EAcWeddingVoluntaryPart : uint8
	{
		Bells, Organ, Full, Choir
	};

	struct FAcWeddingVoluntaryStatement
	{
		EAcWeddingVoluntaryPart Part = EAcWeddingVoluntaryPart::Full;
		float Energy = 1.0f;
	};
}

// The tune, eight bars of eighths in 4/4, D4 = 12: D G Em A | D G A D.
static constexpr FAcLandscapeNote WeddingVoluntaryTune[] =
{
	{0, 12, 3}, {3, 16, 1}, {4, 19, 4},
	{8, 21, 2}, {10, 19, 2}, {12, 17, 2}, {14, 16, 2},
	{16, 14, 2}, {18, 16, 1}, {19, 17, 1}, {20, 19, 4},
	{24, 24, 3}, {27, 23, 1}, {28, 21, 2}, {30, 19, 2},
	{32, 24, 4}, {36, 19, 2}, {38, 21, 2},
	{40, 17, 3}, {43, 19, 1}, {44, 21, 2}, {46, 17, 2},
	{48, 16, 2}, {50, 14, 2}, {52, 19, 2}, {54, 11, 2},
	{56, 12, 8}
};
// The organ's chord each bar, lightly voiced (an unused slot repeats the top note). Bar 4 is an
// open A fifth, so the tune's D5 over it is a suspension rather than a rub against C#.
static constexpr int32 WeddingVoluntaryChords[8][3] =
{
	{0, 4, 7}, {0, 5, 9}, {2, 5, 9}, {2, 7, 7}, {0, 4, 7}, {0, 5, 9}, {-1, 2, 7}, {0, 4, 7}
};
static constexpr int32 WeddingVoluntaryChordNotes[8] = {3, 3, 3, 2, 3, 3, 3, 3};
static constexpr int32 WeddingVoluntaryPedal[8] = {-12, -7, -10, -5, -12, -7, -5, -12};
static constexpr float WeddingVoluntaryChordBeat[8] = {1.0f, 0.0f, 0.6f, 0.0f, 0.85f, 0.0f, 0.6f, 0.0f};
static constexpr float WeddingVoluntaryUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float WeddingVoluntaryPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};

static constexpr FAcWeddingVoluntaryStatement WeddingVoluntaryPlan[10] =
{
	{EAcWeddingVoluntaryPart::Bells, 0.90f},
	{EAcWeddingVoluntaryPart::Organ, 0.93f},
	{EAcWeddingVoluntaryPart::Full, 1.00f},
	{EAcWeddingVoluntaryPart::Choir, 0.85f},
	{EAcWeddingVoluntaryPart::Full, 0.97f},
	{EAcWeddingVoluntaryPart::Bells, 0.90f},
	{EAcWeddingVoluntaryPart::Organ, 0.95f},
	{EAcWeddingVoluntaryPart::Full, 1.00f},
	{EAcWeddingVoluntaryPart::Choir, 0.87f},
	{EAcWeddingVoluntaryPart::Full, 1.00f}
};

// ---- The bell dance ----------------------------------------------------------------------------

namespace
{
	// How a bell-dance statement plays: the oboe over the band, the oboe with hand chimes ringing
	// its beats over a viola pad and a busier tambourine, or the tune plucked on the violins while
	// the oboe rests.
	enum class EAcWeddingBellDancePart : uint8
	{
		Plain, Bells, Pizzicato
	};

	struct FAcWeddingBellDanceStatement
	{
		EAcWeddingBellDancePart Part = EAcWeddingBellDancePart::Plain;
		float Energy = 1.0f;
	};
}

// The dance tune, eight bars of eighths in 4/4, D4 = 12: D G A D | D G A D.
static constexpr FAcLandscapeNote WeddingBellDanceTune[] =
{
	{0, 12, 1}, {1, 16, 1}, {2, 19, 2}, {4, 19, 1}, {5, 21, 1}, {6, 19, 2},
	{8, 17, 1}, {9, 21, 1}, {10, 24, 2}, {12, 21, 2}, {14, 17, 2},
	{16, 14, 1}, {17, 19, 1}, {18, 23, 2}, {20, 21, 1}, {21, 19, 1}, {22, 17, 2},
	{24, 16, 2}, {26, 14, 2}, {28, 12, 4},
	{32, 19, 1}, {33, 24, 1}, {34, 28, 2}, {36, 26, 1}, {37, 24, 1}, {38, 21, 2},
	{40, 17, 2}, {42, 21, 1}, {43, 19, 1}, {44, 17, 2}, {46, 16, 2},
	{48, 14, 1}, {49, 16, 1}, {50, 19, 2}, {52, 11, 2}, {54, 14, 2},
	{56, 12, 6}
};
// D G A D each four bars: the pizzicato violins' off-beat chords, the viola pad and the bass root.
static constexpr int32 WeddingBellDanceChop[4][3] = {{7, 12, 16}, {9, 12, 17}, {7, 11, 14}, {7, 12, 16}};
static constexpr int32 WeddingBellDancePad[4][2] = {{4, 7}, {5, 9}, {2, 7}, {4, 7}};
static constexpr int32 WeddingBellDanceRoots[4] = {-12, -7, -5, -12};
// The harpsichord's running broken chord, an eighth at a time: D from D3, G from G2, A from A2.
static constexpr int32 WeddingBellDanceRun[4][8] =
{
	{0, 7, 12, 16, 12, 7, 12, 7}, {-7, 0, 5, 9, 5, 0, 5, 0}, {-5, 2, 7, 11, 7, 2, 7, 2}, {0, 7, 12, 16, 12, 7, 12, 7}
};
static constexpr float WeddingBellDanceUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float WeddingBellDancePhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};

static constexpr FAcWeddingBellDanceStatement WeddingBellDancePlan[11] =
{
	{EAcWeddingBellDancePart::Plain, 0.90f},
	{EAcWeddingBellDancePart::Bells, 0.97f},
	{EAcWeddingBellDancePart::Plain, 0.93f},
	{EAcWeddingBellDancePart::Bells, 1.00f},
	{EAcWeddingBellDancePart::Pizzicato, 0.85f},
	{EAcWeddingBellDancePart::Plain, 0.95f},
	{EAcWeddingBellDancePart::Bells, 1.00f},
	{EAcWeddingBellDancePart::Pizzicato, 0.87f},
	{EAcWeddingBellDancePart::Plain, 0.95f},
	{EAcWeddingBellDancePart::Bells, 1.00f},
	{EAcWeddingBellDancePart::Bells, 0.97f}
};

void FAcMusicRenderer::AddWeddingScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddWeddingVoluntary(Bar, Unit);
	}
	else
	{
		AddWeddingBellDance(Bar, Unit);
	}
}

void FAcMusicRenderer::AddWeddingVoluntary(uint64 Bar, int32 Unit)
{
	// Original voluntary in D major, 4/4 at quarter = 112 on eighths. The organ states the tune
	// over its own chords pulsing on the beats and a detached pedal on 1 and 3; handbells double it
	// an octave up; tubular bells peal upward from D4 to D5; a frame drum walks, and a tambourine
	// joins the second half of the full statements.
	const FAcVenuePiece& Piece = AcWeddingVoluntaryPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcWeddingVoluntaryStatement& Plan = WeddingVoluntaryPlan[FMath::Clamp(Position.Statement, 0, Piece.Statements - 1)];
	const float Closing = Position.bClosing && StatementBar >= 4 ? WeddingClosingFade[StatementBar - 4] : 1.0f;
	const bool bEnding = Position.bClosing && StatementBar == 7;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(WeddingVoluntaryUnitDb, WeddingVoluntaryPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.15f;
	};
	constexpr float DrumSend = 2.0f;
	const bool bBells = Plan.Part == EAcWeddingVoluntaryPart::Bells;
	const bool bChoir = Plan.Part == EAcWeddingVoluntaryPart::Choir;
	const bool bFull = Plan.Part == EAcWeddingVoluntaryPart::Full;

	// The tune: the organ's, but the handbells' alone in the choir and in the bells' answer (the
	// second half of a bells statement).
	const bool bOrganTune = Plan.Part == EAcWeddingVoluntaryPart::Organ || bFull;
	const bool bHandbellTune = bChoir || (bBells && StatementBar >= 4);
	const int32 TuneStep = StatementBar * 8 + Unit;
	for (const FAcLandscapeNote& Note : WeddingVoluntaryTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 24 ? 1.5f : 0.0f;
		const float Seconds = Note.Eighths * EighthSeconds();
		if (bOrganTune)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.06f);
			AddVoice(ETimbre::Organ, Note.Semitones, 0.060f * Level(Unit, Accent) * Touch.Lift, Seconds * 0.85f, 0.0f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.04f);
		}
		// Handbells are damped as the next one rings: the note holds short of its length and the
		// bell's own ring carries it on (left to ring, the stepwise notes rubbed).
		const float BellSeconds = FMath::Max(0.12f, Seconds * 0.95f - 0.4f);
		if (bFull)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.006f, 0.10f);
			AddVoice(ETimbre::HandChimes, Note.Semitones + 12, 0.030f * Level(Unit, Accent) * Touch.Lift, BellSeconds, 0.30f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		if (bHandbellTune)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.10f);
			AddVoice(ETimbre::HandChimes, Note.Semitones, 0.060f * Level(Unit, Accent) * Touch.Lift, BellSeconds, 0.15f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	// The peals: twice to open a bells statement, and over the last bar of a bells or full one.
	const bool bPeal = (bBells && (StatementBar == 0 || StatementBar == 2)) || ((bBells || bFull) && StatementBar == 7);
	if (bPeal)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.12f);
		AddVoice(ETimbre::TubularBells2, WeddingPeal[Unit], 0.040f * (Unit == 0 ? 1.0f : 0.8f) * Closing * Touch.Lift, 1.6f,
			0.20f + 0.10f * (Unit % 3 - 1), true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The organ's chords on the beats, lighter under the choir; the closing bar holds a full D.
	const float ChordScale = bChoir ? 0.7f : 1.0f;
	if (bEnding)
	{
		if (Unit == 0)
		{
			static constexpr int32 FinalChord[4] = {0, 7, 12, 16};
			for (int32 Voice = 0; Voice < 4; ++Voice)
			{
				AddVoice(ETimbre::Organ, FinalChord[Voice], 0.018f * Level(0, 0.0f), 7.5f * EighthSeconds(), -0.20f + 0.13f * Voice, true,
					ELayer::Ambient, 0.01f * Voice, 0.05f);
			}
			AddVoice(ETimbre::Organ, -12, 0.034f * Level(0, 0.0f), 7.5f * EighthSeconds(), 0.05f, true);
		}
	}
	else
	{
		if (WeddingVoluntaryChordBeat[Unit] > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.005f, 0.08f);
			for (int32 Voice = 0; Voice < WeddingVoluntaryChordNotes[StatementBar]; ++Voice)
			{
				AddVoice(ETimbre::Organ, WeddingVoluntaryChords[StatementBar][Voice], 0.016f * ChordScale * WeddingVoluntaryChordBeat[Unit]
					* Level(Unit, 0.0f) * Touch.Lift, 1.5f * EighthSeconds(), -0.20f + 0.10f * Voice, true, ELayer::Ambient,
					Touch.LateSeconds + 0.01f * Voice);
			}
		}
		// The pedal, detached, on 1 and 3.
		if (Unit == 0 || Unit == 4)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.08f);
			AddVoice(ETimbre::Organ, WeddingVoluntaryPedal[StatementBar], 0.032f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f)
				* Touch.Lift, 2.5f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// The frame drum on 1 and 3 (the bells open without it, the choir keeps only the 1); the
	// tambourine on 2 and 4 through the second half of a full statement.
	const bool bDrum = !(bBells && StatementBar < 4) && !bEnding && (!bChoir || Unit == 0);
	if (bDrum && (Unit == 0 || Unit == 4))
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.005f, 0.10f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.030f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bFull && StatementBar >= 4 && !bEnding && (Unit == 2 || Unit == 6))
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.005f, 0.12f);
		AddVoice(ETimbre::Tambourine, 0, 0.010f * Level(Unit, 0.0f) * Touch.Lift, 0.25f, 0.35f, false, ELayer::Ambient,
			Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddWeddingBellDance(uint64 Bar, int32 Unit)
{
	// Original bell dance in D major, 4/4 at quarter = 120 on eighths. An oboe plays the dance tune
	// over pizzicato-violin chords on the off-beats and a detached pizzicato bass on the 1 that picks
	// up into each phrase end; in the bells statements hand chimes ring the tune's beat notes an
	// octave up over a viola pad and the tambourine fills in; in the pizzicato statements the violins
	// pluck the tune while the oboe rests. Under it all a harpsichord runs the chord in eighths; a
	// frame drum on 1 and 3 with a skip into each, the tambourine on 2 and 4, a triangle at each
	// phrase end.
	const FAcVenuePiece& Piece = AcWeddingBellDancePiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcWeddingBellDanceStatement& Plan = WeddingBellDancePlan[FMath::Clamp(Position.Statement, 0, Piece.Statements - 1)];
	const float Closing = Position.bClosing && StatementBar >= 4 ? WeddingClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(WeddingBellDanceUnitDb, WeddingBellDancePhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.12f;
	};
	constexpr float DrumSend = 2.0f;
	const bool bBells = Plan.Part == EAcWeddingBellDancePart::Bells;
	const bool bPizzicato = Plan.Part == EAcWeddingBellDancePart::Pizzicato;
	const int32 Chord = StatementBar % 4;
	const bool bPhraseEnd = Chord == 3;

	const int32 TuneStep = StatementBar * 8 + Unit;
	for (const FAcLandscapeNote& Note : WeddingBellDanceTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 24 ? 1.5f : 0.0f;
		if (bPizzicato)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.10f);
			AddVoice(ETimbre::ViolinPizzicato, Note.Semitones, 0.060f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds(),
				0.10f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else
		{
			// The oboe leaves room between its notes; a long note still ends early.
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			const float Seconds = FMath::Min(Note.Eighths * EighthSeconds() * 0.8f, Note.Eighths >= 6 ? 1.2f : 0.6f);
			AddVoice(ETimbre::Oboe, Note.Semitones, 0.050f * Level(Unit, Accent) * Touch.Lift, Seconds, 0.0f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.015f);
		}
		// The hand chimes ring the notes that fall on a beat, an octave up.
		if (bBells && Note.Step % 2 == 0)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.006f, 0.12f);
			AddVoice(ETimbre::HandChimes, Note.Semitones + 12, 0.020f * Level(Unit, Accent) * Touch.Lift, 2.0f * EighthSeconds(), 0.35f,
				true, ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	// The pizzicato violins' off-beat chords (not under the plucked tune).
	if (!bPizzicato && (Unit == 2 || Unit == 6))
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.10f);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			AddVoice(ETimbre::ViolinPizzicato, WeddingBellDanceChop[Chord][Voice], 0.022f * 0.8f * Level(Unit, 0.0f) * Touch.Lift,
				0.8f * EighthSeconds(), -0.30f, true, ELayer::Ambient, Touch.LateSeconds + 0.012f * Voice);
		}
	}
	// The bass: a detached root on the 1, and a pick-up (the fifth, then a step) into each phrase end.
	const int32 Root = WeddingBellDanceRoots[Chord];
	if (Unit == 0 || (bPhraseEnd && Unit >= 6))
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.08f);
		const int32 Tone = Unit == 0 ? Root : Unit == 6 ? Root + 7 : Root + 2;
		const float Weight = Unit == 0 ? 1.0f : Unit == 6 ? 0.6f : 0.5f;
		AddVoice(ETimbre::ContrabassPizzicato, Tone, 0.055f * Weight * Level(Unit, 0.0f) * Touch.Lift,
			(Unit == 0 ? 1.5f : 0.8f) * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// The viola pad under the bells, a bar at a time.
	if (bBells && Unit == 0)
	{
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			AddVoice(ETimbre::ViolaSection, WeddingBellDancePad[Chord][Voice], 0.010f * Level(0, 0.0f), 7.6f * EighthSeconds(),
				0.25f, true, ELayer::Ambient, 0.02f * Voice, 0.4f);
		}
	}

	// The drive (after the listener's "could be a bit more upbeat"): a harpsichord running the chord
	// in eighths under everything.
	{
		const FHumanTouch Touch = GetHumanTouch(9, 0.005f, 0.10f);
		AddVoice(ETimbre::Harpsichord, WeddingBellDanceRun[Chord][Unit], 0.050f * (Unit % 2 == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f)
			* Touch.Lift, 0.6f * EighthSeconds(), -0.15f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The frame drum on 1 and 3, with a skip into each; the tambourine on 2 and 4 and lightly on the
	// off-beats between, fuller under the bells; the triangle at each phrase end.
	const float FrameDrum = Unit == 0 ? 1.0f : Unit == 4 ? 0.7f : Unit == 3 ? 0.35f : Unit == 7 ? 0.45f : 0.0f;
	if (FrameDrum > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.005f, 0.10f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.050f * FrameDrum * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.12f);
		AddVoice(ETimbre::Tambourine, 0, 0.011f * 0.8f * Level(Unit, 0.0f) * Touch.Lift, 0.25f, 0.35f, false, ELayer::Ambient,
			Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	else if (Unit % 2 == 1)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.004f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.007f * (Unit == 7 ? 0.45f : 0.4f) * (bBells ? 1.0f : 0.8f) * Level(Unit, 0.0f) * Touch.Lift,
			0.2f, 0.40f, false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bPhraseEnd && Unit == 7)
	{
		AddVoice(ETimbre::Triangle, 0, 0.012f * 0.7f * Level(Unit, 0.0f), 1.0f, -0.40f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}
