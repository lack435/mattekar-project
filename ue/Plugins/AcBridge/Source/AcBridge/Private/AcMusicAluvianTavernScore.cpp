#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

namespace
{
	// One chord of the tavern band: the guitar's strum (low string to high, every tone on a
	// recorded string), and the plucked cello's root and fifth.
	struct FAcTavernChord
	{
		int32 Strum[3];
		int32 Root;
		int32 Fifth;
	};
}

// D minor, written against the default root (D3) like every score: the A part over D minor
// and C, the B part lifting through F, both closing through A minor (the minor v).
static constexpr FAcTavernChord TavernChords[] =
{
	{{0, 3, 7}, 0, 7},      // D minor
	{{2, 5, 10}, -2, 5},    // C
	{{3, 7, 10}, 3, 10},    // F
	{{2, 7, 10}, -5, 2}     // A minor
};
enum : int32 { TavernDm, TavernC, TavernF, TavernAm };

// Each statement plays the A part (bars 0-7) then the B part (bars 8-15).
static constexpr int32 TavernHarmony[AcLandscapeStatementBars] =
{
	TavernDm, TavernDm, TavernC, TavernC, TavernDm, TavernDm, TavernAm, TavernDm,
	TavernF, TavernF, TavernC, TavernC, TavernDm, TavernDm, TavernAm, TavernDm
};

// The jig, at D4: the A part, mostly between A3 and B-flat 4, and the B part, which climbs to
// the high D.
static constexpr FAcLandscapeNote TavernPartA[] =
{
	{0, 7, 2}, {2, 15, 1}, {3, 12, 1}, {4, 14, 1}, {5, 15, 1}, {6, 17, 1}, {7, 15, 1}, {8, 14, 1}, {9, 15, 2},
	{11, 12, 1}, {12, 10, 2}, {14, 14, 1}, {15, 17, 2}, {17, 14, 1}, {18, 10, 1}, {19, 14, 1}, {20, 17, 1}, {21, 14, 2},
	{23, 10, 1}, {24, 12, 2}, {26, 15, 1}, {27, 19, 2}, {29, 15, 1}, {30, 20, 1}, {31, 19, 1}, {32, 17, 1}, {33, 15, 2},
	{35, 19, 1}, {36, 19, 1}, {37, 17, 1}, {38, 15, 1}, {39, 14, 2}, {41, 10, 1}, {42, 12, 6}
};
static constexpr FAcLandscapeNote TavernPartB[] =
{
	{0, 15, 2}, {2, 19, 1}, {3, 24, 2}, {5, 19, 1}, {6, 20, 1}, {7, 19, 1}, {8, 15, 1}, {9, 19, 2}, {11, 15, 1},
	{12, 14, 2}, {14, 17, 1}, {15, 22, 2}, {17, 17, 1}, {18, 22, 1}, {19, 20, 1}, {20, 19, 1}, {21, 17, 2}, {23, 14, 1},
	{24, 15, 2}, {26, 19, 1}, {27, 24, 2}, {29, 19, 1}, {30, 20, 2}, {32, 19, 1}, {33, 17, 1}, {34, 15, 1}, {35, 14, 1},
	{36, 14, 2}, {38, 10, 1}, {39, 7, 2}, {41, 10, 1}, {42, 12, 6}
};
// The viola's held counter-line, one chord tone a bar.
static constexpr int32 TavernCounter[AcLandscapeStatementBars] = {7, 3, 5, 2, 3, 0, 2, 3, 7, 10, 10, 5, 7, 3, 2, 3};

static constexpr float TavernClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

float GetAcTavernLevelDb(int32 StatementBar, int32 Eighth)
{
	// The shared shaped dynamics were measured for, and first approved in, this tavern.
	return GetAcShapedLevelDb(StatementBar, Eighth);
}

// The ten statements: who plays the A part and how full the band is. bAnswer gives the A part
// to the fiddle as well; bInterlude leaves the guitar alone (the B part an octave down), the
// drums resting but for the frame drum's downbeat; bFull has guitar and fiddle play the A part
// together and the darbuka drive harder; bDescant adds the viola's counter-line.
static const FAcLandscapeStatement& GetAcTavernStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[AcFriendlyStatements] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, false, true, 0.95f},
		{true, false, false, false, 0.95f},
		{false, false, true, true, 1.00f},
		{true, false, true, false, 1.00f},
		{false, false, false, false, 0.92f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, AcFriendlyStatements - 1)];
}

