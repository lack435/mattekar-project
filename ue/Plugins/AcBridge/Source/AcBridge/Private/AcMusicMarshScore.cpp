#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the marsh: the cello section's tremolo on the root and fifth, low and
	// close like light moving on dark water, and four tones the marimba drips through.
	struct FAcMarshChord
	{
		int32 Tremolo[2];
		int32 Drips[4];
	};
}

// D Aeolian: D minor, F, C, B-flat, G minor and A minor. The tremolo never holds the third,
// and no chord's drips hold a tone a semitone from the melody note they sound under (C
// leaves out E under the theme's E-F, G minor leaves out B-flat under its B-flat-A). Every
// tremolo note sits within two semitones of a recorded root.
static constexpr FAcMarshChord MarshChords[] =
{
	{{-12, -5}, {15, 12, 7, 3}},  // D minor
	{{-9, -2}, {15, 10, 7, 3}},   // F
	{{-14, -7}, {17, 10, 5, -2}}, // C
	{{-4, 3}, {15, 12, 8, 3}},    // B-flat
	{{-7, 0}, {17, 12, 5, 0}},    // G minor
	{{-5, 2}, {19, 14, 7, 2}}     // A minor
};
enum : int32 { MarshDm, MarshF, MarshC, MarshBb, MarshGm, MarshAm };

static constexpr float MarshArc[AcMarshStatementBars] = {0.76f, 0.82f, 0.88f, 0.92f, 1.00f, 0.96f, 0.86f};
static constexpr float MarshClosingFade[3] = {0.80f, 0.68f, 0.58f};

