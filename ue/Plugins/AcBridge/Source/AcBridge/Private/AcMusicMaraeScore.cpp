#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Written in D like every score and sounding in B (GetAcMusicScoreRootOffset), the key of the
// approved Siraluun clip: B Aeolian over B, E, G and A. Danger turns it Phrygian on the bar line
// (the C-sharp falls to C, AcLandscapeDarkPitch).

// The theme's bass under each of its eight bars: B B E B G B A B.
static constexpr int32 MaraeBass[8] = {0, 0, 5, 0, -4, 0, -2, 0};
// Aeolian's scale, for the tuned tom's chord over each bass.
static constexpr int32 MaraeAeolian[7] = {0, 2, 3, 5, 7, 8, 10};

static constexpr float MaraeArc[AcLandscapeStatementBars] =
{
	0.80f, 0.84f, 0.88f, 0.90f, 0.94f, 0.97f, 0.98f, 0.96f,
	0.94f, 0.96f, 1.00f, 1.00f, 0.97f, 0.93f, 0.88f, 0.84f
};
static constexpr float MaraeClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddMaraeScore(uint64 Bar, int32 Eighth)
{
	// Original "Siraluun", Marae Lassel, the Aun Tumerok homeland of delta waterfalls and plateau
	// cliffs: a small ocarina calls the theme high, over a folk harp's rolled fifths and a soft
	// cello drone, a low tom on the clip's war pattern and a light shaker. The ocarina is a high
	// voice, so it breathes: it sings only half of most statements (the cello section takes the
	// other half in its warm register, the clip's palette A), and in some statements it calls
	// and the cello answers phrase by phrase. The interlude is the Tumerok answer: a hand-drum
	// passage over the harp and the drone, with no melody at all.
	// Each piece plays one of three calls (Music card 83): the approved one or an alternate.
	static constexpr FAcLandscapeNote Theme[] =
	{
		{0, 0, 3}, {3, 7, 3}, {6, 5, 2}, {8, 7, 1}, {9, 8, 3}, {12, 7, 6}, {18, 3, 2}, {20, 5, 1}, {21, 7, 3},
		{24, 12, 3}, {27, 10, 2}, {29, 8, 1}, {30, 7, 3}, {33, 8, 2}, {35, 5, 1}, {36, 7, 3}, {39, 2, 3}, {42, 0, 6}
	};
	// "Delta falls": from the fifth, a leap to the octave and a cascade down.
	static constexpr FAcLandscapeNote DeltaFalls[] =
	{
		{0, 7, 3}, {3, 12, 3}, {6, 10, 2}, {8, 8, 1}, {9, 7, 3}, {12, 5, 3}, {15, 3, 3}, {18, 2, 2}, {20, 3, 1},
		{21, 7, 3}, {24, 8, 3}, {27, 7, 2}, {29, 5, 1}, {30, 7, 3}, {33, 3, 3}, {36, 2, 3}, {39, -2, 3}, {42, 0, 6}
	};
	// "Plateau call": the open-fifth call again, its held note the high octave.
	static constexpr FAcLandscapeNote PlateauCall[] =
	{
		{0, 0, 2}, {2, 0, 1}, {3, 7, 3}, {6, 8, 3}, {9, 7, 3}, {12, 12, 6}, {18, 10, 2}, {20, 8, 1}, {21, 7, 3},
		{24, 5, 3}, {27, 7, 2}, {29, 8, 1}, {30, 7, 3}, {33, 3, 2}, {35, 2, 1}, {36, 3, 3}, {39, 2, 3}, {42, 0, 6}
	};
	static const TArrayView<const FAcLandscapeNote> Themes[AcRegionThemes] =
	{
		MakeArrayView(Theme), MakeArrayView(DeltaFalls), MakeArrayView(PlateauCall)
	};
	// The hand-drum passage, bar by bar: (eighth, weight) for the large hand drum, the frame drum
	// and the bongos, building over the sixteen bars to a flourish on the last.
	static constexpr float HandDrum[6] = {1.0f, 0.0f, 0.0f, 0.7f, 0.0f, 0.0f};
	static constexpr float FrameDrum[6] = {0.0f, 0.0f, 0.5f, 0.0f, 0.6f, 0.0f};
	static constexpr float Bongo[6] = {0.0f, 0.45f, 0.0f, 0.0f, 0.0f, 0.55f};
	static constexpr float BongoFill[6] = {0.4f, 0.5f, 0.55f, 0.6f, 0.7f, 0.85f};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const auto BassAt = [](int32 AtBar) { return MaraeBass[AtBar % 8]; };
	const float Arc = MaraeArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? MaraeClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	// The theme, the harp's rolled fifths and the drums follow the score's own shaped dynamics
	// (Music card 85), a breathing call's: a soft slope through the bar, each two-bar phrase
	// swelling into its second bar, the theme leaning into its top notes; the held cello drone
	// keeps its arc. The make-up holds the score at its approved level.
	static constexpr FAcShapedProfile BreathDynamics{{0.0f, -1.0f, -1.5f, -1.0f, -1.8f, -2.2f}, {-1.5f, 0.0f, -1.5f, 0.0f}};
	constexpr float ShapedDepth = 1.0f;
	constexpr float ShapedMakeup = 1.06f;
	const auto Shaped = [&](int32 AtEighth, float AccentDb)
	{
		return ShapedMakeup * GetAcShapedLevel(StatementBar, AtEighth, AccentDb, ShapedDepth, BreathDynamics);
	};
	// The tuned tom plays the chord tone of the bar nearest its own pitch.
	const auto TomTone = [&]()
	{
		int32 Triad[3]{};
		GetAcLandscapeTriad(MaraeAeolian, BassAt(StatementBar), Triad);
		for (int32& Tone : Triad)
		{
			Tone = AcLandscapeDarkPitch(Tone, bDarkMode);
		}
		return GetAcMusicTunedDrumTone(ScoreParameters.RootMidi, Triad, AcMusicTunedTomMidi);
	};
	// The harp's and the cello's lowest notes come from their low recordings of the same sets.
	const auto HarpAt = [&](int32 Tone) { return ScoreParameters.RootMidi + Tone < 47 ? ETimbre::FolkHarpLow : ETimbre::Harp; };
	const auto CelloAt = [&](int32 Tone)
	{
		const int32 Midi = ScoreParameters.RootMidi + Tone;
		return Midi <= 41 || (Midi >= 46 && Midi <= 48) ? ETimbre::CelloSectionLow : ETimbre::Bowed;
	};

	// The bed: the folk harp's rolled root, fifth and octave every second bar on the bass, and
	// a soft cello drone on the bass with the fifth over the tonic.
	if (Eighth == 0 && StatementBar % 2 == 0)
	{
		const int32 Root = BassAt(StatementBar);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			static constexpr int32 Rolled[3] = {0, 7, 12};
			const FHumanTouch Touch = GetHumanTouch(1 + Voice, 0.01f, 0.10f);
			const int32 Tone = AcLandscapeDarkPitch(Root + Rolled[Voice], bDarkMode);
			AddVoice(HarpAt(Tone), Tone, (0.030f - 0.004f * Voice) * Arc * Shaped(0, 0.0f) * Touch.Lift,
				2.0f * BarSeconds, -0.3f + 0.3f * Voice, true, ELayer::Ambient, 0.05f * Voice + Touch.LateSeconds);
		}
	}
	if (Eighth == 0 && !bHeavy && (StatementBar % 4 == 0 || BassAt(StatementBar) != BassAt(StatementBar - 1)))
	{
		int32 Bars = 1;
		while (StatementBar + Bars < AcLandscapeStatementBars && Bars < 4 && (StatementBar + Bars) % 4 != 0
			&& BassAt(StatementBar + Bars) == BassAt(StatementBar))
		{
			++Bars;
		}
		const int32 Root = BassAt(StatementBar);
		const FHumanTouch Touch = GetHumanTouch(4, 0.03f, 0.08f);
		AddVoice(CelloAt(Root), Root, 0.012f * Arc * Touch.Lift, Bars * BarSeconds - 0.3f, -0.2f, true, ELayer::Ambient,
			Touch.LateSeconds, Position.PieceBar == 0 ? 1.8f : 0.6f);
		if (Root == 0)
		{
			AddVoice(CelloAt(7), 7, 0.008f * Arc * Touch.Lift, Bars * BarSeconds - 0.4f, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds + 0.1f, Position.PieceBar == 0 ? 1.8f : 0.6f);
		}
	}

	if (Plan.bInterlude)
	{
		// The Tumerok answer: sixteen bars of hand drums, the frame drum and bongos joining as it
		// builds, a bongo flourish to close.
		const float Build = 0.55f + 0.45f * StatementBar / 15.0f;
		const bool bFlourish = StatementBar == 15 || (StatementBar == 7 && (Arrangement & 4u) != 0);
		const float Hand = HandDrum[Eighth];
		const float Frame = StatementBar >= 4 ? FrameDrum[Eighth] : 0.0f;
		const float Bongos = bFlourish ? BongoFill[Eighth] : StatementBar >= 8 ? Bongo[Eighth] : 0.0f;
		if (Hand > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.010f, 0.15f);
			AddVoice(ETimbre::GiantHandDrum, 0, 0.100f * Hand * Build * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.8f, -0.15f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
		if (Frame > 0.0f)
		{
			// The bank's Drum is VCSL's large frame drum (HDrumL); the small one is Vissidal's.
			const FHumanTouch Touch = GetHumanTouch(6, 0.010f, 0.15f);
			AddVoice(ETimbre::Drum, 0, 0.070f * Frame * Build * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.6f, 0.15f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
		if (Bongos > 0.0f)
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.008f, 0.15f);
			AddVoice(ETimbre::Bongo, 0, 0.060f * Bongos * Build * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.4f, 0.35f, false, ELayer::Ambient,
				Touch.LateSeconds);
		}
		if (StatementBar % 4 == 3 && Eighth == 5 && !bHeavy)
		{
			AddVoice(ETimbre::TomMalletTuned, TomTone(), 0.040f * Build * Arc * Shaped(Eighth, 0.0f), 0.6f, -0.3f, false, ELayer::Ambient);
		}
		return;
	}

	// The clip's motion: a low tom on the war pattern and a light shaker.
	{
		const float Tom = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.8f : Eighth == 4 ? 0.4f : 0.0f;
		if (Tom > 0.0f && !bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(8, 0.008f, 0.12f);
			AddVoice(ETimbre::TomMalletTuned, TomTone(), 0.034f * Tom * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.6f, -0.1f, false, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Eighth == 1 || Eighth == 4)
		{
			const FHumanTouch Touch = GetHumanTouch(9, 0.008f, 0.20f);
			AddVoice(ETimbre::Shaker, 0, 0.014f * Arc * Shaped(Eighth, 0.0f) * Touch.Lift, 0.3f, 0.3f, false, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// The theme. The ocarina sings one half of each statement and the cello section the other:
	// the ocarina states in the opening, return, climax and closing statements, and answers in
	// the answer statements. Some statements split the ocarina's half further: it calls the
	// first and third phrases and the cello answers the second and fourth.
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 ThemeStep = (StatementBar % 8) * 6 + Eighth;
	const int32 Phrase = ThemeStep < 18 ? 0 : ThemeStep < 24 ? 1 : ThemeStep < 36 ? 2 : 3;
	bool bOcarina = Plan.bAnswer ? bAnswerHalf : !bAnswerHalf;
	if (bOcarina && (Arrangement & 64u) != 0 && Phrase % 2 == 1)
	{
		bOcarina = false;
	}
	for (const FAcLandscapeNote& Note : Themes[RegionTheme(Position.Piece)])
	{
		if (Note.Step != ThemeStep)
		{
			continue;
		}
		const bool bLast = ThemeStep == 42 && bAnswerHalf;
		const int32 Tone = AcLandscapeDarkPitch(bLast ? 12 : Note.Semitones, bDarkMode);
		const float Seconds = Note.Eighths * EighthSeconds();
		const float Level = Shaped(Eighth, Note.Semitones >= 10 ? 1.5f : 0.0f);
		if (bOcarina)
		{
			const FHumanTouch Touch = GetHumanTouch(10, 0.012f, 0.10f);
			AddVoice(ETimbre::OcarinaSmall, Tone + 36, 0.040f * Level * Touch.Lift, Seconds, 0.15f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.05f);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(11, 0.015f, 0.08f);
			AddVoice(CelloAt(Tone), Tone, 0.090f * Level * Touch.Lift, Seconds * 1.03f, -0.1f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.12f);
		}
		break;
	}
}
