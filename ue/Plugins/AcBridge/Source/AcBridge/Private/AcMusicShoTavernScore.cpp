#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The Sho tavern (Music card 84): two pieces taking turns, a teahouse in D minor pentatonic
// (D F G A C) and a festival in miyako-bushi (D E-flat G A B-flat), both warmer and darker than
// the Sho town's ringing major pentatonic. Written against the default root (D3) like every
// score. A venue answers no danger, so the band plays full from the first bar and never darkens.

static constexpr float ShoClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};
// The dan tranh's press: the player pushes the string and lets it back, the pitch dipping and
// returning just after the pluck.
static constexpr FAcMusicPitchWobble DanTranhPress{0.0f, -90.0f, 2.5f, 0.15f};

// ---- The teahouse ------------------------------------------------------------------------------

// Each eight-bar statement: the A part (bars 0-3), then the B part (bars 4-7), on eighths.
static constexpr FAcLandscapeNote TeahousePartA[] =
{
	{0, 19, 2}, {2, 22, 1}, {3, 19, 1}, {4, 17, 3}, {7, 15, 1},
	{8, 17, 2}, {10, 15, 1}, {11, 12, 1}, {12, 15, 4},
	{16, 12, 2}, {18, 10, 1}, {19, 12, 1}, {20, 15, 2}, {22, 17, 1}, {23, 19, 1},
	{24, 17, 3}, {27, 15, 1}, {28, 12, 4}
};
static constexpr FAcLandscapeNote TeahousePartB[] =
{
	{0, 24, 3}, {3, 22, 1}, {4, 19, 2}, {6, 22, 2},
	{8, 24, 2}, {10, 22, 2}, {12, 24, 1}, {13, 22, 1}, {14, 19, 2},
	{16, 17, 2}, {18, 19, 1}, {19, 17, 1}, {20, 15, 2}, {22, 12, 2},
	{24, 15, 1}, {25, 17, 1}, {26, 15, 1}, {27, 12, 1}, {28, 12, 4}
};
// D D C D | F C G D, a root a bar, and the zither's ripple over each: the root, its fifth, the
// octave and the scale's tone above that (the minor third over D, the major second over C and
// G, the major third over F).
static constexpr int32 TeahouseRoots[8] = {0, 0, -2, 0, 3, -2, 5, 0};
static int32 GetTeahouseRippleTop(int32 Root)
{
	return Root == 0 ? 15 : Root == 3 ? 16 : 14;
}
static constexpr float TeahouseUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float TeahousePhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};

// Eight statements. bAnswer gives the A part to the flute and the B part to the zither; bInterlude
// leaves the zither alone over the bass; bFull has the flute join the zither's A part; bDescant
// lays the zither's tremolo under the A part's long notes.
static const FAcLandscapeStatement& GetTeahouseStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[8] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, true, false, false, 0.80f},
		{false, false, true, false, 0.95f},
		{true, false, false, true, 0.95f},
		{false, false, true, true, 1.00f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 7)];
}

// ---- The festival ------------------------------------------------------------------------------

// Each sixteen-bar statement: the A part (bars 0-7), then the B part (bars 8-15), on sixteenths
// of 2/4.
static constexpr FAcLandscapeNote FestivalPartA[] =
{
	{0, 19, 2}, {2, 17, 2}, {4, 19, 4},
	{8, 17, 2}, {10, 13, 2}, {12, 12, 4},
	{16, 12, 2}, {18, 13, 2}, {20, 17, 2}, {22, 19, 2},
	{24, 20, 2}, {26, 19, 2}, {28, 24, 4},
	{32, 24, 2}, {34, 20, 2}, {36, 19, 2}, {38, 20, 2},
	{40, 19, 2}, {42, 17, 2}, {44, 19, 4},
	{48, 17, 2}, {50, 13, 1}, {51, 17, 1}, {52, 13, 2}, {54, 12, 2},
	{56, 12, 8}
};
static constexpr FAcLandscapeNote FestivalPartB[] =
{
	{0, 12, 2}, {2, 12, 1}, {3, 13, 1}, {4, 17, 4},
	{8, 19, 2}, {10, 17, 2}, {12, 13, 2}, {14, 12, 2},
	{16, 8, 2}, {18, 12, 2}, {20, 17, 4},
	{24, 13, 2}, {26, 12, 2}, {28, 8, 4},
	{32, 12, 2}, {34, 13, 2}, {36, 17, 2}, {38, 19, 2},
	{40, 20, 2}, {42, 19, 2}, {44, 17, 4},
	{48, 19, 2}, {50, 17, 2}, {52, 13, 2}, {54, 17, 2},
	{56, 12, 8}
};
static constexpr float FestivalUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.5f, -3.0f, -1.5f, -2.5f};
static constexpr float FestivalPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The zither's drone ostinato under the flute: D3, A3, D4, A3 on the eighths.
static constexpr int32 FestivalOstinato[4] = {0, 7, 12, 7};
static constexpr float FestivalOstinatoWeight[4] = {1.0f, 0.6f, 0.75f, 0.6f};

