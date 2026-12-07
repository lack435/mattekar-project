#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Aluvian towns' livelier track, "Fair Day" (Music card 109): pipe and tabor in 4/4 at
// quarter = 120, D Mixolydian. A tenor recorder and the forte fiddle trade an eight-bar A part and
// an eight-bar B part, the recorder joining the fiddle's last phrase in some statements, over a
// guitar chuck on 2 and 4 and a pizzicato cello on the 1 that picks up into each phrase's end. The
// town brings the tabor (the small frame drum), a tambourine and a triangle at each part.
// Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	enum class EFairDayVoice : uint8 { Recorder, Fiddle };

	struct FAcFairDayStatement
	{
		EFairDayVoice PartA;
		EFairDayVoice PartB;
		// The recorder joins the fiddle softly for the B part's last phrase.
		bool bJoin;
		// A lighter statement: the tabor only, no tambourine.
		bool bLight;
		float Energy;
	};
}

// The dance, in eighths from its part's start, from D3.
static constexpr FAcLandscapeNote FairDayPartA[] =
{
	{0, 12, 2}, {2, 16, 1}, {3, 19, 1}, {4, 24, 2}, {6, 19, 2}, {8, 21, 1}, {9, 19, 1}, {10, 17, 2}, {12, 16, 2}, {14, 14, 2},
	{16, 22, 2}, {18, 19, 1}, {19, 22, 1}, {20, 26, 2}, {22, 24, 2}, {24, 21, 1}, {25, 19, 1}, {26, 17, 1}, {27, 16, 1},
	{28, 19, 4}, {32, 24, 2}, {34, 19, 1}, {35, 16, 1}, {36, 24, 2}, {38, 19, 2}, {40, 17, 1}, {41, 19, 1}, {42, 21, 2},
	{44, 17, 2}, {46, 14, 2}, {48, 16, 2}, {50, 14, 1}, {51, 12, 1}, {52, 10, 2}, {54, 14, 2}, {56, 12, 6}
};
static constexpr FAcLandscapeNote FairDayPartB[] =
{
	{0, 17, 3}, {3, 19, 1}, {4, 21, 2}, {6, 24, 2}, {8, 26, 3}, {11, 24, 1}, {12, 21, 2}, {14, 19, 2},
	{16, 22, 2}, {18, 24, 2}, {20, 26, 2}, {22, 22, 2}, {24, 24, 6}, {30, 19, 2},
	{32, 17, 2}, {34, 21, 2}, {36, 24, 2}, {38, 21, 2}, {40, 19, 2}, {42, 16, 2}, {44, 12, 2}, {46, 16, 2},
	{48, 14, 2}, {50, 17, 1}, {51, 16, 1}, {52, 14, 2}, {54, 10, 2}, {56, 12, 6}
};
// Where the B part's last phrase starts, for the recorder joining it.
static constexpr int32 FairDayJoinStep = 32;

// The chords, a bar each: the A part D D C D D G C D, the B part G D C D G D C D.
enum : int32 { FairDayD, FairDayC, FairDayG };
static constexpr int32 FairDayHarmony[16] = {FairDayD, FairDayD, FairDayC, FairDayD, FairDayD, FairDayG, FairDayC, FairDayD,
	FairDayG, FairDayD, FairDayC, FairDayD, FairDayG, FairDayD, FairDayC, FairDayD};
static constexpr int32 FairDayChordTones[3][3] = {{0, 4, 7}, {-2, 2, 5}, {-7, 0, 5}};
static constexpr int32 FairDayRoots[3] = {-12, -14, -7};

// Five statements: the recorder's A and the fiddle's B, then the other way round, a lighter one,
// the fullest with the recorder joining, and the closing.
static constexpr FAcFairDayStatement FairDayPlan[] =
{
	{EFairDayVoice::Recorder, EFairDayVoice::Fiddle, false, false, 0.92f},
	{EFairDayVoice::Fiddle, EFairDayVoice::Recorder, false, false, 0.95f},
	{EFairDayVoice::Recorder, EFairDayVoice::Fiddle, false, true, 0.84f},
	{EFairDayVoice::Recorder, EFairDayVoice::Fiddle, true, false, 1.00f},
	{EFairDayVoice::Fiddle, EFairDayVoice::Recorder, false, false, 0.92f}
};
static_assert(UE_ARRAY_COUNT(FairDayPlan) == AcAluvianFairDayTrack.Statements);

static constexpr float FairDayBarDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.5f, -3.0f, -1.5f, -2.5f};
static constexpr float FairDayPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float FairDayClosingFade[4] = {0.85f, 0.72f, 0.6f, 0.5f};

