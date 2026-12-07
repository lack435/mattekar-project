#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Grassland's lively track, "Drover's way" (Music card 104): the road walked at a drover's pace,
// 6/8 at dotted-quarter = 96. The oboe dances the road theme's head and runs up to the E above;
// the bassoon brings back the approved "Weathered road" theme itself at this pace while the oboe
// answers its long notes with a turn. A small frame drum and a little tambourine, pizzicato cello
// on the 1 only (a pickup into phrase ends), a viola-pizzicato chuck on the 4 and, in the fuller
// statements, held violas. Ported from the listener-approved clip (card104_tracks.py).

namespace
{
	// One chord: the pizzicato bass, the viola chuck's two notes and the held viola, from D.
	struct FAcDroversChord
	{
		int32 Bass;
		int32 Chuck[2];
		int32 Pad;
	};

	// What one eight-bar half of a statement plays.
	enum class EDroversHalf : uint8 { BassoonTheme, Dance, DanceAnswer, BassoonDance };

	struct FAcDroversStatement
	{
		EDroversHalf Halves[2];
		bool bTambourine;
		bool bPad;
		// The bassoon holds the bass line under the second half.
		bool bHeldBass;
		float Energy;
	};
}

enum : int32 { DroversDm, DroversF, DroversC, DroversG, DroversAm };
static constexpr FAcDroversChord DroversChords[] =
{
	{-12, {7, 12}, 0},
	{-9, {7, 10}, 3},
	{-14, {5, 10}, 2},
	{-7, {5, 9}, 0},
	{-5, {7, 10}, 2}
};
// Each half: D minor, D minor, F, C, D minor, A minor, G, D minor (the approved theme's own).
static constexpr int32 DroversHarmony[8] = {DroversDm, DroversDm, DroversF, DroversC, DroversDm, DroversAm, DroversG, DroversDm};

// The oboe's dance at D4, and its answer, which climbs to the F and lands on the upper D.
static constexpr FAcLandscapeNote DroversDance[] =
{
	{0, 12, 2}, {2, 19, 1}, {3, 22, 2}, {5, 19, 1}, {6, 15, 2}, {8, 14, 1}, {9, 12, 3},
	{12, 12, 1}, {13, 14, 1}, {14, 15, 1}, {15, 17, 2}, {17, 19, 1}, {18, 22, 2}, {20, 21, 1}, {21, 19, 3},
	{24, 24, 2}, {26, 22, 1}, {27, 19, 2}, {29, 22, 1}, {30, 24, 3}, {33, 26, 3},
	{36, 24, 2}, {38, 22, 1}, {39, 21, 1}, {40, 19, 1}, {41, 17, 1}, {42, 15, 2}, {44, 14, 1}, {45, 12, 3}
};
static constexpr FAcLandscapeNote DroversDanceAnswer[] =
{
	{36, 24, 2}, {38, 26, 1}, {39, 27, 2}, {41, 26, 1}, {42, 24, 2}, {44, 22, 1}, {45, 24, 3}
};
// The approved Grassland theme's first eight bars (AcMusicGrasslandScore.cpp), on the bassoon.
static constexpr FAcLandscapeNote DroversRoadTheme[] =
{
	{0, 0, 5}, {6, 7, 2}, {9, 10, 3}, {13, 7, 2}, {16, 3, 3}, {20, 2, 3},
	{24, 0, 5}, {30, 7, 2}, {33, 10, 3}, {37, 9, 2}, {40, 7, 3}, {44, 3, 3}
};
// The oboe's turns over the bassoon's two long tonics.
static constexpr FAcLandscapeNote DroversTurns[] = {{3, 24, 1}, {4, 22, 1}, {5, 21, 1}, {27, 24, 1}, {28, 26, 1}, {29, 24, 1}};

