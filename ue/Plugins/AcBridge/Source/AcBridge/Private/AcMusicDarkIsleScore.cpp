#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in C (GetAcMusicScoreRootOffset -2), the key of the
// approved temple-duet clip: C Phrygian over C, D-flat, A-flat and B-flat. Danger turns it
// Locrian on the bar line: the fifth falls to G-flat, and the drone drops its fifth for the
// octave so the bed never holds the natural fifth against it.
static int32 DarkIslePitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && PitchClass == 7 ? Semitones - 1 : Semitones;
}

// The theme's bass under each of its eight bars: C C C D-flat A-flat A-flat B-flat C.
static constexpr int32 DarkIsleBass[8] = {0, 0, 0, 1, -4, -4, -2, 0};

static constexpr float DarkIsleArc[AcLandscapeStatementBars] =
{
	0.80f, 0.83f, 0.86f, 0.89f, 0.92f, 0.95f, 0.96f, 0.94f,
	0.92f, 0.94f, 0.97f, 0.98f, 0.95f, 0.91f, 0.87f, 0.83f
};
static constexpr float DarkIsleClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddDarkIsleScore(uint64 Bar, int32 Eighth)
{
	// Original "Temple of N'cthail", the Dark Isle, risen from the seabed with its Falatacot
	// temples: a warm marimba states a slow, narrow theme that opens with the Falatacot cell
	// (fifth, fourth, fifth) and sinks, and a soft Renaissance organ answers it, over a cello
	// drone on the Phrygian bass, a soft frame drum on every downbeat and a finger cymbal every
	// fourth bar. No bowed cymbals (the listener: too intense for background music). The
	// statements trade who calls: the answer statements give the organ the statement and the
	// marimba the answer, and the interlude is the organ alone over the drone, the drum resting.
	// Each piece plays one of three themes (Music card 83), every one opening with the cell: the
	// approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 5, 3}, {9, 3, 3}, {12, 1, 5}, {17, 0, 1}, {18, 1, 6},
		{24, 3, 3}, {27, 5, 1}, {28, 7, 2}, {30, 8, 3}, {33, 7, 3}, {36, 5, 2}, {38, 3, 1}, {39, 1, 3}, {42, 0, 6}
	};
	// "Sunken seal": the cell, then a slow sink to a held tonic and a low leading-tone close.
	static constexpr FAcLandscapeNote SunkenSeal[] =
	{
		{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 8, 3}, {9, 7, 3}, {12, 5, 2}, {14, 3, 1}, {15, 1, 3}, {18, 0, 6},
		{24, 1, 3}, {27, 3, 1}, {28, 1, 2}, {30, 5, 3}, {33, 3, 3}, {36, 1, 3}, {39, -2, 3}, {42, 0, 6}
	};
	// "Grael sleeps": the cell, then a held fourth that sighs down through the flat second.
	static constexpr FAcLandscapeNote GraelSleeps[] =
	{
		{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 3, 3}, {9, 1, 2}, {11, 3, 1}, {12, 5, 6}, {18, 3, 3}, {21, 1, 3},
		{24, 0, 3}, {27, 1, 1}, {28, 3, 2}, {30, 5, 3}, {33, 7, 3}, {36, 5, 2}, {38, 3, 1}, {39, 1, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(SunkenSeal), MakeArrayView(GraelSleeps)
	};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const auto BassAt = [](int32 AtBar) { return DarkIsleBass[AtBar % 8]; };
	const float Arc = DarkIsleArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? DarkIsleClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The duet, the frame drum and the finger cymbal follow the score's own shaped dynamics
	// (Music card 85), a temple's: flat within the bar, a weighty downbeat only every second bar
	// like a slow tide, the theme leaning into its top note; the held cello drone keeps its arc.
	// The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile TempleDynamics{{0.0f, -0.6f, -0.8f, -0.6f, -1.0f, -1.2f}, {0.0f, -2.5f, -0.8f, -2.5f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.14f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, TempleDynamics);
	};
	const bool bAnswerHalf = StatementBar >= 8;
	// The cello's lowest notes come from its low recordings of the same section.
	const auto CelloAt = [&](int32 Tone)
	{
		const int32 Midi = ScoreParameters.RootMidi + Tone;
		return Midi <= 41 || (Midi >= 46 && Midi <= 48) ? ETimbre::CelloSectionLow : ETimbre::Bowed;
	};

	// The bed: the cello drone on the bass, re-bowed where it moves and at least every four
	// bars, with the fifth (the octave under danger) over the tonic.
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
		AddVoice(CelloAt(Root), Root, 0.016f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.2f, true, ELayer::Ambient,
			Touch.LateSeconds, Position.PieceBar == 0 ? 1.8f : 0.8f);
		if (Root == 0)
		{
			const int32 Pedal = bDarkMode ? 12 : 7;
			AddVoice(CelloAt(Pedal), Pedal, 0.010f * Arc * Touch.Lift, Bars * BarSeconds - 0.4f, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.1f, Position.PieceBar == 0 ? 1.8f : 0.8f);
		}
	}

	// The temple: a soft frame drum on every downbeat, a lighter second stroke in the fuller
	// statements, and a finger cymbal on the second beat of every fourth bar; all of it rests
	// in the interlude, where the organ is alone over the drone.
	if (!Plan.bInterlude)
	{
		if (Eighth == 0 && !bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.01f, 0.15f);
			AddVoice(ETimbre::Drum, 0, 0.022f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.9f, -0.05f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Eighth == 3 && Plan.bFull && StatementBar % 2 == 1 && !bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.01f, 0.15f);
			AddVoice(ETimbre::Drum, 0, 0.009f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.6f, 0.10f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Eighth == 3 && StatementBar % 4 == 3)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.01f, 0.15f);
			AddVoice(ETimbre::FingerCymbal, 0, 0.012f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 1.2f, 0.30f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The theme at C4: the marimba states and the organ answers, as the clip has it; answer
	// statements swap them, and the interlude gives the organ both halves.
	const bool bOrgan = Plan.bInterlude || (Plan.bAnswer ? !bAnswerHalf : bAnswerHalf);
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const int32 Tone = 12 + DarkIslePitch(Note.Semitones, bDarkMode);
		const float Seconds = Note.Eighths * EighthSeconds();
		const float Level = Shaped(Eighth, Note.Semitones >= 8 ? 1.5f : 0.0f);
		if (bOrgan)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
			AddVoice(ETimbre::RenaissanceOrgan, Tone, (Plan.bInterlude ? 0.024f : 0.028f) * Level * Touch.Lift, Seconds, 0.10f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.15f);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.012f, 0.10f);
			AddVoice(ETimbre::Marimba, Tone, 0.032f * Level * Touch.Lift, Seconds + 0.7f, -0.10f, true, ELayer::Ambient,
				Touch.LateSeconds);
		}
		break;
	}
}
