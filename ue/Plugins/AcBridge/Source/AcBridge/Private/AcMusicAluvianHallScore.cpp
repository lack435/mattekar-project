#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Aluvian meeting hall (Music card 86): two pieces taking turns, a brass intrada in D
// Mixolydian and a minuet in D Lydian, civic and bright where the taverns dance. Both come home
// without a dominant: the intrada from C to D, the minuet from E to D. Written against the default
// root (D3) like every score. A venue answers no danger, so the hall never darkens.

static constexpr float AluvianHallClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// ---- The intrada -------------------------------------------------------------------------------

// Each eight-bar statement: the horn's A part (bars 0-3) low, then the trumpet's B part (bars 4-7)
// with the horn an octave below it, on eighths.
static constexpr FAcLandscapeNote AluvianIntradaPartA[] =
{
	{0, 0, 4}, {4, 7, 2}, {6, 5, 2},
	{8, 4, 2}, {10, 5, 2}, {12, 7, 4},
	{16, 9, 2}, {18, 7, 2}, {20, 5, 2}, {22, 4, 2},
	{24, 5, 2}, {26, 2, 2}, {28, 7, 4}
};
static constexpr FAcLandscapeNote AluvianIntradaPartB[] =
{
	{0, 19, 4}, {4, 22, 2}, {6, 21, 2},
	{8, 19, 4}, {12, 17, 2}, {14, 19, 2},
	{16, 16, 2}, {18, 17, 2}, {20, 19, 2}, {22, 22, 2},
	{24, 22, 6}, {30, 21, 2}
};
// The closing statement's last bar: the trumpet comes home from C to A over the C chord turning
// to D, the horn beneath it from C to D.
static constexpr FAcLandscapeNote AluvianIntradaEnding[] = {{24, 22, 4}, {28, 19, 4}};
static constexpr FAcLandscapeNote AluvianIntradaEndingBelow[] = {{24, 10, 4}, {28, 0, 4}};
// The trombones' chord a bar: D D G Am | Am D D C, voiced in the sackbuts' range, and the tuba's
// root under each.
static constexpr int32 AluvianIntradaChord[8] = {0, 0, 1, 2, 2, 0, 0, 3};
static constexpr int32 AluvianIntradaVoicing[4][4] =
{
	{-12, -5, 0, 4}, {-7, -3, 0, 5}, {-5, -2, 2, 2}, {-14, -7, -2, 2}
};
static constexpr int32 AluvianIntradaTuba[4] = {-12, -7, -5, -2};
// The horn's held tones under the trumpet in the descants: E, F#, A, F#... under Am D D C.
static constexpr int32 AluvianIntradaDescant[4] = {2, 4, 7, 4};
static constexpr float AluvianIntradaUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float AluvianIntradaPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The tabor drives on the eighths into each beat: 1, and-2, 3, and-4.
static constexpr float AluvianIntradaTabor[8] = {1.0f, 0.0f, 0.5f, 0.4f, 0.75f, 0.0f, 0.55f, 0.45f};

// Ten statements. bAnswer swaps the parts (the trumpet states A, the horn answers B low);
// bInterlude rests the drums and leaves the horn alone over the trombones; bFull has horn and
// trumpet play A together in octaves; bDescant has the horn hold chord tones under the trumpet's B
// instead of doubling it.
static const FAcLandscapeStatement& GetAluvianIntradaStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[10] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, true, false, 0.95f},
		{true, false, false, true, 0.95f},
		{false, false, false, false, 0.92f},
		{false, true, false, false, 0.82f},
		{false, false, true, true, 1.00f},
		{false, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 9)];
}

// ---- The minuet --------------------------------------------------------------------------------