// Twelve statements. bAnswer gives the A part to the zither and the B part to the flute;
// bInterlude rests the stick drums and leaves the zither alone; bFull has flute and zither play
// the A part together and the stick drums double every bar; bDescant has the flute join the
// zither's B part.
static const FAcLandscapeStatement& GetFestivalStatement(int32 Statement)
{
	static constexpr FAcLandscapeStatement Plan[12] =
	{
		{false, false, false, false, 0.88f},
		{true, false, false, false, 0.92f},
		{false, false, false, true, 0.92f},
		{false, false, false, false, 0.95f},
		{false, true, false, false, 0.80f},
		{false, false, true, false, 1.00f},
		{true, false, false, false, 0.95f},
		{false, false, false, true, 0.95f},
		{false, false, true, true, 1.00f},
		{true, false, true, false, 1.00f},
		{false, false, false, false, 0.92f},
		{true, false, false, false, 0.90f}
	};
	return Plan[FMath::Clamp(Statement, 0, 11)];
}

void FAcMusicRenderer::AddShoTavernScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddShoTeahouse(Bar, Unit);
	}
	else
	{
		AddShoFestival(Bar, Unit);
	}
}

void FAcMusicRenderer::AddShoTeahouse(uint64 Bar, int32 Unit)
{
	// Original "Steam over Lanterns", a Sho teahouse: the dan tranh sings a D minor-pentatonic
	// tune, pressing its fourths, sevenths and long notes; the flute takes the B part while the
	// zither ripples the chord beneath. A pizzicato bass, a woodblock on the back beats and a
	// small frame drum on the downbeats. 4/4 at quarter = 84 on eighths.
	const FAcVenuePiece& Piece = AcShoTeahousePiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetTeahouseStatement(Position.Statement);
	const bool bPartB = StatementBar >= 4;
	const float Closing = Position.bClosing && StatementBar >= 4 ? ShoClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(TeahouseUnitDb, TeahousePhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 1.04f;
	};
	constexpr float DrumSend = 2.5f;
	const int32 Root = TeahouseRoots[StatementBar];

	// Who sings: the zither the A part and the flute the B part, swapped in the answers; the
	// zither alone in the interlude; the flute joins the A part in the fuller statements.
	const bool bZitherSings = Plan.bInterlude || (bPartB ? Plan.bAnswer : !Plan.bAnswer || Plan.bFull);
	const bool bFluteSings = !Plan.bInterlude && (bPartB ? !Plan.bAnswer : Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = (StatementBar % 4) * 8 + Unit;
	for (const FAcLandscapeNote& Note : bPartB ? TArrayView<const FAcLandscapeNote>(TeahousePartB)
		: TArrayView<const FAcLandscapeNote>(TeahousePartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 22 ? 1.5f : 0.0f;
		const float Together = bZitherSings && bFluteSings ? 0.8f : 1.0f;
		if (bZitherSings)
		{
			const int32 PitchClass = Note.Semitones % 12;
			const bool bPress = PitchClass == 5 || PitchClass == 10 || Note.Eighths >= 4;
			const FHumanTouch Touch = GetHumanTouch(1, 0.010f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones, 0.11f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 1.3f, -0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f,
				bPress ? DanTranhPress : FAcMusicPitchWobble{});
		}
		if (bFluteSings)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.012f, 0.08f);
			AddVoice(ETimbre::Flute, Note.Semitones, 0.060f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.9f, 0.25f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Plan.bDescant && !bPartB && Note.Eighths >= 3)
		{
			// The zither's tremolo shimmers under the A part's long notes.
			AddVoice(ETimbre::DanTranhTremolo, Note.Semitones - 12, 0.030f * Level(Unit, 0.0f), Note.Eighths * EighthSeconds(), 0.35f,
				true, ELayer::Ambient, 0.03f, 0.08f);
		}
		break;
	}

	// The zither ripples the chord under the flute: the root, its fifth, the octave and the
	// scale's tone above, rising and falling on the eighths.
	if (bFluteSings && !bZitherSings)
	{
		const int32 Ripple[8] = {0, 7, 12, GetTeahouseRippleTop(Root), 12, 7, 0, 7};
		const FHumanTouch Touch = GetHumanTouch(3, 0.008f, 0.12f);
		AddVoice(ETimbre::DanTranh, Root + Ripple[Unit], 0.040f * Level(Unit, 0.0f) * Touch.Lift, 0.5f, -0.35f, true, ELayer::Ambient,
			Touch.LateSeconds);
	}

	// The pizzicato bass: the root on the bar, the fifth on the third beat.
	if (Unit == 0 || Unit == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.008f, 0.08f);
		const int32 Bass = Root - 12 + (Unit == 4 ? 7 : 0);
		AddVoice(ETimbre::ContrabassPizzicato, Bass, 0.035f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift,
			3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The small frame drum on the downbeats (and lightly before the third beat), the woodblock
	// on the back beats; the interlude keeps the bass alone under the zither.
	if (Plan.bInterlude)
	{
		return;
	}
	static constexpr float Frame[8] = {1.0f, 0.0f, 0.0f, 0.4f, 0.7f, 0.0f, 0.0f, 0.0f};
	if (Frame[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.008f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.040f * Frame[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.5f, -0.10f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.006f, 0.12f);
		AddVoice(ETimbre::WoodClick, 0, 0.014f * (Unit == 2 ? 0.8f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift, 0.2f, 0.30f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddShoFestival(uint64 Bar, int32 Unit)
{
	// Original "Paper Lantern Night", a Sho festival: a flute leads a quick miyako-bushi tune
	// over taiko-like stick drums (don, don, do-ko), a slit drum on the off-beats, a shaker and a
	// woodblock's clack; the dan tranh picks a drone ostinato under the flute and takes the B part
	// low, pressing its long notes. A pizzicato bass on the drone. 2/4 at quarter = 132 on
	// sixteenths.
	const FAcVenuePiece& Piece = AcShoFestivalPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcLandscapeStatement& Plan = GetFestivalStatement(Position.Statement);
	const bool bPartB = StatementBar >= 8;
	const float Closing = Position.bClosing && StatementBar >= 12 ? ShoClosingFade[StatementBar - 12] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(FestivalUnitDb, FestivalPhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * Closing * 1.02f;
	};
	constexpr float DrumSend = 3.0f;

	// Who plays: the flute the A part and the zither the B part, swapped in the answers; the
	// zither alone in the interlude; both on the A part in the fuller statements and on the B
	// part in the descants.
	const bool bFluteSings = !Plan.bInterlude && (bPartB ? Plan.bAnswer || Plan.bDescant : !Plan.bAnswer || Plan.bFull);
	const bool bZitherSings = Plan.bInterlude || (bPartB ? !Plan.bAnswer : Plan.bAnswer || Plan.bFull);
	const int32 TuneStep = (StatementBar % 8) * 8 + Unit;
	for (const FAcLandscapeNote& Note : bPartB ? TArrayView<const FAcLandscapeNote>(FestivalPartB)
		: TArrayView<const FAcLandscapeNote>(FestivalPartA))
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 20 ? 1.5f : 0.0f;
		const float Together = bZitherSings && bFluteSings ? 0.8f : 1.0f;
		if (bFluteSings)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::Flute, Note.Semitones, 0.080f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.9f, 0.20f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (bZitherSings)
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones, 0.12f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 1.2f, -0.15f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f,
				Note.Eighths >= 4 ? DanTranhPress : FAcMusicPitchWobble{});
		}
		break;
	}

	// The zither's drone ostinato on the eighths whenever the flute sings alone.
	if (bFluteSings && !bZitherSings && Unit % 2 == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.12f);
		AddVoice(ETimbre::DanTranh, FestivalOstinato[Unit / 2], 0.045f * FestivalOstinatoWeight[Unit / 2] * Level(Unit, 0.0f) * Touch.Lift,
			0.3f, -0.40f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// The pizzicato bass: D on the beat, A on the second.
	if (Unit == 0 || Unit == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.006f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Unit == 0 ? -12 : -5, 0.032f * (Unit == 0 ? 1.0f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift,
			3.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The drums: the stick drums' don on each beat, do-ko on the last two sixteenths of every
	// second bar (every bar in the fuller statements); the slit drum on the off-beats; the shaker
	// on the sixteenths; the woodblock's clack every second bar. The interlude rests the stick
	// drums.
	if (!Plan.bInterlude)
	{
		const bool bDoko = Unit >= 6 && (StatementBar % 2 == 1 || Plan.bFull);
		if (Unit == 0 || Unit == 4 || bDoko)
		{
			const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.08f);
			const float Weight = Unit == 0 ? 1.0f : Unit == 4 ? 0.8f : Unit == 6 ? 0.6f : 0.7f;
			AddVoice(ETimbre::GiantStickDrum, 0, 0.036f * Weight * Level(Unit - Unit % 4, 0.0f) * Touch.Lift, 0.9f, 0.0f, false,
				ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.006f, 0.10f);
		AddVoice(ETimbre::SlitDrum, 0, 0.020f * (Unit == 2 ? 0.7f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.35f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.004f, 0.15f);
		AddVoice(ETimbre::Shaker, 0, 0.010f * (Unit % 2 == 1 ? 0.7f : 0.45f) * Level(Unit, 0.0f) * Touch.Lift, 0.15f, -0.40f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && StatementBar % 2 == 0 && !Plan.bInterlude)
	{
		AddVoice(ETimbre::Wood, 0, 0.014f * Level(0, 0.0f), 0.2f, 0.15f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{},
			DrumSend);
	}
}