// Eight statements: the bassoon opens with the road theme and the oboe's dance answers; the
// interlude has the bassoon dancing an octave down over a lighter drum; the answering statements
// climb; the climax holds the bass and the violas under the dance. Some pieces swap the interlude
// and the return.
static constexpr FAcDroversStatement DroversPlan[] =
{
	{{EDroversHalf::BassoonTheme, EDroversHalf::Dance}, false, false, false, 0.85f},
	{{EDroversHalf::Dance, EDroversHalf::BassoonTheme}, true, false, false, 0.92f},
	{{EDroversHalf::BassoonDance, EDroversHalf::Dance}, false, true, false, 0.78f},
	{{EDroversHalf::Dance, EDroversHalf::BassoonTheme}, true, false, false, 0.95f},
	{{EDroversHalf::BassoonTheme, EDroversHalf::DanceAnswer}, true, false, false, 1.00f},
	{{EDroversHalf::Dance, EDroversHalf::DanceAnswer}, true, true, true, 1.00f},
	{{EDroversHalf::Dance, EDroversHalf::BassoonTheme}, true, false, false, 0.92f},
	{{EDroversHalf::Dance, EDroversHalf::BassoonTheme}, false, false, false, 0.85f}
};
static_assert(UE_ARRAY_COUNT(DroversPlan) == AcGrasslandDroversWayTrack.Statements);

static constexpr float DroversArc[8] = {0.84f, 0.88f, 0.92f, 0.90f, 0.95f, 1.00f, 0.97f, 0.90f};
static constexpr float DroversClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.50f};
// The drums' and pizzicato's 6/8 lilt: the 1 strong, the 4 fuller, the rest light.
static constexpr float DroversLilt[6] = {1.0f, 0.71f, 0.79f, 0.89f, 0.71f, 0.75f};

