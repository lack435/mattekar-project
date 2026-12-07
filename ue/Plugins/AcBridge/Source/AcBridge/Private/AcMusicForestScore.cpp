#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the canopy: the cello section's bass, two viola voices and four chord
	// tones the harp's arpeggio walks through.
	struct FAcForestChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Harp[4];
	};
}

// Dorian chords on D: i, III, VII, IV and v. The violas sit an octave under the winds,
// so they never rub against the theme; the harp's tones avoid the semitone below any theme
// note it rings under (D minor arpeggiates open fifths, D-A-D-A, for that reason), and G
// leaves its B to the theme, which reaches it from a held C. Every string, harp, flute and
// recorder note is within two semitones of a recorded root.
static constexpr FAcForestChord ForestChords[] =
{
	{-12, {3, 7}, {0, 7, 12, 19}},    // D minor
	{-9, {3, 10}, {3, 10, 15, 19}},   // F
	{-14, {5, 10}, {-2, 5, 10, 14}},  // C
	{-7, {5, 12}, {5, 12, 17, 24}},   // G, open: the theme brings its B
	{-5, {2, 7}, {7, 10, 14, 19}}     // A minor
};
enum : int32 { ForestDm, ForestF, ForestC, ForestG, ForestAm };

// The energy of each statement bar, as in Grassland: soft at the start, the development at
// the peak, easing in the release; the closing statement's release fades into the rest.
static constexpr float ForestArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float ForestClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddForestScore(uint64 Bar, int32 Eighth)
{
	// Original forest sketch, "Under the canopy": a concert flute theme (the listener preferred it
	// to the first tenor recorder) over a low cello pedal and shifting viola chords, a Baroque alto
	// recorder answering it, and folk-harp arpeggios like light through leaves. Each statement
	// opens with two bars of harp; the canopy's bass only moves in the development.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{12, 12, 5}, {17, 15, 4}, {21, 19, 3},
		{26, 17, 5}, {31, 15, 4}, {35, 14, 5}, {40, 12, 6},
		{48, 19, 5}, {53, 22, 4}, {57, 21, 5}, {62, 19, 6},
		{68, 15, 5}, {73, 14, 7}, {80, 12, 8}
	};
	// Answer statements come down from the top of the range instead of climbing to it.
	static constexpr FAcLandscapeNote HighAnswer[] = {{48, 22, 5}, {53, 19, 4}, {57, 17, 5}, {62, 15, 6}, {68, 17, 5}};
	// The alto recorder moves when the theme holds, mostly a third away: a descant over the
	// second passage in some statements, and a line through every development.
	static constexpr FAcLandscapeNote AltoDescant[] = {{24, 21, 4}, {29, 19, 3}, {33, 17, 4}, {40, 15, 6}};
	static constexpr FAcLandscapeNote AltoLine[] = {{49, 15, 4}, {53, 19, 4}, {57, 17, 5}, {62, 14, 5}, {68, 19, 5}};
	static constexpr FAcLandscapeNote AltoAnswer[] = {{49, 19, 4}, {53, 15, 4}, {57, 14, 4}, {62, 19, 6}, {68, 21, 5}};
	// The pedal holds D under the passage and the release; the development opens it up.
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {ForestDm, ForestC, ForestDm, ForestF, ForestG, ForestDm, ForestDm, ForestC,
		ForestF, ForestG, ForestAm, ForestDm, ForestC, ForestDm, ForestDm, ForestC};
	static constexpr int32 PassageColour[8] = {ForestDm, ForestG, ForestDm, ForestF, ForestG, ForestDm, ForestDm, ForestF};
	static constexpr int32 AnswerHarmony[4] = {ForestF, ForestC, ForestDm, ForestG};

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
		return AtBar < 8 && bPassageColour ? PassageColour[AtBar]
			: AtBar >= 8 && AtBar < 12 && Plan.bAnswer ? AnswerHarmony[AtBar - 8] : Harmony[AtBar];
	};
	const FAcForestChord& Chord = ForestChords[ChordAt(StatementBar)];
	const float Arc = ForestArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? ForestClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 0.8f : 0.12f;

	if (Eighth == 0)
	{
		const bool bPedal = StatementBar < 8 || StatementBar >= 12;
		const bool bChordChange = StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1);
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		// The cello holds the tonic for a whole phrase under the passage and the release, and
		// follows the chords through the development.
		if (bPedal ? StatementBar % 4 == 0 : bChordChange)
		{
			const int32 BassBars = bPedal ? 4 : Bars;
			const FHumanTouch Bass = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(bPedal ? -12 : Chord.Bass, bDarkMode), 0.030f * Arc * Bass.Lift,
				BassBars * BarSeconds + 0.25f, 0.25f, true, ELayer::Ambient, Bass.LateSeconds, Swell);
		}
		if (bChordChange)
		{
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				const FHumanTouch Viola = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
				AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode), 0.020f * Arc * Viola.Lift,
					Bars * BarSeconds + 0.25f, Voice == 0 ? -0.05f : 0.10f, true, ELayer::Ambient, Viola.LateSeconds, Swell);
			}
		}
	}

	// In the interlude the harp sings the theme alone over the strings.
	const bool bHarpTheme = Plan.bInterlude && Step < 72;
	const bool bAlternate = Plan.bAnswer && Step >= 48 && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = bAlternate ? TArrayView<const FAcLandscapeNote>(HighAnswer)
		: TArrayView<const FAcLandscapeNote>(Theme);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (bHarpTheme)
			{
				AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.060f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.6f, 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			// Hold through the next attack within a phrase. Shorter written endings still
			// leave breaths before the next phrase.
			AddVoice(ETimbre::ConcertFlute, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 12 ? 0.043f : 0.062f) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f, 0.16f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	if (!Plan.bInterlude)
	{
		const TArrayView<const FAcLandscapeNote> Alto = Step >= 48 && Step < 72
			? (Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(AltoAnswer) : TArrayView<const FAcLandscapeNote>(AltoLine))
			: Step < 48 && Plan.bDescant ? TArrayView<const FAcLandscapeNote>(AltoDescant) : TArrayView<const FAcLandscapeNote>();
		for (const FAcLandscapeNote& Note : Alto)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.10f);
				AddVoice(ETimbre::AltoRecorder, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.044f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.1f, -0.2f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}
	// The harp's arpeggio is the canopy's motion: every eighth in each statement's opening
	// two bars and through the development (and the whole passage in the fuller statements),
	// two strokes a bar otherwise, one in the release. It rises and falls, or cascades down
	// in some statements. The interlude's harp is busy with the theme.
	static constexpr int32 Flow[6] = {0, 1, 2, 3, 2, 1};
	static constexpr int32 Cascade[6] = {3, 2, 1, 0, 1, 2};
	const bool bFlowing = StatementBar < 2 || (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const bool bArpeggio = bHarpTheme ? StatementBar < 2
		: bFlowing ? true
		: StatementBar < 8 ? Eighth == 0 || Eighth == 3
		: StatementBar < 14 && Eighth == 0;
	if (bArpeggio)
	{
		const int32 Index = bFlowing ? ((Arrangement & 32u) != 0 ? Cascade : Flow)[Eighth] : Eighth == 0 ? 0 : 2;
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Chord.Harp[Index], bDarkMode),
			(Eighth == 0 ? 0.036f : 0.026f) * Arc * Touch.Lift, 1.2f, Eighth % 2 == 0 ? -0.3f : -0.15f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (!Plan.bInterlude && (StatementBar == 5 || StatementBar == 10) && Eighth == 5)
	{
		const FHumanTouch Knock = GetHumanTouch(8, 0.008f, 0.12f);
		AddVoice(ETimbre::Wood, 0, 0.017f * Knock.Lift, 0.22f, -0.45f, false, ELayer::Ambient, Knock.LateSeconds);
	}
}
