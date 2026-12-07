#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Sho meeting hall (Music card 86): two pieces taking turns, court music after gagaku in D
// ritsu (D E G A B) and a ritual piece after the bronze bell sets in D zhi (D E G A C), slower and
// more ceremonial than the tavern's teahouse and festival. Written against the default root (D3)
// like every score. A venue answers no danger, so the hall never darkens.

static constexpr float ShoHallClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};
// The gagaku flute's ornament: a long note starts a whole tone low and glides up into place.
static constexpr FAcMusicPitchWobble ShoHallEnbai{0.0f, 0.0f, 0.0f, 0.0f, -200.0f, 0.4f};
// The dan tranh's press, as in the Sho tavern.
static constexpr FAcMusicPitchWobble ShoHallPress{0.0f, -90.0f, 2.5f, 0.15f};

// ---- The gagaku --------------------------------------------------------------------------------

// Each eight-bar statement on eighths: one slow tune, the last half bar a breath.
static constexpr FAcLandscapeNote ShoGagakuTune[] =
{
	{0, 19, 4}, {4, 21, 2}, {6, 19, 2},
	{8, 17, 6}, {14, 14, 2},
	{16, 12, 4}, {20, 14, 2}, {22, 17, 2},
	{24, 19, 8},
	{32, 24, 4}, {36, 21, 2}, {38, 19, 2},
	{40, 21, 2}, {42, 19, 2}, {44, 17, 4},
	{48, 14, 4}, {52, 12, 8}
};
// The organ's mouth-organ cluster a bar, four ritsu tones held and breathing in.
static constexpr int32 ShoGagakuClusters[8][4] =
{
	{12, 17, 19, 24}, {14, 17, 19, 21}, {12, 14, 19, 21}, {14, 19, 21, 24},
	{12, 17, 19, 24}, {14, 17, 19, 21}, {12, 14, 17, 19}, {12, 19, 21, 24}
};
static constexpr float ShoGagakuUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -1.0f, -3.0f, -2.0f, -3.5f};
static constexpr float ShoGagakuPhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};

// Five statements. bAnswer has the dan tranh shadow the flute's tune an octave below, softly;
// bInterlude gives the tune to the dan tranh, pressing its long notes, with only the big drum;
// bFull has the shadow under the fullest statement. (An oboe as the hichiriki was tried here; the
// listener found the clip's flute alone "much more pleasant".)
static const FAcLandscapeStatement& GetShoGagakuStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[5] =
	{
		{false, false, false, false, 0.90f},
		{true, false, false, false, 0.92f},
		{false, true, false, false, 0.85f},
		{false, false, true, false, 1.00f},
		{false, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 4)];
}

// ---- The ritual bells --------------------------------------------------------------------------

// Each eight-bar statement on eighths: the bells' tune.
static constexpr FAcLandscapeNote ShoBellsTune[] =
{
	{0, 12, 2}, {2, 19, 2}, {4, 17, 2}, {6, 19, 2},
	{8, 22, 4}, {12, 19, 4},
	{16, 17, 2}, {18, 14, 2}, {20, 12, 2}, {22, 14, 2},
	{24, 17, 8},
	{32, 19, 2}, {34, 22, 2}, {36, 24, 4},
	{40, 22, 2}, {42, 19, 2}, {44, 17, 4},
	{48, 14, 2}, {50, 17, 2}, {52, 19, 2}, {54, 14, 2},
	{56, 12, 8}
};
// The zither's ripple a bar over its root (D C D G | D C D D): the root, fifth, octave, ninth and
// back, the fourth passing on the way down.
static constexpr int32 ShoBellsRoots[8] = {0, -2, 0, -7, 0, -2, 0, 0};
static constexpr int32 ShoBellsRipple[8] = {0, 7, 12, 14, 12, 7, 5, 7};
static constexpr float ShoBellsUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -1.0f, -3.0f, -2.0f, -3.5f};
static constexpr float ShoBellsPhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};

// Six statements. bAnswer gives the first half to the marimba (the stone chimes) and the second to
// the bells; bInterlude leaves the dan tranh alone with the tune; bFull has the ocarina (the xun)
// double the bells throughout and a gong open; bDescant has it join the second half.
static const FAcLandscapeStatement& GetShoBellsStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[6] =
	{
		{false, false, false, false, 0.90f},
		{false, false, false, true, 0.92f},
		{true, false, false, false, 0.92f},
		{false, true, false, false, 0.82f},
		{false, false, true, false, 1.00f},
		{false, false, false, true, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 5)];
}

void FAcMusicRenderer::AddShoHallScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddShoGagaku(Bar, Unit);
	}
	else
	{
		AddShoBells(Bar, Unit);
	}
}

