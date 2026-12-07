#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Math/UnrealMathUtility.h"

// The Marketplace of Dereth (Music card 88): two pieces taking turns, livelier than the friendly
// score and less of a band than the taverns. Crossroads is a D Mixolydian walking tune that the
// cultures trade two bars at a time (the Aluvian strumstick, the Gharu'ndim oud, the Sho dan tranh,
// a violin); Market Day is a percussion-forward bustle in D Dorian over a balafon hook. Written
// against the default root (D3) like every score. A venue answers no danger, so the market never
// darkens.

static constexpr float MarketClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};

// ---- Crossroads --------------------------------------------------------------------------------

namespace
{
	// How a Crossroads statement deals out the tune: traded two bars at a time, traded back the
	// other way, played together, or the dan tranh alone over the drum.
	enum class EAcMarketCrossroadsPart : uint8
	{
		Traded, TradedBack, Together, Interlude
	};

	// Who plays the Crossroads tune.
	enum class EAcMarketVoice : uint8
	{
		Strumstick, Oud, DanTranh, Violin, All
	};

	struct FAcMarketCrossroadsStatement
	{
		EAcMarketCrossroadsPart Part = EAcMarketCrossroadsPart::Traded;
		float Energy = 1.0f;
	};
}

// The walking tune, eight bars of eighths in 6/8, D4 = 12.
static constexpr FAcLandscapeNote AcMarketCrossroadsTune[] =
{
	{0, 12, 2}, {2, 16, 1}, {3, 19, 3},
	{6, 21, 2}, {8, 19, 1}, {9, 17, 3},
	{12, 16, 2}, {14, 17, 1}, {15, 19, 2}, {17, 16, 1},
	{18, 14, 6},
	{24, 19, 2}, {26, 21, 1}, {27, 22, 3},
	{30, 24, 3}, {33, 22, 3},
	{36, 21, 2}, {38, 19, 1}, {39, 17, 2}, {41, 14, 1},
	{42, 12, 6}
};
// D G D Am | Am G Em D: each bar's root, the pizzicato bass's root and fifth below it.
static constexpr int32 AcMarketCrossroadsRoots[8] = {0, -7, 0, -5, -5, -7, -10, 0};
static constexpr float AcMarketCrossroadsUnitDb[6] = {0.0f, -3.0f, -2.5f, -1.0f, -3.0f, -3.5f};
static constexpr float AcMarketCrossroadsPhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};
// Each pair of bars' voice in the traded statements, and in the traded-back ones.
static constexpr EAcMarketVoice AcMarketTraded[4] =
{
	EAcMarketVoice::Strumstick, EAcMarketVoice::Oud, EAcMarketVoice::DanTranh, EAcMarketVoice::Violin
};
static constexpr EAcMarketVoice AcMarketTradedBack[4] =
{
	EAcMarketVoice::Violin, EAcMarketVoice::DanTranh, EAcMarketVoice::Strumstick, EAcMarketVoice::All
};

static constexpr FAcMarketCrossroadsStatement AcMarketCrossroadsPlan[12] =
{
	{EAcMarketCrossroadsPart::Traded, 0.90f},
	{EAcMarketCrossroadsPart::Together, 0.97f},
	{EAcMarketCrossroadsPart::TradedBack, 0.95f},
	{EAcMarketCrossroadsPart::Together, 1.00f},
	{EAcMarketCrossroadsPart::Interlude, 0.82f},
	{EAcMarketCrossroadsPart::Traded, 0.92f},
	{EAcMarketCrossroadsPart::Together, 1.00f},
	{EAcMarketCrossroadsPart::TradedBack, 0.95f},
	{EAcMarketCrossroadsPart::Interlude, 0.85f},
	{EAcMarketCrossroadsPart::Traded, 0.95f},
	{EAcMarketCrossroadsPart::Together, 1.00f},
	{EAcMarketCrossroadsPart::TradedBack, 0.92f}
};

// ---- Market Day --------------------------------------------------------------------------------

namespace
{
	// How a Market Day statement plays: the hook alone, the hook with the flute answering in the
	// second half, the flute in both halves (the shaker doubling up under the flute), or a drum break.
	enum class EAcMarketDayPart : uint8
	{
		Hook, Answer, Full, Break
	};

