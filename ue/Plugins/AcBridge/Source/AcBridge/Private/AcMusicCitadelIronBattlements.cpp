#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Citadel's brisk stronghold push, "Iron battlements": 4/4 at quarter = 108 in D Dorian
// (RootMidi = 50), five sixteen-bar statements (about 178 s) plus four rest bars (about 9 s).
// Bold French Horn theme answered by soaring TrumpetSustain over taut ViolaSpiccato propulsion,
// crisp HarpsichordEnglish medieval comping, detached PizzicatoCello, Part B ViolaSection swells,
// tactical RopeSnareOn, TimpaniCascade and tubular bells. Heavy creatures clear the low pizzicato
// cello and timpani; active threat (bThreatened) lowers E -> Eb and B -> Bb (D Phrygian), thins
// harpsichord chords for voice headroom, and steps ambient percussion back for the danger drive.

namespace
{
	struct FAcBattlementsChord
	{
		int32 Bass;
		int32 Spic[2];
		int32 Harpsichord[3];
		int32 Violas[2];
		int32 Timpani;
	};

	struct FAcBattlementsStatement
	{
		// Quiet hall interlude: harpsichord, spiccato, pizzicato and horn alone; trumpet & timpani rest.
		bool bInterlude;
		// Full battlements push: ViolaSection swells join Part A bars 4-7 and Trumpet takes lifted answer.
		bool bFull;
		float Energy;
	};
}

// D Dorian chords relative to D3 (MIDI 50): Dm, C, Gm, F, Am, Bb.
static constexpr FAcBattlementsChord BattlementsChords[] =
{
	{-12, {0, 7}, {0, 7, 12}, {0, 7}, -12},        // Dm
	{-14, {-2, 5}, {-2, 5, 10}, {2, 10}, -2},      // C
	{-7, {5, 12}, {-7, 0, 5}, {0, 5}, -5},         // Gm
	{-9, {3, 10}, {3, 10, 15}, {3, 10}, -12},      // F
	{-5, {2, 7}, {-5, 2, 7}, {2, 7}, -5},          // Am
	{-4, {8, 15}, {-4, 3, 8}, {0, 8}, -5}          // Bb
};
enum : int32 { IronDm, IronC, IronGm, IronF, IronAm, IronBb };

static constexpr int32 BattlementsHarmony[16] =
{
	IronDm, IronC, IronGm, IronDm, IronF, IronC, IronAm, IronDm,
	IronBb, IronC, IronDm, IronDm, IronGm, IronF, IronC, IronDm
};

// Bold Part A French Horn fortress theme (bars 0-7, steps 0..63) + closing anchor (bars 14-15).
static constexpr FAcLandscapeNote BattlementsHornNotes[] =
{
	{0, 0, 2}, {2, 7, 3}, {5, 5, 1}, {6, 3, 2},
	{8, 5, 3}, {11, 2, 2}, {13, 0, 3},
	{16, 5, 2}, {18, 8, 3}, {21, 7, 1}, {22, 5, 2},
	{24, 7, 5}, {30, 3, 2},
	{32, 7, 2}, {34, 10, 3}, {37, 7, 1}, {38, 3, 2},
	{40, 5, 3}, {43, 10, 2}, {45, 5, 3},
	{48, 7, 2}, {50, 5, 2}, {52, 3, 2}, {54, 2, 2},
	{56, 0, 6},
	{112, 7, 4}, {116, 5, 2}, {118, 3, 2},
	{120, 0, 6}
};

// Soaring Part B TrumpetSustain battlements fanfare (bars 8-15, steps 64..127).
static constexpr FAcLandscapeNote BattlementsTrumpetNotes[] =
{
	{64, 20, 3}, {67, 19, 2}, {69, 15, 3},
	{72, 17, 3}, {75, 22, 2}, {77, 17, 3},
	{80, 19, 2}, {82, 22, 2}, {84, 24, 4},
	{88, 24, 3}, {91, 22, 2}, {93, 19, 3},
	{96, 20, 3}, {99, 17, 2}, {101, 19, 3},
	{104, 19, 2}, {106, 15, 2}, {108, 17, 2}, {110, 19, 2},
	{112, 22, 3}, {115, 17, 2}, {117, 19, 3},
	{120, 12, 6}
};

