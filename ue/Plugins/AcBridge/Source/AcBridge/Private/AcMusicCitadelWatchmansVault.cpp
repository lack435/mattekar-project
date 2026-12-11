#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Citadel's brooding garrison track, "Watchman's vault": 4/4 at quarter = 78 in D Dorian
// (RootMidi = 50), five twelve-bar statements (about 185 s) plus three rest bars (about 9 s).
// Warm OldTrombone motif answered by crisp TrumpetStraightMute and stealthy BassoonStaccato over
// detached ContrabassPizzicato, offbeat ViolaPizzicato footsteps, calm breathing ViolaSection
// swells, muted RopeSnareOff, deep TimpaniCascade and distant tubular bells. Heavy creatures clear
// the low pizzicato bass and timpani; active threat (bThreatened) lowers E -> Eb and B -> Bb
// (D Phrygian) and steps ambient drums back for the danger drive.

namespace
{
	struct FAcVaultChord
	{
		int32 Bass;
		int32 Pizz[2];
		int32 Swell[2];
		int32 Timpani;
	};

	struct FAcVaultStatement
	{
		// Quiet corridor patrol: pizzicato strings and bassoon carry the watch; trumpet & timpani rest.
		bool bInterlude;
		// Lifted TrumpetStraightMute answer and wider ViolaSection swells.
		bool bFull;
		float Energy;
	};
}

// D Dorian chords relative to D3 (MIDI 50): Dm, G, C, Am.
static constexpr FAcVaultChord VaultChords[] =
{
	{-12, {0, 7}, {0, 7}, -12},     // Dm: bass D2, pizz D3/A3, swell D3/A3, timp D2
	{-7, {5, 9}, {5, 9}, -5},       // G:  bass G2, pizz G3/B3, swell G3/B3, timp A2
	{-14, {-2, 5}, {-2, 5}, -2},    // C:  bass C2, pizz C3/G3, swell C3/G3, timp C3
	{-5, {2, 7}, {2, 7}, -5}        // Am: bass A2, pizz E3/A3, swell E3/A3, timp A2
};
enum : int32 { VaultDm, VaultG, VaultC, VaultAm };

static constexpr int32 VaultHarmony[12] =
{
	VaultDm, VaultDm, VaultG, VaultDm,
	VaultC, VaultDm, VaultAm, VaultDm,
	VaultG, VaultAm, VaultC, VaultDm
};

// Noble, watchful D Dorian OldTrombone motif (bars 0-3, steps 0..31, and bars 8-11, steps 64..95).
static constexpr FAcLandscapeNote VaultTromboneNotes[] =
{
	{0, 0, 3}, {3, 3, 2}, {5, 7, 3},
	{8, 5, 3}, {11, 3, 2}, {13, 0, 3},
	{16, 5, 3}, {19, 9, 2}, {21, 7, 3},
	{24, 0, 6},
	{64, 9, 3}, {67, 7, 2}, {69, 5, 3},
	{72, 7, 3}, {75, 5, 2}, {77, 2, 3},
	{80, 5, 3}, {83, 9, 2}, {85, 7, 3},
	{88, 0, 7}
};

// Crisp D Dorian TrumpetStraightMute watch calls (bars 4-7, steps 32..63, and closing echo bars 10-11).
static constexpr FAcLandscapeNote VaultTrumpetNotes[] =
{
	{32, 17, 3}, {35, 22, 2}, {37, 19, 3},
	{40, 19, 3}, {43, 15, 2}, {45, 12, 3},
	{48, 14, 3}, {51, 17, 2}, {53, 19, 3},
	{56, 12, 6},
	{84, 21, 2}, {86, 19, 2}, {88, 12, 6}
};

