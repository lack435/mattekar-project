#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

static constexpr float HiveArc[AcLandscapeStatementBars] =
{
	0.72f, 0.76f, 0.80f, 0.82f, 0.86f, 0.90f, 0.92f, 0.95f,
	1.00f, 1.00f, 1.00f, 0.97f, 0.92f, 0.88f, 0.84f, 0.80f
};
static constexpr float HiveClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

void FAcMusicRenderer::AddHiveScore(uint64 Bar, int32 Eighth)
{
	// Original "Resin dark", for hives: the hum of the nest, a solo contrabass's tremolo on
	// D and A, never moving; over it the cello section swells in close clusters, two tones a
	// second apart, on the figure's phrase starts, in and out like the nest breathing; once
	// in a while, on a strong phrase, the clusters tremble into a tremolo swarm for a bar;
	// violin-section pizzicato skitters around them; viola-section tremolo swells on F, G
	// and C. In the interlude the pizzicato carries the figure alone.
	static constexpr FAcLandscapeNote Clicks[] =
	{
		{0, 24, 1}, {1, 27, 1}, {2, 29, 1}, {3, 27, 1}, {4, 24, 2},
		{12, 31, 1}, {13, 34, 1}, {14, 31, 2},
		{24, 27, 1}, {25, 29, 1}, {26, 31, 1}, {27, 29, 1}, {28, 27, 2},
		{36, 27, 1}, {37, 24, 3},
		{48, 24, 1}, {49, 27, 1}, {50, 24, 1}, {51, 22, 1}, {52, 24, 2},
		{54, 27, 1}, {55, 29, 1}, {56, 27, 1}, {57, 31, 2},
		{60, 31, 1}, {61, 34, 1}, {62, 31, 1}, {63, 29, 1}, {64, 27, 2},
		{66, 27, 3},
		{72, 24, 1}, {73, 27, 1}, {74, 29, 1}, {75, 27, 1}, {76, 24, 2},
		{84, 24, 3}
	};
	// Answer statements turn the second figure downward instead of rising.
	static constexpr FAcLandscapeNote Turned[] = {{24, 31, 1}, {25, 29, 1}, {26, 27, 1}, {27, 24, 1}, {28, 22, 2}, {36, 22, 1}, {37, 24, 3}};
	// Viola swells on the drone's consonances, one per four bars (two shapes, per statement).
	static constexpr FAcLandscapeNote SwellsLow[] = {{6, 15, 15}, {30, 17, 15}, {54, 10, 15}, {78, 15, 12}};
	static constexpr FAcLandscapeNote SwellsHigh[] = {{6, 22, 15}, {30, 19, 15}, {54, 17, 15}, {78, 15, 12}};
	// The skitter's pitches: the drone's consonances, high.
	static constexpr int32 Skitter[6] = {12, 15, 17, 19, 22, 24};

	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcLandscapeStatement(Position, Variation(Position.Piece));
	const int32 Step = StatementBar * 6 + Eighth;
	const uint32 Arrangement = Variation(Position.Piece * AcLandscapeStatements + Position.Statement);
	const float Arc = HiveArc[StatementBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? HiveClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const float Swell = Position.PieceBar == 0 ? 1.5f : 0.5f;

	// The hum: D and A, renewed every four bars.
	if (Eighth == 0 && StatementBar % 4 == 0)
	{
		const FHumanTouch Low = GetHumanTouch(1, 0.02f, 0.05f);
		AddVoice(ETimbre::ContrabassTremolo, -12, 0.030f * Arc * Low.Lift, 4 * BarSeconds + 0.25f, -0.10f, true,
			ELayer::Ambient, Low.LateSeconds, Swell);
		AddVoice(ETimbre::ContrabassTremolo, -5, 0.016f * Arc * Low.Lift, 4 * BarSeconds + 0.25f, 0.20f, true,
			ELayer::Ambient, Low.LateSeconds + 0.02f, Swell);
	}
	for (const FAcLandscapeNote& Note : (Arrangement & 16u) != 0 ? TArrayView<const FAcLandscapeNote>(SwellsHigh)
		: TArrayView<const FAcLandscapeNote>(SwellsLow))
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.02f, 0.10f);
			AddVoice(ETimbre::ViolaTremolo, Note.Semitones, (Plan.bDescant ? 0.016f : 0.011f) * Arc * Touch.Lift,
				Note.Eighths * EighthSeconds(), (Arrangement & 2u) != 0 ? 0.40f : -0.40f, true, ELayer::Ambient,
				Touch.LateSeconds, 1.5f);
			break;
		}
	}

	// The interlude: the pizzicato carries the figure an octave down.
	const bool bPizzicatoTheme = Plan.bInterlude && Step < 72;
	if (bPizzicatoTheme)
	{
		const TArrayView<const FAcLandscapeNote> Phrase = Plan.bAnswer && Step >= 24 && Step < 48
			? TArrayView<const FAcLandscapeNote>(Turned) : TArrayView<const FAcLandscapeNote>(Clicks);
		for (const FAcLandscapeNote& Note : Phrase)
		{
			if (Note.Step == Step)
			{
				const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.12f);
				AddVoice(ETimbre::ViolinPizzicato, Note.Semitones - 12, 0.058f * Touch.Lift, Note.Eighths * EighthSeconds(),
					-0.20f, true, ELayer::Ambient, Touch.LateSeconds);
				break;
			}
		}
	}

	// The clusters: on the figure's phrase starts (every other bar in the opening and the
	// release, each phrase through the second passage and the development), two cello-section
	// tones a second apart swell in, a hair apart, and fade before the next. Low tones are the
	// bank's section cellos (Bowed), the upper ones their CelloCluster takes. In the interlude
	// they thin to the bars the pizzicato leaves.
	static constexpr int32 Clusters[6][2] = {{7, 9}, {10, 12}, {12, 14}, {14, 15}, {15, 17}, {9, 10}};
	const bool bBusy = StatementBar >= 4 && StatementBar < 12;
	const bool bClusterBar = Plan.bInterlude ? StatementBar % 4 == 2 : bBusy || StatementBar % 2 == 0;
	if (Eighth == 0 && bClusterBar && !(StatementBar >= 14 && Position.bClosing))
	{
		const uint32 Pick = Variation(Bar * 3 + 1);
		// A minor second now and then; mostly whole tones.
		const int32* Pair = Clusters[Pick % 8u < 6u ? Pick % 5u : 5];
		const float Hold = (bBusy ? 1 : 2) * BarSeconds + 0.4f;
		for (int32 Voice = 0; Voice < 2; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(3 + Voice, 0.04f, 0.10f);
			const int32 Tone = Pair[Voice];
			AddVoice(Tone >= 13 ? ETimbre::CelloCluster : ETimbre::Bowed, Tone, (Voice == 0 ? 0.038f : 0.030f) * Arc * Touch.Lift,
				Hold, Voice == 0 ? -0.25f : 0.25f, true, ELayer::Ambient, Touch.LateSeconds + 0.12f * Voice, 0.9f);
		}
	}

	// The swarm: about a bar a minute, on the first bar of the development in some statements
	// (four seeded statements in ten), the clusters break into a cello-section tremolo,
	// three tones close together, swelling and gone.
	if (Eighth == 0 && StatementBar == 8 && !Plan.bInterlude && (Arrangement >> 20) % 5u < 2u)
	{
		static constexpr int32 Swarm[3] = {10, 12, 14};
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(11 + Voice, 0.05f, 0.10f);
			AddVoice(ETimbre::CelloSwarm, Swarm[Voice], 0.020f * Arc * Touch.Lift, BarSeconds + 0.6f, -0.35f + 0.35f * Voice, true,
				ELayer::Ambient, Touch.LateSeconds + 0.15f * Voice, 0.8f);
		}
	}

	// The skitter: seeded pizzicato ticks between the clicks. A couple a bar in the opening,
	// more under the second figure, restless through the development (and the fuller
	// statements), sparse in the release.
	if (Plan.bInterlude)
	{
		return;
	}
	const uint32 Tick = Variation(Bar * 6 + static_cast<uint32>(Eighth));
	const bool bRestless = (StatementBar >= 8 && StatementBar < 12) || (Plan.bFull && StatementBar < 12);
	const uint32 Chance = bRestless ? 70u : StatementBar < 4 ? 20u : StatementBar < 8 ? 35u : StatementBar < 14 ? 20u : 0u;
	if ((Tick % 100u) < Chance && Eighth % 2 == 1)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.015f, 0.20f);
		AddVoice(ETimbre::ViolinPizzicato, Skitter[(Tick >> 8) % 6], 0.028f * Arc * Touch.Lift, 0.5f,
			((Tick >> 16) & 1u) != 0 ? 0.45f : -0.45f, true, ELayer::Ambient, Touch.LateSeconds);
	}
}
