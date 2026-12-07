#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One open-fifth chord of the pass: the cello section's root and fifth, two viola voices
	// (fifth and octave, never a third) and four tones the strumstick picks through.
	struct FAcHighlandsChord
	{
		int32 Root;
		int32 Fifth;
		int32 Violas[2];
		int32 Strum[4];
	};
}

// Open fifths on D, C, G, F and A: the bed never states a third, so the horn's calls colour
// the harmony and the low register stays clear for creature weight (Lugians live here).
// Every horn, string, flute and strumstick note sits within two semitones of a recorded root.
static constexpr FAcHighlandsChord HighlandsChords[] =
{
	{-12, -5, {7, 12}, {0, 7, 12, 19}},  // D
	{-14, -7, {5, 10}, {-2, 5, 10, 17}}, // C
	{-7, 0, {0, 5}, {5, 12, 17, 24}},    // G
	{-9, -2, {-2, 3}, {3, 10, 15, 22}},  // F
	{-5, 2, {2, 7}, {7, 14, 19, 26}}     // A
};
enum : int32 { HighD, HighC, HighG, HighF, HighA };

static constexpr float HighlandsArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float HighlandsClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddHighlandsScore(uint64 Bar, int32 Eighth)
{
	// Original "High pass": horn calls in open fourths and fifths, answered across the pass by
	// a muted horn's echo, over open-fifth strings. A flute is the wind: long tones in each
	// statement's opening, a line through the development. A finger-picked strumstick is the
	// motion, and in the interlude it plays the calls alone. The calls sit in the horn's warm
	// middle register (D3 down to A2), where it is recorded every few semitones.
	static constexpr FAcLandscapeNote Calls[] =
	{
		{24, -5, 3}, {27, 0, 3}, {30, 2, 6}, {36, 0, 5},
		{48, 0, 3}, {51, 5, 3}, {54, 3, 6}, {60, 2, 3}, {63, -2, 3}, {66, 0, 6},
		{72, -5, 6}, {78, -3, 3}, {81, -5, 9}
	};
	// Answer statements close the second call on the tonic instead of the fifth.
	static constexpr FAcLandscapeNote TonicClose[] = {{60, 5, 3}, {63, 3, 3}, {66, 5, 6}, {72, 0, 6}, {78, 2, 3}, {81, 0, 9}};
	// The echo repeats the end of a call, softer and from the other side.
	static constexpr FAcLandscapeNote CallEcho[] = {{42, 2, 2}, {44, 0, 4}, {90, -3, 2}, {92, -5, 4}};
	static constexpr FAcLandscapeNote CloseEcho[] = {{42, 2, 2}, {44, 0, 4}, {90, 2, 2}, {92, 0, 4}};
	// The flute's air over each opening (two shapes, chosen per statement), a descant over
	// the first call in some statements, and a line through the development.
	static constexpr FAcLandscapeNote AirLow[] = {{0, 19, 9}, {12, 17, 6}, {18, 14, 6}};
	static constexpr FAcLandscapeNote AirHigh[] = {{0, 24, 9}, {12, 22, 6}, {18, 19, 6}};
	static constexpr FAcLandscapeNote FluteDescant[] = {{25, 21, 5}, {30, 19, 6}, {36, 17, 6}, {42, 14, 6}};
	static constexpr FAcLandscapeNote FluteLine[] = {{48, 17, 6}, {54, 19, 6}, {60, 17, 3}, {63, 15, 3}, {66, 14, 6}};
	static constexpr FAcLandscapeNote FluteAnswer[] = {{48, 17, 6}, {54, 19, 6}, {60, 24, 3}, {63, 21, 3}, {66, 19, 6}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {HighD, HighD, HighC, HighD, HighD, HighA, HighD, HighD,
		HighG, HighF, HighC, HighD, HighA, HighG, HighD, HighD};
	static constexpr int32 PassageColour[4] = {HighD, HighF, HighC, HighD};
	// The tonic close turns through G before settling on D.
	static constexpr int32 AnswerHarmony[4] = {HighG, HighG, HighD, HighD};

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
			: AtBar >= 10 && AtBar < 14 && Plan.bAnswer ? AnswerHarmony[AtBar - 10] : Harmony[AtBar];
	};
	const FAcHighlandsChord& Chord = HighlandsChords[ChordAt(StatementBar)];
	const float Arc = HighlandsArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? HighlandsClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 0.8f : 0.2f;

	if (Eighth == 0 && (StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1)))
	{
		// Each open fifth sounds until the harmony moves or its four-bar phrase ends.
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		const float Seconds = Bars * BarSeconds + 0.25f;
		// The cellos step aside while a heavy creature is near; the violas keep the open fifth.
		if (!IsAcMusicHeavyCreatureNear(ScoreParameters))
		{
			const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Root, bDarkMode), 0.020f * Arc * Low.Lift, Seconds, 0.12f,
				true, ELayer::Ambient, Low.LateSeconds, Swell);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Fifth, bDarkMode), 0.013f * Arc * Low.Lift, Seconds, 0.30f,
				true, ELayer::Ambient, Low.LateSeconds + 0.015f, Swell);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Viola = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode), 0.017f * Arc * Viola.Lift,
				Seconds, Voice == 0 ? -0.15f : 0.20f, true, ELayer::Ambient, Viola.LateSeconds, Swell);
		}
	}

	// The calls: the horn's, or in the interlude the strumstick's an octave up until the
	// horn returns for the release.
	const bool bStrumCalls = Plan.bInterlude && Step < 72;
	const bool bClose = Plan.bAnswer && Step >= 60;
	const TArrayView<const FAcLandscapeNote> Phrase = bClose ? TArrayView<const FAcLandscapeNote>(TonicClose)
		: TArrayView<const FAcLandscapeNote>(Calls);
	for (const FAcLandscapeNote& Note : Phrase)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (bStrumCalls)
			{
				AddVoice(ETimbre::Strumstick, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode), 0.050f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.5f, 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
			AddVoice(ETimbre::Horn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(StatementBar >= 12 ? 0.040f : 0.050f) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.10f, -0.22f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	// The interlude has no horn call to echo until its release.
	if (!bStrumCalls)
	{
		for (const FAcLandscapeNote& Note : Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(CloseEcho) : TArrayView<const FAcLandscapeNote>(CallEcho))
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(9, 0.020f, 0.10f);
				AddVoice(ETimbre::MutedHorn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.024f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.10f, 0.45f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}

	// The wind: air over every opening; the descant and development line wait out the interlude.
	const TArrayView<const FAcLandscapeNote> Wind = Step < 24 ? ((Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(AirHigh)
			: TArrayView<const FAcLandscapeNote>(AirLow))
		: Plan.bInterlude ? TArrayView<const FAcLandscapeNote>()
		: Step < 48 ? (Plan.bDescant ? TArrayView<const FAcLandscapeNote>(FluteDescant) : TArrayView<const FAcLandscapeNote>())
		: Plan.bAnswer ? TArrayView<const FAcLandscapeNote>(FluteAnswer) : TArrayView<const FAcLandscapeNote>(FluteLine);
	for (const FAcLandscapeNote& Note : Wind)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.10f);
			AddVoice(ETimbre::FluteVibrato, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.034f * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.1f, 0.40f, true, ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}

	// The strumstick's picking: two strokes a bar under the air, four under the first call,
	// every eighth through the development (and the whole passage in the fuller statements),
	// one in the release. Some statements roll up and down instead of picking.
	if (Plan.bInterlude)
	{
		return;
	}
	static constexpr int32 Pick[6] = {0, 2, 3, 1, 2, 3};
	static constexpr int32 Roll[6] = {0, 1, 2, 3, 2, 1};
	const bool bFlowing = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const bool bStrum = bFlowing ? true
		: StatementBar < 4 ? Eighth == 0 || Eighth == 3
		: StatementBar < 8 ? Eighth != 1 && Eighth != 4
		: StatementBar < 14 && Eighth == 0;
	if (bStrum)
	{
		const int32 Tone = Chord.Strum[((Arrangement & 32u) != 0 ? Roll : Pick)[Eighth]];
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::Strumstick, AcLandscapeDarkPitch(Tone, bDarkMode), (Eighth == 0 ? 0.032f : 0.024f) * Arc * Touch.Lift,
			1.0f, 0.30f, true, ELayer::Ambient, Touch.LateSeconds);
	}
}
