#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Highlands' still track, "Cairn" (Music card 104): the pass at a standstill. Written in D like
// every score and sounding in G (AcHighlandsCairnTrack's root offset), G Dorian at dotted-quarter
// = 56. Over a bagpipe drone on G and a low bowed fifth, a low concert flute calls the horn's motif
// from "High pass" (up a fourth, a step, back) slowly with space between; the horn answers across
// the glen and turns home differently while the flute holds the D above. A far bell on G. Danger
// darkens it to G Phrygian on the bar line (AcLandscapeDarkPitch); the bowed fifth steps aside for
// heavy creatures. Ported from the listener-approved clip (card104_tracks.py).

namespace
{
	enum class ECairnStatement : uint8 { FluteCall, HornAnswer, FluteHome, Interlude, HornAlone, HighCall };
}

// The flute's call at G4 (12), its home-turning second half, and the horn's answer at G3 (0).
static constexpr FAcLandscapeNote CairnCall[] =
{
	{0, 7, 3}, {3, 12, 3}, {6, 14, 9}, {15, 12, 3}, {24, 12, 3}, {27, 17, 3}, {30, 15, 3}, {33, 14, 3}, {36, 10, 3}, {39, 12, 6}
};
static constexpr FAcLandscapeNote CairnHome[] = {{24, 12, 3}, {27, 15, 3}, {30, 14, 3}, {33, 12, 3}, {36, 10, 3}, {39, 12, 6}};
static constexpr FAcLandscapeNote CairnAnswer[] =
{
	{0, -5, 3}, {3, 0, 3}, {6, 2, 9}, {15, 0, 3}, {24, 0, 3}, {27, 3, 3}, {30, 2, 3}, {33, 0, 3}, {36, -2, 3}, {39, 0, 6}
};
// The flute's held D above the horn's homeward half, its long breaths in the interlude, and the
// horn's long G and D under the climax's high call.
static constexpr FAcLandscapeNote CairnHold[] = {{24, 19, 12}};
static constexpr FAcLandscapeNote CairnBreaths[] = {{0, 14, 12}, {18, 12, 12}, {36, 10, 6}, {42, 12, 6}};
static constexpr FAcLandscapeNote CairnHornPedal[] = {{0, 0, 12}, {12, -5, 12}, {24, 0, 12}, {36, -5, 12}};

// Ten statements: calls and answers across the glen, an interlude of breaths, the climax's high
// call over the horn's pedal, and a closing call that turns home. Some pieces swap the last call
// and the lone horn.
static constexpr ECairnStatement CairnPlan[] =
{
	ECairnStatement::FluteCall, ECairnStatement::HornAnswer, ECairnStatement::FluteHome, ECairnStatement::Interlude,
	ECairnStatement::HornAlone, ECairnStatement::HighCall, ECairnStatement::HornAnswer, ECairnStatement::FluteCall,
	ECairnStatement::HornAlone, ECairnStatement::FluteHome
};
static_assert(UE_ARRAY_COUNT(CairnPlan) == AcHighlandsCairnTrack.Statements);
static constexpr float CairnEnergy[] = {0.85f, 0.90f, 0.85f, 0.75f, 0.88f, 1.00f, 0.95f, 0.90f, 0.85f, 0.80f};
static_assert(UE_ARRAY_COUNT(CairnEnergy) == AcHighlandsCairnTrack.Statements);

static constexpr float CairnArc[8] = {0.85f, 0.88f, 0.92f, 0.95f, 0.97f, 1.00f, 0.95f, 0.88f};
static constexpr float CairnClosingFade[3] = {0.85f, 0.70f, 0.60f};

