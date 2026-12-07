#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// The Aluvian towns' calmer track, "Lamplight" (Music card 109): an evening in 4/4 at quarter = 66,
// D Mixolydian. The plain violin sings a tune that rises from the tonic and turns on the
// Mixolydian C, over concert-harp broken chords and a low bowed bed; no drums. The town adds only
// the harp's inner eighths. Ported from the listener-approved clip (card109_tracks.py, v2: the
// first tune's opening read as "Silent Night").

namespace
{
	// Who carries the tune in a statement.
	enum class ELamplightLead : uint8 { Violin, Harp };

	struct FAcLamplightStatement
	{
		ELamplightLead Lead;
		// The harp's inner eighths play even outside town.
		bool bFullHarp;
		float Energy;
	};
}

// The tune, in eighths from its statement's start, from D3.
static constexpr FAcLandscapeNote LamplightTune[] =
{
	{0, 12, 2}, {2, 14, 1}, {3, 16, 1}, {4, 19, 4}, {8, 22, 3}, {11, 21, 1}, {12, 19, 2}, {14, 17, 2},
	{16, 14, 2}, {18, 17, 2}, {20, 21, 3}, {23, 19, 1}, {24, 19, 6}, {30, 16, 2},
	{32, 14, 2}, {34, 19, 2}, {36, 24, 3}, {39, 22, 1}, {40, 22, 4}, {44, 19, 2}, {46, 17, 2},
	{48, 14, 3}, {51, 16, 1}, {52, 17, 2}, {54, 14, 2}, {56, 12, 8}
};

// One chord a bar: D, C, G, D, E minor, C, G, D; the harp's four tones from the bass up.
static constexpr int32 LamplightChords[8][4] =
{
	{0, 7, 12, 16}, {-2, 5, 10, 14}, {-7, 0, 5, 9}, {0, 7, 12, 16},
	{2, 9, 14, 17}, {-2, 5, 10, 14}, {-7, 0, 5, 9}, {0, 7, 12, 16}
};
static constexpr int32 LamplightBedRoots[8] = {-12, -14, -7, -12, -10, -14, -7, -12};

// Six statements: the violin's opening and answer, the harp alone in the interlude, the return,
// the fullest and the closing.
static constexpr FAcLamplightStatement LamplightPlan[] =
{
	{ELamplightLead::Violin, false, 0.85f},
	{ELamplightLead::Violin, true, 0.92f},
	{ELamplightLead::Harp, false, 0.78f},
	{ELamplightLead::Violin, false, 0.95f},
	{ELamplightLead::Violin, true, 1.00f},
	{ELamplightLead::Violin, false, 0.88f}
};
static_assert(UE_ARRAY_COUNT(LamplightPlan) == AcAluvianLamplightTrack.Statements);

static constexpr float LamplightBarDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -1.0f, -3.0f, -2.0f, -3.5f};
static constexpr float LamplightPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float LamplightClosingFade[4] = {0.9f, 0.78f, 0.64f, 0.5f};

void FAcMusicRenderer::AddAluvianLamplight(uint64 Bar, int32 Unit)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcAluvianLamplightTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcLamplightStatement& Plan = LamplightPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 4 ? LamplightClosingFade[StatementBar - 4] : 1.0f;
	const float Shape = FMath::Pow(10.0f, (LamplightBarDb[Unit] + LamplightPhraseDb[StatementBar % 4]) / 20.0f);
	const float Level = Plan.Energy * Fade * Shape;
	const float Activity = GetTownTrackActivity();
	const int32 Step = StatementBar * 8 + Unit;

	// The tune: the violin connected and swelling into each note, or the harp ringing it.
	for (const FAcLandscapeNote& Note : LamplightTune)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const int32 Pitch = GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Note.Semitones, bDarkMode);
		const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.05f);
		if (Plan.Lead == ELamplightLead::Violin)
		{
			AddVoice(ETimbre::Violin, Pitch, 0.066f * Level * Touch.Lift, Note.Eighths * EighthSeconds(), -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.09f);
		}
		else
		{
			AddVoice(ETimbre::ConcertHarp, Pitch, 0.060f * Level * Touch.Lift, Note.Eighths * EighthSeconds() + 1.0f, -0.1f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	// The harp's broken chord on the beats; its inner eighths come with the town, or the fuller
	// statements.
	const int32 (&Chord)[4] = LamplightChords[StatementBar % 8];
	const bool bLastBar = Position.bClosing && StatementBar == AcAluvianLamplightTrack.StatementBars - 1;
	static constexpr int32 BeatTone[4] = {0, 1, 2, 3};
	static constexpr float BeatWeight[4] = {0.6f, 0.45f, 0.5f, 0.4f};
	static constexpr int32 InnerTone[4] = {2, 3, 1, 2};
	static constexpr float InnerWeight[4] = {0.3f, 0.28f, 0.3f, 0.25f};
	if (Unit % 2 == 0 && !(bLastBar && Unit > 0))
	{
		const FHumanTouch Pluck = GetHumanTouch(7, 0.008f, 0.1f);
		AddVoice(ETimbre::ConcertHarp, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Chord[BeatTone[Unit / 2]], bDarkMode),
			0.052f * BeatWeight[Unit / 2] * Level * Pluck.Lift, 4.0f * EighthSeconds(), 0.25f, true, ELayer::Ambient,
			Pluck.LateSeconds);
	}
	const float Inner = Plan.bFullHarp ? 1.0f : Activity;
	if (Unit % 2 == 1 && Inner > 0.001f && !bLastBar)
	{
		const FHumanTouch Pluck = GetHumanTouch(8, 0.008f, 0.1f);
		AddVoice(ETimbre::ConcertHarp, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, Chord[InnerTone[Unit / 2]], bDarkMode),
			0.052f * InnerWeight[Unit / 2] * Inner * Level * Pluck.Lift, 2.5f * EighthSeconds(), 0.3f, true, ELayer::Ambient,
			Pluck.LateSeconds);
	}

	// The low bowed bed: the chord's root, a bar each, swelling in.
	if (Unit == 0)
	{
		const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.06f);
		AddVoice(ETimbre::Bowed, GetAcTownDarkPitch(EAcMusicRegion::Aluvian, LamplightBedRoots[StatementBar % 8], bDarkMode), 0.024f * Plan.Energy * Fade * Low.Lift,
			8.0f * EighthSeconds() - 0.2f, -0.2f, true, ELayer::Ambient, Low.LateSeconds, 1.2f);
	}
}