void FAcMusicRenderer::AddAluvianFairDay(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcAluvianFairDayTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcFairDayStatement& Plan = FairDayPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? FairDayClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (FairDayBarDb[Unit] + FairDayPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const float Activity = GetTownTrackActivity();
	const bool bPartB = StatementBar >= 8;
	const int32 Step = (StatementBar % 8) * 8 + Unit;

	// The tune: detached, tongued or bowed short, as a dance.
	const auto Play = [&](TConstArrayView<FAcLandscapeNote> Notes, EFairDayVoice Voice, float Gain, float Pan, int32 FromStep)
	{
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step && Note.Step >= FromStep)
			{
				const bool bRecorder = Voice == EFairDayVoice::Recorder;
				const FHumanTouch Touch = GetHumanTouch(bRecorder ? 5 : 6, 0.01f, 0.06f);
				AddVoice(bRecorder ? ETimbre::TenorRecorderStaccato : ETimbre::ViolinForte,
					GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Note.Semitones, bDarkMode), Gain * Level * Touch.Lift,
					Note.Eighths * EighthSeconds() * 0.85f, Pan, true, ELayer::Ambient, Touch.LateSeconds);
				return;
			}
		}
	};
	const EFairDayVoice Lead = bPartB ? Plan.PartB : Plan.PartA;
	const float LeadGain = Lead == EFairDayVoice::Recorder ? 0.063f : 0.059f;
	const float LeadPan = Lead == EFairDayVoice::Recorder ? -0.15f : 0.15f;
	Play(bPartB ? MakeArrayView(FairDayPartB) : MakeArrayView(FairDayPartA), Lead, LeadGain, LeadPan, 0);
	if (bPartB && Plan.bJoin && Plan.PartB == EFairDayVoice::Fiddle)
	{
		Play(MakeArrayView(FairDayPartB), EFairDayVoice::Recorder, 0.032f, -0.2f, FairDayJoinStep);
	}

	// The band: the guitar's chuck on 2 and 4 and the cello's detached 1, picking up into each
	// four-bar phrase's end. The closing's last bar keeps only its 1.
	const int32 Chord = FairDayHarmony[StatementBar];
	const bool bLastBar = Position.bClosing && StatementBar == AcAluvianFairDayTrack.StatementBars - 1;
	if ((Unit == 2 || Unit == 6) && !bLastBar)
	{
		for (int32 Tone = 0; Tone < 3; ++Tone)
		{
			const FHumanTouch Strum = GetHumanTouch(10 + Tone, 0.006f, 0.1f);
			AddVoice(ETimbre::ClassicalGuitar, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, FairDayChordTones[Chord][Tone], bDarkMode),
				0.022f * Level * Strum.Lift, 0.9f * EighthSeconds(), -0.3f, true, ELayer::Ambient, Strum.LateSeconds + 0.008f * Tone);
		}
	}
	if (Unit == 0)
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.1f);
		AddVoice(ETimbre::PizzicatoCello, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, FairDayRoots[Chord], bDarkMode),
			0.040f * Level * Pluck.Lift, 2.5f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}
	if (Unit == 6 && StatementBar % 4 == 3 && StatementBar + 1 < AcAluvianFairDayTrack.StatementBars)
	{
		const FHumanTouch Pluck = GetHumanTouch(4, 0.008f, 0.1f);
		const int32 Next = FairDayRoots[FairDayHarmony[StatementBar + 1]] + 7;
		AddVoice(ETimbre::PizzicatoCello, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Next, bDarkMode),
			0.040f * 0.55f * Level * Pluck.Lift, EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The town's tabor, tambourine and triangle.
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	static constexpr float Tabor[8] = {1.0f, 0.0f, 0.0f, 0.45f, 0.75f, 0.0f, 0.5f, 0.4f};
	if (Tabor[Unit] > 0.0f)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.040f * Tabor[Unit] * Activity * Level * Hit.Lift, 0.6f, 0.0f, false,
			ELayer::Ambient, Hit.LateSeconds);
	}
	if ((Unit == 2 || Unit == 6) && !Plan.bLight)
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.006f, 0.12f);
		AddVoice(ETimbre::Tambourine, 0, 0.012f * Activity * Level * Hit.Lift, 0.3f, 0.35f, false, ELayer::Ambient, Hit.LateSeconds);
	}
	if (Unit == 0 && StatementBar % 8 == 0)
	{
		AddVoice(ETimbre::Triangle, 0, 0.008f * Activity * Plan.Energy, 1.2f, -0.4f);
	}
}
