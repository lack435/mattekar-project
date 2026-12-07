#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Sho towns' livelier track, "Rice-Planting Song" (Music card 109): a work song in 4/4 at
// quarter = 112, D major pentatonic. The dan tranh and the concert flute trade the eight-bar song
// and its eight-bar answer, the zither picking a low ostinato under the flute, over a detached
// pizzicato bass an octave above the usual (the Sho themes leave the low register free). The town
// brings a mallet tom, clappers on 2 and 4 and a stick drum every fourth bar.
// Ported from the listener-approved clip (card109_tracks.py).

namespace
{
	enum class ERicePlantingVoice : uint8 { Zither, Flute, Rest };

	struct FAcRicePlantingStatement
	{
		// Who sings the song (the first eight bars) and who answers it (the second eight).
		ERicePlantingVoice Song;
		ERicePlantingVoice Answer;
		float Energy;
	};
}

// The song and its answer, in eighths from their half's start, from D3; the flute sings both an
// octave above the zither.
static constexpr FAcLandscapeNote RicePlantingSong[] =
{
	{0, 12, 1}, {1, 14, 1}, {2, 16, 2}, {4, 19, 2}, {6, 16, 2}, {8, 14, 1}, {9, 16, 1}, {10, 14, 1}, {11, 12, 1}, {12, 9, 4},
	{16, 12, 2}, {18, 14, 1}, {19, 16, 1}, {20, 19, 2}, {22, 21, 2}, {24, 24, 3}, {27, 21, 1}, {28, 19, 4},
	{32, 19, 1}, {33, 21, 1}, {34, 24, 2}, {36, 21, 2}, {38, 19, 2}, {40, 16, 2}, {42, 19, 1}, {43, 16, 1}, {44, 14, 4},
	{48, 16, 2}, {50, 14, 1}, {51, 12, 1}, {52, 14, 2}, {54, 9, 2}, {56, 12, 6}
};
static constexpr FAcLandscapeNote RicePlantingAnswer[] =
{
	{0, 9, 2}, {2, 12, 2}, {4, 14, 3}, {7, 12, 1}, {8, 9, 2}, {10, 7, 2}, {12, 9, 4},
	{16, 12, 2}, {18, 14, 2}, {20, 16, 2}, {22, 19, 2}, {24, 16, 6}, {30, 14, 2},
	{32, 14, 1}, {33, 16, 1}, {34, 19, 2}, {36, 16, 2}, {38, 14, 2}, {40, 12, 2}, {42, 9, 2}, {44, 7, 4},
	{48, 9, 2}, {50, 12, 1}, {51, 14, 1}, {52, 12, 2}, {54, 9, 2}, {56, 12, 6}
};

// The bass, a bar each in each half: D D A D G D A D.
static constexpr int32 RicePlantingRoots[8] = {0, 0, 7, 0, 5, 0, 7, 0};

// Five statements: the zither's song and the flute's answer, then the other way round, a lighter
// one whose answer leaves the drums and the ostinato alone, the fullest and the closing.
static constexpr FAcRicePlantingStatement RicePlantingPlan[] =
{
	{ERicePlantingVoice::Zither, ERicePlantingVoice::Flute, 0.92f},
	{ERicePlantingVoice::Flute, ERicePlantingVoice::Zither, 0.95f},
	{ERicePlantingVoice::Zither, ERicePlantingVoice::Rest, 0.84f},
	{ERicePlantingVoice::Zither, ERicePlantingVoice::Flute, 1.00f},
	{ERicePlantingVoice::Flute, ERicePlantingVoice::Zither, 0.92f}
};
static_assert(UE_ARRAY_COUNT(RicePlantingPlan) == AcShoRicePlantingTrack.Statements);

static constexpr float RicePlantingBarDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.5f, -3.0f, -1.5f, -2.5f};
static constexpr float RicePlantingPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float RicePlantingClosingFade[4] = {0.85f, 0.72f, 0.6f, 0.5f};

