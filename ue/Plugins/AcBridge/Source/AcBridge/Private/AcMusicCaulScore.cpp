#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in B-flat (GetAcMusicScoreRootOffset), the key of
// the approved mirror duet: B-flat Aeolian, the diminished fifth (E) only passing on the way into
// the held fifth. Danger turns the mode alien on the bar line: the second and the fifth fall a
// semitone (B-flat C-flat D-flat E-flat F-flat), the octatonic colour the listener first heard.
static int32 CaulDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return bDark && (PitchClass == 2 || PitchClass == 7) ? Semitones - 1 : Semitones;
}

// The theme's bass under each of its eight bars: B-flat four bars, G-flat two, A-flat, B-flat.
static constexpr int32 CaulBass[8] = {0, 0, 0, 0, -4, -4, -2, 0};

static constexpr float CaulArc[AcLandscapeStatementBars] =
{
	0.80f, 0.84f, 0.88f, 0.90f, 0.94f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float CaulClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddCaulScore(uint64 Bar, int32 Eighth)
{
	// Original "Mirror Duet", the Singularity Caul: a vibrato tenor saxophone states a slow
	// lament, and a pedalled grand piano answers it note for note an octave up, its mirror,
	// over a low contrabass that follows the bass, and a bass drum falls on every second bar.
	// The clip's bowed-cymbal swells are left out: the listener hears that colour as horror,
	// not background. In the interlude the piano states and the sax answers. The variety is the
	// clip's own material: who states, the passing tone kept or smoothed, how the answer ends,
	// where the drum falls.
	// Each piece plays one of three laments (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 3}, {3, 7, 3}, {6, 2, 4}, {10, 0, 2}, {12, 5, 2}, {14, 3, 1}, {15, 8, 2}, {17, 6, 1}, {18, 7, 6},
		{24, 12, 2}, {26, 10, 1}, {27, 7, 3}, {30, 8, 3}, {33, 2, 3}, {36, 3, 2}, {38, 2, 1}, {39, 0, 3}, {42, 0, 6}
	};
	// "Mirror descent": from the fifth down to the tonic, then the passing diminished fifth into
	// the held fifth.
	static constexpr FAcLandscapeNote MirrorDescent[] =
	{
		{0, 7, 3}, {3, 5, 3}, {6, 3, 2}, {8, 2, 1}, {9, 0, 3}, {12, 2, 2}, {14, 3, 1}, {15, 5, 2}, {17, 6, 1},
		{18, 7, 6}, {24, 8, 3}, {27, 7, 3}, {30, 3, 2}, {32, 5, 1}, {33, 2, 3}, {36, 3, 2}, {38, 2, 1}, {39, 0, 3},
		{42, 0, 6}
	};
	// "Singular rise": up to the octave first, the diminished fifth passing in the second half.
	static constexpr FAcLandscapeNote SingularRise[] =
	{
		{0, 0, 2}, {2, 3, 1}, {3, 7, 3}, {6, 12, 4}, {10, 10, 2}, {12, 8, 2}, {14, 7, 1}, {15, 5, 3}, {18, 3, 6},
		{24, 2, 3}, {27, 3, 3}, {30, 5, 2}, {32, 6, 1}, {33, 7, 3}, {36, 3, 2}, {38, 2, 1}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(MirrorDescent), MakeArrayView(SingularRise)
	};
	// The passing diminished fifth: a single eighth on the tritone, wherever a theme puts it.
	const auto IsPassingFifth = [](const FAcLandscapeNote& Note) { return Note.Eighths == 1 && Note.Semitones % 12 == 6; };

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return CaulBass[AtBar % 8]; };
	const float Arc = CaulArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? CaulClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The duet and the bass drum follow the score's own shaped dynamics (Music card 85), a slow
	// lament's: barely shaped within the bar, each four-bar phrase swelling into its held note and
	// the next falling back, the lament leaning into its top notes; the held contrabass keeps its
	// arc. The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile LamentDynamics{{0.0f, -0.5f, -1.0f, -0.8f, -1.2f, -1.5f}, {-2.0f, -1.0f, -0.5f, 0.0f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.07f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, LamentDynamics);
	};

	// The contrabass, an octave under the sax, re-bowed where the bass moves and at least every
	// four bars; its lowest notes come from the low recordings of the same bass.
	if (Eighth == 0 && !bHeavy && (StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
			&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
		{
			++Bars;
		}
		const int32 Tone = -12 + BassAt(StatementBar);
		const FHumanTouch Touch = GetHumanTouch(1, 0.03f, 0.08f);
		AddVoice(ScoreParameters.RootMidi + Tone < 35 ? ETimbre::ContrabassLow : ETimbre::Contrabass, Tone,
			0.026f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.20f, true, ELayer::Ambient, Touch.LateSeconds,
			Position.PieceBar == 0 ? 2.0f : 1.0f);
	}

	// The bass drum falls on every second bar, in some statements on the second beat.
	const int32 DrumEighth = (Arrangement & 4u) != 0 && StatementBar % 4 == 2 ? 3 : 0;
	if (StatementBar % 2 == 0 && Eighth == DrumEighth && !bHeavy && !Plan.bInterlude)
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.12f);
		AddVoice(ETimbre::BassDrumLarge, 0, 0.040f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.9f, -0.05f, false, ELayer::Ambient, Touch.LateSeconds);
	}

	// The duet: the sax states (bars 0-7) and the piano mirrors it an octave up (bars 8-15); in
	// the interlude the piano states and the sax answers. Answer statements leave the mirror
	// open on the fifth.
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	const bool bPiano = Plan.bInterlude ? !bAnswerHalf : bAnswerHalf;
	// Some statements smooth the passing diminished fifth away: the note before it holds through.
	const bool bSmooth = (Arrangement & 64u) != 0;
	const TArrayView<const FAcLandscapeNote> Lament = Themes[RegionTheme(Position.Piece)];
	for (int32 Index = 0; Index < Lament.Num(); ++Index)
	{
		const FAcLandscapeNote& Note = Lament[Index];
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		if (bSmooth && IsPassingFifth(Note))
		{
			break;
		}
		const bool bHoldsThrough = bSmooth && Index + 1 < Lament.Num() && IsPassingFifth(Lament[Index + 1]);
		const bool bOpen = Plan.bAnswer && bAnswerHalf && ThemeStep == 42;
		const int32 Tone = CaulDarkPitch(bOpen ? 7 : Note.Semitones, bDarkMode);
		const float Level = Shaped(Eighth, Note.Semitones >= 10 ? 1.5f : 0.0f);
		const float Seconds = (Note.Eighths + (bHoldsThrough ? Lament[Index + 1].Eighths : 0)) * EighthSeconds();
		if (bPiano)
		{
			// The pedalled piano's recordings of this register sit in two of the bank's
			// instruments; each note takes the nearer. Every note rings on into its release.
			const int32 Midi = ScoreParameters.RootMidi + Tone + 12;
			const bool bPedalHigh = Midi <= 61 || (Midi >= 69 && Midi <= 71);
			const FHumanTouch Touch = GetHumanTouch(4, 0.015f, 0.10f);
			AddVoice(bPedalHigh ? ETimbre::GrandPianoPedalHigh : ETimbre::GrandPianoStaccato, Tone + 12, 0.046f * Level * Touch.Lift,
				Seconds + 0.6f, 0.25f, true, ELayer::Ambient, Touch.LateSeconds);
			break;
		}
		const FHumanTouch Touch = GetHumanTouch(5, 0.015f, 0.08f);
		AddVoice(ETimbre::TenorSaxVibrato, Tone, 0.054f * Level * Touch.Lift, Seconds * 1.02f, -0.10f, true, ELayer::Ambient,
			Touch.LateSeconds, 0.08f);
		break;
	}
}
