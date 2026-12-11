#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Forest's darker, mysterious clearing track, "Quiet spire": 4/4 slow air at quarter = 62 in
// D Aeolian (RootMidi = 50), four ten-bar statements (about 155 s) plus three rest bars (12 s).
// Solo bassoon (Reed) opens an ancient frontier motif over dark bowed cello, viola fifths and
// resonant concert harp; FluteVibrato floats above the treeline with distant muted-horn echoes
// and sparse soft vibraphone glints. No drums; danger lowers E -> Eb (D Phrygian).

namespace
{
	struct FAcSpireChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Harp[4];
	};

	struct FAcSpireStatement
	{
		// Still clearing: concert harp and solo BigCatCello carry the line; winds rest until horn sigh.
		bool bInterlude;
		// High ViolaHarmony shimmer and fuller harp on the third statement.
		bool bFull;
		float Energy;
	};
}

// Chords relative to D3 (MIDI 50): Dm, Bb, C, Gm, Am.
static constexpr FAcSpireChord SpireChords[] =
{
	{-12, {0, 7}, {0, 7, 12, 15}},     // Dm: D2, violas D3/A3, harp D3-A3-D4-F4
	{-16, {0, 8}, {-4, 3, 8, 12}},     // Bb: Bb1, violas D3/Bb3, harp Bb2-F3-Bb3-D4
	{-14, {-2, 5}, {-2, 5, 10, 14}},   // C:  C2, violas C3/G3, harp C3-G3-C4-E4
	{-7, {0, 5}, {5, 8, 12, 17}},      // Gm: G2, violas D3/G3, harp G3-Bb3-D4-G4
	{-5, {2, 7}, {-5, 2, 7, 10}}       // Am: A2, violas E3/A3, harp A2-E3-A3-C4
};
enum : int32 { SpireDm, SpireBb, SpireC, SpireGm, SpireAm };

static constexpr int32 SpireHarmony[10] =
{
	SpireDm, SpireBb, SpireC, SpireDm, SpireGm, SpireDm, SpireAm, SpireBb, SpireC, SpireDm
};

// Dark ancient bassoon motif (bars 0-3, steps 0..31, and closing return bars 8-9, steps 64..79).
static constexpr FAcLandscapeNote SpireBassoonNotes[] =
{
	{2, 7, 3}, {5, 3, 3},
	{8, 8, 3}, {11, 5, 2}, {13, 3, 3},
	{16, 5, 3}, {19, 3, 2}, {21, 0, 3},
	{24, 0, 6},
	{66, 5, 3}, {69, 3, 3},
	{72, 0, 6}
};

// FluteVibrato floating above the treeline (bars 4-9, steps 32..79).
static constexpr FAcLandscapeNote SpireFluteNotes[] =
{
	{32, 17, 3}, {35, 20, 2}, {37, 24, 3},
	{40, 22, 2}, {42, 19, 3}, {45, 15, 3},
	{48, 14, 3}, {51, 19, 3}, {54, 17, 2},
	{56, 15, 3}, {59, 12, 5},
	{64, 17, 3}, {67, 14, 3}, {70, 15, 2},
	{72, 12, 6}
};

// Full-statement flute variation on bars 4-5: rises to high D5 -> C5 -> A4 -> G4.
static constexpr FAcLandscapeNote SpireFluteFull[] =
{
	{32, 20, 3}, {35, 24, 2}, {37, 22, 3},
	{40, 19, 3}, {43, 17, 2}, {45, 15, 3},
	{48, 14, 3}, {51, 19, 3}, {54, 17, 2},
	{56, 15, 3}, {59, 12, 5},
	{64, 17, 3}, {67, 14, 3}, {70, 15, 2},
	{72, 12, 6}
};

// Distant muted horn shadow calls (bars 3, 6-7).
static constexpr FAcLandscapeNote SpireHornNotes[] =
{
	{28, 12, 4},
	{52, 10, 4}, {56, 8, 5}
};

// Four ten-bar statements (~155 s) plus three rest bars (~12 s).
static constexpr FAcSpireStatement SpirePlan[] =
{
	{false, false, 0.88f},
	{true, false, 0.80f},
	{false, true, 1.00f},
	{false, false, 0.86f}
};
static_assert(UE_ARRAY_COUNT(SpirePlan) == AcForestQuietSpireTrack.Statements);

static constexpr float SpireUnitDb[8] = {0.0f, -2.5f, -1.2f, -2.8f, -0.6f, -2.5f, -1.4f, -2.8f};
static constexpr float SpirePhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.4f};
static constexpr float SpireClosingFade[3] = {0.84f, 0.66f, 0.48f};

