#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Northern Direlands canyon's calmer, brooding track, "Sunbaked Wash": 4/4 at quarter = 104,
// stepping sixteenths, in D Phrygian Dominant (D major - Eb - Gm - Cm - Eb - D). Chromatic
// Spanish classical guitar states the breathing Part A theme (every note within 0-1 semitone of
// a real recording); a straight-muted trumpet opens Part B before handing off to open trumpet
// over a warm BigCatCello counter-line, detached acoustic bass, cajon, darbuka, flamenco palmas
// (Claps), claves and cabasa. Under threat the major third F# lowers to F, turning sunlit D major
// into dark D Phrygian minor.

namespace
{
	struct FAcWashChord
	{
		int32 Tones[3];
		int32 Bass;
	};

	struct FAcWashStatement
	{
		bool bInterlude;
		// Answer statement lifts bar 4 of Part A to the newly recorded D5 and opens Part B on open trumpet.
		bool bAnswer;
		bool bFull;
		float Energy;
	};
}

// Chords relative to D3 (50): D major, Eb major, Gm, Cm.
static constexpr FAcWashChord WashChords[] =
{
	{{0, 7, 16}, -12},  // D major: D3 A3 F#4, bass D2
	{{1, 5, 13}, -11},  // Eb major: Eb3 G3 Eb4, bass Eb2
	{{0, 5, 8}, -19},   // Gm: D3 G3 Bb3, bass G1
	{{1, 5, 10}, -14}   // Cm: Eb3 G3 C4, bass C2
};
enum : int32 { WashD, WashEb, WashGm, WashCm };

static constexpr int32 WashHarmonyA[8] =
{
	WashD, WashEb, WashD, WashEb, WashGm, WashCm, WashEb, WashD
};
static constexpr int32 WashHarmonyB[8] =
{
	WashGm, WashEb, WashD, WashCm, WashEb, WashEb, WashD, WashD
};

// Part A (8 bars = 128 sixteenths) relative to D3 (50), breathing flamenco guitar phrasing.
static constexpr FAcLandscapeNote WashPartA[] =
{
	{0, 16, 3}, {4, 17, 2}, {6, 16, 2}, {8, 12, 4},
	{16, 13, 3}, {20, 17, 2}, {22, 20, 3}, {26, 17, 2}, {28, 13, 3},
	{32, 12, 2}, {34, 13, 2}, {36, 16, 2}, {38, 17, 2}, {40, 19, 3}, {44, 16, 2}, {46, 12, 2},
	{48, 20, 3}, {52, 17, 2}, {54, 13, 4},
	{64, 17, 3}, {68, 20, 2}, {70, 19, 2}, {72, 17, 3}, {76, 12, 3},
	{80, 22, 3}, {84, 20, 2}, {86, 17, 2}, {88, 13, 4}, {94, 17, 2},
	{96, 20, 3}, {99, 17, 1}, {100, 13, 3}, {104, 17, 3}, {108, 20, 3},
	{112, 16, 2}, {114, 17, 1}, {115, 16, 1}, {116, 13, 3}, {120, 12, 6}
};

// Answer lift on bar 4 of Part A (steps 64..79): uses the native D5 (MIDI 74) recording cleanly.
static constexpr FAcLandscapeNote WashPartABar4Lift[] =
{
	{64, 17, 3}, {68, 20, 2}, {70, 24, 3}, {74, 20, 2}, {76, 17, 3}
};

// Part B (8 bars = 128 sixteenths): first 4 bars muted trumpet, last 4 bars open trumpet.
// Every note sits within 0-1 semitone of TrumpetStraightMute / TrumpetSustain roots.
static constexpr FAcLandscapeNote WashPartBFirst[] =
{
	{0, 24, 4}, {5, 20, 2}, {8, 17, 4},
	{16, 20, 3}, {20, 17, 2}, {22, 13, 4}, {28, 17, 3},
	{32, 19, 3}, {36, 17, 2}, {38, 16, 2}, {40, 12, 4},
	{48, 17, 3}, {52, 13, 2}, {54, 10, 4}, {60, 13, 2}, {62, 17, 2}
};
static constexpr FAcLandscapeNote WashPartBSecond[] =
{
	{64, 20, 4}, {69, 17, 2}, {72, 20, 3}, {76, 17, 3},
	{80, 17, 4}, {85, 13, 2}, {88, 17, 3}, {92, 20, 3},
	{96, 16, 3}, {100, 13, 3}, {104, 12, 7},
	{116, 16, 2}, {118, 13, 2}, {120, 12, 6}
};

// BigCatCello breathing counter-line under Part B (roots 57..75 -> 0-1 st).
static constexpr int32 WashCelloB[8] = {8, 8, 12, 10, 8, 13, 12, 12};

