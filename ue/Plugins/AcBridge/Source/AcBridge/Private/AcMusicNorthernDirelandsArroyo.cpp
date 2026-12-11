#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Northern Direlands canyon's primary track, "Redrock Arroyo": a Spanish rumba-flamenca in
// 4/4 at quarter = 118, stepping sixteenths, in D minor Andalusian (Dm - C - Bb - A7 in Part A;
// Gm - Dm - Eb - A7 in Part B). A Spanish classical guitar states Part A over driving rumba
// strums, cajon and flamenco palmas (Claps); a proud solo trumpet answers Part B over a warm
// cello swell and guitar counter-fills. An acoustic guitar interlude gives the three-minute piece
// breathing space before the full-band climax. Under threat the mode darkens toward Phrygian,
// festive percussion steps back for the danger drive, and low strings yield to heavy creatures.

namespace
{
	struct FAcArroyoChord
	{
		// Three crisp guitar tones relative to D3 (MIDI 50), plus the acoustic bass root.
		int32 Tones[3];
		int32 Bass;
	};

	struct FAcArroyoStatement
	{
		// Acoustic guitar plays both A and B over sparse percussion; trumpet and cello rest.
		bool bInterlude;
		// Upper-octave guitar flourish in Part A and trumpet answer stabs.
		bool bAnswer;
		// Full fiesta energy: shaker, extra palmas, trumpet pickups.
		bool bFull;
		float Energy;
	};
}

// Chords relative to D3 (50): Dm, C, Bb, A7, Gm, Eb. Every tone sits on or within one semitone
// of a recorded ClassicalGuitar root (40..77) and every bass within one of SneakyBass (31..50).
static constexpr FAcArroyoChord ArroyoChords[] =
{
	{{0, 7, 15}, -12},  // Dm: D3 A3 F4, bass D2
	{{-2, 5, 14}, -14}, // C:  C3 G3 E4, bass C2
	{{-4, 3, 12}, -16}, // Bb: Bb2 F3 D4, bass Bb1
	{{-5, 11, 17}, -17},// A7: A2 C#4 G4, bass A1 (no E, so dark Phrygian Eb never rubs)
	{{-7, 0, 8}, -19},  // Gm: G2 D3 Bb3, bass G1
	{{1, 5, 13}, -11}   // Eb: Eb3 G3 Eb4, bass Eb2
};
enum : int32 { ArroyoDm, ArroyoC, ArroyoBb, ArroyoA7, ArroyoGm, ArroyoEb };

static constexpr int32 ArroyoHarmonyA[8] =
{
	ArroyoDm, ArroyoC, ArroyoBb, ArroyoA7, ArroyoDm, ArroyoC, ArroyoBb, ArroyoA7
};
static constexpr int32 ArroyoHarmonyB[8] =
{
	ArroyoGm, ArroyoDm, ArroyoEb, ArroyoA7, ArroyoGm, ArroyoDm, ArroyoBb, ArroyoDm
};

// Part A (8 bars, 128 sixteenths): agile flamenco guitar melody relative to D3 (50).
static constexpr FAcLandscapeNote ArroyoPartA[] =
{
	{0, 12, 3}, {3, 15, 3}, {6, 19, 4}, {10, 17, 2}, {12, 15, 2}, {14, 17, 2},
	{16, 19, 2}, {18, 17, 2}, {20, 14, 5}, {26, 17, 2}, {28, 14, 2}, {30, 10, 2},
	{32, 15, 3}, {35, 14, 1}, {36, 12, 2}, {38, 10, 2}, {40, 8, 4}, {44, 12, 2}, {46, 15, 2},
	{48, 14, 1}, {49, 15, 1}, {50, 14, 2}, {52, 11, 5}, {58, 7, 2}, {60, 11, 2}, {62, 14, 2},
	{64, 15, 3}, {67, 19, 3}, {70, 24, 4}, {74, 22, 2}, {76, 20, 2}, {78, 19, 2},
	{80, 22, 3}, {83, 19, 3}, {86, 17, 4}, {90, 19, 2}, {92, 17, 2}, {94, 14, 2},
	{96, 20, 2}, {98, 19, 2}, {100, 17, 2}, {102, 15, 2}, {104, 12, 4}, {108, 14, 2}, {110, 15, 2},
	{112, 14, 1}, {113, 15, 1}, {114, 14, 2}, {116, 11, 2}, {118, 7, 2}, {120, 11, 7}
};

