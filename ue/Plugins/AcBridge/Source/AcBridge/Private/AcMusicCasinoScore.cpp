#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The casinos (Music card 84), Yaraq's, Holtburg's and Shoushi's alike: two pieces in D minor
// taking turns, a gypsy-jazz swing and a tango of chance. Written against the default root (D3)
// like every score. A venue answers no danger, so the band plays full and never darkens.

static constexpr float CasinoClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// ---- The swing ---------------------------------------------------------------------------------

// Each sixteen-bar statement: the A part (bars 0-7), then the B part (bars 8-15), on swung
// eighths, with chromatic approaches (the leading C-sharp, the passing B and G-sharp).
static constexpr FAcLandscapeNote SwingPartA[] =
{
	{2, 19, 1}, {3, 24, 1}, {4, 27, 2}, {6, 26, 1}, {7, 24, 1},
	{8, 23, 3}, {11, 24, 1}, {12, 19, 4},
	{16, 17, 1}, {17, 19, 1}, {18, 20, 1}, {19, 24, 1}, {20, 26, 2}, {22, 24, 2},
	{24, 15, 3}, {27, 14, 1}, {28, 12, 4},
	{32, 11, 1}, {33, 14, 1}, {34, 17, 1}, {35, 20, 1}, {36, 19, 2}, {38, 17, 1}, {39, 14, 1},
	{40, 15, 1}, {41, 14, 1}, {42, 11, 2}, {44, 7, 4},
	{48, 12, 1}, {49, 15, 1}, {50, 19, 1}, {51, 21, 1}, {52, 24, 2}, {54, 23, 1}, {55, 24, 1},
	{56, 19, 6}
};
static constexpr FAcLandscapeNote SwingPartB[] =
{
	{0, 24, 3}, {3, 20, 1}, {4, 17, 2}, {6, 14, 2},
	{8, 12, 1}, {9, 14, 1}, {10, 17, 1}, {11, 20, 1}, {12, 24, 4},
	{16, 27, 3}, {19, 26, 1}, {20, 24, 2}, {22, 19, 2},
	{24, 21, 2}, {26, 19, 1}, {27, 15, 1}, {28, 12, 4},
	{32, 18, 1}, {33, 21, 1}, {34, 24, 1}, {35, 26, 1}, {36, 24, 2}, {38, 21, 2},
	{40, 23, 2}, {42, 19, 1}, {43, 20, 1}, {44, 19, 2}, {46, 17, 1}, {47, 14, 1},
	{48, 15, 2}, {50, 19, 2}, {52, 24, 2}, {54, 27, 2},
	{56, 24, 6}
};

namespace
{
	// One chord of the casinos' bands: the guitar's (or the piano's) four tones, and the bass's
	// root and fifth, as semitones from D3.
	struct FAcCasinoChord
	{
		int32 Tones[4];
		int32 Root;
		int32 Fifth;
	};
}
static constexpr FAcCasinoChord CasinoDm6{{0, 7, 9, 15}, -12, -5};
static constexpr FAcCasinoChord CasinoGm6{{5, 8, 12, 14}, -7, 0};
static constexpr FAcCasinoChord CasinoA7{{-5, 5, 11, 14}, -5, 2};
static constexpr FAcCasinoChord CasinoE7{{2, 6, 12, 14}, -10, -3};
// Dm6 Dm6 Gm6 Dm6 A7 A7 Dm6 Dm6 | Gm6 Gm6 Dm6 Dm6 E7 A7 Dm6 Dm6.
static const FAcCasinoChord* const SwingHarmony[16] =
{
	&CasinoDm6, &CasinoDm6, &CasinoGm6, &CasinoDm6, &CasinoA7, &CasinoA7, &CasinoDm6, &CasinoDm6,
	&CasinoGm6, &CasinoGm6, &CasinoDm6, &CasinoDm6, &CasinoE7, &CasinoA7, &CasinoDm6, &CasinoDm6
};
static constexpr float SwingUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.5f, -3.0f, -1.5f, -3.0f};
static constexpr float SwingPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};

// Seven statements. bAnswer gives the A part to the guitar and the B part to the fiddle;
// bInterlude leaves the guitar alone on the tune over the bass; bFull has guitar and fiddle play
// the A part an octave apart; bDescant adds a second fiddle a sixth below the long notes.
static const FAcLandscapeStatement& GetSwingStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[7] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, false, true, 0.95f},
		{true, false, true, false, 1.00f},
		{false, false, true, true, 1.00f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 6)];
}

