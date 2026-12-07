#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One chord of the string bed: the cello section's bass, two viola voices, the violin
	// section's top voice and four chord tones the pizzicato ripple walks through.
	struct FAcGrasslandChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Violins;
		int32 Ripple[4];
	};
}

// Dorian chords on D: i, III, VII, IV and v. Every string voice (and the oboe) sits within
// two semitones of a recorded root at the default root, so no section is stretched far
// enough to sound synthetic; the bassoon theme's E and Eb are three from theirs. The violas
// share the bassoon's register, so a chord under one of its suspensions leaves out the note
// it resolves to: C's violas and ripple keep clear of the E below the theme's F, which the
// violins carry an octave or two higher.
static constexpr FAcGrasslandChord GrasslandChords[] =
{
	{-12, {3, 7}, 12, {0, 3, 7, 12}},    // D minor
	{-9, {3, 7}, 10, {3, 7, 10, 15}},    // F
	{-14, {5, 10}, 14, {-2, 5, 10, 14}}, // C
	{-7, {5, 9}, 12, {0, 5, 9, 12}},     // G
	{-5, {2, 7}, 14, {-2, 2, 7, 10}}     // A minor
};
enum : int32 { GrassDm, GrassF, GrassC, GrassG, GrassAm };

// The energy of each statement bar: soft at the start, the development at the peak, easing
// in the release without dropping out, since the next statement follows directly.
static constexpr float GrasslandArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
// The closing statement's release fades further, into the rest.
static constexpr float GrasslandClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddGrasslandScore(uint64 Bar, int32 Eighth)
{
	// Original sketch, "Weathered road". The bassoon theme (D-A-C-A-F-E, an answer, then a
	// falling return) keeps its notes and durations; a string section moves under it, an
	// oboe answers it and a pizzicato ripple carries the development. The default root is D3.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 5}, {6, 7, 2}, {9, 10, 3}, {13, 7, 2}, {16, 3, 3}, {20, 2, 3},
		{24, 0, 5}, {30, 7, 2}, {33, 10, 3}, {37, 9, 2}, {40, 7, 3}, {44, 3, 3},
		{48, 12, 3}, {52, 10, 2}, {55, 7, 4}, {60, 3, 3}, {64, 2, 3}, {68, 0, 3},
		{72, 3, 4}, {78, 2, 4}, {84, 0, 5}
	};
	// Answer statements rise to the octave instead of falling back to the tonic.
	static constexpr FAcLandscapeNote RisingAnswer[] = {{48, 7, 3}, {52, 10, 2}, {55, 12, 4}, {60, 10, 3}, {64, 7, 3}, {68, 5, 3}};
	// The oboe is Grassland's own voice: a counter-line through the development, shaped
	// around whichever theme plays, a descant over the second passage in some statements,
	// and the theme itself in the interlude.
	static constexpr FAcLandscapeNote OboeLine[] = {{49, 15, 3}, {52, 17, 2}, {54, 22, 4}, {58, 19, 2}, {60, 17, 4}, {64, 19, 2}, {66, 17, 2}, {68, 15, 4}};
	static constexpr FAcLandscapeNote OboeAnswer[] = {{49, 15, 3}, {52, 19, 2}, {54, 21, 4}, {58, 19, 2}, {60, 14, 4}, {64, 12, 2}, {66, 14, 6}};
	static constexpr FAcLandscapeNote OboeDescant[] = {{26, 19, 3}, {29, 17, 3}, {32, 14, 4}, {38, 21, 2}, {41, 19, 4}};
	// Harmony moves every bar or two; some statements colour the passage differently, and
	// the answer reharmonises its rising development.
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {GrassDm, GrassDm, GrassF, GrassC, GrassDm, GrassAm, GrassG, GrassDm,
		GrassDm, GrassF, GrassC, GrassDm, GrassG, GrassC, GrassDm, GrassDm};
	static constexpr int32 PassageColour[8] = {GrassDm, GrassC, GrassF, GrassAm, GrassDm, GrassF, GrassG, GrassDm};
	static constexpr int32 AnswerHarmony[4] = {GrassF, GrassDm, GrassAm, GrassC};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 PieceBar = Position.PieceBar;
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const bool bClosing = Position.bClosing;
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const bool bPassageColour = (Arrangement & 8u) != 0;
	const auto ChordAt = [&](int32 AtBar)
	{
		return AtBar < 8 && bPassageColour ? PassageColour[AtBar]
			: AtBar >= 8 && AtBar < 12 && Plan.bAnswer ? AnswerHarmony[AtBar - 8] : Harmony[AtBar];
	};
	const FAcGrasslandChord& Chord = GrasslandChords[ChordAt(StatementBar)];
	const float Arc = GrasslandArc[StatementBar] * Plan.Energy
		* (bClosing && StatementBar >= 12 ? GrasslandClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();

	if (Eighth == 0)
	{
		// A chord sounds until it changes or its four-bar phrase ends; the voices overlap
		// the next chord a little so the section moves legato across statements too.
		if (StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1))
		{
			int32 Bars = 1;
			while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
			{
				++Bars;
			}
			const float Seconds = Bars * BarSeconds + 0.25f;
			const float Swell = PieceBar == 0 ? 0.8f : 0.12f;
			const FHumanTouch Bass = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Bass, bDarkMode), 0.034f * Arc * Bass.Lift, Seconds, 0.28f,
				true, ELayer::Ambient, Bass.LateSeconds, Swell);
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				const FHumanTouch Viola = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
				AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode), 0.022f * Arc * Viola.Lift,
					Seconds, Voice == 0 ? 0.05f : 0.15f, true, ELayer::Ambient, Viola.LateSeconds, Swell);
			}
			// The violins join for the second passage (or from the start in the fuller
			// statements) and climb an octave for the development.
			if (!Plan.bInterlude && StatementBar < 12 && (StatementBar >= 4 || Plan.bFull))
			{
				const FHumanTouch Violins = GetHumanTouch(4, 0.03f, 0.08f);
				const int32 Pitch = Chord.Violins + (StatementBar >= 8 ? 12 : 0);
				AddVoice(ETimbre::ViolinSection, AcLandscapeDarkPitch(Pitch, bDarkMode),
					(StatementBar >= 8 ? 0.017f : 0.020f) * Arc * Violins.Lift, Seconds, -0.3f, true, ELayer::Ambient,
					Violins.LateSeconds, StatementBar == 4 && !Plan.bFull ? 1.0f : 0.12f);
			}
		}
	}

	// In the interlude the oboe carries the theme an octave up until the bassoon's release.
	const bool bOboeTheme = Plan.bInterlude && Step < 72;
	const bool bAlternate = Plan.bAnswer && Step >= 48 && Step < 72;
	const TArrayView<const FAcLandscapeNote> Phrase = bAlternate ? TArrayView<const FAcLandscapeNote>(RisingAnswer)
		: TArrayView<const FAcLandscapeNote>(Theme);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (bOboeTheme)
			{
				AddVoice(ETimbre::Oboe, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode), 0.044f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.1f, -0.1f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			const bool bBowedAnswer = StatementBar >= 8 && StatementBar < 12 && (Arrangement & 2u) != 0;
			AddVoice(bBowedAnswer ? ETimbre::Bowed : ETimbre::Reed, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 12 ? 0.042f : 0.059f) * Touch.Lift, Note.Eighths * EighthSeconds(), 0.12f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	if (Plan.bInterlude)
	{
		return;
	}
	const TArrayView<const FAcLandscapeNote> Oboe = Step >= 48 ? (Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(OboeAnswer)
		: TArrayView<const FAcLandscapeNote>(OboeLine)) : Plan.bDescant ? TArrayView<const FAcLandscapeNote>(OboeDescant)
		: TArrayView<const FAcLandscapeNote>();
	for (const FAcLandscapeNote& Note : Oboe)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.10f);
			AddVoice(ETimbre::Oboe, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.040f * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.1f, -0.1f, true, ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	// The pizzicato ripple is the score's motion: two strokes a bar in the second passage,
	// every eighth through the development (climbing, or rocking in some statements), then one.
	static constexpr int32 Climb[6] = {0, 1, 2, 3, 2, 1};
	static constexpr int32 Rock[6] = {0, 2, 1, 3, 1, 2};
	const bool bRipple = StatementBar >= 8 && StatementBar < 12 ? true
		: StatementBar >= 4 && StatementBar < 8 ? Eighth == 0 || Eighth == 3
		: StatementBar >= 12 && StatementBar < 14 && Eighth == 0;
	if (bRipple)
	{
		const int32 Tone = Chord.Ripple[((Arrangement & 32u) != 0 ? Rock : Climb)[Eighth]];
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::PizzicatoCello, AcLandscapeDarkPitch(Tone, bDarkMode), (Eighth == 0 ? 0.034f : 0.026f) * Arc * Touch.Lift,
			0.7f, 0.22f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// A dry, off-beat wooden pulse gives the ground a physical rhythm.
	const FHumanTouch Knock = GetHumanTouch(8, 0.008f, 0.12f);
	if (StatementBar < 12 && StatementBar % 4 == 2 && (Eighth == 1 || Eighth == 4))
	{
		AddVoice(ETimbre::Wood, Eighth == 1 ? 7 : 12, (Eighth == 1 ? 0.031f : 0.020f) * Knock.Lift, 0.18f, -0.38f,
			false, ELayer::Ambient, Knock.LateSeconds);
	}
	if (StatementBar == 7 && Eighth == 5 && (Arrangement & 4u) != 0)
	{
		AddVoice(ETimbre::Wood, 7, 0.016f * Knock.Lift, 0.15f, 0.35f, false, ELayer::Ambient, Knock.LateSeconds);
	}
}
