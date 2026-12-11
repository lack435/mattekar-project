#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// Forest's purposeful frontier-ranger track, "Deepwood stride": 4/4 at quarter = 104 in D Dorian
// (RootMidi = 50), five sixteen-bar statements (about 185 s) plus four rest bars (9 s). Driving
// fingerpicked chromatic ClassicalGuitar and folk-harp fifths, detached ContrabassPizzicato, dry
// FrameDrumSmall and subtle woodblock pulse, proud ConcertFlute answered by warm French Horn and
// AltoRecorder over widening string swells. Under threat D Dorian darkens to D Phrygian, ambient
// drums step back for the danger drive, and low strings yield to heavy creatures.

namespace
{
	struct FAcStrideChord
	{
		int32 Guitar[4];
		int32 Harp[2];
		int32 Bass;
		int32 Cello;
		int32 Violas[2];
	};

	struct FAcStrideStatement
	{
		// Quiet woodland interlude: guitar, folk harp and alto recorder carry the trail; horn & drums rest/thin.
		bool bInterlude;
		// Alto recorder counter-phrases weave under the flute and horn.
		bool bAlto;
		// Full frontier stride: strings swell across Part A's second half and all of Part B.
		bool bFull;
		float Energy;
	};
}

// Chords relative to D3 (MIDI 50): Dm, C, G, F, Am, Gm, Bb.
static constexpr FAcStrideChord StrideChords[] =
{
	{{0, 7, 12, 15}, {12, 19}, -12, 0, {7, 12}},     // Dm
	{{-2, 5, 10, 14}, {10, 17}, -14, -2, {5, 10}},   // C
	{{-7, 0, 5, 9}, {5, 12}, -7, -7, {5, 9}},        // G
	{{-9, -2, 3, 7}, {15, 22}, -9, 3, {7, 10}},      // F
	{{-5, 2, 7, 10}, {7, 14}, -5, 0, {7, 10}},       // Am
	{{-7, 0, 5, 8}, {5, 12}, -7, -7, {5, 8}},        // Gm
	{{-4, 3, 8, 12}, {8, 15}, -16, 3, {3, 8}}        // Bb (cello uses F3=53, 0 st from Bowed 53)
};
enum : int32 { StrideDm, StrideC, StrideG, StrideF, StrideAm, StrideGm, StrideBb };

static constexpr int32 StrideHarmony[16] =
{
	StrideDm, StrideC, StrideG, StrideDm, StrideF, StrideC, StrideAm, StrideDm,
	StrideGm, StrideF, StrideC, StrideDm, StrideBb, StrideC, StrideG, StrideDm
};

// Proud ConcertFlute ranger theme (Part A bars 0-7, steps 0..63; Part B answers bars 10-11, 14-15).
static constexpr FAcLandscapeNote StrideFluteNotes[] =
{
	{0, 12, 2}, {2, 15, 1}, {3, 19, 3}, {6, 17, 2},
	{8, 14, 3}, {11, 17, 2}, {13, 14, 1}, {14, 12, 2},
	{16, 17, 3}, {19, 19, 2}, {21, 21, 1}, {22, 19, 2},
	{24, 19, 3}, {27, 15, 2}, {29, 12, 3},
	{32, 19, 2}, {34, 22, 2}, {36, 24, 2}, {38, 22, 2},
	{40, 22, 3}, {43, 19, 2}, {45, 17, 3},
	{48, 19, 2}, {50, 17, 2}, {52, 14, 2}, {54, 12, 2},
	{56, 12, 6},
	{80, 22, 3}, {83, 19, 2}, {85, 17, 3},
	{88, 19, 3}, {91, 15, 2}, {93, 12, 3},
	{112, 21, 2}, {114, 24, 2}, {116, 22, 2}, {118, 19, 2},
	{120, 24, 6}
};

// Warm French Horn valley calls in Part B (bars 8-9 and 12-13, steps 64..79 and 96..111).
static constexpr FAcLandscapeNote StrideHornNotes[] =
{
	{64, 5, 3}, {67, 8, 2}, {69, 12, 3},
	{72, 10, 3}, {75, 7, 2}, {77, 3, 3},
	{96, 8, 3}, {99, 12, 2}, {101, 10, 3},
	{104, 10, 3}, {107, 5, 2}, {109, 7, 3}
};