void FAcMusicRenderer::AddShoGagaku(uint64 Bar, int32 Unit)
{
	// Original "Robes of the Court", after gagaku: the organ breathes mouth-organ clusters in D
	// ritsu, the flute (the ryuteki) plays a slow tune that leans into its long notes, the dan tranh
	// (the gakuso) strikes a three-note figure each bar; a finger cymbal (the shoko) on beat 2, a
	// frame-drum roll and the big mallet drum (the taiko) every second bar. 4/4 at quarter = 54 on
	// eighths.
	const FAcVenuePiece& Piece = AcShoGagakuPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetShoGagakuStatement(Position.Statement);
	const float Closing = Position.bClosing && StatementBar >= 4 ? ShoHallClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(ShoGagakuUnitDb, ShoGagakuPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 0.82f;
	};
	constexpr float DrumSend = 2.5f;

	const bool bShadow = !Plan.bInterlude && (Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = StatementBar * 8 + Unit;
	for (const FAcLandscapeNote& Note : ShoGagakuTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 24 ? 1.5f : 0.0f;
		const float Seconds = FMath::Min(Note.Eighths * EighthSeconds() * 0.92f, Note.Eighths >= 6 ? 3.2f : 1.6f);
		if (!Plan.bInterlude)
		{
			// The concert flute (the listener preferred it to the recorder) sits a little drier in
			// the hall than the band, as in the approved clip.
			const FHumanTouch Touch = GetHumanTouch(1, 0.012f, 0.08f);
			AddVoice(ETimbre::ConcertFlute, Note.Semitones, 0.075f * Level(Unit, Accent) * Touch.Lift, Seconds, 0.20f, true,
				ELayer::Ambient, Touch.LateSeconds, 0.08f, Note.Eighths >= 4 ? ShoHallEnbai : FAcMusicPitchWobble{}, 0.7f);
		}
		if (bShadow)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.016f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones - 12, 0.050f * Level(Unit, 0.0f) * Touch.Lift, Note.Eighths * EighthSeconds(),
				-0.30f, true, ELayer::Ambient, Touch.LateSeconds + 0.03f, 0.0f, Note.Eighths >= 4 ? ShoHallPress : FAcMusicPitchWobble{});
		}
		if (Plan.bInterlude)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.010f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones, 0.11f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds() * 1.2f,
				-0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f, Note.Eighths >= 4 ? ShoHallPress : FAcMusicPitchWobble{});
		}
		break;
	}

	// The organ's cluster, swelling in over the bar's first beat.
	if (Unit == 0)
	{
		for (int32 Voice = 0; Voice < 4; ++Voice)
		{
			AddVoice(ETimbre::Organ, ShoGagakuClusters[StatementBar][Voice], 0.018f * Level(0, 0.0f), 7.6f * EighthSeconds(),
				-0.12f + 0.12f * (Voice % 3), true, ELayer::Ambient, 0.02f * Voice, 0.9f);
		}
	}
	// The gakuso's figure: D, A and D struck upward on the bar, the D again on beat 3 (the interlude
	// leaves the tune to it).
	if (!Plan.bInterlude && (Unit == 0 || Unit == 4))
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.10f);
		if (Unit == 0)
		{
			AddVoice(ETimbre::DanTranh, 0, 0.050f * 0.7f * Level(0, 0.0f) * Touch.Lift, 1.2f, -0.35f, true, ELayer::Ambient, 0.0f);
			AddVoice(ETimbre::DanTranh, 7, 0.050f * 0.75f * Level(0, 0.0f) * Touch.Lift, 1.2f, -0.35f, true, ELayer::Ambient, 0.18f);
			AddVoice(ETimbre::DanTranh, 12, 0.050f * Level(0, 0.0f) * Touch.Lift, 1.2f, -0.35f, true, ELayer::Ambient, 0.36f);
		}
		else
		{
			AddVoice(ETimbre::DanTranh, 12, 0.050f * 0.6f * Level(4, 0.0f) * Touch.Lift, 1.2f, -0.35f, true, ELayer::Ambient,
				Touch.LateSeconds);
		}
	}

	// The taiko on every second bar; the shoko on beat 2 and the kakko's roll into the taiko bar
	// (the interlude keeps only the taiko).
	if (Unit == 0 && StatementBar % 2 == 1)
	{
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.180f * Level(0, 0.0f), 1.4f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (Plan.bInterlude)
	{
		return;
	}
	if (Unit == 2)
	{
		AddVoice(ETimbre::FingerCymbal, 0, 0.010f * Level(2, 0.0f), 1.0f, 0.40f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (StatementBar % 2 == 0 && Unit >= 6)
	{
		// Two strokes on the seventh eighth, four on the last, quickening and growing.
		const int32 Strokes = Unit == 6 ? 2 : 4;
		for (int32 Stroke = 0; Stroke < Strokes; ++Stroke)
		{
			const float Weight = (Unit == 6 ? 0.30f : 0.40f) + 0.05f * Stroke;
			AddVoice(ETimbre::FrameDrumSmall, 0, 0.034f * Weight * Level(Unit, 0.0f), 0.4f, -0.10f, false, ELayer::Ambient,
				Stroke * EighthSeconds() / Strokes, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
}

void FAcMusicRenderer::AddShoBells(uint64 Bar, int32 Unit)
{
	// Original "Bronze and Jade", after the ritual bell sets: tubular bells ring a slow D zhi tune,
	// marimba strokes answer its long notes like stone chimes, the dan tranh ripples underneath, and
	// an ocarina (the xun) joins in some statements; a frame drum on beats 2 and 4 and the big
	// mallet drum opening each phrase. 4/4 at quarter = 60 on eighths.
	const FAcVenuePiece& Piece = AcShoBellsPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetShoBellsStatement(Position.Statement);
	const float Closing = Position.bClosing && StatementBar >= 4 ? ShoHallClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(ShoBellsUnitDb, ShoBellsPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 1.16f;
	};
	constexpr float DrumSend = 2.5f;

	const int32 TuneStep = StatementBar * 8 + Unit;
	const bool bSecondHalf = StatementBar >= 4;
	const bool bBells = !Plan.bInterlude && (!Plan.bAnswer || bSecondHalf);
	const bool bStonesLead = Plan.bAnswer && !bSecondHalf;
	const bool bXun = Plan.bFull || (Plan.bDescant && bSecondHalf);
	for (const FAcLandscapeNote& Note : ShoBellsTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 22 ? 1.5f : 0.0f;
		if (bBells)
		{
			// The lower bells for the tune's lower half, the higher set above.
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(Note.Semitones <= 20 ? ETimbre::TubularBells : ETimbre::TubularBells2, Note.Semitones,
				0.060f * Level(Unit, Accent) * Touch.Lift, FMath::Max(1.2f, Note.Eighths * EighthSeconds()), 0.15f, true,
				ELayer::Ambient, Touch.LateSeconds);
		}
		if (bStonesLead)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.08f);
			AddVoice(ETimbre::Marimba, Note.Semitones - 12, 0.090f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds(),
				-0.30f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else if (bBells && Note.Eighths >= 4)
		{
			// The stones answer each long bell note an octave down, two eighths later.
			AddVoice(ETimbre::Marimba, Note.Semitones - 12, 0.055f * Level(Unit, 0.0f), EighthSeconds(), -0.30f, true,
				ELayer::Ambient, 2.0f * EighthSeconds());
		}
		if (Plan.bInterlude)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.010f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones, 0.11f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds() * 1.2f,
				-0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f, Note.Eighths >= 4 ? ShoHallPress : FAcMusicPitchWobble{});
		}
		if (bXun && Note.Eighths >= 2 && Note.Semitones >= 17)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.014f, 0.08f);
			AddVoice(ETimbre::Ocarina, Note.Semitones, 0.040f * Level(Unit, 0.0f) * Touch.Lift,
				FMath::Min(Note.Eighths * EighthSeconds() * 0.9f, 1.2f), 0.30f, true, ELayer::Ambient, Touch.LateSeconds, 0.10f);
		}
		break;
	}

	// The zither's ripple under the bells, and the pizzicato bass: the root on the bar, its fifth on
	// beat 3. The interlude keeps only the bass under the zither's tune.
	const int32 Root = ShoBellsRoots[StatementBar];
	if (!Plan.bInterlude)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.12f);
		AddVoice(ETimbre::DanTranh, Root + ShoBellsRipple[Unit], 0.030f * Level(Unit, 0.0f) * Touch.Lift, 0.6f, -0.35f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	if (Unit == 0 || Unit == 4)
	{
		const int32 Bass = (Root >= -2 ? Root - 12 : Root) + (Unit == 4 ? 7 : 0);
		const FHumanTouch Touch = GetHumanTouch(6, 0.008f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Bass, 0.028f * (Unit == 0 ? 1.0f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift,
			3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// A gong opens the fuller statements; the big mallet drum opens each phrase; the frame drum on
	// beats 2 and 4.
	if (Unit == 0 && StatementBar == 0 && Plan.bFull)
	{
		AddVoice(ETimbre::ConcertGong, 0, 0.018f * Level(0, 0.0f), 3.0f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && StatementBar % 4 == 0 && !Plan.bInterlude)
	{
		AddVoice(ETimbre::GiantMalletDrum, 0, 0.036f * Level(0, 0.0f), 1.4f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.10f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.026f * (Unit == 2 ? 0.6f : 0.5f) * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.10f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}