// Lifted TrumpetStraightMute answer on full statements (bars 4-7 climb to D5 -> C5 -> A4).
static constexpr FAcLandscapeNote VaultTrumpetFull[] =
{
	{32, 19, 3}, {35, 24, 2}, {37, 22, 3},
	{40, 19, 3}, {43, 17, 2}, {45, 12, 3},
	{48, 14, 3}, {51, 19, 2}, {53, 17, 3},
	{56, 12, 6},
	{84, 21, 2}, {86, 19, 2}, {88, 12, 6}
};

// Stealthy D Dorian BassoonStaccato low-reed comments on alternate bars.
static constexpr FAcLandscapeNote VaultBassoonNotes[] =
{
	{12, -5, 1}, {14, -2, 1},
	{28, -5, 1}, {30, -9, 1},
	{44, -5, 1}, {46, 0, 1},
	{60, -5, 1}, {62, -2, 1},
	{76, -5, 1}, {78, -2, 1},
	{84, -3, 1}, {86, -5, 1}
};

// Five twelve-bar statements (~185 s) plus three rest bars (~9 s).
static constexpr FAcVaultStatement VaultPlan[] =
{
	{false, false, 0.90f},
	{false, true, 0.96f},
	{true, false, 0.80f},
	{false, true, 1.00f},
	{false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(VaultPlan) == AcCitadelWatchmansVaultTrack.Statements);

static constexpr float VaultUnitDb[8] = {0.0f, -2.4f, -1.2f, -2.6f, -0.6f, -2.5f, -1.3f, -2.6f};
static constexpr float VaultPhraseDb[4] = {0.0f, -1.0f, -0.4f, -1.4f};
static constexpr float VaultClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.46f};