void FAcMusicRenderer::AddGrasslandDroversWay(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcGrasslandDroversWayTrack);
	if (Position.bResting)
	{
		return;
	}
	const bool bSwap = (Variation(Position.Piece) & 1u) != 0 && (Position.Statement == 2 || Position.Statement == 3);
	const FAcDroversStatement& Plan = DroversPlan[bSwap ? 5 - Position.Statement : Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 HalfBar = StatementBar % 8;
	const int32 Step = HalfBar * 6 + Eighth;
	const EDroversHalf Half = Plan.Halves[StatementBar / 8];
	const bool bLightDrum = Half == EDroversHalf::BassoonDance;
	const FAcDroversChord& Chord = DroversChords[DroversHarmony[HalfBar]];
	const float Arc = DroversArc[HalfBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? DroversClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();

	// The tune: the oboe's dance, the bassoon's road theme with the oboe's turns, or in the
	// interlude the bassoon dancing an octave down.
	const auto Play = [&](const TArrayView<const FAcLandscapeNote> Notes, ETimbre Timbre, int32 Shift, float Gain, float Pan, uint32 Salt)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(Salt, 0.010f, 0.08f);
				AddVoice(Timbre, AcLandscapeDarkPitch(Note.Semitones + Shift, bDarkMode), Gain * Touch.Lift,
					Note.Eighths * EighthSeconds() * 0.92f + 0.08f, Pan, true, ELayer::Ambient, Touch.LateSeconds);
				return;
			}
		}
	};
	switch (Half)
	{
	case EDroversHalf::BassoonTheme:
		Play(MakeArrayView(DroversRoadTheme), ETimbre::Reed, 0, 0.062f, -0.1f, 5);
		Play(MakeArrayView(DroversTurns), ETimbre::Oboe, 0, 0.026f, 0.3f, 6);
		break;
	case EDroversHalf::BassoonDance:
		Play(MakeArrayView(DroversDance), ETimbre::Reed, -12, 0.058f, -0.1f, 5);
		break;
	case EDroversHalf::DanceAnswer:
		Play(Step >= 36 ? MakeArrayView(DroversDanceAnswer) : MakeArrayView(DroversDance), ETimbre::Oboe, 0, 0.046f, 0.05f, 6);
		break;
	default:
		Play(MakeArrayView(DroversDance), ETimbre::Oboe, 0, 0.044f, 0.05f, 6);
		break;
	}

	if (Eighth == 0)
	{
		// The bassoon's held bass line under the climax's second half.
		if (Plan.bHeldBass && StatementBar >= 8)
		{
			const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
			AddVoice(ETimbre::Reed, AcLandscapeDarkPitch(Chord.Bass + 12, bDarkMode), 0.030f * Arc * Low.Lift, BarSeconds - 0.05f,
				-0.25f, true, ELayer::Ambient, Low.LateSeconds, 0.08f);
		}
		// The held violas in the fuller statements.
		if (Plan.bPad)
		{
			const FHumanTouch Pad = GetHumanTouch(2, 0.03f, 0.08f);
			AddVoice(ETimbre::ViolaSection, AcLandscapeDarkPitch(Chord.Pad, bDarkMode), 0.014f * Arc * Pad.Lift, BarSeconds + 0.15f,
				-0.3f, true, ELayer::Ambient, Pad.LateSeconds, 0.25f);
		}
	}

	// Pizzicato cello on the 1, and a pickup (the next chord's fifth) into each phrase's end.
	if (Eighth == 0)
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.10f);
		AddVoice(ETimbre::PizzicatoCello, AcLandscapeDarkPitch(Chord.Bass, bDarkMode), 0.048f * Arc * Pluck.Lift, 2.5f * EighthSeconds(),
			0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}
	if (Eighth == 5 && HalfBar % 4 == 3 && !(Position.bClosing && StatementBar == 15))
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.10f);
		const int32 Next = DroversChords[DroversHarmony[(HalfBar + 1) % 8]].Bass + 7;
		AddVoice(ETimbre::PizzicatoCello, AcLandscapeDarkPitch(Next, bDarkMode), 0.027f * Arc * Pluck.Lift, EighthSeconds(), 0.05f, true,
			ELayer::Ambient, Pluck.LateSeconds);
	}
	// The viola chuck on the 4, resting under the interlude's bassoon dance.
	if (Eighth == 3 && !bLightDrum)
	{
		for (int32 Note = 0; Note < 2; ++Note)
		{
			const FHumanTouch Chuck = GetHumanTouch(8 + Note, 0.006f, 0.12f);
			AddVoice(ETimbre::ViolaPizzicato, AcLandscapeDarkPitch(Chord.Chuck[Note], bDarkMode), 0.018f * Arc * Chuck.Lift,
				EighthSeconds() + 0.3f, 0.3f, true, ELayer::Ambient, Chuck.LateSeconds + 0.004f * Note);
		}
	}

	// The small frame drum (only the 1 under the interlude's dance) and, in the fuller statements,
	// a little tambourine with a shake every fourth bar. The closing's last bar keeps the 1.
	const bool bLastBar = Position.bClosing && StatementBar == 15;
	const bool bDrum = Eighth == 0 || (!bLightDrum && !bLastBar && (Eighth == 3 || Eighth == 5));
	if (bDrum)
	{
		const FHumanTouch Hit = GetHumanTouch(10, 0.008f, 0.12f);
		const float Weight = Eighth == 0 ? 1.0f : Eighth == 3 ? 0.6f : 0.35f;
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.033f * Weight * DroversLilt[Eighth] * Arc * Hit.Lift, 0.5f, 0.0f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Plan.bTambourine && !bLastBar)
	{
		const FHumanTouch Shake = GetHumanTouch(11, 0.008f, 0.15f);
		if (Eighth == 2 || Eighth == 5)
		{
			AddVoice(ETimbre::Tambourine, 0, 0.0035f * Arc * Shake.Lift, 0.25f, -0.35f, false, ELayer::Ambient, Shake.LateSeconds);
		}
		else if (Eighth == 3 && HalfBar % 4 == 1)
		{
			AddVoice(ETimbre::Tambourine, 0, 0.0060f * Arc * Shake.Lift, 0.45f, -0.35f, false, ELayer::Ambient, Shake.LateSeconds);
		}
	}
}
