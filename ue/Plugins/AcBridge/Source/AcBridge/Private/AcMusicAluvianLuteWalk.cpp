#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Aluvian towns' middle track, "The Lute-Maker's Walk" (Music card 109): 6/8 at dotted-quarter
// = 80 in D Dorian. A lute (the lute-stop harpsichord) walks a sixteen-bar tune over a held viola
// fifth and a pizzicato cello on the 1 that picks up into each phrase's end; the plain violin adds
// a slow counter-line to the second half in some statements and sings the first half in the
// interlude. The town brings a small frame drum on the two beats.
// Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	struct FAcLuteWalkStatement
	{
		// The violin sings the first half instead of the lute.
		bool bViolinFirst;
		// The violin's counter-line under the second half.
		bool bCounter;
		float Energy;
	};
}

// The tune's two halves, in eighths from the half's start, from D3.
static constexpr FAcLandscapeNote LuteWalkFirst[] =
{
	{0, 12, 2}, {2, 14, 1}, {3, 15, 2}, {5, 12, 1}, {6, 14, 2}, {8, 10, 1}, {9, 7, 3}, {12, 12, 2}, {14, 15, 1}, {15, 19, 2},
	{17, 17, 1}, {18, 19, 2}, {20, 21, 1}, {21, 19, 3}, {24, 22, 2}, {26, 21, 1}, {27, 19, 2}, {29, 17, 1}, {30, 15, 2},
	{32, 17, 1}, {33, 14, 3}, {36, 17, 2}, {38, 21, 1}, {39, 14, 2}, {41, 15, 1}, {42, 12, 6}
};
static constexpr FAcLandscapeNote LuteWalkSecond[] =
{
	{0, 19, 2}, {2, 24, 1}, {3, 22, 2}, {5, 21, 1}, {6, 22, 3}, {9, 19, 3}, {12, 15, 2}, {14, 19, 1}, {15, 24, 3},
	{18, 22, 2}, {20, 21, 1}, {21, 19, 3}, {24, 15, 2}, {26, 17, 1}, {27, 19, 2}, {29, 22, 1}, {30, 21, 3}, {33, 17, 3},
	{36, 19, 2}, {38, 15, 1}, {39, 14, 2}, {41, 10, 1}, {42, 12, 6}
};
static constexpr FAcLandscapeNote LuteWalkCounter[] =
{
	{0, 15, 6}, {6, 14, 6}, {12, 12, 6}, {18, 10, 6}, {24, 12, 6}, {30, 14, 6}, {36, 14, 6}, {42, 12, 6}
};

// One chord a bar in each half: D minor, C, D minor, A minor, F, C, G, D minor; the cello's roots.
static constexpr int32 LuteWalkRoots[8] = {-12, -14, -12, -5, -9, -14, -7, -12};

// Seven statements, the landscapes' plan: the opening, an answer with the counter-line, the
// violin's interlude, the return, the fullest two and the closing.
static constexpr FAcLuteWalkStatement LuteWalkPlan[] =
{
	{false, false, 0.85f},
	{false, true, 0.92f},
	{true, false, 0.78f},
	{false, true, 0.95f},
	{false, true, 1.00f},
	{true, true, 1.00f},
	{false, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(LuteWalkPlan) == AcAluvianLuteWalkTrack.Statements);

static constexpr float LuteWalkBarDb[6] = {0.0f, -3.0f, -2.0f, -1.0f, -3.0f, -2.5f};
static constexpr float LuteWalkPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float LuteWalkClosingFade[4] = {0.85f, 0.72f, 0.6f, 0.5f};

void FAcMusicRenderer::AddAluvianLuteWalk(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcAluvianLuteWalkTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcLuteWalkStatement& Plan = LuteWalkPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? LuteWalkClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (LuteWalkBarDb[Unit] + LuteWalkPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const bool bSecond = StatementBar >= 8;
	const int32 Step = (StatementBar % 8) * 6 + Unit;

	const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, ETimbre Timbre, float Gain, float Legato, float Swell,
		float Pan, uint32 Salt)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(Salt, 0.01f, 0.06f);
				AddVoice(Timbre, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Note.Semitones, bDarkMode), Gain * Level * Touch.Lift,
					Note.Eighths * EighthSeconds() * Legato, Pan, true, ELayer::Ambient, Touch.LateSeconds, Swell);
				return;
			}
		}
	};
	// The lute's plucks ring past their written length; the violin is bowed, connected.
	if (!bSecond && Plan.bViolinFirst)
	{
		Play(MakeArrayView(LuteWalkFirst), ETimbre::Violin, 0.058f, 1.0f, 0.06f, 0.1f, 6);
	}
	else
	{
		Play(bSecond ? MakeArrayView(LuteWalkSecond) : MakeArrayView(LuteWalkFirst), ETimbre::HarpsichordLute, 0.078f, 1.25f, 0.0f,
			-0.1f, 5);
	}
	if (bSecond && Plan.bCounter)
	{
		Play(MakeArrayView(LuteWalkCounter), ETimbre::Violin, 0.028f, 1.0f, 0.25f, 0.3f, 7);
	}

	// The cello's 1, with the next chord's fifth as a pickup into each four-bar phrase's end; the
	// closing's last bar keeps only its 1.
	const int32 HarmonyBar = StatementBar % 8;
	const bool bLastBar = Position.bClosing && StatementBar == AcAluvianLuteWalkTrack.StatementBars - 1;
	if (Unit == 0)
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.1f);
		AddVoice(ETimbre::PizzicatoCello, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, LuteWalkRoots[HarmonyBar], bDarkMode),
			0.040f * Level * Pluck.Lift, 2.5f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}
	if (Unit == 5 && HarmonyBar % 4 == 3 && !bLastBar)
	{
		const FHumanTouch Pluck = GetHumanTouch(4, 0.008f, 0.1f);
		AddVoice(ETimbre::PizzicatoCello,
			GetAcTownDarkPitch(EAcMusicRegion::Aluvian, LuteWalkRoots[(HarmonyBar + 1) % 8] + 7, bDarkMode),
			0.040f * 0.55f * Level * Pluck.Lift, EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The violas' open fifth on D, in two-bar holds.
	if (Unit == 0 && StatementBar % 2 == 0)
	{
		const float BarSeconds = 6.0f * EighthSeconds();
		for (const int32 Tone : {7, 12})
		{
			const FHumanTouch Bow = GetHumanTouch(Tone, 0.02f, 0.06f);
			AddVoice(ETimbre::ViolaSection, Tone, 0.016f * Plan.Energy * Fade * Bow.Lift, 2.0f * BarSeconds - 0.2f, 0.2f, true,
				ELayer::Ambient, Bow.LateSeconds, 1.0f);
		}
	}

	// The town's small frame drum on the two beats, a ghost before the next.
	const float Activity = GetTownTrackActivity();
	static constexpr float Drum[6] = {1.0f, 0.0f, 0.0f, 0.6f, 0.0f, 0.3f};
	if (Activity > 0.001f && Drum[Unit] > 0.0f && !bLastBar)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.034f * Drum[Unit] * Activity * Level * Hit.Lift, 0.6f, 0.0f, false,
			ELayer::Ambient, Hit.LateSeconds);
	}
}
