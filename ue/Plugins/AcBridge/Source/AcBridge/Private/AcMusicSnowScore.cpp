#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the snowfield: the contrabass's pedal, two high tremolo voices (open
	// fifths, fourths and octaves, so the bed is cold) and four tones the chimes fall through.
	struct FAcSnowChord
	{
		int32 Bass;
		int32 Tremolo[2];
		int32 Chimes[4];
	};
}

// D Dorian voiced in open fifths: D, C, F, G and A minor. The bed never holds the third, so
// the vibraphone's line colours the harmony. Every tremolo and contrabass note sits within
// two semitones of a recorded root. No chord holds a tone a semitone from a melody or echo
// note it sounds under (the theme's F-E sigh sits over D, never an F bass; A minor
// leaves out B under the echo's C), and no chime fall holds two tones a semitone apart once
// danger lowers E and B.
static constexpr FAcSnowChord SnowChords[] =
{
	{-12, {19, 24}, {36, 31, 24, 19}}, // D
	{-14, {17, 24}, {36, 34, 29, 24}}, // C
	{-9, {22, 29}, {34, 29, 24, 22}},  // F
	{-7, {24, 31}, {36, 31, 29, 24}},  // G
	{-5, {26, 31}, {38, 31, 26, 19}}   // A minor
};
enum : int32 { SnowD, SnowC, SnowF, SnowG, SnowAm };