// ---- The tango ---------------------------------------------------------------------------------

// Each eight-bar statement: the A part (bars 0-3), then the B part (bars 4-7), on sixteenths, in
// D harmonic minor.
static constexpr FAcLandscapeNote TangoPartA[] =
{
	{0, 19, 6}, {6, 20, 2}, {8, 19, 4}, {12, 15, 2}, {14, 14, 2},
	{16, 11, 8}, {24, 12, 2}, {26, 14, 2}, {28, 15, 2}, {30, 17, 2},
	{32, 19, 3}, {35, 17, 1}, {36, 15, 2}, {38, 14, 2}, {40, 11, 4}, {44, 14, 4},
	{48, 12, 12}, {60, 19, 2}, {62, 20, 2}
};
static constexpr FAcLandscapeNote TangoPartB[] =
{
	{0, 24, 6}, {6, 22, 2}, {8, 20, 4}, {12, 19, 2}, {14, 17, 2},
	{16, 15, 6}, {22, 19, 2}, {24, 24, 8},
	{32, 18, 3}, {35, 21, 1}, {36, 24, 4}, {40, 23, 3}, {43, 20, 1}, {44, 19, 4},
	{48, 15, 2}, {50, 14, 2}, {52, 12, 12}
};
static constexpr FAcCasinoChord TangoDm{{0, 3, 7, 12}, -12, -5};
static constexpr FAcCasinoChord TangoA7{{-1, 2, 5, 7}, -5, 2};
static constexpr FAcCasinoChord TangoGm{{0, 5, 8, 12}, -7, 0};
static constexpr FAcCasinoChord TangoE7{{0, 2, 6, 9}, -10, -3};
// Dm A7 A7 Dm | Gm Dm E7 Dm.
static const FAcCasinoChord* const TangoHarmony[8] = {&TangoDm, &TangoA7, &TangoA7, &TangoDm, &TangoGm, &TangoDm, &TangoE7, &TangoDm};
// The accordion's answers under the A part in the descants: two short chord tones a bar.
static constexpr int32 TangoAnswer[4] = {15, 23, 26, 24};
static constexpr float TangoUnitDb[16] =
{
	0.0f, -4.0f, -3.0f, -4.0f, -2.0f, -4.0f, -1.5f, -4.0f, -0.5f, -4.0f, -3.0f, -4.0f, -1.5f, -4.0f, -2.5f, -4.0f
};
static constexpr float TangoPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};

// Ten statements. bAnswer gives the A part to the accordion, detached, and the B part to the
// violin; bInterlude leaves the piano alone on the tune over the bass; bFull has violin and
// accordion play the A part together and the snare tap every bar's push; bDescant adds the
// accordion's short answers under the A part.
static const FAcLandscapeStatement& GetTangoStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[10] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, false, true, 0.95f},
		{true, false, false, false, 0.95f},
		{false, false, true, true, 1.00f},
		{true, false, true, false, 1.00f},
		{false, false, false, false, 0.92f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 9)];
}

void FAcMusicRenderer::AddCasinoScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddCasinoSwing(Bar, Unit);
	}
	else
	{
		AddCasinoTango(Bar, Unit);
	}
}

