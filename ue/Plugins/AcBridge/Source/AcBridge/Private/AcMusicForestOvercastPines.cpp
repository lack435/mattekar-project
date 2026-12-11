#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Forest's calm northern-clearing track, "Overcast pines": 3/4 at quarter = 60 in G Dorian
// (RootOffset = 5, sounding from G3 = MIDI 55), five twelve-bar statements (180 s) plus three
// rest bars (9 s). Hushed cello and viola open-fifth canopy, sparse echoing folk harp, a cool
// concert flute air answered low by solo BigCatCello, distant muted-horn sighs and a soft
// alto-recorder counter-line on the return. No drums; heavy creatures thin the low cello bed,
// and danger lowers A -> Ab and E -> Eb (G Phrygian).

namespace
{
	struct FAcOvercastChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Harp[4];
	};

	struct FAcOvercastStatement
	{
		// Folk harp and solo cello carry the clearing quietly; flute and muted horn rest.
		bool bInterlude;
		// Flowing eighth-note harp throughout bars 0-11 instead of sparse arpeggios.
		bool bFlowing;
		// Alto recorder weaves a third/sixth counter-line under the returning flute.
		bool bAlto;
		// Distant muted horn answers the phrase cadences.
		bool bHorn;
		float Energy;
	};
}

// Chords relative to G3 (MIDI 55): Gm, F, C, Dm, GmHigh.
static constexpr FAcOvercastChord OvercastChords[] =
{
	{-12, {-5, 0}, {0, 7, 12, 15}},    // Gm: bass G2, violas D3/G3, harp G3-D4-G4-Bb4
	{-2, {-2, 2}, {-2, 5, 10, 14}},    // F:  bass F3, violas F3/A3, harp F3-C4-F4-A4
	{-7, {-3, 5}, {-7, 0, 5, 9}},      // C:  bass C3, violas E3/C4, harp C3-G3-C4-E4
	{-5, {-5, 2}, {-5, 2, 7, 10}},     // Dm: bass D3, violas D3/A3, harp D3-A3-D4-F4
	{-12, {-5, 3}, {0, 7, 12, 19}}     // GmHigh: bass G2, violas D3/Bb3, harp G3-D4-G4-D5
};
enum : int32 { OvercastGm, OvercastF, OvercastC, OvercastDm, OvercastGmHigh };

static constexpr int32 OvercastHarmony[12] =
{
	OvercastGm, OvercastF, OvercastC, OvercastGmHigh,
	OvercastDm, OvercastF, OvercastC, OvercastGm,
	OvercastGmHigh, OvercastC, OvercastF, OvercastGm
};

// Opening concert flute air (bars 0-3, steps 0..23) and soaring return (bars 8-11, steps 48..71).
static constexpr FAcLandscapeNote OvercastFluteNotes[] =
{
	{2, 19, 3}, {5, 17, 1},
	{6, 17, 2}, {8, 14, 2}, {10, 12, 2},
	{12, 9, 3}, {15, 12, 2}, {17, 14, 1},
	{18, 12, 5},
	{48, 12, 2}, {50, 15, 2}, {52, 19, 2},
	{54, 21, 3}, {57, 19, 2}, {59, 17, 1},
	{60, 17, 2}, {62, 14, 2}, {64, 12, 2},
	{66, 14, 2}, {68, 10, 2}, {70, 12, 2}
};

// Answer lift on bars 8-11 (statements 1 and 3): lingers on D5 -> C5 -> Bb4 -> G4.
static constexpr FAcLandscapeNote OvercastFluteAnswer[] =
{
	{48, 15, 2}, {50, 19, 2}, {52, 21, 2},
	{54, 19, 3}, {57, 17, 2}, {59, 15, 1},
	{60, 14, 2}, {62, 17, 2}, {64, 14, 2},
	{66, 12, 6}
};

// Warm solo BigCatCello answer (bars 4-7, steps 24..47) relative to G3 (55).
static constexpr FAcLandscapeNote OvercastCelloAnswer[] =
{
	{24, 7, 3}, {27, 10, 2}, {29, 9, 1},
	{30, 10, 3}, {33, 7, 2}, {35, 5, 1},
	{36, 9, 3}, {39, 5, 3},
	{42, 3, 2}, {44, 2, 2}, {46, 0, 2}
};

// Alto recorder gentle counter-line under returning flute (bars 8-11, steps 48..71).
static constexpr FAcLandscapeNote OvercastAltoLine[] =
{
	{50, 12, 2}, {52, 15, 2},
	{54, 17, 3}, {57, 14, 3},
	{60, 14, 2}, {62, 10, 4},
	{66, 10, 3}, {69, 9, 2}
};

// Distant muted horn sighs on cadences (bars 6-7 and 10-11).
static constexpr FAcLandscapeNote OvercastHornSighs[] =
{
	{38, 5, 4}, {42, 7, 5},
	{62, 5, 4}, {66, 7, 5}
};

