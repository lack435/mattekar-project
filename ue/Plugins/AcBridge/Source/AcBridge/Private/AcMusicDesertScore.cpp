#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

namespace
{
	// One Hijaz chord: the cello section's bass, two viola voices and four tones the oud's
	// ostinato walks through, all in the oud's low register where it is recorded.
	struct FAcDesertChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Oud[4];
	};
}

// Hijaz on D (D Eb F# G A Bb C): the tonic, C minor, G minor and E-flat over the tonic
// pedal, whose Eb leaning onto D is the mode's sigh. The violas never hold the F# the ney
// leans onto from G, and the drone's fifth (A) only sounds under D, never against Bb.
// Every note sits within two semitones of a recorded root: the oud only has G2, A2 and C3,
// so it stays between F#2 and D3.
static constexpr FAcDesertChord DesertChords[] =
{
	{-12, {0, 7}, {-8, -5, 0, -5}},  // D, the violas open (D-A): the ney carries the third
	{-14, {1, 5}, {-7, -2, 0, -2}},  // C minor
	{-7, {0, 8}, {-7, -4, 0, -4}},   // G minor
	{-12, {1, 8}, {-7, -4, -7, -4}}  // E-flat over the D pedal
};
enum : int32 { DesertD, DesertCm, DesertGm, DesertEb };

static constexpr float DesertArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float DesertClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

static int32 DesertPitch(int32 Semitones, bool bDark)
{
	// Under threat the major third darkens (F# -> F); the lowered second stays.
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && PitchClass == 4 ? 1 : 0);
}

