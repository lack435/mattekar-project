#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in G (GetAcMusicScoreRootOffset +5), the key of the
// approved Yalaini clip: G Lydian over G, A, E and D. Danger darkens it on the bar line toward
// Dorian: the raised fourth, the major third and the major seventh each fall a semitone.
static int32 AsheronDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && (PitchClass == 4 || PitchClass == 6 || PitchClass == 11) ? Semitones - 1 : Semitones;
}

// The theme's bass under each of its eight bars: G G A G E E D G.
static constexpr int32 AsheronBass[8] = {0, 0, 2, 0, -3, -3, -5, 0};
// Lydian's scale, for the chord strokes (root, third and fifth over each bass).
static constexpr int32 AsheronLydian[7] = {0, 2, 4, 6, 7, 9, 11};

static constexpr float AsheronArc[AcLandscapeStatementBars] =
{
	0.80f, 0.84f, 0.88f, 0.90f, 0.94f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float AsheronClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

bool IsAcAsheronHarpsichordHalf(const FAcLandscapePosition& Position, uint32 PieceVariation)
{
	// The opening's statement, the return's first half (wherever the piece puts the return) and
	// the closing's answer.
	const bool bAnswerHalf = Position.StatementBar >= 8;
	return (Position.Statement == 0 && !bAnswerHalf) || (IsAcLandscapeReturn(Position, PieceVariation) && !bAnswerHalf)
		|| (Position.bClosing && bAnswerHalf);
}

void FAcMusicRenderer::AddAsheronScore(uint64 Bar, int32 Eighth)
{
	// Original "Yalaini", Asheron's Isle: a French harpsichord states the theme, then steps back
	// to soft chord strokes on each downbeat while a solo trumpet sings it, over a viola drone on
	// the Lydian bass and sparse, distant tubular bells. No drums. The harpsichord as the only
	// lead tires the ear, so across the piece the trumpet takes most halves outright (with the
	// strokes under it) and the harpsichord states only the opening, the return's first half
	// and the closing answer.
	// Each piece plays one of three themes (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 3}, {3, 2, 3}, {6, 4, 3}, {9, 6, 2}, {11, 4, 1}, {12, 7, 6}, {18, 9, 3}, {21, 7, 2}, {23, 6, 1},
		{24, 7, 3}, {27, 4, 3}, {30, 9, 2}, {32, 11, 1}, {33, 12, 3}, {36, 9, 2}, {38, 7, 1}, {39, 2, 3}, {42, 0, 6}
	};
	// "Sanctum steps": from the fifth down to a held tonic, then up to the octave.
	static constexpr FAcLandscapeNote SanctumSteps[] =
	{
		{0, 7, 3}, {3, 6, 2}, {5, 7, 1}, {6, 9, 3}, {9, 7, 3}, {12, 4, 3}, {15, 2, 3}, {18, 0, 6}, {24, 4, 2},
		{26, 6, 1}, {27, 7, 3}, {30, 9, 3}, {33, 12, 3}, {36, 11, 2}, {38, 9, 1}, {39, 2, 3}, {42, 0, 6}
	};
	// "Spiral path": a rising arpeggio to a held octave, then a winding fall.
	static constexpr FAcLandscapeNote SpiralPath[] =
	{
		{0, 0, 2}, {2, 4, 1}, {3, 7, 3}, {6, 6, 2}, {8, 9, 1}, {9, 7, 3}, {12, 12, 6}, {18, 11, 3}, {21, 9, 2},
		{23, 7, 1}, {24, 6, 3}, {27, 7, 3}, {30, 4, 2}, {32, 2, 1}, {33, 4, 3}, {36, 6, 2}, {38, 4, 1}, {39, 2, 3},
		{42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(SanctumSteps), MakeArrayView(SpiralPath)
	};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return AsheronBass[AtBar % 8]; };
	const float Arc = AsheronArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? AsheronClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The theme, the chord strokes and the bells follow the score's own shaped dynamics (Music
	// card 85), a courtly one: a clear 1, a softer 4 and little decay between, a four-bar phrase
	// opening strong, the theme leaning into its top notes; the held viola drone keeps its arc.
	// The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile CourtDynamics{{0.0f, -1.8f, -2.0f, -1.0f, -2.0f, -2.2f}, {0.0f, -1.0f, -0.5f, -1.5f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.03f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, CourtDynamics);
	};
	const bool bAnswerHalf = StatementBar >= 8;
	const bool bHarpsichord = IsAcAsheronHarpsichordHalf(Position, Variation(Position.Piece));

	// The viola drone on the bass, the fifth over the tonic, re-bowed where the bass moves.
	if (Eighth == 0 && !bHeavy && (StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
			&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
		{
			++Bars;
		}
		const int32 Root = BassAt(StatementBar);
		const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
		AddVoice(ETimbre::ViolaSection, Root, 0.016f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.2f, true, ELayer::Ambient,
			Touch.LateSeconds, Position.PieceBar == 0 ? 1.8f : 0.6f);
		if (Root == 0)
		{
			AddVoice(ETimbre::ViolaSection, 7, 0.010f * Arc * Touch.Lift, Bars * BarSeconds - 0.4f, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.1f, Position.PieceBar == 0 ? 1.8f : 0.6f);
		}
	}

	// The harpsichord's chord strokes under the trumpet, as the clip has them: a major triad
	// (root, third, fifth) on each bar's bass, on the downbeat.
	if (!bHarpsichord && Eighth == 0)
	{
		const int32 Root = BassAt(StatementBar);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			static constexpr int32 Triad[3] = {0, 4, 7};
			const int32 Tone = Root + Triad[Voice];
			const FHumanTouch Touch = GetHumanTouch(2 + Voice, 0.01f, 0.12f);
			AddVoice(ETimbre::HarpsichordFrench, AsheronDarkPitch(Tone, bDarkMode), 0.022f * Arc * Shaped(0, 0.0f) * Touch.Lift, 1.2f,
				-0.2f + 0.2f * Voice, true, ELayer::Ambient, 0.025f * Voice + Touch.LateSeconds);
		}
	}

	// The distant bells: a chord tone of the bar, high, on the first or second beat of some bars.
	if ((Eighth == 0 || Eighth == 3) && (Variation(Bar * 6 + Eighth) % 8u) == 0)
	{
		// A tone of the scale's own triad on the bass, an octave up.
		const int32 Root = BassAt(StatementBar);
		const int32 Degree = Root == 0 ? 0 : Root == 2 ? 1 : Root == -3 ? 5 : 4;
		const int32 Index = Degree + 2 * static_cast<int32>(Variation(Bar + 17) % 3u);
		const int32 Tone = 12 + AsheronLydian[Index % 7] + 12 * (Index / 7) - (Degree >= 4 ? 12 : 0);
		// Kept under the clip's ceiling (G5), near the bells' highest recording.
		const bool bInRange = ScoreParameters.RootMidi + Tone <= 79;
		const FHumanTouch Touch = GetHumanTouch(5, 0.02f, 0.15f);
		if (bInRange)
		{
			AddVoice(ETimbre::TubularBells2, AsheronDarkPitch(Tone, bDarkMode), 0.018f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 1.2f, 0.35f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// The theme, the harpsichord's at G4 or the trumpet's at G3; the second half closes on the
	// octave. Answer statements leave the trumpet's close open on the fifth in some pieces.
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const bool bLast = ThemeStep == 42 && bAnswerHalf;
		const int32 Close = Plan.bAnswer && (Arrangement & 64u) != 0 ? 7 : 12;
		const int32 Tone = AsheronDarkPitch(bLast ? Close : Note.Semitones, bDarkMode);
		const float Seconds = Note.Eighths * EighthSeconds();
		const float Level = Shaped(Eighth, Note.Semitones >= 9 ? 1.5f : 0.0f);
		if (bHarpsichord)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.012f, 0.10f);
			AddVoice(ETimbre::HarpsichordFrench, Tone + 12, 0.080f * Level * Touch.Lift, Seconds, 0.15f, true, ELayer::Ambient,
				Touch.LateSeconds);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.015f, 0.08f);
			AddVoice(ETimbre::TrumpetSustain, Tone, 0.074f * Level * Touch.Lift, Seconds, -0.1f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.06f);
		}
		break;
	}
}