void FAcMusicRenderer::AddMarshScore(uint64 Bar, int32 Eighth)
{
	// Original "Still water", in 9/8 at dotted-quarter = 50: a slow rocking piece. A low
	// clarinet sings in D Aeolian over a cello-section tremolo; a soft tenor trombone answers
	// it from across the water, holds a low counter-line under it and carries the theme in
	// the interlude. A soft marimba is the motion, dripping between the beats and bubbling
	// through the development, and a guiro croaks in the reeds. There is no water wash: a
	// wave-like swell reads as rain or a nearby shore, which a marsh is not.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 7, 6}, {6, 5, 3}, {9, 3, 6}, {15, 0, 3},
		{18, 2, 6}, {24, 3, 3}, {27, 0, 9},
		{36, 12, 6}, {42, 10, 3}, {45, 8, 3}, {48, 7, 6},
		{54, 5, 3}, {57, 2, 6}
	};
	// Some statements open from the high tonic, or turn the development through G.
	static constexpr FAcLandscapeNote HighOpening[] = {{0, 12, 6}, {6, 10, 3}};
	static constexpr FAcLandscapeNote TurnedDevelopment[] = {{36, 5, 6}, {42, 3, 3}, {45, 5, 3}, {48, 10, 6}};
	// Answer statements give the second phrase to the trombone, an octave down, and settle
	// on the tonic instead of hanging on the second.
	static constexpr FAcLandscapeNote TromboneReply[] = {{18, -5, 3}, {21, -7, 3}, {24, -10, 3}, {27, -12, 9}};
	static constexpr FAcLandscapeNote SettledCadence[] = {{54, 2, 3}, {57, 0, 6}};
	// The trombone's low counter-line under the second phrase in some statements.
	static constexpr FAcLandscapeNote Counter[] = {{18, -5, 9}, {27, -7, 9}};
	static constexpr int32 Harmony[AcMarshStatementBars] = {MarshDm, MarshF, MarshC, MarshDm, MarshBb, MarshGm, MarshAm};
	static constexpr int32 PassageColour[2] = {MarshDm, MarshBb};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar, AcMarshStatementBars, AcMarshRestBars);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const int32 Step = StatementBar * EighthsPerBar + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const bool bPassageColour = (Arrangement & 8u) != 0;
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 2 && bPassageColour ? PassageColour[AtBar]
			: AtBar == AcMarshStatementBars - 1 && Plan.bAnswer ? MarshDm : Harmony[AtBar];
	};
	const FAcMarshChord& Chord = MarshChords[ChordAt(StatementBar)];
	const float Arc = MarshArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 4 ? MarshClosingFade[StatementBar - 4] : 1.0f);
	const float Eighths = EighthSeconds();
	const float BarSeconds = EighthsPerBar * Eighths;
	const float Swell = Position.PieceBar == 0 ? 1.5f : 0.4f;

	if (Eighth == 0 && (StatementBar % 2 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		// Each chord shimmers until the harmony moves or its two-bar phrase ends.
		int32 Bars = 1;
		while (StatementBar + Bars < AcMarshStatementBars && (StatementBar + Bars) % 2 != 0
			&& ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Low = GetHumanTouch(1 + Voice, 0.02f, 0.06f);
			AddVoice(ETimbre::CelloTremolo, AcLandscapeDarkPitch(Chord.Tremolo[Voice], bDarkMode),
				(Voice == 0 ? 0.024f : 0.016f) * Arc * Low.Lift, Bars * BarSeconds + 0.25f, Voice == 0 ? -0.20f : 0.25f, true,
				ELayer::Ambient, Low.LateSeconds, Swell);
		}
	}

	// The theme: the clarinet's, or in the interlude the trombone's an octave down until the
	// clarinet returns for the cadence. Answer statements hand the second phrase across.
	const bool bTromboneTheme = Plan.bInterlude && StatementBar < AcMarshStatementBars - 1;
	const bool bReply = Plan.bAnswer && Step >= 18 && Step < 36;
	const TArrayView<const FAcLandscapeNote> Phrase = Step < 9 && (Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(HighOpening)
		: bReply ? TArrayView<const FAcLandscapeNote>(TromboneReply)
		: Step >= 36 && Step < 54 && (Arrangement & 64u) != 0 ? TArrayView<const FAcLandscapeNote>(TurnedDevelopment)
		: Step >= 54 && Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(SettledCadence)
		: TArrayView<const FAcLandscapeNote>(Theme);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
			// An octave down, the second phrase's E-F step grinds; the trombone leaves out the F.
			if (bTromboneTheme && Note.Step == 24)
			{
				break;
			}
			if (bReply || bTromboneTheme)
			{
				AddVoice(ETimbre::Trombone, AcLandscapeDarkPitch(Note.Semitones - (bReply ? 0 : 12), bDarkMode),
					0.040f * Touch.Lift, Note.Eighths * Eighths, 0.30f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			AddVoice(ETimbre::Clarinet, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 4 ? 0.041f : 0.048f) * Touch.Lift, Note.Eighths * Eighths + 0.05f, -0.12f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	// The counter-line waits out the trombone's own reply and theme.
	if (Plan.bDescant && !Plan.bAnswer && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : Counter)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.10f);
				AddVoice(ETimbre::Trombone, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.026f * Touch.Lift,
					Note.Eighths * Eighths + 0.2f, 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.6f);
				break;
			}
		}
	}

	// The reeds: a guiro croak once a statement.
	const int32 CroakBar = (Arrangement & 4u) != 0 ? 1 : 4;
	if (!Plan.bInterlude && StatementBar == CroakBar && Eighth == 7)
	{
		AddVoice(ETimbre::Guiro, 0, 0.018f * Plan.Energy, 0.7f, CroakBar == 1 ? 0.55f : -0.50f);
	}

	// The drips: two a bar between the beats in the opening phrase, three in the second,
	// bubbling pairs through the development (and from the start in the fuller statements),
	// one in the cadence. Some statements ripple upward instead of falling.
	if (Plan.bInterlude)
	{
		return;
	}
	static constexpr int32 Fall[9] = {0, 0, 1, 1, 1, 2, 2, 2, 3};
	static constexpr int32 Rise[9] = {3, 3, 2, 2, 2, 1, 1, 1, 0};
	const bool bBubbling = (StatementBar >= 4 && StatementBar < 6) || (Plan.bFull && StatementBar < 6);
	const bool bDrip = bBubbling ? Eighth % 3 != 0
		: StatementBar < 2 ? Eighth == 4 || Eighth == 7
		: StatementBar < 4 ? Eighth == 1 || Eighth == 4 || Eighth == 7
		: Eighth == 4;
	if (bDrip)
	{
		const int32 Tone = Chord.Drips[((Arrangement & 32u) != 0 ? Rise : Fall)[Eighth]];
		const FHumanTouch Touch = GetHumanTouch(7, 0.012f, 0.18f);
		AddVoice(ETimbre::Marimba, AcLandscapeDarkPitch(Tone, bDarkMode), (Eighth % 3 == 1 ? 0.030f : 0.022f) * Arc * Touch.Lift,
			1.2f, Eighth % 3 == 1 ? 0.40f : -0.35f, true, ELayer::Ambient, Touch.LateSeconds);
	}
}
