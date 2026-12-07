#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in C (GetAcMusicScoreRootOffset -2), the key of the
// approved Summer Palace clip: C Dorian over C, F, B-flat and G. Danger turns it Phrygian on the
// bar line like the other Dorian landscapes (AcLandscapeDarkPitch).

// The theme's bass under each of its eight bars: C C F C B-flat B-flat G C.
static constexpr int32 VissidalBass[8] = {0, 0, 5, 0, -2, -2, -5, 0};
// Dorian's scale, for the kalimba's chord tones over each bass.
static constexpr int32 VissidalDorian[7] = {0, 2, 3, 5, 7, 9, 10};

static constexpr float VissidalArc[AcLandscapeStatementBars] =
{
	0.82f, 0.86f, 0.90f, 0.92f, 0.95f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float VissidalClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// The harp's themes over eight bars of six eighths, each opening with the Falatacot cell: each
// piece plays one of three (Music card 83), the approved one or an alternate.
static constexpr FAcLandscapeNote VissidalTheme[] =
{
	{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 9, 2}, {8, 10, 1}, {9, 12, 3}, {12, 10, 2}, {14, 9, 1}, {15, 7, 3},
	{18, 5, 2}, {20, 3, 1}, {21, 2, 3}, {24, 3, 2}, {26, 5, 1}, {27, 7, 3}, {30, 12, 3}, {33, 10, 2}, {35, 9, 1},
	{36, 7, 3}, {39, 5, 2}, {41, 2, 1}, {42, 0, 6}
};
// "High tide": the cell, a leap to the octave, a held octave, then the ebb.
static constexpr FAcLandscapeNote VissidalHighTide[] =
{
	{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 12, 3}, {9, 10, 2}, {11, 9, 1}, {12, 7, 3}, {15, 9, 2}, {17, 10, 1},
	{18, 12, 6}, {24, 10, 2}, {26, 9, 1}, {27, 7, 3}, {30, 5, 2}, {32, 3, 1}, {33, 5, 3}, {36, 3, 2}, {38, 2, 1},
	{39, 2, 3}, {42, 0, 6}
};
// "Palace stair": the cell, a quick stepwise climb, and a long descending stair.
static constexpr FAcLandscapeNote VissidalPalaceStair[] =
{
	{0, 7, 3}, {3, 5, 1}, {4, 7, 2}, {6, 9, 1}, {7, 10, 1}, {8, 12, 4}, {12, 9, 2}, {14, 7, 1}, {15, 5, 3},
	{18, 3, 3}, {21, 2, 3}, {24, 3, 1}, {25, 5, 1}, {26, 7, 1}, {27, 9, 3}, {30, 7, 2}, {32, 3, 1}, {33, 5, 3},
	{36, 2, 3}, {39, -2, 3}, {42, 0, 6}
};
static const TArrayView<const FAcLandscapeNote> VissidalThemes[AcRegionThemes] =
{
	MakeArrayView(VissidalTheme), MakeArrayView(VissidalHighTide), MakeArrayView(VissidalPalaceStair)
};
// A harp note rings 0.4 s past its written length: up to two eighths at the drive's fastest push.
static constexpr int32 VissidalHarpRingEighths = 2;

bool GetAcVissidalHarpNote(int32 Theme, int32 ThemeStep, bool bAnswerHalf, int32& OutTone, int32& OutEighths)
{
	for (const FAcLandscapeNote& Note : VissidalThemes[FMath::Clamp(Theme, 0, AcRegionThemes - 1)])
	{
		if (Note.Step == ThemeStep)
		{
			// At C4; the answer half closes on the upper tonic.
			OutTone = 12 + (Note.Step == 42 && bAnswerHalf ? 12 : Note.Semitones);
			OutEighths = Note.Eighths;
			return true;
		}
	}
	return false;
}

bool IsAcVissidalSparkleClear(int32 Theme, int32 ThemeStep, bool bAnswerHalf, bool bDark, int32 Tone)
{
	// Every harp note still sounding at ThemeStep, ringing past its written length, including the
	// previous half's closing note ringing into this half's first eighths.
	for (int32 Step = ThemeStep - VissidalHarpRingEighths - 6; Step <= ThemeStep; ++Step)
	{
		const bool bPreviousHalf = Step < 0;
		int32 HarpTone = 0;
		int32 Eighths = 0;
		if (!GetAcVissidalHarpNote(Theme, bPreviousHalf ? Step + 48 : Step, bPreviousHalf ? !bAnswerHalf : bAnswerHalf, HarpTone,
			Eighths) || ThemeStep >= Step + Eighths + VissidalHarpRingEighths)
		{
			continue;
		}
		const int32 Interval = FMath::Abs(Tone - AcLandscapeDarkPitch(HarpTone, bDark)) % 12;
		if (Interval == 1 || Interval == 11)
		{
			return false;
		}
	}
	return true;
}

void FAcMusicRenderer::AddVissidalScore(uint64 Bar, int32 Eighth)
{
	// Original "Summer Palace", Vissidal, the Falatacot palace raised from the sea floor: a folk
	// harp states a theme that opens with the Falatacot cell the Dark Isle shares (fifth, fourth,
	// fifth) but rises in a wave to the upper tonic and falls back, and answers it, over a cello
	// drone on the Dorian bass, a Tanzanian kalimba's chord-tone sparkle and a small frame drum's
	// lilting barcarolle. Lighter than the Dark Isle's temple duet, and kept apart from it: no
	// marimba, no organ, a lilt instead of a single slow stroke. The interlude is still water:
	// the harp alone with the sparkle, the drum resting.
	// The barcarolle: eighths 1, 3, 4 and 6 of the bar, strong-light-strong-light.
	static constexpr float Lilt[6] = {1.0f, 0.0f, 0.35f, 0.7f, 0.0f, 0.35f};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const auto BassAt = [](int32 AtBar) { return VissidalBass[AtBar % 8]; };
	const float Arc = VissidalArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? VissidalClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The harp, the frame drum's lilt and the kalimba follow the score's own shaped dynamics
	// (Music card 85), a barcarolle's: the lilt's strong 1, light 3 and fuller 4, two-bar phrases
	// rocking rather than falling away, the harp leaning into its top notes; the held cello drone
	// keeps its arc. The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile BarcarolleDynamics{{0.0f, -3.5f, -2.0f, -1.0f, -3.5f, -2.0f}, {0.0f, -1.0f, 0.0f, -1.0f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.11f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, BarcarolleDynamics);
	};
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	const int32 Theme = RegionTheme(Position.Piece);
	const auto CelloAt = [&](int32 Tone)
	{
		const int32 Midi = ScoreParameters.RootMidi + Tone;
		return Midi <= 41 || (Midi >= 46 && Midi <= 48) ? ETimbre::CelloSectionLow : ETimbre::Bowed;
	};

	// The cello drone on the bass, with the fifth over the tonic.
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
		AddVoice(CelloAt(Root), Root, 0.020f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.2f, true, ELayer::Ambient,
			Touch.LateSeconds, Position.PieceBar == 0 ? 1.6f : 0.6f);
		if (Root == 0)
		{
			AddVoice(CelloAt(7), 7, 0.012f * Arc * Touch.Lift, Bars * BarSeconds - 0.4f, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.1f, Position.PieceBar == 0 ? 1.6f : 0.6f);
		}
	}

	// The small frame drum's lilt, resting in the interlude.
	if (!Plan.bInterlude && Lilt[Eighth] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.15f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.020f * Lilt[Eighth] * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.5f, 0.10f, false, ELayer::Ambient,
			Touch.LateSeconds);
	}

	// The theme at C4.
	int32 HarpTone = 0;
	int32 HarpEighths = 0;
	if (GetAcVissidalHarpNote(Theme, ThemeStep, bAnswerHalf, HarpTone, HarpEighths))
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.012f, 0.10f);
		AddVoice(ETimbre::Harp, AcLandscapeDarkPitch(HarpTone, bDarkMode), (Plan.bInterlude ? 0.046f : 0.052f) * Shaped(Eighth, HarpTone >= 22 ? 1.5f : 0.0f) * Touch.Lift,
			HarpEighths * EighthSeconds() + 0.4f, 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The kalimba's sparkle: a chord tone of the bar around C5 on some off eighths, never a
	// semitone from a harp note still sounding; a little busier in the answer and the still water.
	if (Eighth == 1 || Eighth == 2 || Eighth == 4 || Eighth == 5)
	{
		const uint32 Roll = Variation(Bar * 6 + Eighth + 101);
		const uint32 Chance = Plan.bInterlude ? 45u : bAnswerHalf ? 40u : 30u;
		if (Roll % 100u < Chance)
		{
			const int32 Root = BassAt(StatementBar);
			const int32 Degree = Root == 0 ? 0 : Root == 5 ? 3 : Root == -2 ? 6 : 4;
			const int32 Index = Degree + 2 * static_cast<int32>((Roll >> 8) % 3u);
			int32 Tone = 24 + VissidalDorian[Index % 7] + 12 * (Index / 7) - (Degree >= 4 ? 12 : 0);
			// The kalimba's measured tines reach about G5.
			while (ScoreParameters.RootMidi + Tone > 79)
			{
				Tone -= 12;
			}
			Tone = AcLandscapeDarkPitch(Tone, bDarkMode);
			if (IsAcVissidalSparkleClear(Theme, ThemeStep, bAnswerHalf, bDarkMode, Tone))
			{
				const FHumanTouch Touch = GetHumanTouch(4, 0.010f, 0.20f);
				const float Pan = ((Roll >> 16) % 100u) / 100.0f * 1.2f - 0.6f;
				AddVoice(ETimbre::KalimbaTanzania, Tone, 0.016f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 1.0f, Pan, true, ELayer::Ambient,
					Touch.LateSeconds);
			}
		}
	}
}
