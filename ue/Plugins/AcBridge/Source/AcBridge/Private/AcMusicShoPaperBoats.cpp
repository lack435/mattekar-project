#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Sho towns' middle track, "Paper Boats" (Music card 109): 3/4 at quarter = 92 in D major
// pentatonic. The dan tranh sings eight bars and an ocarina answers eight more while the zither
// plucks under it; a dan tranh tremolo holds each phrase's long bar. The town brings a woodblock
// on 2 and 3 and a small frame drum on the 1. Ported from the listener-approved clip
// (card109_tracks.py).

namespace
{
	struct FAcPaperBoatsStatement
	{
		// The zither plays the answer too (the ocarina rests).
		bool bZitherAnswers;
		// The tremolo holds every bar's last beat, not only the long bars.
		bool bFullTremolo;
		float Energy;
	};
}

// The zither's tune and the ocarina's answer (an octave above these), in eighths from their half's
// start, from D3.
static constexpr FAcLandscapeNote PaperBoatsTune[] =
{
	{0, 16, 2}, {2, 19, 2}, {4, 21, 2}, {6, 19, 4}, {10, 16, 2}, {12, 14, 2}, {14, 16, 2}, {16, 12, 2}, {18, 14, 6},
	{24, 16, 2}, {26, 19, 2}, {28, 24, 2}, {30, 21, 4}, {34, 19, 2}, {36, 16, 2}, {38, 14, 2}, {40, 9, 2}, {42, 12, 6}
};
static constexpr FAcLandscapeNote PaperBoatsAnswer[] =
{
	{0, 12, 4}, {4, 14, 2}, {6, 16, 2}, {8, 14, 2}, {10, 12, 2}, {12, 9, 4}, {16, 7, 2}, {18, 9, 6},
	{24, 12, 2}, {26, 14, 2}, {28, 19, 2}, {30, 16, 4}, {34, 14, 2}, {36, 12, 2}, {38, 9, 2}, {40, 14, 2}, {42, 12, 6}
};

// Five statements: the zither's tune and the ocarina's answer, a fuller one, the zither alone in
// the interlude, the return and the closing.
static constexpr FAcPaperBoatsStatement PaperBoatsPlan[] =
{
	{false, false, 0.88f},
	{false, true, 0.95f},
	{true, false, 0.8f},
	{false, true, 1.00f},
	{false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(PaperBoatsPlan) == AcShoPaperBoatsTrack.Statements);

static constexpr float PaperBoatsBarDb[6] = {0.0f, -3.0f, -1.5f, -3.0f, -1.5f, -3.0f};
static constexpr float PaperBoatsPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float PaperBoatsClosingFade[4] = {0.85f, 0.72f, 0.6f, 0.5f};

void FAcMusicRenderer::AddShoPaperBoats(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcShoPaperBoatsTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcPaperBoatsStatement& Plan = PaperBoatsPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? PaperBoatsClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (PaperBoatsBarDb[Unit] + PaperBoatsPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const bool bAnswerHalf = StatementBar >= 8;
	const bool bOcarina = bAnswerHalf && !Plan.bZitherAnswers;
	const int32 Step = (StatementBar % 8) * 6 + Unit;

	for (const FAcLandscapeNote& Note : bAnswerHalf ? MakeArrayView(PaperBoatsAnswer) : MakeArrayView(PaperBoatsTune))
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Sho, Note.Semitones, bDarkMode);
		const FHumanTouch Touch = GetHumanTouch(5, 0.01f, 0.06f);
		if (bOcarina)
		{
			AddVoice(ETimbre::Ocarina, Pitch + 12, 0.046f * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.95f, 0.2f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.06f);
		}
		else
		{
			FAcMusicPitchWobble Scoop{};
			if (Note.Eighths >= 4)
			{
				Scoop.ScoopCents = -100.0f;
				Scoop.ScoopSeconds = 0.11f;
			}
			AddVoice(ETimbre::DanTranh, Pitch, 0.062f * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 1.3f, -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.0f, Scoop);
		}
		break;
	}

	// Under the ocarina the zither plucks D, A and D up the bar.
	const bool bLastBar = Position.bClosing && StatementBar == AcShoPaperBoatsTrack.StatementBars - 1;
	if (bOcarina && Unit % 2 == 0 && !(bLastBar && Unit > 0))
	{
		static constexpr int32 Plucks[3] = {0, 7, 12};
		static constexpr float Weight[3] = {0.8f, 0.5f, 0.45f};
		const FHumanTouch Pluck = GetHumanTouch(9, 0.006f, 0.1f);
		AddVoice(ETimbre::DanTranh, GetAcTownDarkPitch(EAcMusicRegion::Sho, Plucks[Unit / 2], bDarkMode),
			0.036f * Weight[Unit / 2] * Level * Pluck.Lift, 2.5f * EighthSeconds(), -0.35f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The tremolo holds D and A under each phrase's long bar (every fourth), or every bar's last
	// beat in a fuller statement.
	const bool bLongBar = StatementBar % 4 == 3;
	if ((Unit == 0 && bLongBar) || (Plan.bFullTremolo && Unit == 4 && !bLongBar && !bLastBar))
	{
		const float Seconds = (bLongBar ? 6.0f : 2.0f) * EighthSeconds();
		for (const int32 Tone : {0, 7})
		{
			const FHumanTouch Bow = GetHumanTouch(Tone + 30, 0.01f, 0.06f);
			AddVoice(ETimbre::DanTranhTremolo, Tone, 0.026f * Plan.Energy * Fade * Bow.Lift, Seconds, 0.3f, true, ELayer::Ambient,
				Bow.LateSeconds, 0.4f);
		}
	}

	// The town's woodblock on 2 and 3 and frame drum on the 1.
	const float Activity = GetTownTrackActivity();
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	if (Unit == 2 || Unit == 4)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::Wood, 0, (Unit == 2 ? 0.016f : 0.0125f) * Activity * Level * Hit.Lift, 0.2f, 0.3f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Unit == 0)
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.045f * Activity * Level * Hit.Lift, 0.6f, -0.1f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
}
