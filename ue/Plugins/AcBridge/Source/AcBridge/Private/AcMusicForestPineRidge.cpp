#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Forest's brisk, sweeping trail track, "Pine ridge": 6/8 at dotted-quarter = 96 in D Dorian
// (RootMidi = 50), six twenty-four-bar statements (180 s) plus eight rest bars (10 s). Sweeping
// folk harp and ClassicalGuitar 6/8 stride, detached PizzicatoCello, frame drum, soft giant hand
// drum and wood tap, trading the ridge melody between ConcertFlute and Oboe with AltoRecorder
// counter-phrases and wide viola/cello swells. Under threat D Dorian turns Phrygian, ambient
// percussion steps back, and low strings/giant drum yield to heavy creatures.

namespace
{
	struct FAcPineChord
	{
		int32 Harp[4];
		int32 Guitar[3];
		int32 Bass;
		int32 Cello;
		int32 Violas[2];
	};

	struct FAcPineStatement
	{
		// Harp and guitar alone carry the 6/8 ridge figure softly; winds rest.
		bool bInterlude;
		// Swap roles: Oboe states Part A and ConcertFlute answers Part B.
		bool bSwap;
		// Full ridge sweep: alto recorder counter-answers and wider string swells.
		bool bFull;
		float Energy;
	};
}

// Chords relative to D3 (MIDI 50): Dm, C, F, G, Am.
static constexpr FAcPineChord PineChords[] =
{
	{{0, 7, 12, 19}, {0, 7, 12}, -12, 0, {0, 7}},     // Dm
	{{-2, 5, 10, 14}, {-2, 5, 10}, -14, -2, {-2, 5}}, // C
	{{3, 10, 15, 19}, {-9, -2, 3}, -9, 3, {3, 10}},   // F
	{{5, 12, 17, 21}, {-7, 0, 5}, -7, -7, {5, 12}},   // G
	{{7, 14, 19, 22}, {-5, 2, 7}, -5, -7, {2, 7}}     // Am
};
enum : int32 { PineDm, PineC, PineF, PineG, PineAm };

static constexpr int32 PineHarmony[24] =
{
	PineDm, PineDm, PineC, PineC, PineF, PineC, PineG, PineDm, PineAm, PineG, PineC, PineDm,
	PineF, PineF, PineG, PineG, PineAm, PineC, PineG, PineDm, PineF, PineC, PineG, PineDm
};

// Part A (bars 0-11, steps 0..71) relative to D3 (50).
static constexpr FAcLandscapeNote PinePartA[] =
{
	{0, 12, 2}, {2, 15, 1}, {3, 19, 3},
	{6, 17, 2}, {8, 15, 1}, {9, 14, 3},
	{12, 10, 2}, {14, 14, 1}, {15, 17, 3},
	{18, 19, 2}, {20, 17, 1}, {21, 14, 3},
	{24, 15, 2}, {26, 19, 1}, {27, 22, 3},
	{30, 22, 2}, {32, 19, 1}, {33, 17, 3},
	{36, 21, 2}, {38, 19, 1}, {39, 17, 3},
	{42, 19, 5},
	{48, 19, 2}, {50, 22, 1}, {51, 26, 3},
	{54, 24, 2}, {56, 21, 1}, {57, 19, 3},
	{60, 17, 2}, {62, 14, 1}, {63, 17, 3},
	{66, 12, 5}
};

// Part B (bars 12-23, steps 72..143) relative to D3 (50).
static constexpr FAcLandscapeNote PinePartB[] =
{
	{72, 19, 3}, {75, 15, 2}, {77, 19, 1},
	{78, 22, 3}, {81, 19, 3},
	{84, 21, 3}, {87, 17, 2}, {89, 19, 1},
	{90, 21, 3}, {93, 24, 3},
	{96, 22, 2}, {98, 21, 1}, {99, 19, 3},
	{102, 17, 2}, {104, 14, 1}, {105, 17, 3},
	{108, 19, 2}, {110, 17, 1}, {111, 15, 3},
	{114, 12, 5},
	{120, 15, 2}, {122, 19, 1}, {123, 22, 3},
	{126, 22, 2}, {128, 19, 1}, {129, 17, 3},
	{132, 21, 2}, {134, 19, 1}, {135, 17, 3},
	{138, 12, 5}
};