// Answer variation for bars 4-7 of Part A (steps 64..127): climbs to F5 on bar 4 and cascades.
static constexpr FAcLandscapeNote ArroyoPartAAnswer[] =
{
	{64, 19, 3}, {67, 24, 3}, {70, 27, 4}, {74, 24, 2}, {76, 22, 2}, {78, 19, 2},
	{80, 22, 3}, {83, 24, 3}, {86, 19, 4}, {90, 17, 2}, {92, 14, 2}, {94, 17, 2},
	{96, 20, 2}, {98, 19, 2}, {100, 15, 2}, {102, 12, 2}, {104, 15, 4}, {108, 17, 2}, {110, 15, 2},
	{112, 14, 1}, {113, 15, 1}, {114, 14, 2}, {116, 11, 2}, {118, 14, 2}, {120, 11, 7}
};

// Part B (8 bars, 128 sixteenths): proud solo trumpet answer (or lyrical guitar in the interlude).
static constexpr FAcLandscapeNote ArroyoPartB[] =
{
	{0, 17, 6}, {6, 20, 2}, {8, 24, 4}, {12, 22, 2}, {14, 20, 2},
	{16, 19, 6}, {22, 17, 2}, {24, 15, 4}, {28, 12, 3},
	{32, 20, 4}, {36, 17, 2}, {38, 15, 2}, {40, 13, 4}, {44, 17, 2}, {46, 20, 2},
	{48, 19, 6}, {54, 17, 2}, {56, 14, 4}, {60, 11, 3},
	{64, 17, 2}, {66, 20, 2}, {68, 24, 4}, {72, 27, 4}, {76, 26, 2}, {78, 24, 2},
	{80, 24, 4}, {84, 19, 4}, {88, 15, 4}, {92, 19, 3},
	{96, 20, 4}, {100, 15, 4}, {104, 14, 4}, {108, 11, 4},
	{112, 12, 4}, {116, 19, 2}, {118, 24, 9}
};

// Guitar counter-fills during Part B's trumpet breaths (bars 1, 3, 5 of Part B).
static constexpr FAcLandscapeNote ArroyoPartBFills[] =
{
	{26, 12, 2}, {28, 15, 2}, {30, 19, 2},
	{58, 7, 2}, {60, 11, 2}, {62, 14, 2},
	{90, 12, 2}, {92, 15, 2}, {94, 19, 2}
};

// Five sixteen-bar statements (~163 s) plus five rest bars (~10 s).
static constexpr FAcArroyoStatement ArroyoPlan[] =
{
	{false, false, false, 0.90f},
	{false, true, true, 0.96f},
	{true, false, false, 0.80f},
	{false, true, true, 1.00f},
	{false, false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(ArroyoPlan) == AcNorthernDirelandsArroyoTrack.Statements);

// Rumba-flamenca bar shape (dB per sixteenth) and four-bar phrase shape.
static constexpr float ArroyoUnitDb[16] =
{
	0.0f, -3.5f, -2.5f, -1.0f, -2.5f, -3.5f, -0.5f, -3.0f,
	-1.5f, -3.5f, -1.2f, -3.0f, -0.4f, -3.5f, -1.5f, -3.0f
};
static constexpr float ArroyoPhraseDb[4] = {0.0f, -1.2f, -0.5f, -1.8f};
static constexpr float ArroyoClosingFade[4] = {0.86f, 0.74f, 0.62f, 0.50f};

// Under danger, lower E -> Eb and B -> Bb (Phrygian), preserving A7's C# leading tone.
static int32 ArroyoDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && (PitchClass == 2 || PitchClass == 9) ? 1 : 0);
}