static constexpr float SnowArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float SnowClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddSnowScore(uint64 Bar, int32 Eighth)
{
	// Original "White distance": a soft-mallet vibraphone sings a slow line of wide leaps
	// over a high violin tremolo and a low contrabass pedal; the end of each phrase comes
	// back from the other side, an octave up, as if across a snowfield. Hand chimes are the
	// falling snow, and in the interlude they ring the theme alone. A soft cymbal roll is the
	// wind at the start of the piece and under its fullest statements.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 12, 3}, {3, 19, 3}, {6, 26, 4}, {10, 24, 2}, {12, 22, 3}, {15, 19, 3}, {18, 21, 2},
		{24, 12, 3}, {27, 19, 3}, {30, 27, 4}, {34, 26, 2}, {36, 24, 3}, {39, 22, 3}, {42, 19, 3},
		{48, 17, 3}, {51, 24, 3}, {54, 22, 6}, {60, 15, 3}, {63, 22, 3}, {66, 19, 6},
		{72, 29, 3}, {75, 26, 3}, {78, 24, 6}, {84, 19, 3}, {87, 14, 3}, {90, 12, 6}
	};
	// Some statements open from the fifth instead of the tonic, or turn the development
	// through G and C instead of leaning on them.
	static constexpr FAcLandscapeNote HighOpening[] = {{0, 19, 3}, {3, 24, 3}};
	static constexpr FAcLandscapeNote TurnedDevelopment[] = {{48, 19, 3}, {51, 24, 3}, {54, 29, 6}, {60, 22, 3}, {63, 17, 3}, {66, 19, 6}};
	// Answer statements climb to the high A in the second phrase instead of falling back.
	static constexpr FAcLandscapeNote Climb[] = {{24, 12, 3}, {27, 19, 3}, {30, 26, 3}, {33, 29, 3}, {36, 31, 6}, {42, 26, 3}};
	// The far side's echo of each phrase's last two notes, an octave up.
	static constexpr FAcLandscapeNote Echo[] = {{20, 31, 2}, {22, 33, 2}, {44, 34, 2}, {46, 31, 2}};
	static constexpr FAcLandscapeNote ClimbEcho[] = {{20, 31, 2}, {22, 33, 2}, {45, 38, 3}};
	// The tremolo's descant over the second phrase in some statements: a slow fall from A.
	static constexpr FAcLandscapeNote Descant[] = {{24, 31, 6}, {30, 29, 6}, {36, 27, 6}, {42, 26, 6}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {SnowD, SnowD, SnowF, SnowG, SnowD, SnowD, SnowC, SnowAm,
		SnowG, SnowC, SnowF, SnowAm, SnowC, SnowG, SnowAm, SnowD};
	static constexpr int32 PassageColour[4] = {SnowD, SnowC, SnowF, SnowG};
	static constexpr int32 ClimbHarmony[4] = {SnowD, SnowC, SnowAm, SnowAm};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const bool bPassageColour = (Arrangement & 8u) != 0;
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 4 && bPassageColour ? PassageColour[AtBar]
			: AtBar >= 4 && AtBar < 8 && Plan.bAnswer ? ClimbHarmony[AtBar - 4] : Harmony[AtBar];
	};
	const FAcSnowChord& Chord = SnowChords[ChordAt(StatementBar)];
	const float Arc = SnowArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? SnowClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 1.2f : 0.3f;

	if (Eighth == 0 && (StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		// Each chord sounds until the harmony moves or its four-bar phrase ends.
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		const float Seconds = Bars * BarSeconds + 0.25f;
		// The contrabass steps aside while a heavy creature is near; the tremolo keeps the chord.
		if (!IsAcMusicHeavyCreatureNear(ScoreParameters) && !Plan.bInterlude)
		{
			const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Contrabass, AcLandscapeDarkPitch(Chord.Bass, bDarkMode), 0.024f * Arc * Low.Lift, Seconds, -0.10f,
				true, ELayer::Ambient, Low.LateSeconds, Swell);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch High = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
			AddVoice(ETimbre::ViolinTremolo, AcLandscapeDarkPitch(Chord.Tremolo[Voice], bDarkMode), 0.012f * Arc * High.Lift,
				Seconds, Voice == 0 ? -0.30f : 0.30f, true, ELayer::Ambient, High.LateSeconds, Swell);
		}
	}

	// The theme: the vibraphone's, or in the interlude the chimes' an octave up until the
	// vibraphone returns for the release.
	const bool bChimeTheme = Plan.bInterlude && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = Step < 6 && (Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(HighOpening)
		: Plan.bAnswer && Step >= 24 && Step < 48 ? TArrayView<const FAcLandscapeNote>(Climb)
		: Step >= 48 && Step < 72 && (Arrangement & 64u) != 0 ? TArrayView<const FAcLandscapeNote>(TurnedDevelopment)
		: TArrayView<const FAcLandscapeNote>(Theme);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (bChimeTheme)
			{
				AddVoice(ETimbre::HandChimes, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode), 0.040f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.6f, 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			AddVoice(ETimbre::Vibraphone, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 12 ? 0.030f : 0.036f) * Touch.Lift, Note.Eighths * EighthSeconds(), -0.18f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	// The echo answers from the far side, on the vibraphone or in some statements the chimes;
	// the interlude has no vibraphone phrase to echo.
	if (!bChimeTheme)
	{
		const bool bChimeEcho = (Arrangement & 128u) != 0;
		for (const FAcLandscapeNote& Note : Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(ClimbEcho) : TArrayView<const FAcLandscapeNote>(Echo))
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(9, 0.020f, 0.10f);
				AddVoice(bChimeEcho ? ETimbre::HandChimes : ETimbre::Vibraphone, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					(bChimeEcho ? 0.020f : 0.016f) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.30f, 0.50f, true,
					ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}
	// The climbing answer keeps the second phrase to itself.
	if (Plan.bDescant && !Plan.bInterlude && !Plan.bAnswer)
	{
		for (const FAcLandscapeNote& Note : Descant)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.10f);
				AddVoice(ETimbre::ViolinTremolo, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.016f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.2f, 0.15f, true, ELayer::Ambient, Touch.LateSeconds, 0.4f);
				break;
			}
		}
	}

	// The wind: a soft cymbal roll as the piece begins and under its fullest statements.
	if (Eighth == 0 && StatementBar == 0 && (Position.PieceBar == 0 || Plan.bFull))
	{
		AddVoice(ETimbre::SuspendedCymbal, 0, 0.012f * Plan.Energy, 8.0f, (Arrangement & 2u) != 0 ? -0.35f : 0.35f);
	}

	// Falling snow: one chime a bar in the opening, two in the second phrase, a fall on the
	// off-beats through the development (and the whole passage in the fuller statements),
	// one a bar in the first half of the release. Some statements scatter instead of falling.
	if (Plan.bInterlude)
	{
		return;
	}
	static constexpr int32 Fall[6] = {0, 0, 1, 1, 2, 3};
	static constexpr int32 Scatter[6] = {1, 1, 3, 3, 0, 2};
	const bool bFlowing = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const bool bChime = bFlowing ? Eighth % 2 == 1
		: StatementBar < 4 ? Eighth == 4
		: StatementBar < 8 ? Eighth == 1 || Eighth == 4
		: StatementBar < 14 && Eighth == 4;
	if (bChime)
	{
		const int32 Tone = Chord.Chimes[((Arrangement & 32u) != 0 ? Scatter : Fall)[Eighth]];
		const FHumanTouch Touch = GetHumanTouch(7, 0.015f, 0.20f);
		AddVoice(ETimbre::HandChimes, AcLandscapeDarkPitch(Tone, bDarkMode), 0.016f * Arc * Touch.Lift, 1.4f,
			(Eighth % 2 == 0 ? 0.40f : -0.40f) * (StatementBar % 2 == 0 ? 1.0f : 0.6f), true, ELayer::Ambient, Touch.LateSeconds);
	}
}
