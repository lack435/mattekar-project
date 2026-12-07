#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the shore: two soft viola-section tones (an open fifth or fourth around
	// D3-E4), the pizzicato bass's root and fifth, and the hang tones the tide arpeggiates.
	struct FAcCoastChord
	{
		int32 Violas[2];
		int32 Bass[2];
		int32 Tide[4];
	};
}

// D Dorian: D minor, F, C, G and A minor. Every viola and bass note sits within two semitones
// of a recorded root; the hang's tones are its own D-minor notes. The violas hold only the
// chord's root and fifth, an octave or more under the accordion, so they never sit a semitone
// from the tune; no tide chord holds a tone a semitone from the melody note it sounds under
// (A minor leaves out C under the melody's B, so the tide is A, E and A).
static constexpr FAcCoastChord CoastChords[] =
{
	{{0, 7}, {-12, -5}, {12, 15, 19, 24}},    // D minor
	{{3, 10}, {-9, -2}, {15, 19, 22, 15}},    // F
	{{-2, 5}, {-14, -7}, {14, 17, 22, 14}},   // C
	{{5, 12}, {-19, -12}, {12, 17, 24, 12}},  // G
	{{7, 14}, {-17, -10}, {7, 14, 19, 7}}     // A minor
};
enum : int32 { CoastDm, CoastF, CoastC, CoastG, CoastAm };

