#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Resin dark's busier track, "Worker lines" (Music card 105): the hive at work, 6/8 at
// dotted-quarter = 96. Viola and violin pizzicato interlock in working eighths on the drone's
// consonances; a solo violin spiccato carries the nest figure, then its answer turned downward;
// cello-section clusters swell on the phrase starts over a low piano thud and a soft hand drum.
// Ported from the listener-approved clip (card105_alternates.py).

namespace
{
	enum class EWorkerFigure : uint8 { Rising, Turned, None };

	struct FAcWorkerStatement
	{
		EWorkerFigure Parts[3];
		// The violin pizzicato carries the figure instead of the spiccato, over a lighter drum.
		bool bInterlude;
		float Energy;
	};

	// One pluck of the work's pattern: its eighth, which of the pair's tones and its weight.
	struct FAcWorkerPluck
	{
		int32 Eighth;
		int32 Tone;
		float Weight;
	};
}

// The nest figure and its turned answer, in eighths from each part's start, an octave below the
// hive's (D4).
static constexpr FAcLandscapeNote WorkerFigure[] =
{
	{0, 12, 1}, {1, 15, 1}, {2, 17, 1}, {3, 15, 1}, {4, 12, 2},
	{12, 19, 1}, {13, 22, 1}, {14, 19, 2},
	{24, 15, 1}, {25, 17, 1}, {26, 19, 1}, {27, 17, 1}, {28, 15, 2},
	{36, 15, 1}, {37, 12, 3}
};
static constexpr FAcLandscapeNote WorkerTurned[] =
{
	{0, 12, 1}, {1, 15, 1}, {2, 17, 1}, {3, 15, 1}, {4, 12, 2},
	{12, 19, 1}, {13, 22, 1}, {14, 19, 2},
	{24, 19, 1}, {25, 17, 1}, {26, 15, 1}, {27, 12, 1}, {28, 10, 2},
	{36, 10, 1}, {37, 12, 3}
};
// The pizzicato's two tones, a new pair every two bars, from D3: the violas play them as written,
// the violins lift any below C4 a fifth.
static constexpr int32 WorkerPairs[4][2] = {{12, 7}, {15, 12}, {12, 5}, {10, 7}};
// The viola pattern (eighth, which tone, weight) and the violins' answering one.
static constexpr FAcWorkerPluck WorkerViolaPattern[] = {{0, 1, 0.90f}, {2, 0, 0.60f}, {4, 1, 0.65f}};
static constexpr FAcWorkerPluck WorkerViolinPattern[] = {{1, 0, 0.45f}, {3, 1, 0.55f}, {5, 0, 0.45f}};
// The cello-section clusters, every four bars from bar 4.
static constexpr int32 WorkerClusters[4][2] = {{7, 9}, {10, 12}, {5, 7}, {7, 8}};

// Five statements of four bars' work and three eight-bar parts: rising, turned, rising; turned
// first; an interlude where the pizzicato carries the figure; the fullest; and the closing.
static constexpr FAcWorkerStatement WorkerPlan[] =
{
	{{EWorkerFigure::Rising, EWorkerFigure::Turned, EWorkerFigure::Rising}, false, 0.92f},
	{{EWorkerFigure::Turned, EWorkerFigure::Rising, EWorkerFigure::Turned}, false, 0.96f},
	{{EWorkerFigure::Rising, EWorkerFigure::None, EWorkerFigure::Turned}, true, 0.84f},
	{{EWorkerFigure::Rising, EWorkerFigure::Turned, EWorkerFigure::Rising}, false, 1.00f},
	{{EWorkerFigure::Rising, EWorkerFigure::Turned, EWorkerFigure::Rising}, false, 0.92f}
};
static_assert(UE_ARRAY_COUNT(WorkerPlan) == AcResinWorkerLinesTrack.Statements);

static constexpr float WorkerBarDb[6] = {0.0f, -3.0f, -2.0f, -0.8f, -3.0f, -2.2f};
static constexpr float WorkerPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
static constexpr float WorkerClosingFade[4] = {0.85f, 0.72f, 0.60f, 0.50f};

