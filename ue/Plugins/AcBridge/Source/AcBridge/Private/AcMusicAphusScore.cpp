#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in A (GetAcMusicScoreRootOffset -5, so the root is
// A2 and the clip's registers hold: the sax at A2, the kalimba at A3, the drone at A1), the key
// of the approved duet clip: A Mixolydian over A, G and D. Danger turns it Phrygian on the bar
// line: the second, the third and the sixth each fall a semitone.
static int32 AphusPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && (PitchClass == 2 || PitchClass == 4 || PitchClass == 9) ? Semitones - 1 : Semitones;
}

// The theme's bass under each of its eight bars: A A A G D D G A.
static constexpr int32 AphusBass[8] = {0, 0, 0, -2, 5, 5, -2, 0};

static constexpr float AphusArc[AcLandscapeStatementBars] =
{
	0.84f, 0.87f, 0.90f, 0.92f, 0.95f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.89f, 0.85f
};
static constexpr float AphusClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// Mixolydian's scale, for the tuned tom's chord over each bass.
static constexpr int32 AphusMixolydian[7] = {0, 2, 4, 5, 7, 9, 10};

void FAcMusicRenderer::AddAphusScore(uint64 Bar, int32 Eighth)
{
	// Original "Oolutanga's Refuge", Aphus Lassel, the jungle island of the freed tuskers: a
	// bear sax and a Kenyan kalimba trade a hopping theme phrase by phrase -- the sax calls the
	// first and third two-bar phrases and the kalimba answers; in the second half they swap,
	// the kalimba calling and the sax having the last word. Under them a contrabass drone on the
	// Mixolydian bass, a low tom on the chord (the first and second beats), conga on the off
	// eighths and a light shaker. Tuskers are "some funny, some mean... a bit bananas", so the
	// fuller statements trade single bars instead of phrases, and some statements make the sax
	// the mean tusker: short stomping notes with a bass-drum stomp under its turns. The
	// interlude is the kalimba alone over the drone and the shaker.
	// Each piece plays one of three themes (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 1}, {1, 4, 1}, {2, 7, 1}, {3, 9, 2}, {5, 7, 1}, {6, 5, 2}, {8, 4, 1}, {9, 2, 3}, {12, 0, 1},
		{13, 4, 1}, {14, 7, 1}, {15, 12, 3}, {18, 10, 2}, {20, 9, 1}, {21, 7, 3}, {24, 9, 1}, {25, 7, 1},
		{26, 9, 1}, {27, 12, 3}, {30, 10, 2}, {32, 7, 1}, {33, 9, 3}, {36, 7, 2}, {38, 4, 1}, {39, 2, 3}, {42, 0, 6}
	};
	// "Banana run": hopping down the triad, up to the octave, and tumbling home.
	static constexpr FAcLandscapeNote BananaRun[] =
	{
		{0, 7, 1}, {1, 4, 1}, {2, 0, 1}, {3, 4, 2}, {5, 7, 1}, {6, 9, 2}, {8, 7, 1}, {9, 4, 3}, {12, 5, 1},
		{13, 9, 1}, {14, 12, 1}, {15, 10, 3}, {18, 7, 2}, {20, 9, 1}, {21, 5, 3}, {24, 4, 1}, {25, 7, 1}, {26, 12, 1},
		{27, 10, 2}, {29, 7, 1}, {30, 9, 3}, {33, 5, 2}, {35, 4, 1}, {36, 2, 2}, {38, 4, 1}, {39, 2, 3}, {42, 0, 6}
	};
	// "Tusker stomp": heavier, longer notes for the mean sax.
	static constexpr FAcLandscapeNote TuskerStomp[] =
	{
		{0, 0, 2}, {2, 0, 1}, {3, 5, 3}, {6, 7, 2}, {8, 5, 1}, {9, 4, 3}, {12, 2, 2}, {14, 4, 1}, {15, 0, 3},
		{18, 7, 3}, {21, 5, 3}, {24, 0, 2}, {26, 4, 1}, {27, 7, 3}, {30, 12, 2}, {32, 10, 1}, {33, 9, 3}, {36, 5, 2},
		{38, 4, 1}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(BananaRun), MakeArrayView(TuskerStomp)
	};
	static constexpr float Shake[6] = {0.0f, 0.6f, 0.4f, 0.0f, 0.6f, 0.4f};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return AphusBass[AtBar % 8]; };
	const float Arc = AphusArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? AphusClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	// Tuskers are heavy creatures, and the island is full of them: while one is near, its own
	// cue carries the low end, so the drone lifts an octave, the tom plays lighter and the
	// bass-drum stomp rests, but the texture holds.
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The duet and the drums follow the score's own shaped dynamics (Music card 85), a playful,
	// lopsided one: the off-eighths under the conga leaning in, while the mean tusker's stomping
	// statements hit the 1 and the 4 hard; the theme leans into its top notes and the held drone
	// keeps its arc. The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile RompDynamics{{0.0f, -3.5f, -0.5f, -1.5f, -3.5f, -0.3f}, {0.0f, -1.0f, -0.5f, -1.5f}};
	static constexpr FAcShapedProfile StompDynamics{{1.0f, -3.0f, -3.0f, 1.0f, -3.0f, -3.0f}, {0.0f, -1.0f, -0.5f, -1.5f}};
	const FAcShapedProfile& Profile = !Plan.bInterlude && (Arrangement & 4u) != 0 ? StompDynamics : RompDynamics;
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.06f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, Profile);
	};
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	// Who plays this step: phrases (two bars) normally, single bars in the fuller statements.
	const bool bByBar = Plan.bFull;
	const bool bFirstVoice = bByBar ? (ThemeStep / 6) % 2 == 0 : (ThemeStep / 12) % 2 == 0;
	const bool bSax = !Plan.bInterlude && (bAnswerHalf ? !bFirstVoice : bFirstVoice);
	// The mean tusker: some statements stamp the sax's turns.
	const bool bStomp = !Plan.bInterlude && (Arrangement & 4u) != 0;

	// The contrabass drone on the bass, with the fifth over the tonic; an octave up (A2) while
	// a heavy creature is near, the upper notes on the cello section. A heavy creature arriving
	// or leaving mid-bow re-bows the drone in its new octave on that bar line.
	const bool bRebow = Eighth == 0 && bHeavyChanged;
	if (bRebow)
	{
		// The drone is the score's only bowed voice.
		ReleaseVoices(ELayer::Ambient, ETimbre::Bowed, 0.3f);
	}
	if (Eighth == 0 && (bRebow || StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
			&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
		{
			++Bars;
		}
		const int32 Octave = bHeavy ? 0 : -12;
		const auto DroneAt = [&](int32 Tone)
		{
			const int32 Midi = ScoreParameters.RootMidi + Tone;
			return Midi < 35 ? ETimbre::ContrabassLow : Midi <= 47 ? ETimbre::Contrabass : ETimbre::Bowed;
		};
		const int32 Tone = Octave + BassAt(StatementBar);
		const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
		AddVoice(DroneAt(Tone), Tone,
			0.018f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.2f, true, ELayer::Ambient, Touch.LateSeconds,
			Position.PieceBar == 0 ? 1.2f : 0.5f);
		if (BassAt(StatementBar) == 0)
		{
			AddVoice(DroneAt(Octave + 7), Octave + 7, 0.010f * Arc * Touch.Lift, Bars * BarSeconds - 0.4f, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.1f, Position.PieceBar == 0 ? 1.2f : 0.5f);
		}
	}

	// The drums: the tom on the two beats, conga on the off eighths, the shaker light; the
	// interlude keeps only the shaker. A stomping statement puts a bass-drum stomp under the
	// sax's bars.
	if (!Plan.bInterlude)
	{
		if (Eighth == 0 || Eighth == 3)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.15f);
			// The tuned tom on the chord tone of the bar nearest its own pitch, as the clip retuned it.
			int32 Triad[3]{};
			GetAcLandscapeTriad(AphusMixolydian, BassAt(StatementBar), Triad);
			for (int32& Tone : Triad)
			{
				Tone = AphusPitch(Tone, bDarkMode);
			}
			AddVoice(ETimbre::TomMalletTuned, GetAcMusicTunedDrumTone(ScoreParameters.RootMidi, Triad, AcMusicTunedTomMidi),
				(Eighth == 0 ? 0.030f : 0.018f) * (bHeavy ? 0.6f : 1.0f) * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.6f, -0.1f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Eighth == 2 || Eighth == 5)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.15f);
			AddVoice(ETimbre::CongaOpen, 0, (Eighth == 2 ? 0.022f : 0.026f) * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.5f, 0.25f, false,
				ELayer::Ambient, Touch.LateSeconds);
		}
		if (bStomp && bSax && (Eighth == 0 || Eighth == 3) && !bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.10f);
			AddVoice(ETimbre::BassDrumLarge, 0, (Eighth == 0 ? 0.034f : 0.024f) * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.8f, 0.0f, false,
				ELayer::Ambient, Touch.LateSeconds);
		}
	}
	if (Shake[Eighth] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.20f);
		AddVoice(ETimbre::Shaker, 0, (Plan.bInterlude ? 0.011f : 0.014f) * Shake[Eighth] * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.3f, 0.35f,
			false, ELayer::Ambient, Touch.LateSeconds);
	}

	// The theme: the sax at A2, the kalimba at A3; the second half closes on the octave.
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const bool bLast = ThemeStep == 42 && bAnswerHalf;
		const int32 Tone = AphusPitch(bLast ? 12 : Note.Semitones, bDarkMode);
		const float Seconds = Note.Eighths * EighthSeconds();
		const float Level = Shaped(Eighth, Note.Semitones >= 10 ? 1.5f : 0.0f);
		if (bSax)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.015f, 0.10f);
			AddVoice(ETimbre::BaritoneSax, Tone, 0.100f * Level * Touch.Lift, Seconds * (bStomp ? 0.55f : 0.9f), -0.10f, true,
				ELayer::Ambient, Touch.LateSeconds, bStomp ? 0.02f : 0.03f);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.10f);
			AddVoice(ETimbre::KalimbaKenya, Tone + 12, 0.115f * Level * Touch.Lift, Seconds + 0.5f, 0.15f, true, ELayer::Ambient,
				Touch.LateSeconds);
		}
		break;
	}
}