void FAcMusicRenderer::AddCasinoSwing(uint64 Bar, int32 Unit)
{
	// Original "House Edge", a casino's gypsy-jazz swing: a fiddle (the forte violin) plays a
	// D minor tune with chromatic approaches over a nylon guitar's la pompe (bass-ish strokes on
	// one and three, the chord snapped on two and four, ghosted between) and a pizzicato bass on
	// the two-feel. No drums, as the style has none: the guitar is the drum. 4/4 at quarter = 144
	// on swung eighths.
	const FAcVenuePiece& Piece = AcCasinoSwingPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetSwingStatement(Position.Statement);
	const bool bPartB = StatementBar >= 8;
	const float Closing = Position.bClosing && StatementBar >= 12 ? CasinoClosingFade[StatementBar - 12] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(SwingUnitDb, SwingPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 0.90f;
	};
	// The swing: each beat's second eighth falls a third of an eighth late.
	const float Swing = Unit % 2 == 1 ? EighthSeconds() / 3.0f : 0.0f;
	const FAcCasinoChord& Chord = *SwingHarmony[StatementBar];

	const bool bGuitarSings = Plan.bInterlude || (!bPartB && (Plan.bAnswer || Plan.bFull));
	const bool bFiddleSings = !Plan.bInterlude && (bPartB || !Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = (StatementBar % 8) * 8 + Unit;
	for (const FAcLandscapeNote& Note : bPartB ? TArrayView<const FAcLandscapeNote>(SwingPartB)
		: TArrayView<const FAcLandscapeNote>(SwingPartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 24 ? 1.5f : 0.0f;
		const float Together = bGuitarSings && bFiddleSings ? 0.8f : 1.0f;
		const float Seconds = Note.Eighths * EighthSeconds();
		if (bFiddleSings)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::ViolinForte, Note.Semitones, 0.12f * Together * Level(Unit, Accent) * Touch.Lift, Seconds * 0.85f, 0.10f,
				true, ELayer::Ambient, Swing + Touch.LateSeconds, 0.02f);
			if (Plan.bDescant && Note.Eighths >= 2)
			{
				AddVoice(ETimbre::Violin, Note.Semitones - 9, 0.05f * Level(Unit, 0.0f) * Touch.Lift, Seconds * 0.8f, 0.35f, true,
					ELayer::Ambient, Swing + Touch.LateSeconds + 0.02f, 0.05f);
			}
		}
		if (bGuitarSings)
		{
			// The guitar's lead an octave down where the fiddle also plays.
			const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
			AddVoice(ETimbre::ClassicalGuitar, Note.Semitones - (bFiddleSings ? 12 : 0), 0.08f * Together * Level(Unit, Accent) * Touch.Lift,
				Seconds * 0.8f + 0.3f, -0.15f, true, ELayer::Ambient, Swing + Touch.LateSeconds);
		}
		break;
	}

	// La pompe: the chord on every beat, short, the bass-ish strokes on one and three lighter
	// than the snapped two and four, a ghost before two and four.
	static constexpr float Pompe[8] = {0.7f, 0.0f, 1.0f, 0.25f, 0.7f, 0.0f, 1.0f, 0.25f};
	if (Pompe[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.10f);
		const float Length = (Unit % 2 == 1 ? 0.3f : 0.6f) * EighthSeconds();
		for (int32 String = 0; String < 4; ++String)
		{
			AddVoice(ETimbre::ClassicalGuitar, Chord.Tones[String], 0.020f * Pompe[Unit] * Level(Unit - Unit % 2, 0.0f) * Touch.Lift,
				Length, -0.35f, true, ELayer::Ambient, Swing + Touch.LateSeconds + 0.008f * String);
		}
	}
	// The bass's two-feel: the root on one, the fifth on three.
	if (Unit == 0 || Unit == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Unit == 0 ? Chord.Root : Chord.Fifth,
			0.038f * (Unit == 0 ? 1.0f : 0.8f) * Level(Unit, 0.0f) * Touch.Lift, 3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient,
			Touch.LateSeconds);
	}
}