void FAcMusicRenderer::AddNorthernDirelandsArroyo(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcNorthernDirelandsArroyoTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcArroyoStatement& Plan = ArroyoPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const bool bPartB = StatementBar >= 8;
	const int32 PartBar = StatementBar % 8;
	const int32 Step = PartBar * 16 + Unit;
	const bool bLastBar = Position.bClosing && StatementBar == AcNorthernDirelandsArroyoTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 12 ? ArroyoClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (ArroyoUnitDb[Unit] + ArroyoPhraseDb[PartBar % 4]) / 20.0f);
	constexpr float ArroyoMakeup = 1.52f;
	const float Level = ArroyoMakeup * Plan.Energy * Fade * Shape;
	const float StepSec = EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float DarkPercScale = bDarkMode ? 0.55f : 1.0f;

	// Current chord: bar 6 of Part B splits Bb (units 0-7) and A7 (units 8-15).
	const int32 ChordIndex = !bPartB ? ArroyoHarmonyA[PartBar]
		: (PartBar == 6 && Unit >= 8) ? ArroyoA7 : ArroyoHarmonyB[PartBar];
	const FAcArroyoChord& Chord = ArroyoChords[ChordIndex];

	// 1. Lead melody: Spanish classical guitar in Part A (and in the acoustic interlude's Part B);
	// proud solo trumpet in Part B.
	if (!bPartB)
	{
		const bool bUseAnswer = Plan.bAnswer && Step >= 64;
		const TConstArrayView<FAcLandscapeNote> Notes = bUseAnswer
			? MakeArrayView(ArroyoPartAAnswer) : MakeArrayView(ArroyoPartA);
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.07f);
				const float Accent = Note.Semitones >= 19 ? 1.16f : 1.0f;
				AddVoice(ETimbre::ClassicalGuitar, ArroyoDarkPitch(Note.Semitones, bDarkMode),
					0.068f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 1.15f, 0.22f, true,
					ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
		// Staccato trumpet pickup at the end of bar 7 leading into Part B's brass entrance.
		if (!Plan.bInterlude && PartBar == 7 && (Unit == 12 || Unit == 14))
		{
			const int32 PickupPitch = Unit == 12 ? 7 : 12;
			const FHumanTouch Touch = GetHumanTouch(6, 0.005f, 0.06f);
			AddVoice(ETimbre::TrumpetStaccato, ArroyoDarkPitch(PickupPitch, bDarkMode),
				0.044f * Level * Touch.Lift, 2.0f * StepSec * 0.85f, 0.12f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}
	else
	{
		for (const FAcLandscapeNote& Note : ArroyoPartB)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(7, 0.007f, 0.07f);
				const float Accent = Note.Semitones >= 24 ? 1.15f : 1.0f;
				if (Plan.bInterlude)
				{
					// Interlude: lyrical nylon guitar takes Part B an octave warmer where high.
					const int32 GuitarPitch = Note.Semitones >= 26 ? Note.Semitones - 12 : Note.Semitones;
					AddVoice(ETimbre::ClassicalGuitar, ArroyoDarkPitch(GuitarPitch, bDarkMode),
						0.066f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 1.15f, 0.20f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
				else
				{
					AddVoice(ETimbre::TrumpetSustain, ArroyoDarkPitch(Note.Semitones, bDarkMode),
						0.056f * Accent * Level * Touch.Lift, Note.Eighths * StepSec * 0.90f, 0.12f, true,
						ELayer::Ambient, Touch.LateSeconds, 0.02f);
				}
				break;
			}
		}
		// Agile guitar counter-fills during Part B's trumpet breaths.
		if (!Plan.bInterlude)
		{
			for (const FAcLandscapeNote& Fill : ArroyoPartBFills)
			{
				if (Fill.Step == Step)
				{
					const FHumanTouch Touch = GetHumanTouch(8, 0.005f, 0.08f);
					AddVoice(ETimbre::ClassicalGuitar, ArroyoDarkPitch(Fill.Semitones, bDarkMode),
						0.045f * Level * Touch.Lift, Fill.Eighths * StepSec * 1.1f, 0.28f, true,
						ELayer::Ambient, Touch.LateSeconds);
					break;
				}
			}
		}
	}

	// 2. Rumba-flamenca rhythm guitar comping (3-note Spanish triads with tight rasgueado spread).
	const bool bDownStrum = Unit == 0 || Unit == 6 || Unit == 12;
	const bool bUpStrum = !Plan.bInterlude && (Unit == 3 || Unit == 10 || Unit == 14);
	if (bLastBar)
	{
		if (Unit == 0 || Unit == 12)
		{
			for (int32 Tone = 0; Tone < 3; ++Tone)
			{
				const FHumanTouch Strum = GetHumanTouch(10 + Tone, 0.005f, 0.08f);
				const float Duration = Unit == 12 ? 6.0f * StepSec : 3.0f * StepSec;
				AddVoice(ETimbre::ClassicalGuitar, ArroyoDarkPitch(Chord.Tones[Tone], bDarkMode),
					0.032f * Level * Strum.Lift * (1.0f - 0.08f * Tone), Duration, -0.36f, true,
					ELayer::Ambient, Strum.LateSeconds + Tone * (Unit == 12 ? 0.020f : 0.012f));
			}
		}
	}
	else if (bDownStrum || bUpStrum)
	{
		// In the acoustic interlude, keep only gentle arpeggiated downbeats (0, 6, 12).
		const float Weight = Unit == 0 ? 1.0f : Unit == 6 ? 0.88f : Unit == 12 ? 0.86f
			: Unit == 3 ? 0.70f : Unit == 10 ? 0.65f : 0.56f;
		const float StrumGain = (Plan.bInterlude ? 0.024f : 0.029f) * Weight * Level;
		const float Duration = (bDownStrum ? 2.0f : 1.3f) * StepSec;
		const float Spread = Plan.bInterlude ? 0.018f : (bDownStrum ? 0.010f : 0.007f);
		const int32 Count = bUpStrum ? 2 : 3;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Tone = bUpStrum ? (2 - Index) : Index;
			const FHumanTouch Strum = GetHumanTouch(10 + Tone, 0.004f, 0.09f);
			AddVoice(ETimbre::ClassicalGuitar, ArroyoDarkPitch(Chord.Tones[Tone], bDarkMode),
				StrumGain * Strum.Lift * (1.0f - 0.07f * Index), Duration, -0.36f, true,
				ELayer::Ambient, Strum.LateSeconds + Index * Spread);
		}
	}

	// 3. Detached acoustic bass (SneakyBass): on the 1, with light syncopated 6th-sixteenth and
	// phrase-end fifth pickups on odd bars; yields to heavy creatures.
	if (!bHeavy)
	{
		const bool bSplitBass = bPartB && PartBar == 6 && Unit == 8;
		if (Unit == 0 || bSplitBass)
		{
			const FHumanTouch Touch = GetHumanTouch(15, 0.005f, 0.08f);
			AddVoice(ETimbre::SneakyBass, ArroyoDarkPitch(Chord.Bass, bDarkMode),
				0.044f * Level * Touch.Lift, 3.2f * StepSec, 0.04f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else if (!bLastBar && !Plan.bInterlude && PartBar % 2 == 1 && (Unit == 6 || Unit == 14))
		{
			const int32 Pitch = Unit == 14 ? Chord.Bass + 7 : Chord.Bass;
			const FHumanTouch Touch = GetHumanTouch(16, 0.005f, 0.09f);
			AddVoice(ETimbre::SneakyBass, ArroyoDarkPitch(Pitch, bDarkMode),
				0.024f * Level * Touch.Lift, 1.8f * StepSec, 0.04f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 4. Warm cello swell under Part B's trumpet (rests in the interlude and for heavy creatures).
	if (bPartB && !Plan.bInterlude && !bHeavy && (Unit == 0 || (PartBar == 6 && Unit == 8)))
	{
		const float SpanBars = (PartBar == 6) ? 0.5f : 1.0f;
		const int32 CelloPitch = Chord.Bass + 12;
		AddVoice(ETimbre::Bowed, ArroyoDarkPitch(CelloPitch, bDarkMode),
			0.020f * ArroyoMakeup * Plan.Energy * Fade, SpanBars * 16.0f * StepSec - 0.08f, -0.15f, true,
			ELayer::Ambient, 0.0f, 0.30f);
	}

	// 5. Crisp Spanish percussion: Cajon, real flamenco palmas (Claps), Claves, Shaker.
	if (bLastBar)
	{
		if (Unit == 0 || Unit == 12)
		{
			AddVoice(ETimbre::Cajon, 0, 0.040f * Level * DarkPercScale, 0.45f, 0.0f, false, ELayer::Ambient);
		}
		if (Unit == 6 || Unit == 12)
		{
			AddVoice(ETimbre::Claps, 0, 0.022f * Level * DarkPercScale, 0.35f, 0.30f, false, ELayer::Ambient);
		}
		return;
	}
	if (Unit == 0 || Unit == 6 || (!Plan.bInterlude && (Unit == 8 || Unit == 12)))
	{
		const float Weight = Unit == 0 ? 1.0f : Unit == 12 ? 0.85f : Unit == 6 ? 0.72f : 0.45f;
		const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
		AddVoice(ETimbre::Cajon, 0, (Plan.bInterlude ? 0.022f : 0.040f) * Weight * Level * DarkPercScale * Hit.Lift,
			0.45f, 0.0f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.85f);
	}
	if (!Plan.bInterlude && !bHeavy && (Unit == 0 || Unit == 6))
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.005f, 0.10f);
		AddVoice(ETimbre::GiantHandDrum, 0, (Unit == 0 ? 0.024f : 0.014f) * Level * DarkPercScale * Hit.Lift,
			0.50f, -0.05f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	// Real flamenco palmas (VCSL Claps): driving rumba accents on 3, 6, 10, 12, 14.
	if (!Plan.bInterlude && (Unit == 3 || Unit == 6 || Unit == 10 || Unit == 12 || (Plan.bFull && Unit == 14)))
	{
		const float Weight = Unit == 12 ? 0.92f : Unit == 6 ? 0.80f : Unit == 3 ? 0.68f : Unit == 10 ? 0.62f : 0.52f;
		const FHumanTouch Hit = GetHumanTouch(22, 0.006f, 0.14f);
		AddVoice(ETimbre::Claps, 0, 0.024f * Weight * Level * DarkPercScale * Hit.Lift,
			0.35f, (Unit == 3 || Unit == 10) ? -0.28f : 0.32f, false, ELayer::Ambient,
			Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.9f);
	}
	// Dry claves on off-accents (6, 12) for woody crispness alongside palmas.
	if (Unit == 6 || Unit == 12)
	{
		const FHumanTouch Hit = GetHumanTouch(23, 0.005f, 0.12f);
		AddVoice(ETimbre::Claves, 0, (Plan.bInterlude ? 0.010f : 0.014f) * Level * DarkPercScale * Hit.Lift,
			0.20f, 0.35f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
	}
	// Subtle shaker on full statements.
	if (Plan.bFull && !bDarkMode && (Unit == 2 || Unit == 4 || Unit == 10 || Unit == 14))
	{
		const FHumanTouch Hit = GetHumanTouch(24, 0.005f, 0.12f);
		AddVoice(ETimbre::Shaker, 0, 0.011f * Level * Hit.Lift, 0.16f, 0.42f, false, ELayer::Ambient,
			Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.6f);
	}
}
