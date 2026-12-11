#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Citadel's stiller cold-stone track, "Torchlit keep": 3/4 at quarter = 60 in D Dorian/Aeolian
// (RootMidi = 50), five twelve-bar statements (180 s) plus three rest bars (9 s). Solo BigCatCello
// answered across the vaulted gallery by distant MutedHorn over hollow Contrabass and ViolaSection
// open fifths, sparse French harpsichord arpeggios, and resonant tubular bells. No drums; heavy
// creatures duck the low contrabass bed to 55% gain, and active threat (bThreatened) lowers E -> Eb
// and B -> Bb (D Phrygian).

namespace
{
	struct FAcKeepChord
	{
		int32 Bass;
		int32 Violas[2];
		int32 Harpsichord[4];
	};

	struct FAcKeepStatement
	{
		// Still gallery: French harpsichord and quiet solo cello carry the hall; muted horn rests.
		bool bInterlude;
		// Flowing eighth-note harpsichord throughout bars 0-11 instead of sparse broken chords.
		bool bFlowing;
		// High ViolaHarmony stone resonance on bars 8-11 of the climax statement.
		bool bHarmony;
		// Distant muted horn answers the phrase cadences.
		bool bHorn;
		float Energy;
	};
}

// Chords relative to D3 (MIDI 50): Dm, C, Gm, Bb, Am.
static constexpr FAcKeepChord KeepChords[] =
{
	{-12, {0, 7}, {0, 7, 12, 15}},       // Dm: bass D2, violas D3/A3, hpsi D3-A3-D4-F4
	{-14, {-2, 5}, {-2, 5, 10, 14}},     // C:  bass C2, violas C3/G3, hpsi C3-G3-C4-E4
	{-7, {0, 5}, {-7, 0, 5, 8}},         // Gm: bass G2, violas D3/G3, hpsi G2-D3-G3-Bb3
	{-16, {0, 8}, {-4, 3, 8, 12}},       // Bb: bass Bb1, violas D3/Bb3, hpsi Bb2-F3-Bb3-D4
	{-5, {2, 7}, {-5, 2, 7, 10}}         // Am: bass A2, violas E3/A3, hpsi A2-E3-A3-C4
};
enum : int32 { KeepDm, KeepC, KeepGm, KeepBb, KeepAm };

static constexpr int32 KeepHarmony[12] =
{
	KeepDm, KeepC, KeepGm, KeepDm,
	KeepBb, KeepC, KeepAm, KeepDm,
	KeepGm, KeepDm, KeepC, KeepDm
};

// Opening architectural BigCatCello melody (bars 0-3, steps 0..23) and climbing return (bars 8-11, steps 48..71).
static constexpr FAcLandscapeNote KeepCelloNotes[] =
{
	{0, 12, 3}, {3, 15, 2}, {5, 14, 1},
	{6, 17, 3}, {9, 14, 2}, {11, 10, 1},
	{12, 12, 3}, {15, 17, 2}, {17, 15, 1},
	{18, 12, 5},
	{48, 17, 3}, {51, 20, 2}, {53, 19, 1},
	{54, 19, 3}, {57, 15, 2}, {59, 12, 1},
	{60, 14, 3}, {63, 17, 2}, {65, 14, 1},
	{66, 12, 6}
};

// Answer lift on bars 8-11 (statements 1 and 3): lingers on A4 -> Bb4 -> A4 -> F4 -> E4 -> D4.
static constexpr FAcLandscapeNote KeepCelloAnswer[] =
{
	{48, 19, 3}, {51, 20, 2}, {53, 19, 1},
	{54, 15, 3}, {57, 17, 2}, {59, 15, 1},
	{60, 14, 3}, {63, 10, 3},
	{66, 12, 6}
};

// Quiet BigCatCello murmur in the interlude's middle bars (bars 4-7, steps 24..47).
static constexpr FAcLandscapeNote KeepCelloInterlude[] =
{
	{24, 8, 3}, {27, 12, 3},
	{30, 10, 3}, {33, 7, 3},
	{36, 14, 3}, {39, 10, 3},
	{42, 12, 5}
};

// Distant MutedHorn answering across the stone gallery (bars 4-7 and dark closing echo bars 10-11).
static constexpr FAcLandscapeNote KeepHornNotes[] =
{
	{24, 8, 3}, {27, 12, 3},
	{30, 10, 3}, {33, 5, 3},
	{36, 14, 3}, {39, 10, 3},
	{42, 12, 5},
	{63, 3, 3}, {66, 0, 6}
};

// Five twelve-bar statements (180 s) plus three rest bars (9 s).
static constexpr FAcKeepStatement KeepPlan[] =
{
	{false, false, false, true, 0.88f},
	{false, true, false, true, 0.94f},
	{true, false, false, false, 0.80f},
	{false, true, true, true, 1.00f},
	{false, false, false, true, 0.86f}
};
static_assert(UE_ARRAY_COUNT(KeepPlan) == AcCitadelTorchlitKeepTrack.Statements);

static constexpr float KeepUnitDb[6] = {0.0f, -2.4f, -1.2f, -2.6f, -1.5f, -2.8f};
static constexpr float KeepPhraseDb[4] = {0.0f, -1.0f, -0.4f, -1.4f};
static constexpr float KeepClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.44f};

