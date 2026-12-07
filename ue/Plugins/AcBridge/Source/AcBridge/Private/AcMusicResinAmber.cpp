#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Resin dark's still track, "Amber" (Music card 105): the hive at rest, 6/8 at dotted-quarter = 60.
// A didgeridoo breathes on D through the whole piece; soft low grand-piano clusters, two tones a
// step apart, ring for two bars each; a soft-mallet xylophone picks out the nest figure slowly,
// with space around it; viola-tremolo swells rise on the drone's consonances. Ported from the
// listener-approved clip (card105_alternates.py).

namespace
{
	// Which shape of the nest figure each half of a statement plays.
	enum class EAmberFigure : uint8 { Rising, Turned, None };

	struct FAcAmberStatement
	{
		EAmberFigure Halves[2];
		float Energy;
	};
}

// The nest figure (AcMusicHiveScore.cpp's), in eighths from its start at bar 1 or bar 9, at D5;
// the turned answer falls through its second phrase instead of rising.
static constexpr FAcLandscapeNote AmberFigure[] =
{
	{0, 24, 1}, {1, 27, 1}, {2, 29, 1}, {3, 27, 1}, {4, 24, 2},
	{12, 31, 1}, {13, 34, 1}, {14, 31, 2},
	{24, 27, 1}, {25, 29, 1}, {26, 31, 1}, {27, 29, 1}, {28, 27, 2},
	{36, 27, 1}, {37, 24, 3}
};
static constexpr FAcLandscapeNote AmberTurned[] =
{
	{0, 24, 1}, {1, 27, 1}, {2, 29, 1}, {3, 27, 1}, {4, 24, 2},
	{12, 31, 1}, {13, 34, 1}, {14, 31, 2},
	{24, 31, 1}, {25, 29, 1}, {26, 27, 1}, {27, 24, 1}, {28, 22, 2},
	{36, 22, 1}, {37, 24, 3}
};
// The piano's clusters, one every two bars, from D3.
static constexpr int32 AmberClusters[8][2] = {{-5, -3}, {-7, -5}, {-4, -2}, {-9, -7}, {-5, -4}, {-7, -5}, {-5, -3}, {-12, -10}};
// The viola swells: bar, tone from D3 and length in bars.
static constexpr int32 AmberSwells[4][3] = {{3, 7, 3}, {7, 5, 3}, {11, 3, 3}, {14, 7, 2}};

// Five statements: the figure twice; rising then turned; an interlude where it plays once and
// the second half rests on the drone and the swells; turned again; and the closing.
static constexpr FAcAmberStatement AmberPlan[] =
{
	{{EAmberFigure::Rising, EAmberFigure::Rising}, 0.92f},
	{{EAmberFigure::Rising, EAmberFigure::Turned}, 0.96f},
	{{EAmberFigure::Rising, EAmberFigure::None}, 0.84f},
	{{EAmberFigure::Rising, EAmberFigure::Turned}, 1.00f},
	{{EAmberFigure::Rising, EAmberFigure::Rising}, 0.92f}
};
static_assert(UE_ARRAY_COUNT(AmberPlan) == AcResinAmberTrack.Statements);

static constexpr float AmberBarDb[6] = {0.0f, -2.0f, -1.5f, -1.0f, -2.0f, -1.5f};
static constexpr float AmberPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float AmberClosingFade[4] = {0.85f, 0.72f, 0.60f, 0.50f};

void FAcMusicRenderer::AddResinAmber(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcResinAmberTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcAmberStatement& Plan = AmberPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 12 ? AmberClosingFade[StatementBar - 12] : 1.0f;
	const float Phrase = FMath::Pow(10.0f, AmberPhraseDb[StatementBar % 4] / 20.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	// Under a threat the nest's E and B darken to the drive's E-flat and B-flat.
	const auto Tone = [this](int32 Semitones) { return AcLandscapeDarkPitch(Semitones, bThreatened); };

	// The nest figure on the xylophone, from bar 1 and bar 9.
	if (StatementBar >= 1 && StatementBar != 8)
	{
		const int32 HalfIndex = StatementBar < 9 ? 0 : 1;
		const int32 Step = (StatementBar - (HalfIndex == 0 ? 1 : 9)) * 6 + Eighth;
		const EAmberFigure Figure = Plan.Halves[HalfIndex];
		const TConstArrayView<FAcLandscapeNote> Notes = Figure == EAmberFigure::Turned ? MakeArrayView(AmberTurned)
			: Figure == EAmberFigure::Rising ? MakeArrayView(AmberFigure) : TConstArrayView<FAcLandscapeNote>();
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(5, 0.012f, 0.06f);
				const float Level = Plan.Energy * Fade * Phrase * FMath::Pow(10.0f, AmberBarDb[Eighth] / 20.0f);
				AddVoice(ETimbre::Xylophone, Tone(Note.Semitones), (HalfIndex == 0 ? 0.056f : 0.048f) * Level * Touch.Lift,
					Note.Eighths * EighthSeconds() + 0.6f, HalfIndex == 0 ? -0.2f : 0.25f, true, ELayer::Ambient,
					Touch.LateSeconds);
				break;
			}
		}
	}
	if (Eighth != 0)
	{
		return;
	}

	// The didgeridoo's breath on D, renewed every three bars and crossfading with the last.
	if (Position.PieceBar % 3 == 0)
	{
		const FHumanTouch Breath = GetHumanTouch(1, 0.02f, 0.04f);
		if (FVoice* Voice = AddVoice(ETimbre::Didgeridoo, -12, 0.041f * Fade * Breath.Lift, 3.0f * BarSeconds + 0.8f, 0.0f, true,
			ELayer::Ambient, Breath.LateSeconds, 1.8f))
		{
			Voice->ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * 2.4f));
			Voice->bQuadraticRelease = true;
		}
	}

	// The piano's clusters every two bars, out of a heavy creature's low register.
	if (StatementBar % 2 == 0 && !IsAcMusicHeavyCreatureNear(ScoreParameters))
	{
		const int32 (&Cluster)[2] = AmberClusters[StatementBar / 2];
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(7 + Voice, 0.01f, 0.08f);
			AddVoice(ETimbre::GrandPiano, Tone(Cluster[Voice]), 0.033f * (Voice == 0 ? 1.0f : 0.8f) * Fade * Phrase * Touch.Lift,
				2.0f * BarSeconds, 0.0f, true, ELayer::Ambient, 0.25f * Voice * EighthSeconds() + Touch.LateSeconds);
		}
	}

	// The violas' swells.
	for (const int32 (&Swell)[3] : AmberSwells)
	{
		if (Swell[0] == StatementBar)
		{
			const FHumanTouch Touch = GetHumanTouch(9, 0.02f, 0.08f);
			if (FVoice* Voice = AddVoice(ETimbre::ViolaTremolo, Tone(Swell[1]), 0.028f * Plan.Energy * Fade * Touch.Lift,
				Swell[2] * BarSeconds, 0.4f, true, ELayer::Ambient, Touch.LateSeconds, 1.5f))
			{
				Voice->ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * 1.8f));
				Voice->bQuadraticRelease = true;
			}
			break;
		}
	}
}
