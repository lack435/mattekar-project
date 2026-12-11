#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Northern Direlands canyon's second track, "Tethana Trail": a dusty 6/8 Spanish Sevillanas
// gallop at dotted-quarter = 104 with classic 3/4 hemiola turnaround bars, in D minor Andalusian.
// Classical guitar states the fiery 12-bar A part and a forte fiddle (ViolinForte) answers the
// 12-bar B part, with staccato trumpet hemiola fanfares, warm horn swells, ContrabassPizzicato
// on the downbeat, and frame drum, cajon, flamenco palmas (Claps), tambourine and claves.

namespace
{
	struct FAcTrailChord
	{
		int32 Tones[3];
		int32 Bass;
	};

	struct FAcTrailStatement
	{
		bool bInterlude;
		// Swap roles: fiddle states Part A and guitar answers Part B.
		bool bSwap;
		bool bFull;
		float Energy;
	};
}

static constexpr FAcTrailChord TrailChords[] =
{
	{{0, 7, 15}, -12},   // Dm
	{{-2, 5, 14}, -14},  // C
	{{-4, 3, 12}, -16},  // Bb
	{{-5, 11, 17}, -17}, // A7 (no E, clean in dark Phrygian)
	{{-7, 0, 8}, -19},   // Gm
	{{1, 5, 13}, -11}    // Eb
};
enum : int32 { TrailDm, TrailC, TrailBb, TrailA7, TrailGm, TrailEb };

// 12-bar Spanish compas harmony for Part A and Part B.
static constexpr int32 TrailHarmonyA[12] =
{
	TrailDm, TrailDm, TrailC, TrailC, TrailBb, TrailBb, TrailA7, TrailA7, TrailDm, TrailC, TrailBb, TrailA7
};
static constexpr int32 TrailHarmonyB[12] =
{
	TrailGm, TrailGm, TrailDm, TrailDm, TrailEb, TrailEb, TrailA7, TrailA7, TrailGm, TrailDm, TrailBb, TrailA7
};

// Part A (12 bars = 72 eighths) relative to D3 (50).
static constexpr FAcLandscapeNote TrailPartA[] =
{
	{0, 12, 2}, {2, 15, 1}, {3, 19, 3}, {6, 17, 2}, {8, 15, 1}, {9, 14, 2}, {11, 12, 1},
	{12, 10, 2}, {14, 14, 1}, {15, 17, 3}, {18, 19, 2}, {20, 17, 1}, {21, 14, 2}, {23, 10, 1},
	{24, 8, 2}, {26, 12, 1}, {27, 15, 3}, {30, 17, 2}, {32, 15, 2}, {34, 12, 2},
	{36, 14, 1}, {37, 15, 1}, {38, 14, 1}, {39, 11, 3}, {42, 7, 2}, {44, 11, 1}, {45, 14, 3},
	{48, 15, 2}, {50, 19, 1}, {51, 24, 3}, {54, 22, 2}, {56, 19, 1}, {57, 17, 3},
	{60, 20, 2}, {62, 17, 1}, {63, 15, 3}, {66, 14, 2}, {68, 11, 2}, {70, 7, 2}
};

// Part B (12 bars = 72 eighths) relative to D3 (50).
static constexpr FAcLandscapeNote TrailPartB[] =
{
	{0, 17, 3}, {3, 20, 2}, {5, 24, 1}, {6, 22, 2}, {8, 20, 1}, {9, 19, 2}, {11, 17, 1},
	{12, 19, 3}, {15, 15, 2}, {17, 12, 1}, {18, 15, 2}, {20, 17, 1}, {21, 19, 3},
	{24, 20, 3}, {27, 17, 2}, {29, 13, 1}, {30, 17, 2}, {32, 20, 2}, {34, 17, 2},
	{36, 19, 3}, {39, 17, 2}, {41, 14, 1}, {42, 11, 3}, {45, 14, 2}, {47, 19, 1},
	{48, 20, 3}, {51, 24, 2}, {53, 27, 1}, {54, 24, 3}, {57, 19, 2}, {59, 15, 1},
	{60, 20, 2}, {62, 17, 1}, {63, 15, 3}, {66, 14, 2}, {68, 11, 2}, {70, 14, 2}
};

// Six 24-bar statements (~166 s) plus nine rest bars (~10 s).
static constexpr FAcTrailStatement TrailPlan[] =
{
	{false, false, false, 0.90f},
	{false, true, false, 0.95f},
	{true, false, false, 0.80f},
	{false, false, true, 0.96f},
	{false, false, true, 1.00f},
	{false, false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(TrailPlan) == AcNorthernDirelandsTrailTrack.Statements);

static constexpr float TrailUnitDb[6] = {0.0f, -2.5f, -1.5f, -0.8f, -2.5f, -1.8f};
static constexpr float TrailPhraseDb[4] = {0.0f, -1.2f, -0.5f, -1.6f};
static constexpr float TrailClosingFade[4] = {0.86f, 0.74f, 0.62f, 0.50f};

static int32 TrailDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && (PitchClass == 2 || PitchClass == 9) ? 1 : 0);
}

