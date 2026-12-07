#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in E (GetAcMusicScoreRootOffset), the key of the
// approved "Tenkarrdun" clip: E Aeolian over E, C and D. Danger turns it Phrygian on the bar line
// (the F-sharp falls to F in every octave, AcLandscapeDarkPitch).

// The theme's bass under each of its eight bars (semitones from the tonic): E E E E C E D E.
static constexpr int32 AerlintheBass[8] = {0, 0, 0, 0, -4, 0, -2, 0};

static constexpr float AerlintheArc[AcLandscapeStatementBars] =
{
	0.80f, 0.84f, 0.88f, 0.90f, 0.94f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float AerlintheClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddAerlintheScore(uint64 Bar, int32 Eighth)
{
	// Original "Tenkarrdun", Aerlinthe: a harsh volcanic frontier. A war tuba states a low,
	// heavy lament and answers itself, ending on the octave, under a high cello-section drone
	// on the tonic and fifth that follows the bass; a bass-drum heartbeat and gong swells are
	// the island's breath. The clip's bowed-cymbal swells are left out: the listener hears that
	// colour as horror, not background. The clip's shape, held for three minutes: the variety
	// is its own material (the heartbeat's weight, where the gong falls, how the answer ends),
	// never a brighter or higher layer.
	// Each piece plays one of three laments (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 2}, {2, 7, 1}, {3, 5, 3}, {6, 3, 2}, {8, 2, 1}, {9, 0, 3}, {12, 2, 1}, {13, 3, 2}, {15, 7, 3},
		{18, 5, 3}, {21, 2, 3}, {24, 12, 2}, {26, 10, 1}, {27, 8, 3}, {30, 7, 2}, {32, 8, 1}, {33, 7, 3},
		{36, 5, 2}, {38, 3, 1}, {39, 2, 3}, {42, 0, 6}
	};
	// "Ash fall": from the fifth, sinking into a held tonic halfway, like ash settling.
	static constexpr FAcLandscapeNote AshFall[] =
	{
		{0, 7, 3}, {3, 5, 3}, {6, 3, 2}, {8, 5, 1}, {9, 2, 3}, {12, 0, 6}, {18, 3, 2}, {20, 5, 1}, {21, 7, 3},
		{24, 8, 3}, {27, 7, 2}, {29, 5, 1}, {30, 3, 3}, {33, 2, 3}, {36, 3, 2}, {38, 2, 1}, {39, -2, 3}, {42, 0, 6}
	};
	// "Dericost stones": repeated tonics like stone blocks, then a heavy climb to the octave.
	static constexpr FAcLandscapeNote DericostStones[] =
	{
		{0, 0, 3}, {3, 0, 2}, {5, 3, 1}, {6, 7, 3}, {9, 5, 3}, {12, 3, 2}, {14, 2, 1}, {15, 0, 3}, {18, 7, 6},
		{24, 8, 2}, {26, 7, 1}, {27, 12, 3}, {30, 10, 3}, {33, 7, 3}, {36, 5, 3}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(AshFall), MakeArrayView(DericostStones)
	};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return AerlintheBass[AtBar % 8]; };
	const float Arc = AerlintheArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? AerlintheClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The tuba's lament, the heartbeat and the gong follow the shaped dynamics (Music card 85: the
	// 1 loudest and the bar sliding down, two-bar phrases opening strong, the answer building),
	// and the lament leans into its high notes; the held drone keeps its arc. The make-up holds
	// the score at its approved level.
	constexpr float ShapedDepth = 1.25f;
	constexpr float ShapedMakeup = 1.21f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth);
	};

	// The high drone: the cello section two octaves above the tuba's tonic, with the fifth over
	// the tonic, re-bowed where the bass moves and at least every four bars. The cello's high
	// recordings are split across three of the bank's instruments of the same set.
	if (Eighth == 0 && (StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
			&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
		{
			++Bars;
		}
		const int32 Root = 12 + BassAt(StatementBar);
		const float Seconds = Bars * BarSeconds - 0.3f;
		const float Swell = Position.PieceBar == 0 ? 1.8f : 1.0f;
		const auto CelloAt = [](int32 Semitones)
		{
			return Semitones >= 17 ? ETimbre::CelloSectionHigh : Semitones >= 11 ? ETimbre::CelloCluster : ETimbre::Bowed;
		};
		const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
		AddVoice(CelloAt(Root), Root, 0.021f * Arc * Touch.Lift, Seconds, -0.20f, true, ELayer::Ambient,
			Touch.LateSeconds, Swell);
		if (BassAt(StatementBar) == 0)
		{
			const FHumanTouch Fifth = GetHumanTouch(2, 0.03f, 0.08f);
			AddVoice(CelloAt(Root + 7), Root + 7, 0.014f * Arc * Fifth.Lift, Seconds - 0.1f, 0.20f, true, ELayer::Ambient,
				Fifth.LateSeconds + 0.1f, Swell);
		}
	}

	// The heartbeat: the bass drum on the bar and, lighter, on the second beat; the climax
	// statements add a third, softer stroke. It rests in the interlude and steps aside for heavy
	// creatures, whose cues share its register.
	if (!Plan.bInterlude && !bHeavy)
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.45f : Eighth == 5 && Plan.bFull ? 0.25f : 0.0f;
		if (Weight > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.12f);
			AddVoice(ETimbre::BassDrumLarge, 0, 0.058f * Weight * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.9f, -0.05f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The gong swells on the clip's bars, or in some statements on the bars between, so the
	// breath falls differently each time.
	if (Eighth == 0)
	{
		const bool bShifted = (Arrangement & 8u) != 0;
		const bool bGong = bShifted ? StatementBar % 4 == 2 : StatementBar % 4 == 0 && StatementBar > 0;
		if (bGong || Position.PieceBar == 0)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.02f, 0.10f);
			AddVoice(ETimbre::Gong, 0, 0.043f * Arc * Shaped(0, 0.0f) * Touch.Lift, 3.0f, 0.10f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The war tuba: the theme low (bars 0-7) and its own answer (bars 8-15), which closes on the
	// octave; answer statements leave it open on the fifth instead, never higher.
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const bool bLast = ThemeStep == 42;
		const int32 Tone = bLast && bAnswerHalf ? (Plan.bAnswer ? 7 : 12) : Note.Semitones;
		const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.08f);
		// The lament leans into its high notes (the C above and up to the octave).
		const float Level = Shaped(Eighth, Tone >= 8 ? 1.5f : 0.0f);
		AddVoice(ETimbre::WarTuba, AcLandscapeDarkPitch(Tone, bDarkMode) - 12,
			(Plan.bInterlude ? 0.080f : 0.073f) * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.95f, -0.05f, true,
			ELayer::Ambient, Touch.LateSeconds);
		break;
	}
}