// AltoRecorder nimble counter-answers at phrase turns (bars 6-7 and 18-19).
static constexpr FAcLandscapeNote PineAltoNotes[] =
{
	{39, 21, 3}, {42, 24, 2}, {44, 22, 1}, {45, 19, 3},
	{111, 21, 3}, {114, 19, 2}, {116, 15, 1}, {117, 19, 3}
};

// Six twenty-four-bar statements (180 s) plus eight rest bars (10 s).
static constexpr FAcPineStatement PinePlan[] =
{
	{false, false, false, 0.90f},
	{false, true, false, 0.95f},
	{true, false, false, 0.80f},
	{false, false, true, 0.96f},
	{false, false, true, 1.00f},
	{false, false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(PinePlan) == AcForestPineRidgeTrack.Statements);

static constexpr float PineUnitDb[6] = {0.0f, -2.5f, -1.6f, -0.8f, -2.6f, -1.8f};
static constexpr float PinePhraseDb[4] = {0.0f, -1.2f, -0.5f, -1.6f};
static constexpr float PineClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.46f};

void FAcMusicRenderer::AddForestPineRidge(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcForestPineRidgeTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcPineStatement& Plan = PinePlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const bool bPartB = StatementBar >= 12;
	const int32 Step = StatementBar * 6 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcForestPineRidgeTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 20 ? PineClosingFade[StatementBar - 20] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (PineUnitDb[Eighth] + PinePhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float PineMakeup = 0.90f;
	const float Level = PineMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float DarkPercScale = bDarkMode ? 0.55f : 1.0f;
	const FAcPineChord& Chord = PineChords[PineHarmony[StatementBar]];

	// 1. Sweeping 6/8 folk harp arpeggio (0-1-2-3-2-1).
	static constexpr int32 HarpOrder[6] = {0, 1, 2, 3, 2, 1};
	static constexpr float HarpWeight[6] = {1.0f, 0.62f, 0.72f, 0.85f, 0.60f, 0.58f};
	if (!bLastBar || Eighth < 3)
	{
		const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.10f);
		AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Chord.Harp[HarpOrder[Eighth]], bDarkMode),
			(Plan.bInterlude ? 0.036f : 0.032f) * HarpWeight[Eighth] * Level * Touch.Lift,
			(bLastBar ? 5.0f : 2.2f) * EighthSeconds(), -0.26f + 0.05f * (Eighth % 2), true,
			ELayer::Ambient, Touch.LateSeconds);
	}

	// 2. Crisp ClassicalGuitar 6/8 trail comping (0, 3, 5; skips weak pickup under threat to preserve voice headroom).
	const bool bStrum = bLastBar ? (Eighth == 0)
		: (Eighth == 0 || Eighth == 3 || (!Plan.bInterlude && !bDarkMode && Eighth == 5));
	if (bStrum)
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.82f : 0.58f;
		const float Gain = (Plan.bInterlude ? 0.024f : 0.028f) * Weight * Level;
		const int32 StrumTones = (Eighth == 5 || bDarkMode) ? 2 : 3;
		for (int32 Tone = 0; Tone < StrumTones; ++Tone)
		{
			const FHumanTouch Strum = GetHumanTouch(2 + Tone, 0.005f, 0.09f);
			AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(Chord.Guitar[Tone], bDarkMode),
				Gain * Strum.Lift * (1.0f - 0.07f * Tone), (bLastBar ? 4.5f : 1.4f) * EighthSeconds(),
				0.30f, true, ELayer::Ambient, Strum.LateSeconds + Tone * 0.009f);
		}
	}

	// 3. Detached PizzicatoCello on beat 1 (with 6th-eighth phrase pickups; yields to heavy creatures).
	if (!bHeavy)
	{
		const bool bPickup = !bLastBar && !Plan.bInterlude
			&& (StatementBar == 3 || StatementBar == 7 || StatementBar == 11 || StatementBar == 15
				|| StatementBar == 19 || StatementBar == 22)
			&& Eighth == 5;
		if (Eighth == 0 || bPickup)
		{
			const int32 Pitch = bPickup ? (Chord.Bass + (Chord.Bass <= -9 ? 7 : -5)) : Chord.Bass;
			const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.08f);
			AddVoice(ETimbre::PizzicatoCello, AcLandscapeDarkPitch(Pitch, bDarkMode),
				(bPickup ? 0.026f : 0.044f) * Level * Touch.Lift, 2.4f * EighthSeconds(),
				0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 4. Wide viola/cello swells in Part B (every two bars; rests in interlude).
	if (!Plan.bInterlude && bPartB && StatementBar % 2 == 0 && Eighth == 0)
	{
		const float Span = 2.0f * BarSeconds + 0.15f;
		if (!bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.02f, 0.07f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Cello, bDarkMode),
				0.022f * PineMakeup * Plan.Energy * Fade * Touch.Lift, Span, -0.15f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.22f);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(7 + Voice, 0.02f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode),
				0.014f * PineMakeup * Plan.Energy * Fade * Touch.Lift, Span, Voice == 0 ? -0.24f : 0.24f, true,
				ELayer::Ambient, Touch.LateSeconds + 0.02f * Voice, 0.24f);
		}
	}

	// 5. Lead: ConcertFlute states Part A and Oboe answers Part B (swapped in statement 1; harp sings in interlude).
	const bool bOboeLeads = !Plan.bInterlude && (bPartB != Plan.bSwap);
	const TConstArrayView<FAcLandscapeNote> LeadView = bPartB ? MakeArrayView(PinePartB) : MakeArrayView(PinePartA);
	for (const FAcLandscapeNote& Note : LeadView)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(9, 0.008f, 0.07f);
			if (Plan.bInterlude)
			{
				if (!bPartB)
				{
					AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
						0.044f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.45f, 0.14f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
			}
			else if (bOboeLeads)
			{
				// Keep Oboe within its natural E4..E5 sweet spot (bar 8's E5=26 is 2 st from Oboe 77=F5 -> clean!).
				AddVoice(ETimbre::Oboe, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.044f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.10f, -0.16f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.03f);
			}
			else
			{
				AddVoice(ETimbre::ConcertFlute, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.048f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f, 0.14f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.025f);
			}
			break;
		}
	}

	// 6. AltoRecorder nimble counter-answers on full statements.
	if (Plan.bFull && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : PineAltoNotes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(10, 0.009f, 0.08f);
				AddVoice(ETimbre::AltoRecorder, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.026f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.10f, 0.26f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.03f);
				break;
			}
		}
	}

	// 7. Grounded 6/8 woodland percussion: large frame drum, soft giant hand drum and wood tap.
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::Drum, 0, 0.038f * Level * DarkPercScale, 0.48f, -0.14f, false, ELayer::Ambient);
		}
		return;
	}
	const bool bDrumHit = Plan.bInterlude ? (Eighth == 0) : (Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 5);
	if (bDrumHit)
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.78f : Eighth == 5 ? 0.50f : 0.42f;
		const FHumanTouch Hit = GetHumanTouch(11, 0.007f, 0.12f);
		AddVoice(ETimbre::Drum, 0,
			(Plan.bInterlude ? 0.022f : 0.040f) * Weight * Level * DarkPercScale * Hit.Lift,
			0.45f, -0.14f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && !bHeavy && StatementBar % 2 == 0 && Eighth == 0)
	{
		const FHumanTouch Hit = GetHumanTouch(12, 0.006f, 0.10f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.030f * Level * DarkPercScale * Hit.Lift,
			0.50f, -0.04f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && StatementBar % 2 == 1 && Eighth == 5)
	{
		const FHumanTouch Hit = GetHumanTouch(13, 0.006f, 0.12f);
		AddVoice(ETimbre::Wood, 0, 0.014f * Level * DarkPercScale * Hit.Lift,
			0.18f, 0.36f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
	}
}