void FAcMusicRenderer::AddResinWorkerLines(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcResinWorkerLinesTrack);
	if (Position.bResting)
	{
		return;
	}
	const FAcWorkerStatement& Plan = WorkerPlan[Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const float Fade = Position.bClosing && StatementBar >= 24 ? WorkerClosingFade[StatementBar - 24] : 1.0f;
	const float Phrase = FMath::Pow(10.0f, WorkerPhraseDb[StatementBar % 4] / 20.0f);
	const float Level = Plan.Energy * Fade * Phrase * FMath::Pow(10.0f, WorkerBarDb[Eighth] / 20.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	// Under a threat the clusters' and pairs' B and E darken to the drive's B-flat and E-flat.
	const auto Tone = [this](int32 Semitones) { return AcLandscapeDarkPitch(Semitones, bThreatened); };

	// The figure, in three eight-bar parts after four bars of work.
	if (StatementBar >= 4)
	{
		const int32 PartIndex = (StatementBar - 4) / 8;
		const int32 Step = ((StatementBar - 4) % 8) * 6 + Eighth;
		const EWorkerFigure Figure = Plan.Parts[PartIndex];
		const TConstArrayView<FAcLandscapeNote> Notes = Figure == EWorkerFigure::Turned ? MakeArrayView(WorkerTurned)
			: Figure == EWorkerFigure::Rising ? MakeArrayView(WorkerFigure) : TConstArrayView<FAcLandscapeNote>();
		for (const FAcLandscapeNote& Note : Notes)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.06f);
				const float Gain = Plan.bInterlude ? 0.043f : PartIndex == 2 ? 0.064f : 0.061f;
				AddVoice(Plan.bInterlude ? ETimbre::ViolinPizzicato : ETimbre::SoloViolinSpiccato, Tone(Note.Semitones),
					Gain * Level * Touch.Lift, Note.Eighths * EighthSeconds() * 0.9f, PartIndex == 1 ? 0.15f : -0.15f, true,
					ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}

	// The work: viola pizzicato from the first bar, the violins joining from the third; both
	// rest in the closing's last bar.
	const bool bLastBar = Position.bClosing && StatementBar == AcResinWorkerLinesTrack.StatementBars - 1;
	const int32 (&Pair)[2] = WorkerPairs[(StatementBar / 2) % 4];
	if (!bLastBar)
	{
		for (const FAcWorkerPluck& Pattern : WorkerViolaPattern)
		{
			if (Pattern.Eighth == Eighth)
			{
				const FHumanTouch Pluck = GetHumanTouch(3, 0.006f, 0.12f);
				AddVoice(ETimbre::ViolaPizzicato, Tone(Pair[Pattern.Tone]), 0.052f * Pattern.Weight * Level * Pluck.Lift,
					EighthSeconds() + 0.2f, -0.3f, true, ELayer::Ambient, Pluck.LateSeconds);
			}
		}
		for (const FAcWorkerPluck& Pattern : WorkerViolinPattern)
		{
			if (StatementBar >= 2 && !Plan.bInterlude && Pattern.Eighth == Eighth)
			{
				const int32 Written = Pair[Pattern.Tone];
				const FHumanTouch Pluck = GetHumanTouch(4, 0.006f, 0.12f);
				AddVoice(ETimbre::ViolinPizzicato, Tone(Written < 10 ? Written + 7 : Written), 0.052f * Pattern.Weight * Level * Pluck.Lift,
					EighthSeconds() + 0.2f, 0.35f, true, ELayer::Ambient, Pluck.LateSeconds);
			}
		}
	}
	if (Eighth == 0)
	{
		// The clusters: two cello-section tones a step apart, every four bars from the fourth.
		if (StatementBar >= 4 && StatementBar % 4 == 0 && !Plan.bInterlude && StatementBar < 26)
		{
			const int32 (&Cluster)[2] = WorkerClusters[(StatementBar / 4 - 1) % 4];
			for (int32 Voice = 0; Voice < 2; ++Voice)
			{
				const FHumanTouch Touch = GetHumanTouch(11 + Voice, 0.03f, 0.08f);
				AddVoice(ETimbre::Bowed, Tone(Cluster[Voice]), 0.0157f * (Voice == 0 ? 0.9f : 0.7f) * Plan.Energy * Fade * Touch.Lift,
					2.0f * BarSeconds, Voice == 0 ? -0.25f : 0.25f, true, ELayer::Ambient, Touch.LateSeconds + 0.1f * Voice,
					Voice == 0 ? 0.8f : 0.9f);
			}
		}
		// The low piano thud every other bar, out of a heavy creature's low register.
		if (StatementBar % 2 == 0 && !bLastBar && !IsAcMusicHeavyCreatureNear(ScoreParameters))
		{
			const FHumanTouch Thud = GetHumanTouch(13, 0.01f, 0.08f);
			AddVoice(ETimbre::GrandPiano, -24, 0.021f * Plan.Energy * Fade * Phrase * Thud.Lift, 1.5f, 0.0f, true, ELayer::Ambient,
				Thud.LateSeconds);
		}
	}

	// The soft hand drum on the 1 and the 4 once the figure starts; only the 1 in the interlude.
	if (StatementBar >= 4 && !bLastBar && (Eighth == 0 || (Eighth == 3 && !Plan.bInterlude)))
	{
		const FHumanTouch Hit = GetHumanTouch(10, 0.008f, 0.12f);
		AddVoice(ETimbre::Drum, 0, 0.0286f * (Eighth == 0 ? 1.0f : 0.55f) * Level * Hit.Lift, 0.5f, 0.0f, false, ELayer::Ambient,
			Hit.LateSeconds);
	}
}