void FAcMusicRenderer::AddCitadelWatchmansVault(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcCitadelWatchmansVaultTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcVaultStatement& Plan = VaultPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 8 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcCitadelWatchmansVaultTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 8 ? VaultClosingFade[StatementBar - 8] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (VaultUnitDb[Eighth] + VaultPhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float VaultMakeup = 1.48f;
	const float Level = VaultMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float ThreatPercScale = bThreatened ? 0.55f : 1.0f;
	const FAcVaultChord& Chord = VaultChords[VaultHarmony[StatementBar]];

	// 1. Detached ContrabassPizzicato on beat 1 with phrase-end fifth pickups.
	if (!bHeavy)
	{
		const bool bPickup = !bLastBar && !Plan.bInterlude
			&& (StatementBar == 3 || StatementBar == 7 || StatementBar == 10) && Eighth == 7;
		if (Eighth == 0 || bPickup)
		{
			const int32 Pitch = bPickup ? (Chord.Bass + (Chord.Bass <= -11 ? 7 : -5)) : Chord.Bass;
			const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.08f);
			AddVoice(ETimbre::ContrabassPizzicato, AcLandscapeDarkPitch(Pitch, bThreatened),
				(bPickup ? 0.019f : 0.030f) * Level * Touch.Lift, 2.4f * EighthSeconds(),
				0.04f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 2. Cautious ViolaPizzicato footsteps on offbeats (units 2 and 6).
	if (!bLastBar && (Eighth == 2 || Eighth == 6))
	{
		const int32 Tone = Chord.Pizz[Eighth == 2 ? 0 : 1];
		const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.09f);
		AddVoice(ETimbre::ViolaPizzicato, AcLandscapeDarkPitch(Tone, bThreatened),
			(Eighth == 2 ? 0.027f : 0.022f) * Level * Touch.Lift, 1.6f * EighthSeconds(),
			Eighth == 2 ? -0.28f : 0.24f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 3. Calm, measured ViolaSection breathing swells (bars 4-7 and 10-11; bars 4-11 on full statements).
	const bool bSwellBar = !Plan.bInterlude && Eighth == 0
		&& ((StatementBar >= 4 && StatementBar <= 7) || (Plan.bFull && StatementBar >= 8) || StatementBar >= 10);
	if (bSwellBar)
	{
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(3 + Voice, 0.025f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Swell[Voice], bThreatened),
				0.024f * VaultMakeup * Plan.Energy * Fade * Touch.Lift, BarSeconds * 0.90f,
				Voice == 0 ? -0.34f : 0.34f, true, ELayer::Ambient, Touch.LateSeconds + 0.03f * Voice, 0.40f);
		}
	}

	// 4. Warm, brooding D Dorian OldTrombone motif (bars 0-3 and 8-11; rests bars 0-3 in interlude).
	for (const FAcLandscapeNote& Note : VaultTromboneNotes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.010f, 0.08f);
			if (Plan.bInterlude && Step < 32)
			{
				AddVoice(ETimbre::BassoonStaccato, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.036f * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.85f, -0.16f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.015f);
			}
			else
			{
				AddVoice(ETimbre::OldTrombone, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.064f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.18f, -0.14f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.045f);
			}
			break;
		}
	}

	// 5. Crisp D Dorian TrumpetStraightMute watch calls (bars 4-7 and closing echo; rests in interlude).
	if (!Plan.bInterlude)
	{
		const TConstArrayView<FAcLandscapeNote> TrpView = Plan.bFull
			? MakeArrayView(VaultTrumpetFull) : MakeArrayView(VaultTrumpetNotes);
		for (const FAcLandscapeNote& Note : TrpView)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(6, 0.010f, 0.08f);
				AddVoice(ETimbre::TrumpetStraightMute, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
					0.038f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.14f, 0.26f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.03f);
				break;
			}
		}
	}

	// 6. Stealthy D Dorian BassoonStaccato comments on alternate bars.
	for (const FAcLandscapeNote& Note : VaultBassoonNotes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.008f, 0.09f);
			AddVoice(ETimbre::BassoonStaccato, AcLandscapeDarkPitch(Note.Semitones, bThreatened),
				0.022f * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.78f, -0.22f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.01f);
			break;
		}
	}

	// 7. Distant tubular bells on opening and return turns.
	if (Eighth == 0 && (StatementBar == 0 || StatementBar == 8))
	{
		const int32 BellPitch = StatementBar == 8 ? 19 : 24;
		AddVoice(ETimbre::TubularBells2, BellPitch, 0.014f * VaultMakeup * Plan.Energy * Fade, 3.2f, 0.38f,
			true, ELayer::Ambient, 0.0f, 0.02f);
	}

	// 8. Disciplined watch-patrol percussion: RopeSnareOff + deep TimpaniCascade.
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::RopeSnareOff, 0, 0.022f * Level * ThreatPercScale, 0.35f, -0.16f, false, ELayer::Ambient);
			if (!bHeavy)
			{
				AddVoice(ETimbre::TimpaniCascade, -12, 0.022f * Level * ThreatPercScale, 1.4f, 0.14f, true, ELayer::Ambient);
			}
		}
		return;
	}
	const bool bSnareHit = Plan.bInterlude ? (Eighth == 0)
		: (Eighth == 0 || Eighth == 4 || (StatementBar % 2 == 1 && Eighth == 7));
	if (bSnareHit)
	{
		const float Weight = Eighth == 0 ? 0.85f : Eighth == 4 ? 0.70f : 0.42f;
		const FHumanTouch Hit = GetHumanTouch(8, 0.007f, 0.12f);
		AddVoice(ETimbre::RopeSnareOff, 0,
			(Plan.bInterlude ? 0.014f : 0.024f) * Weight * Level * ThreatPercScale * Hit.Lift,
			0.35f, -0.16f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && !bHeavy && StatementBar % 2 == 0 && Eighth == 0)
	{
		const FHumanTouch Hit = GetHumanTouch(9, 0.006f, 0.08f);
		AddVoice(ETimbre::TimpaniCascade, Chord.Timpani, 0.022f * Level * ThreatPercScale * Hit.Lift,
			1.35f, 0.14f, true, ELayer::Ambient, Hit.LateSeconds, 0.008f, FAcMusicPitchWobble{}, 0.85f);
	}
}
