#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"

// Highlands' lively track, "Ridge march" (Music card 104): the pass crossed at a march, 6/8 at
// dotted-quarter = 92. The horn's calls from "High pass" set in march rhythm and climbing to the D
// above; a trumpet takes them up an octave while the horns hold the open fifths; in the climax both
// together with the flute's long tones on top. Tuned timpani (D and A), a rope drum with rolls into
// each statement, contrabass pizzicato on the 1 and the strumstick's eighths over open fifths (no
// thirds, as in "High pass"). The timpani and contrabass step aside for heavy creatures. Ported from
// the listener-approved clip (card104_tracks.py).

namespace
{
	// One open-fifth chord: the contrabass, the strumstick's four tones, the horns' held fifth and
	// the flute's long tone, from D.
	struct FAcRidgeChord
	{
		int32 Bass;
		int32 Strum[4];
		int32 Fifth;
		int32 Air;
	};

	enum class ERidgeHalf : uint8 { HornCalls, TrumpetCalls, Together, StrumCalls };

	struct FAcRidgeStatement
	{
		ERidgeHalf Halves[2];
		// The second half closes on the high D instead of the tonic below.
		bool bAnswer;
		// The opening and the interlude march lightly: the timpani's 1, no rope drum.
		bool bLight;
		float Energy;
	};
}

enum : int32 { RidgeD, RidgeC, RidgeA, RidgeF };
static constexpr FAcRidgeChord RidgeChords[] =
{
	{-12, {0, 7, 12, 19}, 7, 19},
	{-14, {-2, 5, 10, 17}, 5, 17},
	{-17, {7, 14, 19, 26}, 2, 26},
	{-9, {3, 10, 15, 22}, 10, 22}
};
static constexpr int32 RidgeHarmony[8] = {RidgeD, RidgeC, RidgeD, RidgeA, RidgeD, RidgeC, RidgeF, RidgeD};

// The horn's calls at D3 (the trumpet's an octave up), and the answer's climb to the high D.
static constexpr FAcLandscapeNote RidgeCalls[] =
{
	{0, -5, 2}, {2, 0, 1}, {3, 2, 3}, {6, 0, 2}, {8, -2, 1}, {9, 0, 3},
	{12, 0, 2}, {14, 5, 1}, {15, 7, 3}, {18, 5, 2}, {20, 3, 1}, {21, 2, 3},
	{24, 7, 2}, {26, 10, 1}, {27, 12, 3}, {30, 10, 2}, {32, 7, 1}, {33, 5, 3},
	{36, 3, 2}, {38, 2, 1}, {39, 0, 2}, {41, -2, 1}, {42, 0, 6}
};
static constexpr FAcLandscapeNote RidgeAnswer[] = {{36, 3, 2}, {38, 5, 1}, {39, 7, 2}, {41, 10, 1}, {42, 12, 6}};

static constexpr FAcRidgeStatement RidgePlan[] =
{
	{{ERidgeHalf::HornCalls, ERidgeHalf::TrumpetCalls}, false, true, 0.85f},
	{{ERidgeHalf::HornCalls, ERidgeHalf::TrumpetCalls}, false, false, 0.92f},
	{{ERidgeHalf::StrumCalls, ERidgeHalf::HornCalls}, false, true, 0.78f},
	{{ERidgeHalf::HornCalls, ERidgeHalf::TrumpetCalls}, false, false, 0.95f},
	{{ERidgeHalf::HornCalls, ERidgeHalf::TrumpetCalls}, true, false, 1.00f},
	{{ERidgeHalf::Together, ERidgeHalf::Together}, true, false, 1.00f},
	{{ERidgeHalf::HornCalls, ERidgeHalf::TrumpetCalls}, false, false, 0.92f},
	{{ERidgeHalf::HornCalls, ERidgeHalf::HornCalls}, true, false, 0.85f}
};
static_assert(UE_ARRAY_COUNT(RidgePlan) == AcHighlandsRidgeMarchTrack.Statements);

static constexpr float RidgeArc[8] = {0.86f, 0.88f, 0.92f, 0.90f, 0.95f, 1.00f, 0.97f, 0.90f};
static constexpr float RidgeClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.50f};