void FAcMusicRenderer::AddAluvianTavernScore(uint64 Bar, int32 Eighth)
{
	// Original "The Mattekar's Rest", the Aluvian tavern, and every tavern of no town culture: a
	// band plays a two-part jig in D minor at dotted-quarter = 120. A nylon guitar picks the A
	// part and the fiddle answers with the B part over a second guitar's strum, a plucked cello
	// bass, a frame drum's jig pattern on a giant hand drum's thump, and a darbuka driving with
	// accents, triplets and fills. Every voice follows one dynamic map (GetAcTavernLevelDb), and
	// the drums ring wetter in the room. A tavern answers no danger: no dark mode, no drive, no
	// stinger, no creature cue.
	const FAcLandscapePosition Position = GetAcLandscapePosition(Bar, AcLandscapeStatementBars, AcFriendlyRestBars,
		AcFriendlyStatements);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetAcTavernStatement(Position.Statement);
	const uint32 Arrangement = Variation(Position.Piece * AcFriendlyStatements + Position.Statement);
	const FAcTavernChord& Chord = TavernChords[TavernHarmony[StatementBar]];
	const bool bPartB = StatementBar >= 8;
	const float Closing = Position.bClosing && StatementBar >= 12 ? TavernClosingFade[StatementBar - 12] : 1.0f;
	const auto Level = [&](int32 AtEighth, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcTavernLevelDb(StatementBar, AtEighth) + AccentDb) / 20.0f) * Plan.Energy * Closing * 0.8f;
	};
	// The jig's lilt: the middle eighth of each beat a touch late.
	const float Lilt = Eighth % 3 == 1 ? 0.018f : 0.0f;
	constexpr float DrumSend = 3.0f;

	// The tune. The A part is the guitar's (with the fiddle in answer statements, both in the
	// fuller ones); the B part is the fiddle's, leaning into its leaps to the high D, or in the
	// interlude the guitar's an octave down.
	const int32 TuneStep = (StatementBar % 8) * 6 + Eighth;
	for (const FAcLandscapeNote& Note : bPartB ? TArrayView<const FAcLandscapeNote>(TavernPartB)
		: TArrayView<const FAcLandscapeNote>(TavernPartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const bool bGuitar = bPartB ? Plan.bInterlude : !Plan.bAnswer || Plan.bFull;
		const bool bFiddle = bPartB ? !Plan.bInterlude : (Plan.bAnswer || Plan.bFull) && !Plan.bInterlude;
		const float Together = bGuitar && bFiddle ? 0.85f : 1.0f;
		if (bGuitar)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::ClassicalGuitar, Note.Semitones - (bPartB ? 12 : 0), 0.070f * Together * Level(Eighth, 0.0f) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.8f + 0.3f, 0.20f, true, ELayer::Ambient, Lilt + Touch.LateSeconds);
		}
		if (bFiddle)
		{
			const float Accent = bPartB && Note.Semitones == 24 ? 1.0f : 0.0f;
			const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
			AddVoice(ETimbre::ViolinForte, Note.Semitones, 0.135f * Together * Level(Eighth, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.9f, -0.10f, true, ELayer::Ambient, Lilt + Touch.LateSeconds, 0.02f);
		}
		break;
	}

	// The viola's held counter-line, under the A part in the descant statements and under the B
	// part in the fuller ones.
	if (Eighth == 0 && !Plan.bInterlude && ((Plan.bDescant && !bPartB) || (Plan.bFull && bPartB)))
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.03f, 0.06f);
		AddVoice(ETimbre::ViolaSection, TavernCounter[StatementBar], 0.016f * Level(0, 0.0f) * Touch.Lift,
			EighthsPerBar * EighthSeconds() - 0.05f, 0.55f, true, ELayer::Ambient, 0.03f + Touch.LateSeconds, 0.15f);
	}

	// The strum: down on each beat, a lighter up-strum on each beat's last eighth (and in some
	// statements on the second beat's middle eighth too); the interlude keeps the down-strums.
	static constexpr float StrumWeight[6] = {1.0f, 0.0f, 0.55f, 0.65f, 0.0f, 0.5f};
	const bool bExtraUp = (Arrangement & 4u) != 0 && Eighth == 4;
	const float Strum = Plan.bInterlude ? (Eighth % 3 == 0 ? StrumWeight[Eighth] : 0.0f)
		: bExtraUp ? 0.35f : StrumWeight[Eighth];
	if (Strum > 0.0f)
	{
		const bool bDown = Eighth % 3 == 0;
		const FHumanTouch Touch = GetHumanTouch(4, 0.010f, 0.10f);
		for (int32 String = 0; String < 3; ++String)
		{
			AddVoice(ETimbre::ClassicalGuitar, Chord.Strum[bDown ? String : 2 - String], 0.017f * Strum * Level(Eighth, 0.0f) * Touch.Lift,
				1.8f * EighthSeconds(), -0.60f, true, ELayer::Ambient, Lilt + Touch.LateSeconds + 0.010f * String);
		}
	}

	// The plucked cello: the root on the bar, the fifth on the second beat (in some statements
	// the root again, a heavier boom-boom).
	if (Eighth == 0 || Eighth == 3)
	{
		const int32 Tone = Eighth == 0 || (Arrangement & 128u) != 0 ? Chord.Root : Chord.Fifth;
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.08f);
		AddVoice(ETimbre::PizzicatoCello, Tone, 0.040f * (Eighth == 0 ? 1.0f : 0.8f) * Level(Eighth, 0.0f) * Touch.Lift,
			2.5f * EighthSeconds(), 0.10f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The frame drum's jig pattern (a pickup roll every fourth bar) over the giant hand drum's
	// thump on the bar, and on the second beat of every other bar, with a soft bass drum
	// beneath; the interlude keeps only the frame drum's downbeat.
	static constexpr float FramePattern[6] = {1.0f, 0.0f, 0.35f, 0.55f, 0.0f, 0.4f};
	static constexpr float FramePickup[6] = {1.0f, 0.0f, 0.35f, 0.55f, 0.45f, 0.6f};
	const float Frame = Plan.bInterlude ? (Eighth == 0 ? 0.8f : 0.0f) : (StatementBar % 4 == 3 ? FramePickup : FramePattern)[Eighth];
	if (Frame > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.008f, 0.10f);
		AddVoice(ETimbre::Drum, 0, 0.040f * Frame * Level(Eighth, 0.0f) * Touch.Lift, 0.5f, 0.0f, false, ELayer::Ambient,
			Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (!Plan.bInterlude && (Eighth == 0 || (Eighth == 3 && StatementBar % 2 == 1)))
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.008f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, (Eighth == 0 ? 0.060f : 0.035f) * Level(0, 0.0f) * Touch.Lift, 1.0f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		if (Eighth == 0)
		{
			AddVoice(ETimbre::BassDrumLarge, 0, 0.015f * Level(0, 0.0f), 0.8f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
	}

	// The darbuka: a fill into each part (doubling up on its last beat), a three-stroke triplet
	// climbing into every fourth bar (or, in some statements, into the second of each four),
	// and an accent on the second beat of each phrase's softer bar. The accents take the bar's
	// downbeat level: they are the drive, not part of its slide.
	if (Plan.bInterlude)
	{
		return;
	}
	const bool bFill = StatementBar == 7 || (StatementBar == 15 && !Position.bClosing);
	const int32 TripletBar = (Arrangement & 16u) != 0 ? 1 : 3;
	float Strike = 0.0f;
	if (bFill)
	{
		Strike = 0.45f + 0.10f * Eighth;
	}
	else if (StatementBar % 4 == TripletBar && Eighth >= 3)
	{
		static constexpr float Triplet[3] = {0.55f, 0.7f, 0.9f};
		Strike = Triplet[Eighth - 3];
	}
	else if (StatementBar % 2 == 1 && Eighth == 3)
	{
		Strike = Plan.bFull ? 0.9f : 0.75f;
	}
	if (Strike > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.006f, 0.10f);
		const float Gain = 0.035f * Strike * Level(0, 0.0f) * Touch.Lift;
		AddVoice(ETimbre::Darbuka, 0, Gain, 0.35f, 0.25f, false, ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
		if (bFill && Eighth >= 3)
		{
			AddVoice(ETimbre::Darbuka, 0, Gain * 1.05f, 0.30f, 0.25f, false, ELayer::Ambient,
				Touch.LateSeconds + 0.5f * EighthSeconds(), 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
}