void FAcMusicRenderer::AddHighlandsCairn(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcHighlandsCairnTrack);
	if (Position.bResting)
	{
		return;
	}
	const bool bSwap = (Variation(Position.Piece) & 1u) != 0 && (Position.Statement == 7 || Position.Statement == 8);
	const int32 Statement = bSwap ? 15 - Position.Statement : Position.Statement;
	const ECairnStatement Plan = CairnPlan[Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 Step = StatementBar * 6 + Eighth;
	const float Arc = CairnArc[StatementBar] * CairnEnergy[Statement]
		* (Position.bClosing && StatementBar >= 5 ? CairnClosingFade[StatementBar - 5] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bLastBar = Position.bClosing && StatementBar == 7;

	const auto Play = [&](const TArrayView<const FAcLandscapeNote> Notes, ETimbre Timbre, int32 Shift, float Gain, float Pan,
		uint32 Salt, float Swell, float SendScale)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(Salt, 0.020f, 0.08f);
				AddVoice(Timbre, AcLandscapeDarkPitch(Note.Semitones + Shift, bDarkMode), Gain * (0.7f + 0.3f * Arc) * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.25f, Pan, true, ELayer::Ambient, Touch.LateSeconds, Swell, FAcMusicPitchWobble{},
					SendScale);
				return;
			}
		}
	};
	const bool bSecondHalf = Step >= 24;
	switch (Plan)
	{
	case ECairnStatement::FluteCall:
		Play(MakeArrayView(CairnCall), ETimbre::ConcertFlute, 0, 0.068f, -0.15f, 5, 0.10f, 1.0f);
		break;
	case ECairnStatement::FluteHome:
		Play(bSecondHalf ? MakeArrayView(CairnHome) : MakeArrayView(CairnCall), ETimbre::ConcertFlute, 0, 0.068f, -0.15f, 5, 0.10f, 1.0f);
		break;
	case ECairnStatement::HornAnswer:
		Play(MakeArrayView(CairnAnswer), ETimbre::Horn, 0, 0.050f, 0.40f, 6, 0.08f, 1.5f);
		Play(MakeArrayView(CairnHold), ETimbre::ConcertFlute, 0, 0.030f, -0.30f, 7, 0.60f, 1.0f);
		break;
	case ECairnStatement::HornAlone:
		Play(MakeArrayView(CairnAnswer), ETimbre::Horn, 0, 0.052f, 0.40f, 6, 0.08f, 1.5f);
		break;
	case ECairnStatement::HighCall:
		Play(MakeArrayView(CairnCall), ETimbre::ConcertFlute, 12, 0.054f, -0.15f, 5, 0.10f, 1.0f);
		Play(MakeArrayView(CairnHornPedal), ETimbre::Horn, 0, 0.025f, 0.35f, 6, 0.80f, 1.5f);
		break;
	default:
		Play(MakeArrayView(CairnBreaths), ETimbre::ConcertFlute, 0, 0.043f, -0.20f, 5, 0.50f, 1.0f);
		break;
	}

	if (Eighth != 0)
	{
		return;
	}
	// The bagpipe drone on G, sounded again every two bars so its recordings crossfade.
	if (StatementBar % 2 == 0 && !bLastBar)
	{
		const FHumanTouch Drone = GetHumanTouch(1, 0.02f, 0.05f);
		const float Seconds = Position.bClosing && StatementBar == 6 ? 2.0f * BarSeconds : 2.0f * BarSeconds + 0.9f;
		AddVoice(ETimbre::BagpipeDrone, 0, 0.022f * (0.8f + 0.2f * Arc) * Drone.Lift, Seconds, -0.1f, true, ELayer::Ambient,
			Drone.LateSeconds, Position.PieceBar == 0 ? 2.0f : 1.2f);
	}
	// The low bowed fifth (G2 every four bars, D3 between), stepping aside for heavy creatures.
	if (!IsAcMusicHeavyCreatureNear(ScoreParameters) && StatementBar % 2 == 0)
	{
		const bool bRoot = StatementBar % 4 == 0;
		const int32 Bars = Position.bClosing ? FMath::Min(4, 8 - StatementBar) : 4;
		const FHumanTouch Low = GetHumanTouch(bRoot ? 2 : 3, 0.03f, 0.06f);
		AddVoice(ETimbre::Bowed, bRoot ? -12 : -5, (bRoot ? 0.014f : 0.010f) * Arc * Low.Lift, Bars * BarSeconds - 0.3f,
			bRoot ? 0.2f : -0.25f, true, ELayer::Ambient, Low.LateSeconds, bRoot ? 1.5f : 1.8f);
	}
	// A far bell on G at the end of some answering statements.
	if (StatementBar == 6 && Statement % 2 == 1 && Variation(Position.Piece * 16 + Statement) % 3u != 0)
	{
		const FHumanTouch Toll = GetHumanTouch(4, 0.02f, 0.10f);
		AddVoice(ETimbre::TubularBells2, 12, 0.015f * Toll.Lift, 5.0f, -0.5f, true, ELayer::Ambient, Toll.LateSeconds, 0.0f,
			FAcMusicPitchWobble{}, 1.5f);
	}
}