// Each twelve-bar statement on eighths of 3/4: the A part (bars 0-3), the B part (bars 4-7) and the
// close (bars 8-11), which comes home to D.
static constexpr FAcLandscapeNote AluvianMinuetPartA[] =
{
	{0, 12, 2}, {2, 16, 3}, {5, 14, 1},
	{6, 12, 2}, {8, 19, 4},
	{12, 21, 2}, {14, 19, 3}, {17, 18, 1},
	{18, 16, 2}, {20, 14, 4}
};
static constexpr FAcLandscapeNote AluvianMinuetPartB[] =
{
	{0, 16, 2}, {2, 19, 3}, {5, 24, 1},
	{6, 23, 2}, {8, 21, 4},
	{12, 19, 2}, {14, 18, 3}, {17, 16, 1},
	{18, 18, 2}, {20, 19, 4}
};
static constexpr FAcLandscapeNote AluvianMinuetClose[] =
{
	{0, 24, 2}, {2, 23, 3}, {5, 21, 1},
	{6, 19, 2}, {8, 16, 3}, {11, 18, 1},
	{12, 18, 2}, {14, 14, 4},
	{18, 12, 6}
};
// The harpsichord's chord a bar: D D E E | D Bm E E | Bm D E D (the raised fourth's E major is
// the Lydian colour), with the bowed bass's root under each and the violas' held counter-line.
static constexpr int32 AluvianMinuetChord[12] = {0, 0, 1, 1, 0, 2, 1, 1, 2, 0, 1, 0};
static constexpr int32 AluvianMinuetVoicing[3][4] = {{0, 4, 7, 12}, {2, 6, 9, 14}, {-3, 4, 9, 12}};
static constexpr int32 AluvianMinuetBass[3] = {-12, -10, -3};
static constexpr int32 AluvianMinuetCounter[12] = {7, 4, 6, 9, 7, 4, 6, 9, 4, 7, 6, 4};
static constexpr float AluvianMinuetUnitDb[6] = {0.0f, -3.0f, -2.5f, -3.5f, -2.0f, -4.0f};
static constexpr float AluvianMinuetPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The harpsichord strikes all three beats, the first the strongest.
static constexpr float AluvianMinuetStrike[6] = {1.0f, 0.0f, 0.6f, 0.0f, 0.6f, 0.0f};

// Nine statements. bAnswer gives the A part to the harpsichord and the rest to the violin;
// bInterlude leaves the harpsichord alone with the tune; bFull has the violas double the close an
// octave below and hold their counter-line throughout; bDescant has them hold it under the A part
// as well as the B part.
static const FAcLandscapeStatement& GetAluvianMinuetStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[9] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.95f},
		{false, true, false, false, 0.80f},
		{false, false, true, false, 0.95f},
		{true, false, false, true, 0.95f},
		{false, false, false, false, 0.92f},
		{false, false, true, true, 1.00f},
		{false, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 8)];
}

void FAcMusicRenderer::AddAluvianHallScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddAluvianIntrada(Bar, Unit);
	}
	else
	{
		AddAluvianMinuet(Bar, Unit);
	}
}