static constexpr float CoastArc[AcLandscapeStatementBars] =
{
	0.74f, 0.78f, 0.82f, 0.84f, 0.88f, 0.92f, 0.94f, 0.96f,
	1.00f, 1.00f, 1.00f, 0.98f, 0.93f, 0.88f, 0.84f, 0.80f
};
static constexpr float CoastClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddCoastScore(uint64 Bar, int32 Eighth)
{
	// Original "Tideline": a button accordion plays a lilting folk tune in D Dorian, the
	// sound of a fishing village rather than the sea, and a hang answers each phrase with a
	// short figure. Through the development the hang turns the harmony over in arpeggios that
	// thicken and thin from bar to bar (the tide, never a wash) above a quiet pizzicato bass
	// that plucks each bar's root and walks through the development; soft viola-section
	// sustains carry the moving harmony in open fifths. In the interlude the hang sings the
	// tune alone. The violas and the bass step aside for heavy creatures.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 12, 2}, {2, 14, 1}, {3, 15, 2}, {5, 17, 1}, {6, 19, 3}, {9, 17, 2}, {11, 15, 1},
		{12, 14, 2}, {14, 15, 1}, {15, 12, 3}, {18, 19, 4},
		{24, 12, 2}, {26, 14, 1}, {27, 15, 2}, {29, 17, 1}, {30, 19, 2}, {32, 22, 1}, {33, 21, 3},
		{36, 19, 2}, {38, 17, 1}, {39, 15, 2}, {41, 14, 1}, {42, 12, 4},
		{48, 19, 3}, {51, 22, 3}, {54, 24, 4}, {58, 22, 2}, {60, 21, 3}, {63, 19, 3}, {66, 17, 6},
		{72, 17, 2}, {74, 15, 1}, {75, 14, 3}, {78, 15, 2}, {80, 14, 1}, {81, 12, 3},
		{84, 19, 3}, {87, 15, 3}, {90, 12, 6}
	};
	// Some statements open from the A, falling, instead of climbing from the D.
	static constexpr FAcLandscapeNote HighOpening[] = {{0, 19, 2}, {2, 17, 1}, {3, 15, 2}, {5, 14, 1}};
	// Answer statements turn the second phrase upward and leave it open on the A.
	static constexpr FAcLandscapeNote Answer[] =
	{
		{24, 12, 2}, {26, 14, 1}, {27, 15, 2}, {29, 17, 1}, {30, 19, 2}, {32, 24, 1}, {33, 22, 3},
		{36, 21, 2}, {38, 19, 1}, {39, 17, 3}, {42, 19, 4}
	};
	// Some statements answer the opening phrase by falling from the A and leaving it open, or
	// close the release by stepping down through the A instead of the G.
	static constexpr FAcLandscapeNote FallingSecondPhrase[] = {{24, 19, 2}, {26, 17, 1}, {27, 15, 2}, {29, 14, 1}, {30, 12, 2},
		{32, 14, 1}, {33, 15, 3}, {36, 17, 2}, {38, 19, 1}, {39, 22, 2}, {41, 21, 1}, {42, 19, 4}};
	static constexpr FAcLandscapeNote SteppingRelease[] = {{72, 19, 2}, {74, 17, 1}, {75, 15, 3}, {78, 14, 2}, {80, 12, 1},
		{81, 14, 3}, {84, 15, 3}, {87, 14, 3}, {90, 12, 6}};
	// Some statements turn the development: it climbs to the high D before settling on G.
	static constexpr FAcLandscapeNote TurnedDevelopment[] = {{48, 22, 3}, {51, 19, 3}, {54, 17, 4}, {58, 19, 2}, {60, 21, 3},
		{63, 24, 3}, {66, 17, 6}};
	// The hang's reply at the end of each phrase, in two shapes.
	static constexpr FAcLandscapeNote Reply[] = {{21, 24, 1}, {22, 22, 1}, {23, 19, 2}, {45, 17, 1}, {46, 19, 1}, {47, 24, 2}};
	static constexpr FAcLandscapeNote ReplyFalling[] = {{21, 19, 1}, {22, 24, 1}, {23, 22, 2}, {45, 24, 1}, {46, 19, 1}, {47, 17, 2}};
	// A descant over the second phrase in some statements: one hang stroke a bar.
	static constexpr FAcLandscapeNote Descant[] = {{24, 24, 6}, {30, 24, 6}, {36, 17, 6}, {42, 19, 6}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {CoastDm, CoastDm, CoastC, CoastAm, CoastDm, CoastG, CoastC, CoastDm,
		CoastF, CoastC, CoastAm, CoastG, CoastDm, CoastC, CoastF, CoastDm};
	static constexpr int32 AnswerHarmony[4] = {CoastDm, CoastF, CoastG, CoastAm};
	// Some statements colour the opening phrase differently.
	static constexpr int32 PassageColour[4] = {CoastDm, CoastF, CoastG, CoastAm};
	// How many tide notes each development bar carries: the tide comes in and goes out.
	static constexpr int32 TideCount[2][4] = {{2, 3, 4, 3}, {3, 2, 4, 2}};
	static constexpr int32 TidePlaces[5][4] = {{0, 0, 0, 0}, {2, 0, 0, 0}, {1, 4, 0, 0}, {1, 3, 5, 0}, {1, 2, 4, 5}};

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
			: AtBar >= 4 && AtBar < 8 && Plan.bAnswer ? AnswerHarmony[AtBar - 4] : Harmony[AtBar];
	};
	const FAcCoastChord& Chord = CoastChords[ChordAt(StatementBar)];
	const float Arc = CoastArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? CoastClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);

	// The viola bed, re-bowed at each chord change and at least every two bars, well before
	// the recorded sustains run out.
	if (Eighth == 0 && !bHeavy && (StatementBar % 2 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		const int32 Bars = StatementBar % 2 == 0 && ChordAt(StatementBar + 1) == ChordAt(StatementBar) ? 2 : 1;
		const float Seconds = Bars * BarSeconds + 0.3f;
		const float Swell = Position.PieceBar == 0 ? 1.0f : 0.25f;
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(1 + Voice, 0.03f, 0.08f);
			const int32 Tone = AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode);
			AddVoice(Tone >= 14 ? ETimbre::ViolaHarmony : ETimbre::ViolaSection, Tone,
				(Plan.bInterlude ? 0.014f : 0.020f) * Arc * Touch.Lift, Seconds, Voice == 0 ? -0.20f : 0.20f, true,
				ELayer::Ambient, Touch.LateSeconds, Swell);
		}
	}

	// The bass: the root on each bar, then walking (root, fifth and in some statements the
	// octave on the last eighth) through the development, and from the second phrase in the
	// fuller statements.
	const bool bWalking = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar >= 4 && StatementBar < 12);
	if (!bHeavy && !Plan.bInterlude
		&& (Eighth == 0 || (bWalking && (Eighth == 3 || (Eighth == 5 && (Arrangement & 4u) != 0)))))
	{
		const int32 Tone = Eighth == 0 ? Chord.Bass[0] : Eighth == 3 ? Chord.Bass[1] : Chord.Bass[0] + 12;
		const FHumanTouch Touch = GetHumanTouch(3, 0.015f, 0.12f);
		AddVoice(ETimbre::SneakyBass, AcLandscapeDarkPitch(Tone, bDarkMode), (Eighth == 0 ? 0.070f : 0.056f) * Arc * Touch.Lift,
			1.2f, -0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The tune: the accordion's, or in the interlude the hang's until the accordion returns
	// for the release.
	const bool bHangTheme = Plan.bInterlude && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = Step < 6 && (Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(HighOpening)
		: Plan.bAnswer && Step >= 24 && Step < 48 ? TArrayView<const FAcLandscapeNote>(Answer)
		: Step >= 24 && Step < 48 && (Arrangement & 512u) != 0 ? TArrayView<const FAcLandscapeNote>(FallingSecondPhrase)
		: Step >= 48 && Step < 72 && (Arrangement & 128u) != 0 ? TArrayView<const FAcLandscapeNote>(TurnedDevelopment)
		: Step >= 72 && (Arrangement & 1024u) != 0 ? TArrayView<const FAcLandscapeNote>(SteppingRelease)
		: TArrayView<const FAcLandscapeNote>(Theme);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
			if (bHangTheme)
			{
				AddVoice(ETimbre::Hang, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.056f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 1.2f, 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			AddVoice(ETimbre::ButtonAccordion, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 12 ? 0.039f : 0.048f) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.05f, -0.15f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}

	// The hang answers the accordion's phrases, or holds a descant over the second phrase.
	if (!bHangTheme)
	{
		const bool bDescant = Plan.bDescant && !Plan.bAnswer;
		for (const FAcLandscapeNote& Note : bDescant && Step >= 24 && Step < 48 ? TArrayView<const FAcLandscapeNote>(Descant)
			: (Arrangement & 64u) != 0 ? TArrayView<const FAcLandscapeNote>(ReplyFalling) : TArrayView<const FAcLandscapeNote>(Reply))
		{
			if (Note.Step == Step && !(bDescant && Step >= 45 && Step < 48))
			{
				const FHumanTouch Touch = GetHumanTouch(9, 0.020f, 0.10f);
				AddVoice(ETimbre::Hang, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), (bDescant ? 0.031f : 0.042f) * Touch.Lift,
					Note.Eighths * EighthSeconds() + 1.0f, 0.45f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}

	// The tide: hang arpeggios over the development whose density rises and falls bar by bar,
	// rising or falling through the chord by statement; the fuller statements let a lighter
	// tide in from the second phrase.
	const bool bTide = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar >= 4 && StatementBar < 8);
	if (bTide && !Plan.bInterlude)
	{
		const int32 Count = StatementBar >= 8 ? TideCount[(Arrangement >> 8) & 1u][StatementBar - 8] : 1 + (StatementBar % 2);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (TidePlaces[Count][Index] == Eighth)
			{
				const bool bFalling = (Arrangement & 32u) != 0;
				const int32 Tone = Chord.Tide[bFalling ? (Count - 1 - Index) % 4 : Index % 4];
				const FHumanTouch Touch = GetHumanTouch(7, 0.015f, 0.18f);
				AddVoice(ETimbre::Hang, AcLandscapeDarkPitch(Tone, bDarkMode), 0.026f * Arc * Touch.Lift, 1.6f,
					Index % 2 == 0 ? 0.35f : -0.35f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}
}
