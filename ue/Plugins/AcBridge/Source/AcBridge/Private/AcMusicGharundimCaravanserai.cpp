#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Gharu'ndim towns' calmer track, "Evening Caravanserai" (Music card 109): 4/4 at quarter = 66
// in D harmonic minor, the towns' raised seventh. The plain violin, low like a kamancheh, sings a
// slow evening song (its C-sharp to B-flat step is the colour); the concert harp as the qanun
// answers its long notes with a falling run, and sings the song itself in the interlude. An oud on
// the 1 and a low bowed drone; the town adds a soft frame drum and a finger cymbal.
// Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	struct FAcCaravanseraiStatement
	{
		// The qanun sings the song instead of the violin (and answers nothing).
		bool bQanunLeads;
		float Energy;
	};
}

// The song, in eighths from its statement's start, from D3.
static constexpr FAcLandscapeNote CaravanseraiSong[] =
{
	{0, 19, 3}, {3, 20, 1}, {4, 19, 2}, {6, 17, 2}, {8, 15, 4}, {12, 14, 2}, {14, 15, 2},
	{16, 17, 2}, {18, 15, 1}, {19, 14, 1}, {20, 12, 2}, {22, 11, 2}, {24, 12, 8},
	{32, 12, 2}, {34, 15, 2}, {36, 19, 4}, {40, 20, 3}, {43, 23, 1}, {44, 24, 4},
	{48, 23, 2}, {50, 20, 2}, {52, 19, 2}, {54, 17, 1}, {55, 15, 1}, {56, 14, 2}, {58, 11, 2}, {60, 12, 4}
};
// The qanun's falling runs, A G F E D, in the song's two long notes (bars 3 and 5).
static constexpr FAcLandscapeNote CaravanseraiRuns[] =
{
	{26, 31, 1}, {27, 29, 1}, {28, 27, 1}, {29, 26, 1}, {30, 24, 2},
	{44, 31, 1}, {45, 29, 1}, {46, 27, 1}, {47, 26, 1}, {48, 24, 2}
};

// The oud's roots, a bar each: D D G A D D B-flat A.
static constexpr int32 CaravanseraiRoots[8] = {0, 0, -7, -5, 0, 0, -4, -5};

// Six statements: the violin's opening and answer, the qanun's interlude, the return, the fullest
// and the closing.
static constexpr FAcCaravanseraiStatement CaravanseraiPlan[] =
{
	{false, 0.85f},
	{false, 0.92f},
	{true, 0.78f},
	{false, 0.95f},
	{false, 1.00f},
	{false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(CaravanseraiPlan) == AcGharundimCaravanseraiTrack.Statements);

static constexpr float CaravanseraiBarDb[8] = {0.0f, -3.0f, -2.0f, -2.5f, -1.0f, -3.0f, -1.5f, -3.0f};
static constexpr float CaravanseraiPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float CaravanseraiClosingFade[4] = {0.9f, 0.78f, 0.64f, 0.5f};

void FAcMusicRenderer::AddGharundimCaravanserai(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcGharundimCaravanseraiTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcCaravanseraiStatement& Plan = CaravanseraiPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 4 ? CaravanseraiClosingFade[StatementBar - 4] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (CaravanseraiBarDb[Unit] + CaravanseraiPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const int32 Step = StatementBar * 8 + Unit;

	// The song: the violin bowed connected and swelling in, or the qanun ringing it.
	for (const FAcLandscapeNote& Note : CaravanseraiSong)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Gharundim, Note.Semitones, bDarkMode);
		const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.05f);
		if (Plan.bQanunLeads)
		{
			AddVoice(ETimbre::ConcertHarp, Pitch, 0.120f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 1.0f, -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		else
		{
			AddVoice(ETimbre::Violin, Pitch, 0.130f * Level * Touch.Lift, Note.Eighths * EighthSeconds(), -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.1f);
		}
		break;
	}
	if (!Plan.bQanunLeads)
	{
		for (const FAcLandscapeNote& Note : CaravanseraiRuns)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Pluck = GetHumanTouch(9, 0.008f, 0.08f);
				AddVoice(ETimbre::ConcertHarp, GetAcTownDarkPitch(EAcMusicRegion::Gharundim, Note.Semitones, bDarkMode),
					0.074f * Level * Pluck.Lift, Note.Eighths * EighthSeconds() * 1.4f, 0.35f, true, ELayer::Ambient, Pluck.LateSeconds);
				break;
			}
		}
	}

	// The oud on the 1 and a soft stroke before the 4; the closing's last bar keeps only its 1.
	const bool bLastBar = Position.bClosing && StatementBar == AcGharundimCaravanseraiTrack.StatementBars - 1;
	if (Unit == 0 || (Unit == 5 && !bLastBar))
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.1f);
		AddVoice(ETimbre::Oud, CaravanseraiRoots[StatementBar % 8], 0.046f * (Unit == 0 ? 1.0f : 0.35f) * Level * Pluck.Lift,
			3.0f * EighthSeconds(), -0.3f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The bowed drone, D and A in two-bar holds.
	if (Unit == 0 && StatementBar % 2 == 0)
	{
		const float BarSeconds = 8.0f * EighthSeconds();
		for (const int32 Tone : {-12, -5})
		{
			const FHumanTouch Bow = GetHumanTouch(Tone + 40, 0.02f, 0.06f);
			AddVoice(ETimbre::Bowed, Tone, 0.012f * Plan.Energy * Fade * Bow.Lift, 2.0f * BarSeconds - 0.2f, 0.1f, true,
				ELayer::Ambient, Bow.LateSeconds, 1.4f);
		}
	}

	// The town's soft frame drum and a finger cymbal every four bars.
	const float Activity = GetTownTrackActivity();
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	static constexpr float Drum[8] = {1.0f, 0.0f, 0.0f, 0.4f, 0.6f, 0.0f, 0.0f, 0.0f};
	if (Drum[Unit] > 0.0f)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.026f * Drum[Unit] * Activity * Level * Hit.Lift, 0.6f, 0.0f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Unit == 0 && StatementBar % 4 == 0)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.008f * Activity * Plan.Energy, 1.5f, 0.45f);
	}
}