	struct FAcMarketDayStatement
	{
		EAcMarketDayPart Part = EAcMarketDayPart::Hook;
		float Energy = 1.0f;
	};
}

// The flute's four-bar answer, eighths in 4/4, D4 = 12.
static constexpr FAcLandscapeNote AcMarketDayAnswer[] =
{
	{2, 19, 1}, {3, 21, 1}, {4, 19, 2}, {6, 15, 2},
	{10, 17, 1}, {11, 19, 1}, {12, 17, 2}, {14, 14, 2},
	{18, 19, 1}, {19, 22, 1}, {20, 24, 2}, {22, 22, 2},
	{26, 21, 1}, {27, 19, 1}, {28, 17, 2}, {30, 12, 2}
};
// Dm C Dm G, a bar each: the balafon's broken chord over each root.
static constexpr int32 AcMarketDayRoots[4] = {0, -2, 0, 5};
static constexpr int32 AcMarketDayShape[4][8] =
{
	{0, 7, 12, 15, 12, 7, 3, 7}, {0, 7, 12, 16, 12, 7, 4, 7}, {0, 7, 12, 15, 12, 7, 3, 7}, {0, 7, 11, 14, 11, 7, 4, 7}
};
static constexpr float AcMarketDayUnitDb[8] = {0.0f, -3.0f, -1.5f, -2.5f, -0.8f, -3.0f, -1.5f, -2.5f};
static constexpr float AcMarketDayPhraseDb[4] = {0.0f, -1.0f, -0.5f, -1.5f};
static constexpr float AcMarketDayDarbuka[8] = {0.9f, 0.0f, 0.5f, 0.6f, 0.8f, 0.0f, 0.6f, 0.45f};
static constexpr float AcMarketDayCello[8] = {1.0f, 0.0f, 0.0f, 0.6f, 0.7f, 0.0f, 0.5f, 0.0f};

static constexpr FAcMarketDayStatement AcMarketDayPlan[11] =
{
	{EAcMarketDayPart::Hook, 0.90f},
	{EAcMarketDayPart::Answer, 0.95f},
	{EAcMarketDayPart::Full, 1.00f},
	{EAcMarketDayPart::Break, 0.85f},
	{EAcMarketDayPart::Answer, 0.95f},
	{EAcMarketDayPart::Full, 1.00f},
	{EAcMarketDayPart::Hook, 0.92f},
	{EAcMarketDayPart::Answer, 0.97f},
	{EAcMarketDayPart::Full, 1.00f},
	{EAcMarketDayPart::Break, 0.88f},
	{EAcMarketDayPart::Answer, 0.95f}
};

void FAcMusicRenderer::AddMarketplaceScore(uint64 Bar, int32 Unit)
{
	if (GetForcedVenuePiece() == 0)
	{
		AddMarketCrossroads(Bar, Unit);
	}
	else
	{
		AddMarketDay(Bar, Unit);
	}
}

