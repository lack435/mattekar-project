#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Sho towns' calmer track, "Still Pond" (Music card 109): 4/4 at quarter = 56 in D major
// pentatonic. A breathy bass recorder plays the shakuhachi, scooping up into its long notes, over
// sparse dan tranh dyads that ring a bar; the zither answers in the tune's holds, and in the
// interlude it sings the tune itself. No drums: the town adds a woodblock every other bar.
// Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	struct FAcStillPondStatement
	{
		// The dan tranh carries the tune instead of the shakuhachi.
		bool bZitherLeads;
		float Energy;
	};
}

// The tune, in eighths from its statement's start, from D3: it climbs from the tonic, falls to the
// low A and arches up to B before coming home (v2: the first tune opened A-B-A-F#, which the
// listener heard as "Silent Night").
static constexpr FAcLandscapeNote StillPondTune[] =
{
	{0, 12, 4}, {4, 14, 2}, {6, 16, 2}, {8, 19, 6}, {14, 16, 2}, {16, 14, 3}, {19, 12, 1}, {20, 9, 4}, {24, 7, 8},
	{32, 12, 2}, {34, 16, 2}, {36, 19, 4}, {40, 21, 6}, {46, 19, 2}, {48, 16, 3}, {51, 14, 1}, {52, 12, 2}, {54, 14, 2},
	{56, 12, 8}
};
// The zither's falling replies in the holds (bars 1, 3 and 7), in eighths from the statement's start.
static constexpr FAcLandscapeNote StillPondReplies[] =
{
	{12, 33, 1}, {13, 31, 1}, {14, 28, 2},
	{28, 31, 1}, {29, 28, 1}, {30, 26, 2},
	{60, 33, 1}, {61, 31, 1}, {62, 26, 2}
};

// Five statements: the shakuhachi's opening and answer, the zither's interlude, the return and the
// closing.
static constexpr FAcStillPondStatement StillPondPlan[] =
{
	{false, 0.85f},
	{false, 0.92f},
	{true, 0.8f},
	{false, 0.95f},
	{false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(StillPondPlan) == AcShoStillPondTrack.Statements);

static constexpr float StillPondBarDb[8] = {0.0f, -2.0f, -1.0f, -2.5f, -0.5f, -2.5f, -1.5f, -3.0f};
static constexpr float StillPondPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float StillPondClosingFade[4] = {0.9f, 0.78f, 0.64f, 0.5f};

void FAcMusicRenderer::AddShoStillPond(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcShoStillPondTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcStillPondStatement& Plan = StillPondPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 4 ? StillPondClosingFade[StatementBar - 4] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (StillPondBarDb[Unit] + StillPondPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const int32 Step = StatementBar * 8 + Unit;

	// The tune: the shakuhachi breathes into each note and scoops up into the long ones; the zither
	// presses its long notes up into place the same way.
	for (const FAcLandscapeNote& Note : StillPondTune)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		FAcMusicPitchWobble Scoop{};
		if (Note.Eighths >= 4)
		{
			Scoop.ScoopCents = -100.0f;
			Scoop.ScoopSeconds = 0.11f;
		}
		const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Sho, Note.Semitones, bDarkMode);
		const FHumanTouch Touch = GetHumanTouch(5, 0.014f, 0.05f);
		if (Plan.bZitherLeads)
		{
			AddVoice(ETimbre::DanTranh, Pitch, 0.075f * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 1.3f, -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.0f, Scoop);
		}
		else
		{
			AddVoice(ETimbre::BassRecorder, Pitch, 0.034f * Level * Touch.Lift, Note.Eighths * EighthSeconds(), -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.18f, Scoop);
		}
		break;
	}

	// The zither: a dyad on D and A each bar (the closing's last adds the D above), and its replies
	// in the shakuhachi's holds.
	const bool bLastBar = Position.bClosing && StatementBar == AcShoStillPondTrack.StatementBars - 1;
	if (Unit == 0)
	{
		static constexpr int32 Dyad[3] = {0, 7, 12};
		static constexpr float Weight[3] = {1.0f, 0.8f, 0.6f};
		for (int32 Tone = 0; Tone < (bLastBar ? 3 : 2); ++Tone)
		{
			const FHumanTouch Pluck = GetHumanTouch(10 + Tone, 0.006f, 0.08f);
			AddVoice(ETimbre::DanTranh, GetAcTownDarkPitch(EAcMusicRegion::Sho, Dyad[Tone], bDarkMode),
				0.056f * Weight[Tone] * Plan.Energy * Fade * Pluck.Lift, 6.0f * EighthSeconds(), 0.3f, true, ELayer::Ambient,
				Pluck.LateSeconds + 0.06f * Tone);
		}
	}
	if (!Plan.bZitherLeads)
	{
		for (const FAcLandscapeNote& Note : StillPondReplies)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Pluck = GetHumanTouch(12, 0.01f, 0.08f);
				AddVoice(ETimbre::DanTranh, GetAcTownDarkPitch(EAcMusicRegion::Sho, Note.Semitones, bDarkMode),
					0.050f * Level * Pluck.Lift, Note.Eighths * EighthSeconds() * 1.6f, 0.35f, true, ELayer::Ambient, Pluck.LateSeconds);
				break;
			}
		}
	}

	// The town's woodblock, on the third beat of every other bar.
	const float Activity = GetTownTrackActivity();
	if (Activity > 0.001f && Unit == 4 && StatementBar % 2 == 1)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::Wood, 0, 0.014f * Activity * Plan.Energy * Hit.Lift, 0.2f, -0.3f, false, ELayer::Ambient, Hit.LateSeconds);
	}
}
