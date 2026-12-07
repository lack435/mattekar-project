#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Gharu'ndim towns' middle track, "Courtyard Fountain" (Music card 109): 7/8 grouped 3+2+2 at an
// eighth of about 0.22 s, in D harmonic minor. The psaltery leads eight bars, sustaining its long
// notes by a santur-like tremolo, and the concert flute answers with eight bars of long tones
// while the psaltery fills its holds (the approved Market of the dunes' roles reversed); some
// statements swap them. An oud on the three beats; the town brings a frame drum (dum, tek, tek),
// a tambourine and a finger cymbal. Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	struct FAcCourtyardStatement
	{
		// The flute takes the tune and the psaltery the answer.
		bool bSwapped;
		float Energy;
	};
}

// The psaltery's tune and the flute's answer, in eighths from their half's start, from D3.
static constexpr FAcLandscapeNote CourtyardTune[] =
{
	{0, 24, 3}, {3, 26, 2}, {5, 27, 2}, {7, 31, 3}, {10, 29, 2}, {12, 27, 2}, {14, 26, 3}, {17, 27, 2}, {19, 26, 2},
	{21, 24, 3}, {24, 23, 4}, {28, 31, 3}, {31, 32, 2}, {33, 31, 2}, {35, 36, 3}, {38, 35, 2}, {40, 32, 2}, {42, 31, 3},
	{45, 29, 2}, {47, 27, 2}, {49, 26, 3}, {52, 24, 3}
};
static constexpr FAcLandscapeNote CourtyardAnswer[] =
{
	{0, 31, 3}, {3, 29, 2}, {5, 31, 2}, {7, 32, 5}, {12, 31, 2}, {14, 29, 3}, {17, 27, 2}, {19, 29, 2}, {21, 31, 7},
	{28, 27, 3}, {31, 29, 2}, {33, 31, 2}, {35, 35, 3}, {38, 32, 2}, {40, 31, 2}, {42, 29, 3}, {45, 27, 2}, {47, 26, 2},
	{49, 24, 7}
};
// The psaltery's fills in the answer's two long notes: A G F E.
static constexpr FAcLandscapeNote CourtyardFills[] =
{
	{23, 31, 1}, {24, 29, 1}, {25, 27, 1}, {26, 26, 2},
	{51, 31, 1}, {52, 29, 1}, {53, 27, 1}, {54, 26, 2}
};

// The oud's roots, a bar each in each half: D D D A D G D A.
static constexpr int32 CourtyardRoots[8] = {0, 0, 0, -5, 0, -7, 0, -5};

// Seven statements, the landscapes' plan: the opening, the answer, a swapped interlude, the
// return, the fullest, a swapped climax and the closing.
static constexpr FAcCourtyardStatement CourtyardPlan[] =
{
	{false, 0.85f},
	{false, 0.92f},
	{true, 0.8f},
	{false, 0.95f},
	{false, 1.00f},
	{true, 1.00f},
	{false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(CourtyardPlan) == AcGharundimCourtyardTrack.Statements);

// Each eighth of the 3+2+2 bar, in dB: the dum strongest, the two teks next.
static constexpr float CourtyardBarDb[7] = {0.0f, -3.0f, -2.5f, -1.0f, -3.0f, -1.5f, -3.0f};
static constexpr float CourtyardPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float CourtyardClosingFade[4] = {0.85f, 0.72f, 0.6f, 0.5f};

void FAcMusicRenderer::AddGharundimCourtyard(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcGharundimCourtyardTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcCourtyardStatement& Plan = CourtyardPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? CourtyardClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (CourtyardBarDb[Unit] + CourtyardPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 Step = (StatementBar % 8) * 7 + Unit;

	const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, bool bPsaltery, float Gain, float Pan, uint32 Salt)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step != Step)
			{
				continue;
			}
			const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Gharundim, Note.Semitones, bDarkMode);
			const FHumanTouch Touch = GetHumanTouch(Salt, 0.008f, 0.06f);
			const float Accent = Note.Semitones >= 31 ? 1.19f : 1.0f;
			if (bPsaltery)
			{
				// A santur-like tremolo: every eighth of a longer note struck again, softer.
				const int32 Strokes = Note.Eighths >= 2 ? Note.Eighths : 1;
				for (int32 Stroke = 0; Stroke < Strokes; ++Stroke)
				{
					AddVoice(ETimbre::Psaltery, Pitch, Gain * Accent * Level * Touch.Lift * (Stroke == 0 ? 1.0f : 0.55f),
						EighthSeconds() * 1.2f, Pan, true, ELayer::Ambient, Touch.LateSeconds + Stroke * EighthSeconds());
				}
			}
			else
			{
				AddVoice(ETimbre::ConcertFlute, Pitch, Gain * Accent * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.95f, Pan,
					true, ELayer::Ambient, Touch.LateSeconds, 0.04f);
			}
			return;
		}
	};
	const bool bPsalteryLeads = bAnswerHalf == Plan.bSwapped;
	Play(bAnswerHalf ? MakeArrayView(CourtyardAnswer) : MakeArrayView(CourtyardTune), bPsalteryLeads,
		bPsalteryLeads ? 0.052f : 0.056f, bPsalteryLeads ? 0.25f : -0.2f, bPsalteryLeads ? 6 : 5);
	if (bAnswerHalf && !Plan.bSwapped)
	{
		Play(MakeArrayView(CourtyardFills), true, 0.033f, 0.3f, 7);
	}

	// The oud on the three beats; the closing's last bar keeps only its 1.
	const bool bLastBar = Position.bClosing && StatementBar == AcGharundimCourtyardTrack.StatementBars - 1;
	static constexpr float OudBeat[7] = {1.0f, 0.0f, 0.0f, 0.55f, 0.0f, 0.5f, 0.0f};
	if (OudBeat[Unit] > 0.0f && !(bLastBar && Unit > 0))
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.006f, 0.1f);
		AddVoice(ETimbre::Oud, CourtyardRoots[StatementBar % 8], 0.070f * OudBeat[Unit] * Level * Pluck.Lift, 1.6f * EighthSeconds(),
			-0.3f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The town's frame drum (dum, tek, tek and a ghost), a tambourine and a finger cymbal.
	const float Activity = GetTownTrackActivity();
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	static constexpr float Drum[7] = {1.0f, 0.0f, 0.0f, 0.6f, 0.0f, 0.55f, 0.3f};
	if (Drum[Unit] > 0.0f)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.005f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.050f * Drum[Unit] * Activity * Level * Hit.Lift, 0.6f, 0.0f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Unit == 1 || Unit == 4)
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.005f, 0.12f);
		AddVoice(ETimbre::Tambourine, 0, (Unit == 1 ? 0.008f : 0.007f) * Activity * Level * Hit.Lift, 0.2f, -0.35f, false,
			ELayer::Ambient, Hit.LateSeconds);
	}
	if (Unit == 0 && StatementBar % 4 == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.008f * Activity * Plan.Energy, 1.3f, 0.45f);
	}
}