void FAcMusicRenderer::AddForestQuietSpire(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcForestQuietSpireTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcSpireStatement& Plan = SpirePlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 8 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcForestQuietSpireTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 7 ? SpireClosingFade[StatementBar - 7] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (SpireUnitDb[Eighth] + SpirePhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float SpireMakeup = 1.16f;
	const float Level = SpireMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const FAcSpireChord& Chord = SpireChords[SpireHarmony[StatementBar]];

	// 1. Dark bowed cello + viola fifths/thirds canopy on bar downbeats.
	if (Eighth == 0)
	{
		const float BassScale = bHeavy ? 0.55f : 1.0f;
		const FHumanTouch BassTouch = GetHumanTouch(1, 0.02f, 0.06f);
		AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Bass, bDarkMode),
			0.023f * BassScale * SpireMakeup * Plan.Energy * Fade * BassTouch.Lift, BarSeconds + 0.35f,
			-0.15f, true, ELayer::Ambient, BassTouch.LateSeconds, Position.PieceBar == 0 ? 0.9f : 0.32f);
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(2 + Voice, 0.03f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode),
				0.022f * SpireMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds + 0.30f,
				Voice == 0 ? -0.25f : 0.25f, true, ELayer::Ambient, Touch.LateSeconds + 0.04f * Voice, 0.38f);
		}
		// High ViolaHarmony shimmer through the dark spire's middle bars on the climax statement.
		if (Plan.bFull && StatementBar >= 4 && StatementBar <= 7)
		{
			static constexpr int32 HighShimmer[4] = {17, 19, 19, 15};
			const FHumanTouch Touch = GetHumanTouch(9, 0.03f, 0.08f);
			AddVoice(ETimbre::ViolaHarmony, AcLandscapeDarkPitch(HighShimmer[StatementBar - 4], bDarkMode),
				0.010f * SpireMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds + 0.25f, 0.32f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.45f);
		}
	}

	// 2. Resonant ConcertHarp slow mysterious arpeggios (0, 2, 4, 6; closing bar 0, 2, 4).
	const bool bHarpStep = bLastBar ? (Eighth == 0 || Eighth == 2 || Eighth == 4)
		: (Eighth % 2 == 0 || (Plan.bFull && (Eighth == 3 || Eighth == 7)));
	if (bHarpStep)
	{
		const int32 HarpIdx = Eighth % 2 == 0 ? (Eighth / 2) : (Eighth == 3 ? 2 : 1);
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 4 ? 0.82f : Eighth == 2 ? 0.74f : 0.60f;
		const FHumanTouch Touch = GetHumanTouch(4, 0.014f, 0.10f);
		AddVoice(ETimbre::ConcertHarp, AcLandscapeDarkPitch(Chord.Harp[HarpIdx], bDarkMode),
			0.030f * Weight * Level * Touch.Lift, (bLastBar ? 6.0f : 4.8f) * EighthSeconds(),
			-0.24f + 0.06f * (HarpIdx % 2), true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 3. Solo Bassoon (Reed) opening ancient motif (or solo BigCatCello an octave up in the interlude).
	for (const FAcLandscapeNote& Note : SpireBassoonNotes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.014f, 0.08f);
			if (Plan.bInterlude)
			{
				AddVoice(ETimbre::BigCatCello, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode),
					0.044f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.22f, -0.10f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.08f);
			}
			else
			{
				AddVoice(ETimbre::Reed, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.056f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.20f, -0.12f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.05f);
			}
			break;
		}
	}

	// 4. FluteVibrato floating above the treeline (bars 4-9; rests in the still interlude).
	if (!Plan.bInterlude)
	{
		const TConstArrayView<FAcLandscapeNote> FluteView = Plan.bFull
			? MakeArrayView(SpireFluteFull) : MakeArrayView(SpireFluteNotes);
		for (const FAcLandscapeNote& Note : FluteView)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.012f, 0.08f);
				AddVoice(ETimbre::FluteVibrato, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.044f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.22f, 0.18f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.05f);
				break;
			}
		}
	}

	// 5. Distant muted horn shadow echoes.
	for (const FAcLandscapeNote& Note : SpireHornNotes)
	{
		if (Note.Step == Step && (!Plan.bInterlude || Step >= 52))
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.020f, 0.08f);
			AddVoice(ETimbre::MutedHorn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				0.024f * SpireMakeup * Plan.Energy * Fade * Touch.Lift, Note.Eighths * EighthSeconds() + 0.28f,
				0.36f, true, ELayer::Ambient, Touch.LateSeconds, 0.20f);
			break;
		}
	}

	// 6. Sparse hushed vibraphone harmonic glints (frost-blade / arcane stillness).
	if ((Step == 32 || Step == 60 || Step == 74) && !bDarkMode)
	{
		const int32 VibeTone = Step == 60 ? 19 : 24;
		AddVoice(ETimbre::Vibraphone, VibeTone, 0.009f * SpireMakeup * Plan.Energy * Fade, 3.0f,
			Step == 60 ? -0.30f : 0.30f, true, ELayer::Ambient, 0.0f, 0.01f);
	}
}