// AltoRecorder counter-phrases answering the flute (bars 4-7 and 14-15).
static constexpr FAcLandscapeNote StrideAltoNotes[] =
{
	{36, 19, 2}, {38, 17, 2},
	{40, 17, 3}, {43, 14, 5},
	{52, 19, 2}, {54, 17, 2},
	{56, 15, 2}, {58, 14, 4},
	{112, 17, 2}, {114, 21, 2}, {116, 19, 4},
	{120, 19, 6}
};

// Five sixteen-bar statements (~185 s) plus four rest bars (~9 s).
static constexpr FAcStrideStatement StridePlan[] =
{
	{false, false, false, 0.90f},
	{false, true, true, 0.96f},
	{true, false, false, 0.80f},
	{false, true, true, 1.00f},
	{false, false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(StridePlan) == AcForestDeepwoodStrideTrack.Statements);

static constexpr float StrideUnitDb[8] = {0.0f, -2.5f, -1.2f, -2.2f, -0.5f, -2.5f, -1.0f, -2.0f};
static constexpr float StridePhraseDb[4] = {0.0f, -1.2f, -0.5f, -1.6f};
static constexpr float StrideClosingFade[4] = {0.86f, 0.72f, 0.58f, 0.46f};

void FAcMusicRenderer::AddForestDeepwoodStride(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcForestDeepwoodStrideTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcStrideStatement& Plan = StridePlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 8 + Eighth;
	const bool bLastBar = Position.bClosing && StatementBar == AcForestDeepwoodStrideTrack.StatementBars - 1;
	const float Fade = Position.bClosing && StatementBar >= 12 ? StrideClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (StrideUnitDb[Eighth] + StridePhraseDb[StatementBar % 4]) / 20.0f);
	constexpr float StrideMakeup = 0.98f;
	const float Level = StrideMakeup * Plan.Energy * Fade * Shape;
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const float DarkPercScale = bDarkMode ? 0.55f : 1.0f;
	const FAcStrideChord& Chord = StrideChords[StrideHarmony[StatementBar]];

	// 1. Fingerpicked chromatic ClassicalGuitar ostinato (gentle arpeggio in interlude/close).
	static constexpr int32 GtrOrder[8] = {0, 1, 2, 1, 3, 2, 1, 2};
	static constexpr float GtrWeight[8] = {1.0f, 0.62f, 0.78f, 0.58f, 0.88f, 0.62f, 0.74f, 0.60f};
	const bool bPlayGtr = bLastBar ? (Eighth < 4) : (!Plan.bInterlude || Eighth % 2 == 0);
	if (bPlayGtr)
	{
		const int32 Tone = bLastBar ? Chord.Guitar[Eighth] : Chord.Guitar[GtrOrder[Eighth]];
		const float Weight = bLastBar ? (1.0f - 0.06f * Eighth) : GtrWeight[Eighth];
		const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.09f);
		AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(Tone, bDarkMode),
			0.038f * Weight * Level * Touch.Lift, (bLastBar ? 5.0f : 2.1f) * EighthSeconds(),
			-0.30f + 0.04f * (Eighth % 2), true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 2. Folk harp downbeat & beat-3 fifth sparkles.
	if (!bLastBar && (Eighth == 0 || Eighth == 4))
	{
		const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.09f);
		AddVoice(ETimbre::Pluck, AcLandscapeDarkPitch(Chord.Harp[Eighth == 0 ? 0 : 1], bDarkMode),
			(Eighth == 0 ? 0.025f : 0.020f) * Level * Touch.Lift, 3.4f * EighthSeconds(),
			0.28f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// 3. Detached ContrabassPizzicato on beat 1, with fifth pickups into phrase boundaries.
	if (!bHeavy)
	{
		const bool bPickup = !bLastBar && !Plan.bInterlude
			&& (StatementBar == 3 || StatementBar == 7 || StatementBar == 11 || StatementBar == 14) && Eighth == 7;
		if (Eighth == 0 || bPickup)
		{
			const int32 Pitch = bPickup ? (Chord.Bass + (Chord.Bass <= -12 ? 7 : -5)) : Chord.Bass;
			const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.08f);
			AddVoice(ETimbre::ContrabassPizzicato, AcLandscapeDarkPitch(Pitch, bDarkMode),
				(bPickup ? 0.024f : 0.038f) * Level * Touch.Lift, 2.4f * EighthSeconds(),
				0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// 4. Warm cello & viola swells across bars 4-7 (on full statements) and Part B (bars 8-15).
	const bool bSwellStart = !Plan.bInterlude && Eighth == 0
		&& ((Plan.bFull && (StatementBar == 4 || StatementBar == 6))
			|| StatementBar == 8 || StatementBar == 10 || StatementBar == 12 || StatementBar == 14 || StatementBar == 15);
	if (bSwellStart)
	{
		const float Span = (StatementBar == 14 || StatementBar == 15) ? BarSeconds + 0.15f : 2.0f * BarSeconds + 0.15f;
		if (!bHeavy)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.02f, 0.07f);
			AddVoice(ETimbre::Bowed, AcLandscapeDarkPitch(Chord.Cello, bDarkMode),
				0.023f * StrideMakeup * Plan.Energy * Fade * Touch.Lift, Span, -0.15f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.22f);
		}
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(5 + Voice, 0.02f, 0.07f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Violas[Voice], bDarkMode),
				0.015f * StrideMakeup * Plan.Energy * Fade * Touch.Lift, Span, Voice == 0 ? -0.25f : 0.25f, true,
				ELayer::Ambient, Touch.LateSeconds + 0.02f * Voice, 0.24f);
		}
	}

	// 5. Lead melody: ConcertFlute (or lyric ClassicalGuitar in the interlude's Part A).
	for (const FAcLandscapeNote& Note : StrideFluteNotes)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(7, 0.008f, 0.07f);
			// Final closing bar settles on tonic D4 (12) instead of leaping to D5.
			const int32 RawPitch = bLastBar && Step == 120 ? 12 : Note.Semitones;
			if (Plan.bInterlude)
			{
				const int32 GtrPitch = RawPitch >= 24 ? RawPitch - 12 : RawPitch;
				AddVoice(ETimbre::ClassicalGuitar, AcLandscapeDarkPitch(GtrPitch, bDarkMode),
					0.052f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.35f, 0.14f, true,
					ELayer::Ambient, Touch.LateSeconds);
			}
			else
			{
				AddVoice(ETimbre::ConcertFlute, AcLandscapeDarkPitch(RawPitch, bDarkMode),
					0.048f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.12f, 0.14f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.025f);
			}
			break;
		}
	}

	// 6. Warm French Horn valley calls in Part B (bars 8-9, 12-13; rests in the interlude).
	if (!Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : StrideHornNotes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(8, 0.010f, 0.07f);
				AddVoice(ETimbre::Horn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.048f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.16f, -0.16f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.04f);
				break;
			}
		}
	}

	// 7. AltoRecorder counter-phrases on answering/climax statements.
	if (Plan.bAlto && !Plan.bInterlude)
	{
		for (const FAcLandscapeNote& Note : StrideAltoNotes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(9, 0.010f, 0.08f);
				AddVoice(ETimbre::AltoRecorder, AcLandscapeDarkPitch(Note.Semitones, bDarkMode),
					0.027f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 0.10f, 0.26f, true,
					ELayer::Ambient, Touch.LateSeconds, 0.03f);
				break;
			}
		}
	}

	// 8. Dry woodland boots-on-moss percussion: FrameDrumSmall + subtle Wood tap.
	if (bLastBar)
	{
		if (Eighth == 0)
		{
			AddVoice(ETimbre::FrameDrumSmall, 0, 0.036f * Level * DarkPercScale, 0.45f, -0.10f, false, ELayer::Ambient);
		}
		return;
	}
	const bool bFrameHit = Plan.bInterlude ? (Eighth == 0) : (Eighth == 0 || Eighth == 3 || Eighth == 4 || Eighth == 6);
	if (bFrameHit)
	{
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 4 ? 0.82f : Eighth == 3 ? 0.55f : 0.45f;
		const FHumanTouch Hit = GetHumanTouch(10, 0.007f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0,
			(Plan.bInterlude ? 0.020f : 0.039f) * Weight * Level * DarkPercScale * Hit.Lift,
			0.42f, -0.10f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.8f);
	}
	if (!Plan.bInterlude && ((StatementBar % 2 == 1 && Eighth == 6)
		|| ((StatementBar == 3 || StatementBar == 7 || StatementBar == 11) && Eighth == 7)))
	{
		const FHumanTouch Hit = GetHumanTouch(11, 0.006f, 0.12f);
		AddVoice(ETimbre::Wood, 0, (Eighth == 6 ? 0.014f : 0.010f) * Level * DarkPercScale * Hit.Lift,
			0.20f, 0.35f, false, ELayer::Ambient, Hit.LateSeconds, 0.0f, FAcMusicPitchWobble{}, 0.7f);
	}
}