void FAcMusicRenderer::AddShoRicePlanting(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcShoRicePlantingTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcRicePlantingStatement& Plan = RicePlantingPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? RicePlantingClosingFade[StatementBar - 12] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (RicePlantingBarDb[Unit] + RicePlantingPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const bool bAnswerHalf = StatementBar >= 8;
	const int32 Step = (StatementBar % 8) * 8 + Unit;
	const ERicePlantingVoice Voice = bAnswerHalf ? Plan.Answer : Plan.Song;

	// The tune: the zither rings and presses its long notes up into place; the flute sings it an
	// octave up, connected.
	for (const FAcLandscapeNote& Note : bAnswerHalf ? MakeArrayView(RicePlantingAnswer) : MakeArrayView(RicePlantingSong))
	{
		if (Note.Step != Step || Voice == ERicePlantingVoice::Rest)
		{
			continue;
		}
		const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Sho, Note.Semitones, bDarkMode);
		const FHumanTouch Touch = GetHumanTouch(5, 0.01f, 0.06f);
		const float Accent = Note.Semitones >= 19 ? 1.19f : 1.0f;
		if (Voice == ERicePlantingVoice::Zither)
		{
			FAcMusicPitchWobble Scoop{};
			if (Note.Eighths >= 4)
			{
				Scoop.ScoopCents = -100.0f;
				Scoop.ScoopSeconds = 0.11f;
			}
			AddVoice(ETimbre::DanTranh, Pitch, 0.061f * Accent * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 1.2f, -0.1f,
				true, ELayer::Ambient, Touch.LateSeconds, 0.0f, Scoop);
		}
		else
		{
			AddVoice(ETimbre::ConcertFlute, Pitch + 12, 0.047f * Accent * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.95f,
				0.2f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
		}
		break;
	}

	// Under the flute (or alone in the lighter answer) the zither picks a low ostinato: A, D, A, D.
	const bool bLastBar = Position.bClosing && StatementBar == AcShoRicePlantingTrack.StatementBars - 1;
	if (Voice != ERicePlantingVoice::Zither && Unit % 2 == 0 && !bLastBar)
	{
		static constexpr int32 Ostinato[4] = {7, 12, 19, 12};
		static constexpr float Weight[4] = {1.0f, 0.6f, 0.75f, 0.6f};
		const FHumanTouch Pluck = GetHumanTouch(9, 0.006f, 0.1f);
		AddVoice(ETimbre::DanTranh, GetAcTownDarkPitch(EAcMusicRegion::Sho, Ostinato[Unit / 2], bDarkMode),
			0.023f * Weight[Unit / 2] * Level * Pluck.Lift, 0.35f, -0.4f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The bass's detached 1, picking up into each four-bar phrase's end.
	const int32 HarmonyBar = StatementBar % 8;
	if (Unit == 0)
	{
		const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.1f);
		AddVoice(ETimbre::ContrabassPizzicato, GetAcTownDarkPitch(EAcMusicRegion::Sho, RicePlantingRoots[HarmonyBar], bDarkMode),
			0.026f * Level * Pluck.Lift, 3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}
	if (Unit == 6 && HarmonyBar % 4 == 3 && !bLastBar)
	{
		const int32 Next = RicePlantingRoots[(HarmonyBar + 1) % 8];
		const FHumanTouch Pluck = GetHumanTouch(4, 0.008f, 0.1f);
		AddVoice(ETimbre::ContrabassPizzicato, GetAcTownDarkPitch(EAcMusicRegion::Sho, Next + 7 <= 9 ? Next + 7 : Next - 5, bDarkMode),
			0.026f * 0.55f * Level * Pluck.Lift, EighthSeconds(), 0.05f, true, ELayer::Ambient, Pluck.LateSeconds);
	}

	// The town's drums: the mallet tom's don, the clappers on 2 and 4, a stick drum every fourth bar.
	const float Activity = GetTownTrackActivity();
	if (Activity < 0.001f || bLastBar)
	{
		return;
	}
	static constexpr float Tom[8] = {1.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.6f, 0.0f, 0.0f};
	if (Tom[Unit] > 0.0f)
	{
		const FHumanTouch Hit = GetHumanTouch(20, 0.006f, 0.12f);
		AddVoice(ETimbre::TomMallet, 0, 0.022f * Tom[Unit] * Activity * Level * Hit.Lift, 0.5f, 0.1f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Hit = GetHumanTouch(21, 0.006f, 0.12f);
		AddVoice(ETimbre::Claves, 0, 0.012f * Activity * Level * Hit.Lift, 0.2f, 0.35f, false, ELayer::Ambient, Hit.LateSeconds);
	}
	if (Unit == 0 && StatementBar % 4 == 0)
	{
		AddVoice(ETimbre::GiantStickDrum, 0, 0.012f * Activity * Plan.Energy, 0.9f, 0.0f);
	}
}