void FAcMusicRenderer::AddNorthernDirelandsTrail(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsTrailTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcTrailStatement& Plan = TrailPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const bool bPartB = StatementBar >= 12;
	const int32 PartBar = StatementBar % 12;
	const int32 Step = PartBar * 6 + Eighth;
	const bool bHemiola = PartBar == 5 || PartBar == 7 || PartBar == 11;
	const bool bLastBar = Position.bClosing && StatementBar == AcNorthernDirelandsTrailTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 20 ? TrailClosingFade[StatementBar - 20] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (TrailUnitDb[Eighth] + TrailPhraseDb[PartBar % 4]) / 20.0f);
	constexpr float TrailMakeup = 1.24f;
	const float Level = TrailMakeup * Plan.Energy * Fade * Shape;
	const float StepSec = EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float DarkPercScale = bDarkMode ? 0.55f : 1.0f;
	const FAcTrailChord& Chord = TrailChords[bPartB ? TrailHarmonyB[PartBar] : TrailHarmonyA[PartBar]];

	// 1. Lead: guitar on Part A and fiddle on Part B (swapped in statement 1; guitar alone in interlude).
	const bool bFiddleLeads = !Plan.bInterlude && (bPartB != Plan.bSwap);
	const TConstArrayView<FAcLandscapeNote> Notes = bPartB ? MakeArrayView(TrailPartB) : MakeArrayView(TrailPartA);
	for (const FAcLandscapeNote& Note : Notes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(bFiddleLeads ? 6 : 5, 0.007f, 0.07f);
			const float Accent = Note.Semitones >= 20 ? 1.15f : 1.0f;
			// Closing final bar settles directly on tonic D4.
			const int32 RawPitch = bLastBar && Eighth == 4 ? 12 : Note.Semitones;
			if (bFiddleLeads)
			{
				AddVoice(ETimbre::ViolinForte, TrailDarkPitch(RawPitch, bDarkMode),
					0.056f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 0.95f, 0.16f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.02f);
				// On climax statement (4), guitar softly doubles Part B an octave/unison for fiery weight.
				if (Plan.bFull && Position.Statement == 4 && bPartB)
				{
					const int32 GtrPitch = RawPitch >= 26 ? RawPitch - 12 : RawPitch;
					AddVoice(ETimbre::ClassicalGuitar, TrailDarkPitch(GtrPitch, bDarkMode),
						0.036f * Level * Touch.Lift, Note.Eighths * StepSec * 1.05f, 0.28f, true,
						ELayer::Ambient, Touch.LateSeconds + 0.008f);
				}
			}
			else
			{
				const int32 GtrPitch = RawPitch >= 27 ? RawPitch - 12 : RawPitch;
				AddVoice(ETimbre::ClassicalGuitar, TrailDarkPitch(GtrPitch, bDarkMode),
					0.068f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 1.12f, 0.22f, true,
					ELayer::Ambient, Touch.LateSeconds);
			}
			break;
		}
	}

	// 2. Trumpet staccato hemiola punctuation on the turnaround bars (bar 7 and bar 11 of each part),
	// plus warm horn pedal at the opening of Part B.
	if (!Plan.bInterlude && (PartBar == 7 || PartBar == 11) && (Eighth == 0 || Eighth == 2 || Eighth == 4))
	{
		static constexpr int32 TurnPitches[3] = {14, 11, 7};
		const int32 Pitch = (bPartB && PartBar == 11 && Eighth == 4) ? 14 : TurnPitches[Eighth / 2];
		const FHumanTouch Touch = GetHumanTouch(9, 0.006f, 0.07f);
		AddVoice(ETimbre::TrumpetStaccato, TrailDarkPitch(Pitch, bDarkMode),
			0.040f * Level * Touch.Lift, 1.7f * StepSec, 0.30f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	if (!Plan.bInterlude && !bHeavy && bPartB && (PartBar == 0 || PartBar == 2) && Eighth == 0)
	{
		AddVoice(ETimbre::Horn, TrailDarkPitch(PartBar == 0 ? -7 : 0, bDarkMode),
			0.026f * TrailMakeup * Plan.Energy * Fade, 11.5f * StepSec, -0.25f, true, ELayer::Ambient, 0.0f, 0.25f);
	}

	// 3. Spanish guitar comping: 6/8 gallop vs 3/4 hemiola (hits on 0, 2, 4).
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			for (int32 Tone = 0; Tone < 3; ++Tone)
			{
				AddVoice(ETimbre::ClassicalGuitar, TrailDarkPitch(TrailChords[TrailDm].Tones[Tone], bDarkMode),
					0.032f * Level * (1.0f - 0.08f * Tone), 5.5f * StepSec, -0.35f, true, ELayer::Ambient, Tone * 0.018f);
			}
		}
	}
	else if (bHemiola ? (Eighth == 0 || Eighth == 2 || Eighth == 4)
		: (Eighth == 0 || Eighth == 3 || (!Plan.bInterlude && (Eighth == 2 || Eighth == 5))))
	{
		const bool bUp = !bHemiola && (Eighth == 2 || Eighth == 5);
		const float Weight = Eighth == 0 ? 1.0f : (bHemiola ? 0.92f : (Eighth == 3 ? 0.88f : 0.64f));
		const float Gain = (Plan.bInterlude ? 0.027f : 0.034f) * Weight * Level;
		const int32 Count = bUp ? 2 : 3;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Tone = bUp ? (2 - Index) : Index;
			const FHumanTouch Strum = GetHumanTouch(11 + Tone, 0.005f, 0.09f);
			AddVoice(ETimbre::ClassicalGuitar, TrailDarkPitch(Chord.Tones[Tone], bDarkMode),
				Gain * Strum.Lift * (1.0f - 0.07f * Index), (bUp ? 1.1f : 1.8f) * StepSec, -0.36f, true,
				ELayer::Ambient, Strum.LateSeconds + Index * (bUp ? 0.007f : 0.010f));
		}
	}

	// 4. Detached ContrabassPizzicato bass (downbeat only, plus hemiola beats on hemiola bars).
	if (!bHeavy && (Eighth == 0 || (bHemiola && !bLastBar && (Eighth == 2 || Eighth == 4))))
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 2 ? 0.72f : 0.80f;
		const FHumanTouch Touch = GetHumanTouch(15, 0.005f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, TrailDarkPitch(Chord.Bass, bDarkMode),
			0.029f * Weight * Level * Touch.Lift, 2.2f * StepSec, 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 5. Percussion: FrameDrumSmall, Cajon, flamenco Claps, Claves and Tambourine following the hemiola.
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::Cajon, 0, 0.038f * Level * DarkPercScale, 0.5f, 0.0f, false, ELayer::Ambient);
			AddVoice(ETimbre::FrameDrumSmall, 0, 0.030f * Level * DarkPercScale, 0.5f, -0.12f, false, ELayer::Ambient);
		}
		return;
	}
	if (bHemiola)
	{
		if (Eighth == 0 || Eighth == 2 || Eighth == 4)
		{
			const float Weight = Eighth == 0 ? 1.0f : Eighth == 2 ? 0.90f : 0.95f;
			const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
			AddVoice(ETimbre::Cajon, 0, (Plan.bInterlude ? 0.018f : 0.030f) * Weight * Level * DarkPercScale * Hit.Lift,
				0.40f, 0.0f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
			if (!Plan.bInterlude)
			{
				AddVoice(ETimbre::Claps, 0, 0.024f * Weight * Level * DarkPercScale * Hit.Lift,
					0.32f, 0.30f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.9f);
				AddVoice(ETimbre::Claves, 0, 0.014f * Weight * Level * DarkPercScale * Hit.Lift,
					0.20f, -0.32f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
			}
		}
		else if (Plan.bFull && !bDarkMode)
		{
			const FHumanTouch Hit = GetHumanTouch(23, 0.005f, 0.12f);
			AddVoice(ETimbre::Tambourine, 0, 0.011f * Level * Hit.Lift, 0.22f, -0.28f, false, ELayer::Ambient,
				Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
		}
	}
	else
	{
		if (Eighth == 0 || Eighth == 3 || (!Plan.bInterlude && (Eighth == 2 || Eighth == 5)))
		{
			const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.82f : Eighth == 5 ? 0.55f : 0.45f;
			const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
			AddVoice(ETimbre::FrameDrumSmall, 0, (Plan.bInterlude ? 0.018f : 0.032f) * Weight * Level * DarkPercScale * Hit.Lift,
				0.45f, -0.12f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
		}
		if (!Plan.bInterlude && (Eighth == 0 || Eighth == 3))
		{
			const FHumanTouch Hit = GetHumanTouch(21, 0.005f, 0.12f);
			AddVoice(ETimbre::Cajon, 0, (Eighth == 0 ? 0.027f : 0.021f) * Level * DarkPercScale * Hit.Lift,
				0.40f, 0.08f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
		}
		if (!Plan.bInterlude && (Eighth == 2 || Eighth == 5))
		{
			const FHumanTouch Hit = GetHumanTouch(22, 0.006f, 0.14f);
			AddVoice(ETimbre::Claps, 0, (Eighth == 5 ? 0.022f : 0.016f) * Level * DarkPercScale * Hit.Lift,
				0.32f, 0.32f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.9f);
			AddVoice(ETimbre::Claves, 0, 0.012f * Level * DarkPercScale * Hit.Lift,
				0.18f, -0.32f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
		}
		if (Plan.bFull && !bDarkMode && bPartB && (Eighth == 3 || Eighth == 5))
		{
			const FHumanTouch Hit = GetHumanTouch(23, 0.005f, 0.12f);
			AddVoice(ETimbre::Tambourine, 0, 0.010f * Level * Hit.Lift, 0.22f, -0.28f, false, ELayer::Ambient,
				Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
		}
	}
}