void FAcMusicRenderer::AddCitadelTorchlitKeep(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcCitadelTorchlitKeepTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcKeepStatement& Plan = KeepPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 6 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcCitadelTorchlitKeepTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 8 ? KeepClosingFade[StatementBar - 8] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (KeepUnitDb[Eighth] + KeepPhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float KeepMakeup = 1.14f;
	const float Level = KeepMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const FAcKeepChord& Chord = KeepChords[KeepHarmony[StatementBar]];

	// 1. Hollow Contrabass + ViolaSection open-fifth stone bed on bar downbeats.
	if (Eighth == 0)
	{
		const float BassScale = bHeavy ? 0.55f : 1.0f;
		const FHumanTouch BassTouch = GetHumanTouch(1, 0.02f, 0.06f);
		AddVoice(ETimbre::Contrabass, AcLandscapeDarkPitch(Chord.Bass, bThreatened),
			0.026f * BassScale * KeepMakeup * Plan.Energy * Fade * BassTouch.Lift, BarSeconds + 0.35f,
			-0.16f, true, ELayer::Ambient, BassTouch.LateSeconds, Position.PieceBar == 0 ? 0.85f : 0.30f);
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(2 + Voice, 0.03f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bThreatened),
				0.020f * KeepMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds + 0.30f,
				Voice == 0 ? -0.32f : 0.28f, true, ELayer::Ambient, Touch.LateSeconds + 0.03f * Voice, 0.38f);
		}
		// High ViolaHarmony resonance across the climax return (bars 8-11).
		if (Plan.bHarmony && StatementBar >= 8)
		{
			static constexpr int32 HighStone[4] = {19, 17, 14, 15};
			const FHumanTouch Touch = GetHumanTouch(9, 0.03f, 0.08f);
			AddVoice(ETimbre::ViolaHarmony, AcLandscapeDarkPitch(HighStone[StatementBar - 8], bThreatened),
				0.011f * KeepMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds + 0.25f, 0.30f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.42f);
		}
	}

	// 2. Sparse French harpsichord arpeggios echoing down vaulted stone galleries.
	const bool bFlow = Plan.bFlowing || StatementBar >= 8;
	static constexpr int32 SparseTone[6] = {0, -1, 1, 2, -1, 3};
	static constexpr int32 FlowTone[6] = {0, 1, 2, 3, 2, 1};
	const int32 HpsiIdx = bLastBar ? (Eighth < 3 ? Eighth : -1) : (bFlow ? FlowTone[Eighth] : SparseTone[Eighth]);
	if (HpsiIdx >= 0)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.012f, 0.10f);
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.82f : 0.68f;
		AddVoice(ETimbre::HarpsichordFrench, AcLandscapeDarkPitch(Chord.Harpsichord[HpsiIdx], bThreatened),
			0.028f * Weight * Level * Touch.Lift, (bLastBar ? 4.8f : 3.0f) * EighthSeconds(),
			-0.26f + 0.06f * (Eighth % 2), true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 3. Solemn architectural BigCatCello melody (bars 0-3 and 8-11; harpsichord sings bars 0-3 in interlude).
	const bool bAnswerReturn = (Position.Statement == 1 || Position.Statement == 3) && Step >= 48;
	const TConstArrayView<FAcLandscapeNote> CelloView = bAnswerReturn
		? MakeArrayView(KeepCelloAnswer) : MakeArrayView(KeepCelloNotes);
	for (const FAcLandscapeNote& Note : CelloView)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.08f);
			if (Plan.bInterlude)
			{
				if (Step < 24)
				{
					AddVoice(ETimbre::HarpsichordFrench, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
						0.036f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.55f, -0.10f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
			}
			else
			{
				AddVoice(ETimbre::BigCatCello, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.052f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.22f, -0.10f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.055f);
			}
			break;
		}
	}

	// Quiet BigCatCello answer during the still interlude (bars 4-7).
	if (Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : KeepCelloInterlude)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.014f, 0.08f);
				AddVoice(ETimbre::BigCatCello, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.042f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.22f, 0.14f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.06f);
				break;
			}
		}
	}

	// 4. Distant MutedHorn answering across the keep (bars 4-7 and closing low echo).
	if (Plan.bHorn && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : KeepHornNotes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(7, 0.018f, 0.08f);
				AddVoice(ETimbre::MutedHorn, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.034f * KeepMakeup * Plan.Energy * Fade * Touch.Lift, Note.Eighths * EighthSeconds() + 0.28f,
					0.34f, true, ELayer::Ambient, Touch.LateSeconds, 0.14f);
				break;
			}
		}
	}

	// 5. Distant stone keep tubular bells on opening, vault turn, and close.
	if (Eighth == 0 && (StatementBar == 0 || StatementBar == 8 || bLastBar))
	{
		const int32 BellPitch = StatementBar == 8 ? 19 : 24;
		AddVoice(ETimbre::TubularBells2, BellPitch, 0.016f * KeepMakeup * Plan.Energy * Fade, 3.6f, 0.40f,
			true, ELayer::Ambient, 0.0f, 0.02f);
	}
}