// Full-statement TrumpetSustain variation on bars 14-15: heroic descending cadence into D4.
static constexpr FAcLandscapeNote BattlementsTrumpetFull[] =
{
	{64, 20, 3}, {67, 19, 2}, {69, 15, 3},
	{72, 17, 3}, {75, 22, 2}, {77, 17, 3},
	{80, 19, 2}, {82, 22, 2}, {84, 24, 4},
	{88, 24, 3}, {91, 22, 2}, {93, 19, 3},
	{96, 20, 3}, {99, 17, 2}, {101, 19, 3},
	{104, 19, 2}, {106, 15, 2}, {108, 17, 2}, {110, 19, 2},
	{112, 22, 2}, {114, 19, 2}, {116, 17, 2}, {118, 15, 2},
	{120, 12, 6}
};

// Five sixteen-bar statements (~178 s) plus four rest bars (~9 s).
static constexpr FAcBattlementsStatement BattlementsPlan[] =
{
	{false, false, 0.90f},
	{false, true, 0.96f},
	{true, false, 0.80f},
	{false, true, 1.00f},
	{false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(BattlementsPlan) == AcCitadelIronBattlementsTrack.Statements);

static constexpr float BattlementsUnitDb[8] = {0.0f, -2.5f, -1.1f, -2.2f, -0.5f, -2.5f, -1.0f, -2.0f};
static constexpr float BattlementsPhraseDb[4] = {0.0f, -1.2f, -0.5f, -1.6f};
static constexpr float BattlementsClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.46f};