// Five 16-bar statements (~185 s) plus four rest bars (~9 s).
static constexpr FAcWashStatement WashPlan[] =
{
	{false, false, false, 0.88f},
	{false, true, false, 0.94f},
	{true, false, false, 0.78f},
	{false, true, true, 1.00f},
	{false, false, false, 0.86f}
};
static_assert(UE_ARRAY_COUNT(WashPlan) == AcNorthernDirelandsWashTrack.Statements);

static constexpr float WashUnitDb[16] =
{
	0.0f, -3.5f, -2.5f, -1.2f, -2.5f, -3.5f, -0.8f, -3.0f,
	-1.5f, -3.5f, -1.5f, -3.0f, -0.6f, -3.5f, -1.8f, -3.0f
};
static constexpr float WashPhraseDb[4] = {0.0f, -1.4f, -0.6f, -2.0f};
static constexpr float WashClosingFade[4] = {0.86f, 0.74f, 0.62f, 0.50f};

// In D Phrygian Dominant, danger lowers the major third F# (4) -> F (3), flipping tonic D major
// to dark D Phrygian minor (as Desert's Dune shade does in Hijaz).
static int32 WashDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && PitchClass == 4 ? 1 : 0);
}

void FAcMusicRenderer::AddNorthernDirelandsWash(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsWashTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcWashStatement& Plan = WashPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const bool bPartB = StatementBar >= 8;
	const int32 PartBar = StatementBar % 8;
	const int32 Step = PartBar * 16 + Unit;
	const bool bLastBar = Position.bClosing && StatementBar == AcNorthernDirelandsWashTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 12 ? WashClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (WashUnitDb[Unit] + WashPhraseDb[PartBar % 4]) / 20.0f);
	constexpr float WashMakeup = 1.66f;
	const float Level = WashMakeup * Plan.Energy * Fade * Shape;
	const float StepSec = EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float DarkPercScale = bDarkMode ? 0.55f : 1.0f;
	const FAcWashChord& Chord = WashChords[bPartB ? WashHarmonyB[PartBar] : WashHarmonyA[PartBar]];

	// 1. Lead melody: chromatic ClassicalGuitar in Part A (and Part B during the acoustic interlude);
	// TrumpetStraightMute -> TrumpetSustain in Part B (reversed/fuller on answer and climax).
	if (!bPartB)
	{
		const bool bLiftBar = Plan.bAnswer && PartBar == 4;
		const TConstArrayView<FAcLandscapeNote> Notes = bLiftBar
			? MakeArrayView(WashPartABar4Lift) : MakeArrayView(WashPartA);
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.07f);
				const float Accent = Note.Semitones >= 20 ? 1.14f : 1.0f;
				AddVoice(ETimbre::ClassicalGuitar, WashDarkPitch(Note.Semitones, bDarkMode),
					0.068f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 0.96f, 0.22f, true,
					ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}
	else
	{
		const bool bFirstHalf = PartBar < 4;
		const TConstArrayView<FAcLandscapeNote> Notes = bFirstHalf
			? MakeArrayView(WashPartBFirst) : MakeArrayView(WashPartBSecond);
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				// In the final closing bar, skip the extra pickup tail so the bar settles quietly.
				if (bLastBar && Step >= 116)
				{
					break;
				}
				const FHumanTouch Touch = GetHumanTouch(7, 0.007f, 0.07f);
				const float Accent = Note.Semitones >= 20 ? 1.12f : 1.0f;
				if (Plan.bInterlude)
				{
					AddVoice(ETimbre::ClassicalGuitar, WashDarkPitch(Note.Semitones, bDarkMode),
						0.066f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 0.98f, 0.20f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
				else
				{
					// Statement 3 (climax) opens on open trumpet throughout; others start muted and open up.
					const bool bUseMuted = bFirstHalf && !Plan.bFull;
					AddVoice(bUseMuted ? ETimbre::TrumpetStraightMute : ETimbre::TrumpetSustain,
						WashDarkPitch(Note.Semitones, bDarkMode),
						(bUseMuted ? 0.056f : 0.052f) * Accent * Level * Touch.Lift,
						Note.Eighths * StepSec * 0.85f, bUseMuted ? 0.18f : 0.10f, true,
						ELayer::Ambient, Touch.LateSeconds, 0.016f);
				}
				break;
			}
		}
	}

	// 2. Spacious flamenco guitar comping (0, 6, 10, 12).
	if (bLastBar)
	{
		if (Unit == 0)
		{
			for (int32 Tone = 0; Tone < 3; ++Tone)
			{
				AddVoice(ETimbre::ClassicalGuitar, WashDarkPitch(WashChords[WashD].Tones[Tone], bDarkMode),
					0.032f * Level * (1.0f - 0.08f * Tone), 8.0f * StepSec, -0.34f, true,
					ELayer::Ambient, Tone * 0.024f);
			}
		}
	}
	else if (Unit == 0 || Unit == 6 || Unit == 12 || (!Plan.bInterlude && Unit == 10))
	{
		const bool bUp = Unit == 6 || Unit == 10;
		const float Weight = Unit == 0 ? 1.0f : Unit == 12 ? 0.82f : Unit == 6 ? 0.65f : 0.56f;
		const float Gain = (Plan.bInterlude ? 0.024f : 0.029f) * Weight * Level;
		const int32 Count = bUp ? 2 : 3;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Tone = bUp ? (2 - Index) : Index;
			const FHumanTouch Strum = GetHumanTouch(11 + Tone, 0.005f, 0.08f);
			AddVoice(ETimbre::ClassicalGuitar, WashDarkPitch(Chord.Tones[Tone], bDarkMode),
				Gain * Strum.Lift * (1.0f - 0.07f * Index), (bUp ? 1.6f : 2.6f) * StepSec, -0.34f, true,
				ELayer::Ambient, Strum.LateSeconds + Index * (bUp ? 0.010f : 0.015f));
		}
	}

	// 3. Breathing BigCatCello counter-line under Part B (6-8 sixteenths per bar, never static slabs).
	if (bPartB && !bLastBar && Unit == 2)
	{
		const FHumanTouch Touch = GetHumanTouch(14, 0.008f, 0.07f);
		AddVoice(ETimbre::BigCatCello, WashDarkPitch(WashCelloB[PartBar], bDarkMode),
			0.032f * WashMakeup * Plan.Energy * Fade * Touch.Lift, 8.0f * StepSec, -0.22f, true,
			ELayer::Ambient, Touch.LateSeconds, 0.10f);
	}

	// 4. Detached SneakyBass on the 1 only (plus phrase-end fifth pickup on bars 3, 7, 14); yields to heavy creatures.
	if (!bHeavy)
	{
		if (Unit == 0)
		{
			const FHumanTouch Touch = GetHumanTouch(15, 0.005f, 0.08f);
			AddVoice(ETimbre::SneakyBass, WashDarkPitch(Chord.Bass, bDarkMode),
				0.042f * Level * Touch.Lift, 3.0f * StepSec, 0.04f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else if (!bLastBar && !Plan.bInterlude && (StatementBar == 3 || StatementBar == 7 || StatementBar == 14) && Unit == 12)
		{
			const FHumanTouch Touch = GetHumanTouch(16, 0.005f, 0.09f);
			AddVoice(ETimbre::SneakyBass, WashDarkPitch(Chord.Bass + 7, bDarkMode),
				0.024f * Level * Touch.Lift, 1.8f * StepSec, 0.04f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 5. Sparse desert-Spanish percussion: Cajon, dry Darbuka, subtle Claps, Claves, Cabasa.
	if (bLastBar)
	{
		if (Unit == 0)
		{
			AddVoice(ETimbre::Cajon, 0, 0.036f * Level * DarkPercScale, 0.55f, 0.0f, false, ELayer::Ambient);
		}
		return;
	}
	if (Unit == 0 || (!Plan.bInterlude && (Unit == 10 || Unit == 12)))
	{
		const float Weight = Unit == 0 ? 0.95f : Unit == 12 ? 0.78f : 0.52f;
		const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
		AddVoice(ETimbre::Cajon, 0, (Plan.bInterlude ? 0.020f : 0.036f) * Weight * Level * DarkPercScale * Hit.Lift,
			0.45f, 0.0f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
	}
	if (!Plan.bInterlude && (Unit == 6 || Unit == 14))
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.005f, 0.12f);
		AddVoice(ETimbre::Darbuka, 0, (Unit == 6 ? 0.018f : 0.014f) * Level * DarkPercScale * Hit.Lift,
			0.32f, -0.25f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && (Unit == 3 || Unit == 12))
	{
		const FHumanTouch Hit = GetHumanTouch(22, 0.006f, 0.14f);
		AddVoice(ETimbre::Claps, 0, (Unit == 12 ? 0.018f : 0.013f) * Level * DarkPercScale * Hit.Lift,
			0.30f, 0.32f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
		AddVoice(ETimbre::Claves, 0, 0.011f * Level * DarkPercScale * Hit.Lift,
			0.18f, -0.32f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
	}
	if (Plan.bFull && !bDarkMode && (Unit == 4 || Unit == 12))
	{
		const FHumanTouch Hit = GetHumanTouch(23, 0.005f, 0.12f);
		AddVoice(ETimbre::Cabasa, 0, 0.011f * Level * Hit.Lift, 0.24f, 0.40f, false, ELayer::Ambient,
			Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.65f);
	}
}