void FAcMusicRenderer::AddCasinoTango(uint64 Bar, int32 Unit)
{
	// Original "The Last Card", a casino's tango of chance: a tango violin (the forte violin,
	// marcato and detached, its long notes cut to about a beat) leads a D harmonic-minor tune over
	// an upright piano's marcato stabs on the four beats (the 3-3-2 push closing each part) and
	// a pizzicato bass on the habanera, a soft snare tap on the push, the hand drum under the
	// beats. The button accordion answers in short chord tones. 4/4 at quarter = 112 on
	// sixteenths.
	const FAcVenuePiece& Piece = AcCasinoTangoPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetTangoStatement(Position.Statement);
	const bool bPartB = StatementBar >= 4;
	const bool bPush = StatementBar % 4 == 3 || (Plan.bFull && StatementBar % 2 == 1);
	const float Closing = Position.bClosing && StatementBar >= 4 ? CasinoClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(TangoUnitDb, TangoPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 1.08f;
	};
	constexpr float DrumSend = 2.0f;
	const FAcCasinoChord& Chord = *TangoHarmony[StatementBar];

	const bool bViolinSings = !Plan.bInterlude && (bPartB || !Plan.bAnswer || Plan.bFull);
	const bool bAccordionSings = !Plan.bInterlude && !bPartB && (Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = (StatementBar % 4) * 16 + Unit;
	for (const FAcLandscapeNote& Note : bPartB ? TArrayView<const FAcLandscapeNote>(TangoPartB)
		: TArrayView<const FAcLandscapeNote>(TangoPartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 24 ? 1.5f : 0.0f;
		const float Together = bViolinSings && bAccordionSings ? 0.8f : 1.0f;
		// Detached: a note ends early, a long one after about a beat, a phrase's last a little later.
		const float Written = Note.Eighths * EighthSeconds();
		const float Seconds = FMath::Min(Written * 0.65f, Note.Eighths >= 8 ? 0.9f : 0.45f);
		if (bViolinSings)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::ViolinForte, Note.Semitones, 0.12f * Together * Level(Unit, Accent) * Touch.Lift, Seconds, 0.10f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.012f);
		}
		if (bAccordionSings)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.08f);
			AddVoice(ETimbre::ButtonAccordion, Note.Semitones, 0.075f * Together * Level(Unit, Accent) * Touch.Lift,
				FMath::Min(Written * 0.6f, Note.Eighths >= 8 ? 0.76f : 0.38f), -0.25f, true, ELayer::Ambient, Touch.LateSeconds, 0.015f);
		}
		if (Plan.bInterlude)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.08f);
			AddVoice(ETimbre::Piano, Note.Semitones, 0.075f * Level(Unit, Accent) * Touch.Lift, Seconds + 0.2f, 0.05f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}
	// The accordion's answers under the A part: two short chord tones a bar.
	if (Plan.bDescant && !bPartB && (Unit == 0 || Unit == 8))
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.008f, 0.10f);
		AddVoice(ETimbre::ButtonAccordion, TangoAnswer[StatementBar], 0.040f * Level(Unit, 0.0f) * Touch.Lift, 0.3f, -0.35f, true,
			ELayer::Ambient, Touch.LateSeconds, 0.015f);
	}

	// The piano's stabs: marcato on the four beats, or the 3-3-2 push closing each part.
	static constexpr float Marcato[16] = {1.0f, 0, 0, 0, 0.7f, 0, 0, 0, 0.9f, 0, 0, 0, 0.7f, 0, 0, 0};
	static constexpr float PushStabs[16] = {1.0f, 0, 0, 0, 0, 0, 0.9f, 0, 0, 0, 0, 0, 0.9f, 0, 0, 0};
	const float Stab = (bPush ? PushStabs : Marcato)[Unit];
	if (Stab > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.10f);
		for (int32 Tone = 0; Tone < 4; ++Tone)
		{
			AddVoice(ETimbre::Piano, Chord.Tones[Tone], 0.030f * Stab * Level(Unit - Unit % 4, 0.0f) * Touch.Lift,
				(bPush ? 2.0f : 1.5f) * EighthSeconds(), -0.30f, true, ELayer::Ambient, Touch.LateSeconds + 0.006f * Tone);
		}
		if (bPush && !Plan.bInterlude)
		{
			AddVoice(ETimbre::SnareTap, 0, 0.018f * Stab * Level(0, 0.0f) * Touch.Lift, 0.2f, 0.25f, false, ELayer::Ambient,
				Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
	// The habanera in the bass: the root, the fifth a dotted eighth later and again on the third
	// beat, the root on the fourth.
	static constexpr int32 Habanera[16] = {1, 0, 0, 0, 0, 0, 2, 0, 2, 0, 0, 0, 1, 0, 0, 0};
	static constexpr float HabaneraWeight[16] = {1.0f, 0, 0, 0, 0, 0, 0.75f, 0, 0.8f, 0, 0, 0, 0.7f, 0, 0, 0};
	if (Habanera[Unit] > 0)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.006f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Habanera[Unit] == 1 ? Chord.Root : Chord.Fifth,
			0.038f * HabaneraWeight[Unit] * Level(Unit - Unit % 4, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), 0.05f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (!Plan.bInterlude && (Unit == 0 || Unit == 8))
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, (Unit == 0 ? 0.028f : 0.017f) * Level(0, 0.0f) * Touch.Lift, 0.8f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}