// Five twelve-bar statements (180 s) plus three rest bars (9 s).
static constexpr FAcOvercastStatement OvercastPlan[] =
{
	{false, false, false, true, 0.88f},
	{false, true, true, true, 0.94f},
	{true, false, false, false, 0.80f},
	{false, true, true, true, 1.00f},
	{false, false, false, true, 0.86f}
};
static_assert(UE_ARRAY_COUNT(OvercastPlan) == AcForestOvercastPinesTrack.Statements);

static constexpr float OvercastUnitDb[6] = {0.0f, -2.2f, -1.2f, -2.5f, -1.6f, -2.8f};
static constexpr float OvercastPhraseDb[4] = {0.0f, -1.0f, -0.4f, -1.4f};
static constexpr float OvercastClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.44f};

void FAcMusicRenderer::AddForestOvercastPines(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcForestOvercastPinesTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcOvercastStatement& Plan = OvercastPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 6 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcForestOvercastPinesTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 8 ? OvercastClosingFade[StatementBar - 8] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (OvercastUnitDb[Eighth] + OvercastPhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float OvercastMakeup = 1.14f;
	const float Level = OvercastMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const FAcOvercastChord& Chord = OvercastChords[OvercastHarmony[StatementBar]];

	// 1. Hushed cello bass + viola open-fifth canopy on bar downbeats.
	if (Eighth == 0)
	{
		const bool bPedalPair = StatementBar == 0;
		const bool bSkipPedal = StatementBar == 1;
		if (!bSkipPedal)
		{
			const float BassScale = bHeavy ? 0.55f : 1.0f;
			const float Span = bPedalPair ? 2.0f * BarSeconds + 0.35f : BarSeconds + 0.30f;
			const FHumanTouch Touch = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Bass, bDarkMode),
				0.033f * BassScale * OvercastMakeup * Plan.Energy * Fade * Touch.Lift, Span, -0.18f, true,
				ELayer::Ambient, Touch.LateSeconds, Position.PieceBar == 0 ? 0.8f : 0.32f);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(2 + Voice, 0.03f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode),
				0.021f * OvercastMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds + 0.25f,
				Voice == 0 ? -0.28f : 0.22f, true, ELayer::Ambient, Touch.LateSeconds + 0.03f * Voice, 0.35f);
		}
	}

	// 2. Sparse echoing folk harp arpeggios (or flowing on fuller statements / return bars 8-11).
	const bool bFlow = Plan.bFlowing || StatementBar >= 8;
	static constexpr int32 SparseTone[6] = {0, -1, 1, 2, -1, 3};
	static constexpr int32 FlowTone[6] = {0, 1, 2, 3, 2, 1};
	const int32 HarpIdx = bLastBar ? (Eighth < 3 ? Eighth : -1) : (bFlow ? FlowTone[Eighth] : SparseTone[Eighth]);
	if (HarpIdx >= 0)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.012f, 0.10f);
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.82f : 0.68f;
		AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Chord.Harp[HarpIdx], bDarkMode),
			0.030f * Weight * Level * Touch.Lift, (bLastBar ? 5.0f : 4.0f) * EighthSeconds(),
			-0.26f + 0.06f * (Eighth % 2), true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 3. Concert flute air (bars 0-3 and 8-11; in the interlude, folk harp sings bars 0-3 softly).
	const bool bAnswerReturn = (Position.Statement == 1 || Position.Statement == 3) && Step >= 48;
	const TConstArrayView<FAcLandscapeNote> FluteView = bAnswerReturn
		? MakeArrayView(OvercastFluteAnswer) : MakeArrayView(OvercastFluteNotes);
	for (const FAcLandscapeNote& Note : FluteView)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (Plan.bInterlude)
			{
				if (Step < 24)
				{
					AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
						0.048f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.65f, 0.14f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
			}
			else
			{
				AddVoice(ETimbre::ConcertFlute, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.048f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.16f, 0.14f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.04f);
			}
			break;
		}
	}

	// 4. Solo BigCatCello warm tenor answer (bars 4-7).
	for (const FAcLandscapeNote& Note : OvercastCelloAnswer)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.012f, 0.08f);
			AddVoice(ETimbre::BigCatCello, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
				(Plan.bInterlude ? 0.042f : 0.048f) * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.18f,
				-0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.06f);
			break;
		}
	}

	// 5. Alto recorder counter-line on fuller returning statements (bars 8-11).
	if (Plan.bAlto && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : OvercastAltoLine)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(7, 0.014f, 0.09f);
				AddVoice(ETimbre::AltoRecorder, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.026f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f, -0.22f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.04f);
				break;
			}
		}
	}

	// 6. Distant muted horn sighs on phrase cadences.
	if (Plan.bHorn && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : OvercastHornSighs)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(8, 0.020f, 0.08f);
				AddVoice(ETimbre::MutedHorn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.024f * OvercastMakeup * Plan.Energy * Fade * Touch.Lift, Note.Eighths * EighthSeconds() + 0.25f,
					0.34f, true, ELayer::Ambient, Touch.LateSeconds, 0.18f);
				break;
			}
		}
	}
}