void FAcMusicRenderer::AddMarketCrossroads(uint64 Bar, int32 Unit)
{
	// Original "Crossroads": a D Mixolydian walking tune in 6/8 at dotted-quarter = 96, traded
	// between the cultures two bars at a time, played by them together, and traded back, over a
	// frame drum, darbuka, shaker and a pizzicato bass; the oud keeps a low drone when they play
	// together, and the tambourine joins.
	const FAcVenuePiece& Piece = AcMarketCrossroadsPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcMarketCrossroadsStatement& Plan = AcMarketCrossroadsPlan[FMath::Clamp(Position.Statement, 0, Piece.Statements - 1)];
	const float Closing = Position.bClosing && StatementBar >= 4 ? MarketClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(AcMarketCrossroadsUnitDb, AcMarketCrossroadsPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.06f;
	};
	constexpr float DrumSend = 2.5f;
	const bool bTogether = Plan.Part == EAcMarketCrossroadsPart::Together;
	const bool bInterlude = Plan.Part == EAcMarketCrossroadsPart::Interlude;

	// Who plays these two bars.
	EAcMarketVoice Voice = EAcMarketVoice::All;
	if (Plan.Part == EAcMarketCrossroadsPart::Traded)
	{
		Voice = AcMarketTraded[StatementBar / 2];
	}
	else if (Plan.Part == EAcMarketCrossroadsPart::TradedBack)
	{
		Voice = AcMarketTradedBack[StatementBar / 2];
	}
	else if (bInterlude)
	{
		Voice = EAcMarketVoice::DanTranh;
	}
	const int32 TuneStep = StatementBar * 6 + Unit;
	for (const FAcLandscapeNote& Note : AcMarketCrossroadsTune)
	{
		if (Note.Step != TuneStep)
		{
			continue;
		}
		const float Accent = Note.Semitones >= 21 ? 1.5f : 0.0f;
		const bool bAll = Voice == EAcMarketVoice::All;
		const float Together = bAll ? 0.7f : 1.0f;
		if (Voice == EAcMarketVoice::Strumstick || bAll)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
			AddVoice(ETimbre::Strumstick, Note.Semitones, 0.068f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 0.9f, -0.30f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Voice == EAcMarketVoice::Oud)
		{
			// The oud plays its two bars two octaves down, in its own register.
			const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
			AddVoice(ETimbre::Oud, Note.Semitones - 24, 0.14f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds(), -0.10f,
				true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Voice == EAcMarketVoice::DanTranh || bAll)
		{
			const FHumanTouch Touch = GetHumanTouch(3, 0.010f, 0.08f);
			AddVoice(ETimbre::DanTranh, Note.Semitones, 0.076f * Together * Level(Unit, Accent) * Touch.Lift,
				Note.Eighths * EighthSeconds() * 1.1f, 0.30f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		if (Voice == EAcMarketVoice::Violin || bAll)
		{
			const FHumanTouch Touch = GetHumanTouch(4, 0.010f, 0.08f);
			AddVoice(ETimbre::Violin, Note.Semitones, 0.064f * Together * Level(Unit, Accent) * Touch.Lift,
				FMath::Min(Note.Eighths * EighthSeconds() * 0.8f, Note.Eighths >= 6 ? 1.0f : 0.5f), 0.15f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.03f);
		}
		break;
	}

	// The pizzicato bass: the root on 1, its fifth on 4; the oud's drone on the same beats when
	// the cultures play together.
	const int32 Root = AcMarketCrossroadsRoots[StatementBar];
	if (Unit == 0 || Unit == 3)
	{
		const int32 Bass = Root >= -2 ? Root - 12 : Root;
		const FHumanTouch Touch = GetHumanTouch(5, 0.006f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Unit == 0 ? Bass : Bass + 7, 0.040f * (Unit == 0 ? 1.0f : 0.6f) * Level(Unit, 0.0f)
			* Touch.Lift, 2.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
		if (bTogether)
		{
			AddVoice(ETimbre::Oud, Root, 0.045f * (Unit == 0 ? 0.7f : 0.5f) * Level(Unit, 0.0f),
				2.0f * EighthSeconds(), -0.30f, true, ELayer::Ambient, Touch.LateSeconds);
		}
	}

	// The frame drum on 1 and 4, the darbuka's teks, the shaker on the eighths (not in the
	// interlude), the tambourine on 4 when they play together.
	if (Unit == 0 || Unit == 3)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.006f, 0.10f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.038f * (Unit == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f) * Touch.Lift, 0.5f, 0.0f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bInterlude)
	{
		return;
	}
	if (Unit == 2 || Unit == 5)
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.006f, 0.10f);
		AddVoice(ETimbre::Darbuka, 0, 0.022f * (Unit == 2 ? 0.5f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.004f, 0.15f);
		AddVoice(ETimbre::Shaker, 0, 0.008f * (Unit % 3 == 0 ? 0.7f : 0.45f) * Level(Unit, 0.0f) * Touch.Lift, 0.15f, -0.40f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bTogether && Unit == 3)
	{
		AddVoice(ETimbre::Tambourine, 0, 0.010f * Level(3, 0.0f), 0.25f, 0.35f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
}

void FAcMusicRenderer::AddMarketDay(uint64 Bar, int32 Unit)
{
	// Original "Market Day": percussion-forward bustle in D Dorian, 4/4 at quarter = 116 on
	// eighths. A balafon hook of broken chords over Dm C Dm G, breathing every other bar, over the
	// giant hand drum, a darbuka, cajon back beats, a tambourine, a 3-3-2 clave and a pizzicato
	// cello ostinato; the flute answers in short phrases with the shaker doubling up beneath it, and
	// a drum break rests the hook.
	const FAcVenuePiece& Piece = AcMarketDayPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const FAcMarketDayStatement& Plan = AcMarketDayPlan[FMath::Clamp(Position.Statement, 0, Piece.Statements - 1)];
	const float Closing = Position.bClosing && StatementBar >= 4 ? MarketClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(AcMarketDayUnitDb, AcMarketDayPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Plan.Energy * Closing * 1.24f;
	};
	constexpr float DrumSend = 2.5f;
	const bool bBreak = Plan.Part == EAcMarketDayPart::Break;
	const bool bFull = Plan.Part == EAcMarketDayPart::Full;
	const int32 Chord = StatementBar % 4;
	const int32 Root = AcMarketDayRoots[Chord];

	// The balafon's hook, an octave above the root, breathing (two strokes fewer) every other bar.
	if (!bBreak && !(StatementBar % 2 == 1 && (Unit == 1 || Unit == 5)))
	{
		const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.10f);
		AddVoice(ETimbre::Balafon, Root + 12 + AcMarketDayShape[Chord][Unit], 0.044f * (Unit % 4 == 0 ? 1.0f : 0.7f) * Level(Unit, 0.0f)
			* Touch.Lift, 0.4f, -0.20f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// The flute answers over the second half (both halves in the fuller statements).
	const bool bAnswerHere = (Plan.Part == EAcMarketDayPart::Answer && StatementBar >= 4) || bFull;
	if (bAnswerHere)
	{
		const int32 AnswerStep = (StatementBar % 4) * 8 + Unit;
		for (const FAcLandscapeNote& Note : AcMarketDayAnswer)
		{
			if (Note.Step == AnswerStep)
			{
				const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
				AddVoice(ETimbre::Flute, Note.Semitones, 0.064f * Level(Unit, Note.Semitones >= 22 ? 1.5f : 0.0f) * Touch.Lift,
					FMath::Min(Note.Eighths * EighthSeconds() * 0.8f, 0.4f), 0.30f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
				break;
			}
		}
	}

	// The pizzicato cello ostinato: the root on 1, 4 and 7, its fifth on the third beat.
	if (AcMarketDayCello[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.08f);
		AddVoice(ETimbre::PizzicatoCello, Root - 12 + (Unit == 4 ? 7 : 0), 0.052f * AcMarketDayCello[Unit] * Level(Unit, 0.0f)
			* Touch.Lift, 1.5f * EighthSeconds(), 0.05f, true, ELayer::Ambient, Touch.LateSeconds);
	}

	// The drums. The break keeps the hand drum, darbuka and cajon and drops the rest.
	if (Unit == 0)
	{
		const FHumanTouch Touch = GetHumanTouch(4, 0.004f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.037f * Level(0, 0.0f) * Touch.Lift, 0.8f, 0.0f, false, ELayer::Ambient, Touch.LateSeconds,
			0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (AcMarketDayDarbuka[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(5, 0.004f, 0.12f);
		AddVoice(ETimbre::Darbuka, 0, 0.028f * AcMarketDayDarbuka[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 2 || Unit == 6)
	{
		const FHumanTouch Touch = GetHumanTouch(6, 0.004f, 0.10f);
		AddVoice(ETimbre::Cajon, 0, 0.026f * Level(Unit, 0.0f) * Touch.Lift, 0.3f, -0.10f, false, ELayer::Ambient, Touch.LateSeconds,
			0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bBreak)
	{
		return;
	}
	{
		const FHumanTouch Touch = GetHumanTouch(7, 0.004f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.011f * (Unit % 2 == 1 ? 0.7f : 0.45f) * Level(Unit, 0.0f) * Touch.Lift, 0.2f, -0.35f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 || Unit == 3 || Unit == 6)
	{
		AddVoice(ETimbre::Claves, 0, 0.008f * (Unit == 0 ? 1.0f : 0.9f) * Level(Unit, 0.0f), 0.15f, 0.45f, false, ELayer::Ambient, 0.0f,
			0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bAnswerHere)
	{
		// The shaker doubles up on the sixteenths under the flute.
		for (int32 Half = 0; Half < 2; ++Half)
		{
			AddVoice(ETimbre::Shaker, 0, 0.009f * (Half == 0 ? 0.6f : 1.0f) * Level(Unit, 0.0f), 0.12f, 0.40f, false, ELayer::Ambient,
				Half * EighthSeconds() * 0.5f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
}