void FAcMusicRenderer::AddHighlandsRidgeMarch(uint64 Bar, int32 Eighth)
{
	const FAcLandscapePosition Position = GetAcLandscapeTrackPosition(Bar, AcHighlandsRidgeMarchTrack);
	if (Position.bResting)
	{
		return;
	}
	const bool bSwap = (Variation(Position.Piece) & 1u) != 0 && (Position.Statement == 2 || Position.Statement == 3);
	const FAcRidgeStatement& Plan = RidgePlan[bSwap ? 5 - Position.Statement : Position.Statement];
	const int32 StatementBar = Position.StatementBar;
	const int32 HalfBar = StatementBar % 8;
	const int32 Step = HalfBar * 6 + Eighth;
	const ERidgeHalf Half = Plan.Halves[StatementBar / 8];
	const bool bAnswer = Plan.bAnswer && StatementBar >= 8 && Step >= 36;
	const FAcRidgeChord& Chord = RidgeChords[RidgeHarmony[HalfBar]];
	const float Arc = RidgeArc[HalfBar] * Plan.Energy
		* (Position.bClosing && StatementBar >= 12 ? RidgeClosingFade[StatementBar - 12] : 1.0f);
	const float BarSeconds = EighthsPerBar * EighthSeconds();
	const bool bHeavy = IsAcMusicHeavyCreatureNear(ScoreParameters);
	const bool bLastBar = Position.bClosing && StatementBar == 15;

	// The calls: the horn's, the trumpet's an octave up, both, or the strumstick's in the interlude.
	const TArrayView<const FAcLandscapeNote> Calls = bAnswer ? MakeArrayView(RidgeAnswer) : MakeArrayView(RidgeCalls);
	for (const FAcLandscapeNote& Note : Calls)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		const float Seconds = Note.Eighths * EighthSeconds() * 0.95f + 0.08f;
		if (Half == ERidgeHalf::HornCalls || Half == ERidgeHalf::Together)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.010f, 0.08f);
			AddVoice(ETimbre::Horn, AcLandscapeDarkPitch(Note.Semitones, bDarkMode), 0.050f * (0.7f + 0.3f * Arc) * Touch.Lift, Seconds,
				-0.2f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Half == ERidgeHalf::TrumpetCalls || Half == ERidgeHalf::Together)
		{
			const FHumanTouch Touch = GetHumanTouch(6, 0.010f, 0.08f);
			AddVoice(ETimbre::TrumpetSustain, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode),
				(Half == ERidgeHalf::Together ? 0.036f : 0.060f) * (0.7f + 0.3f * Arc) * Touch.Lift, Seconds, 0.2f, true, ELayer::Ambient,
				Touch.LateSeconds);
		}
		if (Half == ERidgeHalf::StrumCalls)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.010f, 0.08f);
			AddVoice(ETimbre::Strumstick, AcLandscapeDarkPitch(Note.Semitones + 12, bDarkMode), 0.048f * Touch.Lift, Seconds + 0.4f, 0.1f,
				true, ELayer::Ambient, Touch.LateSeconds);
		}
		break;
	}

	if (Eighth == 0)
	{
		// The horns hold the open fifth under the trumpet.
		if (Half == ERidgeHalf::TrumpetCalls)
		{
			const FHumanTouch Hold = GetHumanTouch(2, 0.03f, 0.08f);
			AddVoice(ETimbre::Horn, AcLandscapeDarkPitch(Chord.Fifth, bDarkMode), 0.028f * Arc * Hold.Lift, BarSeconds + 0.05f, -0.4f,
				true, ELayer::Ambient, Hold.LateSeconds, 0.15f);
		}
		// The flute's long tones over the climax and the interlude's strumstick calls.
		if (Half == ERidgeHalf::Together || Half == ERidgeHalf::StrumCalls)
		{
			const FHumanTouch Air = GetHumanTouch(9, 0.03f, 0.10f);
			AddVoice(ETimbre::FluteVibrato, AcLandscapeDarkPitch(Chord.Air, bDarkMode), 0.020f * Arc * Air.Lift, BarSeconds + 0.1f, 0.45f,
				true, ELayer::Ambient, Air.LateSeconds, 0.2f);
		}
		// Contrabass pizzicato on the 1.
		if (!bHeavy)
		{
			const FHumanTouch Pluck = GetHumanTouch(3, 0.008f, 0.10f);
			AddVoice(ETimbre::ContrabassPizzicato, AcLandscapeDarkPitch(Chord.Bass, bDarkMode), 0.020f * Arc * Pluck.Lift,
				3.0f * EighthSeconds(), 0.0f, true, ELayer::Ambient, Pluck.LateSeconds);
		}
	}

	// The strumstick's eighths through the open fifth; under its own calls only the low string.
	static constexpr int32 Pick[6] = {0, 2, 3, 1, 2, 3};
	static constexpr float PickWeight[6] = {1.0f, 0.55f, 0.60f, 0.75f, 0.55f, 0.60f};
	if ((Half != ERidgeHalf::StrumCalls || Eighth == 0) && !(bLastBar && Eighth > 0))
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.010f, 0.15f);
		AddVoice(ETimbre::Strumstick, AcLandscapeDarkPitch(Chord.Strum[Pick[Eighth]], bDarkMode),
			0.028f * PickWeight[Eighth] * Arc * Touch.Lift, 2.5f * EighthSeconds(), 0.3f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// Tuned timpani on D and A (the 1 alone in the light statements), stepping aside for heavy creatures.
	if (!bHeavy && (Eighth == 0 || (Eighth == 3 && !Plan.bLight && !bLastBar)))
	{
		const FHumanTouch Hit = GetHumanTouch(10, 0.006f, 0.10f);
		AddVoice(ETimbre::Timpani, Eighth == 0 ? 0 : -5, (Eighth == 0 ? 0.022f : 0.012f) * Arc * Hit.Lift, 1.6f, 0.0f, false,
			ELayer::Ambient, Hit.LateSeconds);
	}
	// The rope drum's march, and a roll into the next statement (half-eighths on the last bar's
	// second half), outside the light statements.
	if (!Plan.bLight && !bLastBar)
	{
		static constexpr float March[6] = {0.7f, 0.0f, 0.3f, 0.6f, 0.0f, 0.4f};
		const bool bRoll = StatementBar == 15 && Eighth >= 3;
		const FHumanTouch Hit = GetHumanTouch(11, 0.006f, 0.12f);
		if (bRoll)
		{
			for (int32 HalfStep = 0; HalfStep < 2; ++HalfStep)
			{
				const float Weight = 0.45f + 0.075f * ((Eighth - 3) * 2 + HalfStep);
				AddVoice(ETimbre::RopeSnareOff, 0, 0.009f * Weight * Arc * Hit.Lift, 0.4f, 0.15f, false, ELayer::Ambient,
					Hit.LateSeconds + HalfStep * 0.5f * EighthSeconds());
			}
		}
		else if (March[Eighth] > 0.0f)
		{
			AddVoice(ETimbre::RopeSnareOff, 0, 0.009f * March[Eighth] * Arc * Hit.Lift, 0.5f, 0.15f, false, ELayer::Ambient,
				Hit.LateSeconds);
		}
	}
}