void FAcMusicRenderer::AddCitadelIronBattlements(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcCitadelIronBattlementsTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcBattlementsStatement& Plan = BattlementsPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 8 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcCitadelIronBattlementsTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 12 ? BattlementsClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (BattlementsUnitDb[Eighth] + BattlementsPhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float IronMakeup = 1.04f;
	const float Level = IronMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float ThreatPercScale = bThreatened ? 0.55f : 1.0f;
	const FAcBattlementsChord& Chord = BattlementsChords[BattlementsHarmony[StatementBar]];

	// 1. Detached PizzicatoCello downbeat bass + phrase-end fifth pickups.
	if (!bHeavy)
	{
		const bool bPickup = !bLastBar && !Plan.bInterlude
			&& (StatementBar == 3 || StatementBar == 7 || StatementBar == 11 || StatementBar == 14) && Eighth == 6;
		if (Eighth == 0 || bPickup)
		{
			const int32 Pitch = bPickup ? (Chord.Bass + (Chord.Bass <= -9 ? 7 : -5)) : Chord.Bass;
			const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.08f);
			AddVoice(ETimbre::PizzicatoCello, AcLandscapeDarkPitch(Pitch, bThreatened),
				(bPickup ? 0.034f : 0.052f) * Level * Touch.Lift, 2.2f * EighthSeconds(),
				0.06f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 2. Taut ViolaSpiccato propulsion on open fifths.
	if (!bLastBar)
	{
		const bool bPlaySpic = Plan.bInterlude ? (Eighth == 0 || Eighth == 4)
			: (Eighth == 0 || Eighth == 2 || Eighth == 3 || Eighth == 4 || Eighth == 6
				|| (StatementBar % 2 == 1 && !bThreatened && Eighth == 7));
		if (bPlaySpic)
		{
			const int32 Tone = (Eighth == 2 || Eighth == 6) ? Chord.Spic[1] : Chord.Spic[0];
			const float Weight = Eighth == 0 ? 1.0f : Eighth == 4 ? 0.88f : Eighth == 6 ? 0.76f
				: Eighth == 2 ? 0.72f : 0.54f;
			const FHumanTouch Touch = GetHumanTouch(2, 0.007f, 0.09f);
			AddVoice(ETimbre::ViolaSpiccato, AcLandscapeDarkPitch(Tone, bThreatened),
				0.028f * Weight * Level * Touch.Lift, 1.15f * EighthSeconds(),
				-0.26f + 0.08f * (Eighth % 2), true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 3. Crisp HarpsichordEnglish medieval rhythmic comping (2 tones on weak beats / threat for voice headroom).
	const bool bPlayHpsi = bLastBar ? (Eighth == 0)
		: (Eighth == 0 || Eighth == 4 || (!Plan.bInterlude && !bThreatened && (Eighth == 3 || Eighth == 6)));
	if (bPlayHpsi)
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 4 ? 0.82f : 0.66f;
		const int32 Tones = (Eighth == 0 && !bThreatened) ? 3 : 2;
		for (int32 Tone = 0; Tone < Tones; ++Tone)
		{
			const FHumanTouch Touch = GetHumanTouch(3 + Tone, 0.006f, 0.09f);
			AddVoice(ETimbre::HarpsichordEnglish, AcLandscapeDarkPitch(Chord.Harpsichord[Tone], bThreatened),
				0.026f * Weight * (1.0f - 0.08f * Tone) * Level * Touch.Lift,
				(bLastBar ? 4.2f : 1.5f) * EighthSeconds(), 0.28f, true,
				ELayer::Ambient, Touch.LateSeconds + 0.008f * Tone);
		}
	}

	// 4. Heroic ViolaSection swells in Part B (and Part A bars 4-7 on full statements).
	const bool bSwellStart = !Plan.bInterlude && Eighth == 0
		&& ((Plan.bFull && (StatementBar == 4 || StatementBar == 6))
			|| StatementBar == 8 || StatementBar == 9 || StatementBar == 10 || StatementBar == 12
			|| StatementBar == 13 || StatementBar == 14 || StatementBar == 15);
	if (bSwellStart)
	{
		const float Span = (StatementBar == 4 || StatementBar == 6 || StatementBar == 10)
			? 2.0f * BarSeconds + 0.15f : BarSeconds + 0.15f;
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(6 + Voice, 0.02f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bThreatened),
				0.017f * IronMakeup * Plan.Energy * Fade * Touch.Lift, Span,
				Voice == 0 ? -0.32f : 0.32f, true, ELayer::Ambient, Touch.LateSeconds + 0.02f * Voice, 0.20f);
		}
	}

	// 5. Bold Part A French Horn fortress theme + closing tonic anchor.
	for (const FAcLandscapeNote& Note : BattlementsHornNotes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(8, 0.009f, 0.07f);
			AddVoice(ETimbre::Horn, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
				(Plan.bInterlude ? 0.044f : 0.052f) * Level * Touch.Lift,
				Note.Eighths * EighthSeconds() + 0.16f, -0.16f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.035f);
			break;
		}
	}

	// 6. Soaring Part B TrumpetSustain battlements fanfare (rests in the quiet interlude).
	if (!Plan.bInterlude)
	{
		const TConstArrayView<FAcLandscapeNote> TrpView = Plan.bFull
			? MakeArrayView(BattlementsTrumpetFull) : MakeArrayView(BattlementsTrumpetNotes);
		for (const FAcLandscapeNote& Note : TrpView)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(9, 0.008f, 0.07f);
				AddVoice(ETimbre::TrumpetSustain, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.044f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.14f, 0.18f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.03f);
				break;
			}
		}
	}

	// 7. Distant fortress bells on Part A, Part B, and closing resolution.
	if (Eighth == 0 && (StatementBar == 0 || StatementBar == 8 || bLastBar))
	{
		const int32 BellPitch = StatementBar == 8 ? 19 : 24;
		AddVoice(ETimbre::TubularBells2, BellPitch, 0.015f * IronMakeup * Plan.Energy * Fade, 3.2f, 0.38f,
			true, ELayer::Ambient, 0.0f, 0.02f);
	}

	// 8. Tactical RopeSnareOn + TimpaniCascade percussion.
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::RopeSnareOn, 0, 0.038f * Level * ThreatPercScale, 0.30f, -0.18f, false, ELayer::Ambient);
			if (!bHeavy)
			{
				AddVoice(ETimbre::TimpaniCascade, -12, 0.042f * Level * ThreatPercScale, 1.15f, 0.12f, true, ELayer::Ambient);
			}
		}
		return;
	}
	const bool bSnareHit = Plan.bInterlude ? (Eighth == 0)
		: (Eighth == 0 || Eighth == 3 || Eighth == 4 || Eighth == 6
			|| ((StatementBar == 3 || StatementBar == 7 || StatementBar == 11 || StatementBar == 15) && Eighth == 7));
	if (bSnareHit)
	{
		const float Weight = Eighth == 0 ? 0.90f : Eighth == 4 ? 0.78f : Eighth == 6 ? 0.50f : 0.45f;
		const FHumanTouch Hit = GetHumanTouch(10, 0.006f, 0.12f);
		AddVoice(ETimbre::RopeSnareOn, 0,
			(Plan.bInterlude ? 0.024f : 0.038f) * Weight * Level * ThreatPercScale * Hit.Lift,
			0.30f, -0.18f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && !bHeavy && StatementBar % 2 == 0 && Eighth == 0)
	{
		const FHumanTouch Hit = GetHumanTouch(11, 0.006f, 0.08f);
		AddVoice(ETimbre::TimpaniCascade, Chord.Timpani, 0.042f * Level * ThreatPercScale * Hit.Lift,
			1.10f, 0.12f, true, ELayer::Ambient, Hit.LateSeconds, 0.008f, FAcMusicPitchWobble{}, 0.85f);
	}
}