void FAcMusicRenderer::AddAluvianIntrada(uint64 Bar, int32 Unit)
{
	// Original "Hall of the Guild", an intrada for a brass consort: the horn states a D Mixolydian
	// tune low, the trumpet answers above with the horn an octave beneath it, over trombone chords
	// and a tuba; a tabor drives on the eighths and timpani mark each phrase. 4/4 at quarter = 104
	// on eighths.
	const FAcVenuePiece& Piece = AcAluvianIntradaPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAluvianIntradaStatement(Position.Statement);
	const bool bPartB = StatementBar >= 4;
	const bool bEnding = Position.bClosing && StatementBar == 7;
	const float Closing = Position.bClosing && StatementBar >= 4 ? AluvianHallClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(AluvianIntradaUnitDb, AluvianIntradaPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 0.76f;
	};
	constexpr float DrumSend = 2.0f;
	// Room between the notes: a long note still ends early, a phrase's last a little later.
	const auto Held = [this](int32 Eighths)
	{
		return FMath::Min(Eighths * EighthSeconds() * 0.85f, Eighths >= 6 ? 2.6f : 1.3f);
	};

	// Who plays: the horn states A low and the trumpet B with the horn beneath it; swapped in the
	// answers; both on A in the fuller statements; the horn alone in the interlude.
	const bool bTrumpet = !Plan.bInterlude && (bPartB ? !Plan.bAnswer : Plan.bAnswer || Plan.bFull);
	const bool bHorn = Plan.bInterlude || (bPartB ? !Plan.bDescant || Plan.bAnswer : !Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = (StatementBar % 4) * 8 + Unit;
	const TConstArrayView<FAcLandscapeNote> Tune = bEnding && TuneStep >= 24 ? TConstArrayView<FAcLandscapeNote>(AluvianIntradaEnding)
		: bPartB ? TConstArrayView<FAcLandscapeNote>(AluvianIntradaPartB) : TConstArrayView<FAcLandscapeNote>(AluvianIntradaPartA);
	for (int32 Index = 0; Index < Tune.Num(); ++Index)
	{
		const FAcLandscapeNote& Note = Tune[Index];
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = (bPartB ? Note.Semitones >= 22 : Note.Semitones >= 7) ? 1.5f : 0.0f;
		// A is written for the horn (D3 up), B for the trumpet (A4 up): each plays the other's part
		// an octave away.
		const int32 TrumpetTone = bPartB ? Note.Semitones : Note.Semitones + 12;
		const int32 HornTone = bEnding && TuneStep >= 24 ? AluvianIntradaEndingBelow[Index].Semitones
			: bPartB ? Note.Semitones - 12 : Note.Semitones;
		if (bTrumpet)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::TrumpetSustain, TrumpetTone, 0.050f * Level(Unit, Accent) * Touch.Lift, Held(Note.Eighths), 0.15f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.03f);
		}
		if (bHorn)
		{
			// Beneath the trumpet the horn sits back; leading, it carries the tune.
			const float Weight = bTrumpet ? 0.55f : 1.0f;
			const FHumanTouch Touch = GetHumanTouch(2, 0.012f, 0.08f);
			AddVoice(ETimbre::Horn, HornTone, 0.080f * Weight * Level(Unit, bTrumpet ? 0.0f : Accent) * Touch.Lift, Held(Note.Eighths),
				-0.20f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
		}
		break;
	}
	// The descant: the horn holds a chord tone through each bar of the trumpet's B part.
	if (bPartB && Plan.bDescant && !Plan.bAnswer && Unit == 0)
	{
		AddVoice(ETimbre::Horn, AluvianIntradaDescant[StatementBar - 4], 0.040f * Level(0, 0.0f), 7.0f * EighthSeconds(), -0.25f,
			true, ELayer::Ambient, 0.0f, 0.25f);
	}

	// The trombones and the tuba on beats 1 and 3; the closing bar turns from C to D on beat 3.
	if (Unit == 0 || Unit == 4)
	{
		const int32 Chord = bEnding && Unit == 4 ? 0 : AluvianIntradaChord[StatementBar];
		const float Weight = Unit == 0 ? 1.0f : 0.75f;
		for (int32 Voice = 0; Voice < 4; ++Voice)
		{
			if (Voice == 3 && AluvianIntradaVoicing[Chord][3] == AluvianIntradaVoicing[Chord][2])
			{
				continue;
			}
			const FHumanTouch Touch = GetHumanTouch(3 + Voice, 0.010f, 0.10f);
			AddVoice(ETimbre::Trombone, AluvianIntradaVoicing[Chord][Voice], 0.018f * Weight * Level(Unit, 0.0f) * Touch.Lift,
				3.6f * EighthSeconds(), -0.30f + 0.12f * (Voice % 3 - 1), true, ELayer::Ambient, Touch.LateSeconds + 0.008f * Voice);
		}
		// The tuba breathes: one detached note on the bar, a second on beat 3 only to lead into the
		// next phrase, and none while the horn plays alone (a held tuba on every beat fatigued).
		if (!Plan.bInterlude && (Unit == 0 || StatementBar % 4 == 3))
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.008f, 0.08f);
			AddVoice(ETimbre::TubaSustain, AluvianIntradaTuba[Chord], 0.085f * (Unit == 0 ? 1.0f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift,
				2.2f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// The tabor on the eighths and the timpani opening each phrase; the interlude rests both.
	if (Plan.bInterlude)
	{
		return;
	}
	if (AluvianIntradaTabor[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.006f, 0.12f);
		AddVoice(ETimbre::Drum, 0, 0.030f * AluvianIntradaTabor[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.15f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && StatementBar % 4 == 0)
	{
		AddVoice(ETimbre::Timpani, 0, 0.120f * Level(0, 0.0f), 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddAluvianMinuet(uint64 Bar, int32 Unit)
{
	// Original "The Bright Court", a minuet in D Lydian: the plain violin over a harpsichord struck
	// on all three beats and a bowed bass, the violas holding a counter-line beneath the B part.
	// 3/4 at quarter = 104 on eighths.
	const FAcVenuePiece& Piece = AcAluvianMinuetPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAluvianMinuetStatement(Position.Statement);
	const int32 Part = StatementBar / 4;
	const float Closing = Position.bClosing && StatementBar >= 8 ? AluvianHallClosingFade[StatementBar - 8] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(AluvianMinuetUnitDb, AluvianMinuetPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.84f;
	};

	// Who sings: the violin, but the harpsichord takes the A part in the answers and the whole
	// tune in the interlude.
	const bool bHarpsichordSings = Plan.bInterlude || (Part == 0 && Plan.bAnswer);
	const bool bViolinSings = !bHarpsichordSings;
	const int32 TuneStep = (StatementBar % 4) * 6 + Unit;
	const TConstArrayView<FAcLandscapeNote> Tune = Part == 0 ? TConstArrayView<FAcLandscapeNote>(AluvianMinuetPartA)
		: Part == 1 ? TConstArrayView<FAcLandscapeNote>(AluvianMinuetPartB) : TConstArrayView<FAcLandscapeNote>(AluvianMinuetClose);
	for (const FAcLandscapeNote& Note : Tune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 21 ? 1.5f : 0.0f;
		if (bViolinSings)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::Violin, Note.Semitones, 0.090f * Level(Unit, Accent) * Touch.Lift,
				FMath::Min(Note.Eighths * EighthSeconds() * 0.85f, Note.Eighths >= 6 ? 2.0f : 1.0f), 0.20f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.04f);
		}
		if (bHarpsichordSings)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.08f);
			// The Italian harpsichord's recordings reach the tune's top; the continuo's stop there.
			AddVoice(ETimbre::HarpsichordItalian, Note.Semitones, 0.060f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds(),
				0.10f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Plan.bFull && Part == 2)
		{
			// The violas double the close an octave below.
			const FHumanTouch Touch = GetHumanTouch(3, 0.012f, 0.08f);
			AddVoice(ETimbre::ViolaSection, Note.Semitones - 12, 0.030f * Level(Unit, 0.0f) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.9f, 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.05f);
		}
		break;
	}

	// The violas' counter-line, a held chord tone a bar: under the B part, the A part too in the
	// descants, the close too in the fuller statements (where they double the tune instead).
	const bool bCounter = !Plan.bInterlude && (Part == 1 || (Part == 0 && (Plan.bDescant || Plan.bFull)));
	if (bCounter && Unit == 0)
	{
		AddVoice(ETimbre::ViolaSection, AluvianMinuetCounter[StatementBar], 0.028f * Level(0, 0.0f), 5.6f * EighthSeconds(), 0.35f,
			true, ELayer::Ambient, 0.0f, 0.25f);
	}

	// The harpsichord's chord on all three beats and the bowed bass on the bar.
	const int32 Chord = AluvianMinuetChord[StatementBar];
	if (AluvianMinuetStrike[Unit] > 0.0f)
	{
		const float Weight = AluvianMinuetStrike[Unit] * (bHarpsichordSings ? 0.6f : 1.0f);
		for (int32 Voice = 0; Voice < 4; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(4 + Voice, 0.006f, 0.10f);
			AddVoice(ETimbre::Harpsichord, AluvianMinuetVoicing[Chord][Voice], 0.020f * Weight * Level(Unit, 0.0f) * Touch.Lift,
				1.8f * EighthSeconds(), -0.30f, true, ELayer::Ambient, Touch.LateSeconds + 0.012f * Voice);
		}
	}
	if (Unit == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.008f, 0.08f);
		AddVoice(ETimbre::Contrabass, AluvianMinuetBass[Chord], 0.015f * Level(0, 0.0f) * Touch.Lift, 5.5f * EighthSeconds(), 0.05f,
			true, ELayer::Ambient, Touch.LateSeconds, 0.05f);
	}
}