void FAcMusicRenderer::AddDesertScore(uint64 Bar, int32 Eighth)
{
	AddDesertTownScore(Bar, Eighth);
	// Original sketch, "Dune shade", hinting at Hijaz in equal temperament without claiming
	// traditional maqam tuning. A breathy bass recorder (a ney's colour) states the theme
	// over a cello drone on the tonic and fifth; the oud keeps a low ostinato and answers
	// the theme from below; violas sigh between the chords; a soft darbuka moves the
	// development. In the interlude the cellos sing the theme an octave lower.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 12, 5}, {6, 7, 3}, {10, 17, 3},
		{14, 16, 5}, {20, 13, 2}, {23, 12, 5},
		{28, 12, 6}, {34, 13, 3}, {37, 16, 5}, {42, 17, 5},
		{48, 17, 5}, {54, 7, 5}, {60, 10, 4},
		{65, 7, 3}, {69, 17, 3},
		{74, 17, 6}, {80, 16, 4}, {84, 13, 3}, {87, 12, 6}
	};
	// Answer statements give the second phrase to the oud, from below the tonic.
	static constexpr FAcLandscapeNote OudReply[] = {{28, -5, 6}, {34, -4, 3}, {37, -5, 5}, {42, -7, 5}};
	// The violas' sighing line over the second phrase in some statements.
	static constexpr FAcLandscapeNote ViolaDescant[] = {{24, 7, 6}, {30, 5, 6}, {36, 7, 6}, {42, 8, 6}};
	static constexpr int32 Harmony[AcLandscapeStatementBars] = {DesertD, DesertGm, DesertD, DesertCm, DesertD, DesertCm, DesertD, DesertGm,
		DesertGm, DesertD, DesertCm, DesertD, DesertGm, DesertD, DesertEb, DesertD};
	static constexpr int32 PassageColour[4] = {DesertD, DesertCm, DesertD, DesertEb};
	static constexpr int32 ReplyHarmony[4] = {DesertD, DesertGm, DesertD, DesertGm};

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
			: AtBar >= 4 && AtBar < 8 && Plan.bAnswer ? ReplyHarmony[AtBar - 4] : Harmony[AtBar];
	};
	const FAcDesertChord& Chord = DesertChords[ChordAt(StatementBar)];
	const float Arc = DesertArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? DesertClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 0.8f : 0.15f;

	if (Eighth == 0)
	{
		const bool bDrone = StatementBar < 8 || StatementBar >= 12;
		const bool bChordChange = StatementBar % 4 == 0 || ChordAt(StatementBar) != ChordAt(StatementBar - 1);
		int32 Bars = 1;
		while ((StatementBar + Bars) % 4 != 0 && ChordAt(StatementBar + Bars) == ChordAt(StatementBar))
		{
			++Bars;
		}
		// The drone holds the tonic and fifth for a whole phrase under the passage and the
		// release; through the development the bass follows the chords.
		if (bDrone ? StatementBar % 4 == 0 : bChordChange)
		{
			const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
			const float Seconds = (bDrone ? 4 : Bars) * BarSeconds + 0.25f;
			AddVoice(ETimbre::Bowed, DesertPitch(bDrone ? -12 : Chord.Bass, bDarkMode), 0.026f * Arc * Low.Lift, Seconds, -0.10f,
				true, ELayer::Ambient, Low.LateSeconds, Swell);
		}
		// The drone's fifth sounds under D alone; against Bb it would grind.
		if (bDrone && bChordChange && ChordAt(StatementBar) == DesertD)
		{
			const FHumanTouch Fifth = GetHumanTouch(4, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, -5, 0.014f * Arc * Fifth.Lift, Bars * BarSeconds + 0.25f, 0.25f, true, ELayer::Ambient,
				Fifth.LateSeconds, Swell);
		}
		if (bChordChange)
		{
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				const FHumanTouch Viola = GetHumanTouch(2 + Voice, 0.03f, 0.08f);
				AddVoice(ETimbre::ViolaSection, DesertPitch(Chord.Violas[Voice], bDarkMode), 0.018f * Arc * Viola.Lift,
					Bars * BarSeconds + 0.25f, Voice == 0 ? 0.10f : 0.30f, true, ELayer::Ambient, Viola.LateSeconds, Swell);
			}
		}
	}

	// The theme: the ney's, except where the oud answers it, and in the interlude the
	// cellos' an octave lower until the ney returns for the release.
	const bool bCelloTheme = Plan.bInterlude && Step < 72;
	const bool bOudReply = Plan.bAnswer && Step >= 28 && Step < 48;
	for (const FAcLandscapeNote& Note : bOudReply ? TArrayView<const FAcLandscapeNote>(OudReply) : TArrayView<const FAcLandscapeNote>(Theme))
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (bOudReply)
			{
				AddVoice(ETimbre::Pluck, DesertPitch(Note.Semitones, bDarkMode), 0.058f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.18f, 0.20f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			else if (bCelloTheme)
			{
				AddVoice(ETimbre::Bowed, DesertPitch(Note.Semitones - 12, bDarkMode), 0.040f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.15f, -0.15f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			else
			{
				AddVoice(ETimbre::BassRecorder, DesertPitch(Note.Semitones, bDarkMode),
					(StatementBar >= 12 ? 0.048f : 0.064f) * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f, -0.12f, true,
					ELayer::Ambient, Touch.LateSeconds);
			}
			break;
		}
	}
	if (Plan.bDescant && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : ViolaDescant)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.10f);
				AddVoice(ETimbre::ViolaSection, DesertPitch(Note.Semitones, bDarkMode), 0.026f * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.2f, 0.35f, true, ELayer::Ambient, Touch.LateSeconds, 0.3f);
				break;
			}
		}
	}

	// The oud's ostinato is the motion: two strokes a bar in the opening, a dum-tek figure
	// through the second phrase (one stroke while the oud itself answers), five strokes
	// through the development, the figure throughout the fuller statements and the
	// interlude, one in the release.
	static constexpr int32 Figure[6] = {0, 1, 2, 2, 1, 3};
	const bool bDevelopment = StatementBar >= 8 && StatementBar < 12;
	const bool bFigure = (Plan.bFull || Plan.bInterlude) && StatementBar < 12;
	const bool bStroke = bDevelopment ? Eighth != 1
		: bFigure ? Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 5
		: StatementBar < 4 ? Eighth == 0 || Eighth == 3
		: StatementBar < 8 ? (bOudReply ? Eighth == 0 : Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 5)
		: StatementBar < 14 && Eighth == 0;
	if (bStroke)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::Pluck, DesertPitch(Chord.Oud[Figure[Eighth]], bDarkMode),
			(Eighth == 0 ? 0.040f : 0.028f) * Arc * Touch.Lift, 0.9f, 0.20f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// A soft darbuka moves the second phrase and the development (dum, tek, a seeded
	// ghost stroke); the danger layer still owns the strong pulse. A finger cymbal marks
	// each statement's start.
	if (!Plan.bInterlude && StatementBar >= 4 && StatementBar < 12)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.008f, 0.12f);
		if (Eighth == 0)
		{
			AddVoice(ETimbre::Drum, -18, 0.020f * Arc * Touch.Lift, 0.5f, -0.10f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		else if (Eighth == 3)
		{
			AddVoice(ETimbre::Drum, 0, 0.011f * Arc * Touch.Lift, 0.3f, 0.30f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		else if (Eighth == ((Arrangement & 1u) != 0 ? 5 : 4) && StatementBar % 2 == 1)
		{
			AddVoice(ETimbre::Drum, 0, 0.007f * Arc * Touch.Lift, 0.3f, 0.35f, false, ELayer::Ambient, Touch.LateSeconds);
		}
	}
	if (StatementBar == 0 && Eighth == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.010f * Plan.Energy, 2.5f, -0.40f);
	}
}
