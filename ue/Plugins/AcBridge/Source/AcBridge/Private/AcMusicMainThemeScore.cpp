#include "AcMusicRenderer.h"
#include "AcMusicVenuePieces.h"

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// The main theme (Music card 92), "The Long Road", at character select: a D Dorian tune that
// lands on the hopeful B over G and comes home from C to D, at 3/4 and quarter = 138, "ready to
// take on the world". A guitar strums every beat over a pizzicato bass and the giant hand drum;
// brass answers the tune in its held bars; stabs, crashes, tambourine, snare and tom fills drive
// the full statements. Nothing else layers over it: the theme answers no danger. Written against
// the default root (D3) like every score.

namespace
{
	// Each statement's part. A is the main tune; B a contrasting tune that ends open on G and leads
	// back to A.
	enum class EAcMainThemePart : uint8
	{
		Intro, SoftA, FullA, SoftB, FullB, DescantA, InterludeA
	};

	struct FAcMainThemeStatement
	{
		EAcMainThemePart Part = EAcMainThemePart::SoftA;
		float Energy = 1.0f;
	};
}

static constexpr FAcMainThemeStatement AcMainThemePlan[12] =
{
	{EAcMainThemePart::Intro, 0.85f},
	{EAcMainThemePart::SoftA, 0.88f},
	{EAcMainThemePart::FullA, 1.00f},
	{EAcMainThemePart::SoftB, 0.90f},
	{EAcMainThemePart::FullB, 1.00f},
	{EAcMainThemePart::DescantA, 1.00f},
	{EAcMainThemePart::InterludeA, 0.80f},
	{EAcMainThemePart::SoftA, 0.90f},
	{EAcMainThemePart::SoftB, 0.92f},
	{EAcMainThemePart::FullB, 1.00f},
	{EAcMainThemePart::FullA, 1.00f},
	{EAcMainThemePart::DescantA, 1.00f}
};

// The A tune over Dm Dm F G | G C C Dm and the B tune over F C G Dm | F C G G, each eight bars of
// eighths, D4 = 12.
static constexpr FAcLandscapeNote AcMainThemeTuneA[] =
{
	{0, 12, 2}, {2, 14, 2}, {4, 15, 2},
	{6, 19, 4}, {10, 17, 2},
	{12, 15, 2}, {14, 17, 2}, {16, 19, 2},
	{18, 21, 6},
	{24, 24, 2}, {26, 22, 2}, {28, 21, 2},
	{30, 19, 4}, {34, 17, 2},
	{36, 15, 2}, {38, 14, 2}, {40, 10, 2},
	{42, 12, 6}
};
static constexpr FAcLandscapeNote AcMainThemeTuneB[] =
{
	{0, 15, 2}, {2, 17, 2}, {4, 19, 2},
	{6, 22, 6},
	{12, 21, 2}, {14, 19, 2}, {16, 21, 2},
	{18, 24, 4}, {22, 22, 2},
	{24, 19, 2}, {26, 22, 2}, {28, 24, 2},
	{30, 24, 6},
	{36, 21, 2}, {38, 19, 2}, {40, 17, 2},
	{42, 21, 6}
};
// The brass answers, in the tunes' held bars. A: a rising G A B D over G into the next phrase, a
// falling A G F E over Dm home to D. B: G A C over C into the next bar, D C B A over G back to A.
static constexpr FAcLandscapeNote AcMainThemeAnswersA[] =
{
	{20, 17, 1}, {21, 19, 1}, {22, 21, 1}, {23, 24, 1},
	{44, 19, 1}, {45, 17, 1}, {46, 15, 1}, {47, 14, 1}
};
static constexpr FAcLandscapeNote AcMainThemeAnswersB[] =
{
	{9, 17, 1}, {10, 19, 1}, {11, 22, 1},
	{44, 24, 1}, {45, 22, 1}, {46, 21, 1}, {47, 19, 1}
};
// The flute's descant over the climactic A: held chord tones high above the violins.
static constexpr FAcLandscapeNote AcMainThemeDescant[] =
{
	{0, 24, 12}, {12, 22, 6}, {18, 24, 12}, {30, 26, 6}, {36, 24, 6}, {42, 24, 6}
};
// Chords: 0 Dm, 1 F, 2 G, 3 C. The guitar's voicing, the trombones' stab and the bass's root and
// fifth for each.
static constexpr int32 AcMainThemeChordsA[8] = {0, 0, 1, 2, 2, 3, 3, 0};
static constexpr int32 AcMainThemeChordsB[8] = {1, 3, 2, 0, 1, 3, 2, 2};
static constexpr int32 AcMainThemeGuitar[4][4] = {{0, 7, 12, 15}, {3, 7, 10, 15}, {5, 9, 12, 17}, {-2, 5, 10, 14}};
static constexpr int32 AcMainThemeStab[4][3] = {{-12, -5, 3}, {-9, -2, 3}, {-7, 0, 5}, {-14, -7, -2}};
static constexpr int32 AcMainThemeBassRoot[4] = {-12, -9, -7, -14};
static constexpr int32 AcMainThemeBassFifth[4] = {-5, -2, 0, -7};
static constexpr float AcMainThemeUnitDb[6] = {0.0f, -3.5f, -1.5f, -3.5f, -1.8f, -3.5f};
static constexpr float AcMainThemePhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// The frame drum on beats 2 and 3 with a pickup, the tambourine on the eighths.
static constexpr float AcMainThemeFrame[6] = {0.0f, 0.0f, 0.6f, 0.0f, 0.7f, 0.35f};
static constexpr float AcMainThemeTambourine[6] = {0.0f, 0.4f, 0.8f, 0.4f, 0.8f, 0.45f};

static bool IsAcMainThemeFull(EAcMainThemePart Part)
{
	return Part == EAcMainThemePart::FullA || Part == EAcMainThemePart::FullB || Part == EAcMainThemePart::DescantA;
}

void FAcMusicRenderer::AddMainThemeScore(uint64 Bar, int32 Unit)
{
	// The two main themes take turns (AcMusicMainThemeDrumsScore.cpp holds the second).
	if (GetForcedVenuePiece() == 0)
	{
		AddMainThemeLongRoad(Bar, Unit);
	}
	else
	{
		AddMainThemeDrums(Bar, Unit);
	}
}

void FAcMusicRenderer::AddMainThemeLongRoad(uint64 Bar, int32 Unit)
{
	const FAcVenuePiece& Piece = AcMainThemePiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	constexpr float DrumSend = 2.5f;
	// About 9 dB above the other scores' level, as the listener asked for the main theme (first 3 dB,
	// then 6 dB more so both main themes sit at a main-title level).
	constexpr float MakeUp = 2.45f;
	const auto Detached = [this](int32 Eighths, float Legato, float Cap)
	{
		return FMath::Min(Eighths * EighthSeconds() * Legato, Eighths >= 6 ? 2.0f * Cap : Cap);
	};

	if (Position.bResting)
	{
		// The tag: two bars after the music, the band landing on C, then D; then the rest.
		const int32 TagBar = Position.PieceBar - Piece.StatementBars * Piece.Statements;
		if (TagBar >= AcMainThemeTagBars || (Unit != 0 && !(TagBar == 0 && (Unit == 2 || Unit == 4))))
		{
			return;
		}
		const int32 Chord = TagBar == 0 ? 3 : 0;
		const float Level = MakeUp * (TagBar == 0 ? 1.0f : 1.15f);
		for (int32 Voice = 0; Voice < 4; ++Voice)
		{
			AddVoice(ETimbre::ClassicalGuitar, AcMainThemeGuitar[Chord][Voice], 0.025f * Level * (Unit == 0 ? 1.0f : 0.65f),
				TagBar == 0 ? 1.2f * EighthSeconds() : 3.0f, -0.35f, true, ELayer::Ambient, 0.012f * Voice);
		}
		if (Unit != 0)
		{
			return;
		}
		AddVoice(ETimbre::ViolinSection, TagBar == 0 ? 10 : 12, 0.10f * Level, TagBar == 0 ? 4.0f * EighthSeconds() : 2.5f, 0.15f, true,
			ELayer::Ambient, 0.0f, 0.03f);
		AddVoice(ETimbre::Horn, TagBar == 0 ? -2 : 0, 0.05f * Level, TagBar == 0 ? 4.0f * EighthSeconds() : 2.5f, -0.20f, true,
			ELayer::Ambient, 0.0f, 0.03f);
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			AddVoice(ETimbre::Trombone, AcMainThemeStab[Chord][Voice], 0.022f * Level, TagBar == 0 ? 0.35f : 2.0f, -0.25f, true,
				ELayer::Ambient, 0.01f * Voice);
		}
		AddVoice(ETimbre::ContrabassPizzicato, AcMainThemeBassRoot[Chord], 0.045f * Level, 2.0f * EighthSeconds(), 0.05f, true);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.035f * Level, 0.8f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		AddVoice(ETimbre::Timpani, 0, 0.045f * Level, 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
		if (TagBar == 1)
		{
			AddVoice(ETimbre::ClashCymbal, 0, 0.012f * Level, 2.0f, 0.30f, false, ELayer::Ambient, 0.0f, 0.0f, FAcMusicPitchWobble{},
				DrumSend);
		}
		return;
	}

	const int32 StatementBar = Position.StatementBar;
	const FAcMainThemeStatement& Plan = AcMainThemePlan[FMath::Clamp(Position.Statement, 0, Piece.Statements - 1)];
	const EAcMainThemePart Part = Plan.Part;
	const bool bLast = Position.Statement >= Piece.Statements - 1;
	const EAcMainThemePart NextPart = bLast ? EAcMainThemePart::FullA : AcMainThemePlan[Position.Statement + 1].Part;
	const bool bB = Part == EAcMainThemePart::SoftB || Part == EAcMainThemePart::FullB;
	const bool bFull = IsAcMainThemeFull(Part);
	const bool bInterlude = Part == EAcMainThemePart::InterludeA;
	// The last bar of a statement drives into a full one (or into the tag).
	const bool bFill = StatementBar == 7 && (IsAcMainThemeFull(NextPart) || bLast);
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(AcMainThemeUnitDb, AcMainThemePhraseDb, AtUnit, StatementBar, Piece.StatementBars)
			+ AccentDb) / 20.0f) * Plan.Energy * MakeUp;
	};
	const int32 TuneStep = StatementBar * 6 + Unit;

	// The tune.
	if (Part == EAcMainThemePart::Intro)
	{
		// The introduction: four bars of the band, then the brass announcing the tune's first half.
		if (StatementBar >= 4)
		{
			const int32 FanfareStep = (StatementBar - 4) * 6 + Unit;
			for (const FAcLandscapeNote& Note : AcMainThemeTuneA)
			{
				if (Note.Step == FanfareStep && Note.Step < 24)
				{
					const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
					AddVoice(ETimbre::TrumpetSustain, Note.Semitones, 0.050f * Level(Unit, 0.0f) * Touch.Lift,
						Detached(Note.Eighths, 0.8f, 0.6f), 0.20f, true, ELayer::Ambient, Touch.LateSeconds);
					AddVoice(ETimbre::Horn, Note.Semitones - 12, 0.040f * Level(Unit, 0.0f) * Touch.Lift, Detached(Note.Eighths, 0.8f, 0.6f),
						-0.20f, true, ELayer::Ambient, Touch.LateSeconds);
				}
			}
		}
	}
	else
	{
		for (const FAcLandscapeNote& Note : bB ? TConstArrayView<FAcLandscapeNote>(AcMainThemeTuneB)
			: TConstArrayView<FAcLandscapeNote>(AcMainThemeTuneA))
		{
			if (Note.Step != TuneStep)
			{
				continue;
			}
			const float Accent = Note.Semitones >= 21 ? 1.5f : 0.0f;
			if (Part == EAcMainThemePart::SoftA)
			{
				// The plain violin, detached, with a strumstick doubling it.
				const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
				AddVoice(ETimbre::Violin, Note.Semitones, 0.090f * Level(Unit, Accent) * Touch.Lift, Detached(Note.Eighths, 0.75f, 0.55f),
					0.15f, true, ELayer::Ambient, Touch.LateSeconds, 0.02f);
				AddVoice(ETimbre::Strumstick, Note.Semitones, 0.040f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds() * 0.9f,
					-0.25f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			else if (bInterlude)
			{
				const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
				AddVoice(ETimbre::Strumstick, Note.Semitones, 0.075f * Level(Unit, Accent) * Touch.Lift, Note.Eighths * EighthSeconds() * 0.9f,
					-0.10f, true, ELayer::Ambient, Touch.LateSeconds);
			}
			else if (Part == EAcMainThemePart::SoftB)
			{
				// The horn sings the B tune.
				const FHumanTouch Touch = GetHumanTouch(2, 0.012f, 0.08f);
				AddVoice(ETimbre::Horn, Note.Semitones - 12, 0.085f * Level(Unit, Accent) * Touch.Lift, Detached(Note.Eighths, 0.85f, 0.9f),
					-0.10f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
			}
			else
			{
				// The violin section sings, the horn doubling an octave below.
				const FHumanTouch Touch = GetHumanTouch(2, 0.010f, 0.08f);
				AddVoice(ETimbre::ViolinSection, Note.Semitones, 0.090f * Level(Unit, Accent) * Touch.Lift,
					Detached(Note.Eighths, 0.85f, 0.9f), 0.15f, true, ELayer::Ambient, Touch.LateSeconds, 0.04f);
				AddVoice(ETimbre::Horn, Note.Semitones - 12, 0.045f * Level(Unit, Accent) * Touch.Lift, Detached(Note.Eighths, 0.85f, 0.9f),
					-0.20f, true, ELayer::Ambient, Touch.LateSeconds, 0.03f);
			}
			break;
		}
		// The brass answers in the held bars: light in the soft statements, with trombones in the full.
		if (!bInterlude)
		{
			for (const FAcLandscapeNote& Note : bB ? TConstArrayView<FAcLandscapeNote>(AcMainThemeAnswersB)
				: TConstArrayView<FAcLandscapeNote>(AcMainThemeAnswersA))
			{
				if (Note.Step != TuneStep)
				{
					continue;
				}
				const float Weight = bFull ? 1.0f : 0.7f;
				const float Seconds = FMath::Min(EighthSeconds() * 0.7f, 0.3f);
				const FHumanTouch Touch = GetHumanTouch(3, 0.006f, 0.08f);
				AddVoice(ETimbre::TrumpetSustain, Note.Semitones, 0.050f * Weight * Level(Unit, 0.0f) * Touch.Lift, Seconds, 0.20f, true,
					ELayer::Ambient, Touch.LateSeconds);
				if (Part != EAcMainThemePart::SoftB)
				{
					AddVoice(ETimbre::Horn, Note.Semitones - 12, 0.035f * Weight * Level(Unit, 0.0f) * Touch.Lift, Seconds, -0.15f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
				if (bFull)
				{
					AddVoice(ETimbre::Trombone, Note.Semitones - 24, 0.030f * Level(Unit, 0.0f) * Touch.Lift, Seconds, -0.30f, true,
						ELayer::Ambient, Touch.LateSeconds);
				}
				break;
			}
		}
		// The flute's descant over the climax.
		if (Part == EAcMainThemePart::DescantA)
		{
			for (const FAcLandscapeNote& Note : AcMainThemeDescant)
			{
				if (Note.Step == TuneStep)
				{
					AddVoice(ETimbre::FluteVibrato, Note.Semitones, 0.035f * Level(Unit, 0.0f), Note.Eighths * EighthSeconds() * 0.92f, 0.35f,
						true, ELayer::Ambient, 0.0f, 0.15f);
				}
			}
		}
	}

	// The band: the guitar on every beat and the pizzicato bass, root on 1 and fifth on 3.
	const int32 Chord = bB ? AcMainThemeChordsB[StatementBar] : AcMainThemeChordsA[StatementBar];
	if (Unit % 2 == 0)
	{
		const float Weight = (Unit == 0 ? 0.9f : 0.65f) * (bInterlude ? 0.75f : 1.0f);
		for (int32 Voice = 0; Voice < 4; ++Voice)
		{
			const FHumanTouch Touch = GetHumanTouch(4 + Voice, 0.004f, 0.10f);
			AddVoice(ETimbre::ClassicalGuitar, AcMainThemeGuitar[Chord][Voice], 0.025f * Weight * Level(Unit, 0.0f) * Touch.Lift,
				1.2f * EighthSeconds(), -0.35f, true, ELayer::Ambient, Touch.LateSeconds + 0.012f * Voice);
		}
	}
	if (Unit == 0 || Unit == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(8, 0.006f, 0.08f);
		AddVoice(ETimbre::ContrabassPizzicato, Unit == 0 ? AcMainThemeBassRoot[Chord] : AcMainThemeBassFifth[Chord],
			0.040f * (Unit == 0 ? 1.0f : 0.6f) * Level(Unit, 0.0f) * Touch.Lift, 2.0f * EighthSeconds(), 0.05f, true, ELayer::Ambient,
			Touch.LateSeconds);
	}
	// Stabs: a short trombone chord opening each four-bar phrase of the soft and full statements.
	if (Unit == 0 && StatementBar % 4 == 0 && !bInterlude && (Part != EAcMainThemePart::Intro || StatementBar == 4))
	{
		const float Weight = bFull ? 1.0f : 0.75f;
		for (int32 Voice = 0; Voice < 3; ++Voice)
		{
			AddVoice(ETimbre::Trombone, AcMainThemeStab[Chord][Voice], 0.022f * Weight * Level(0, 0.0f), 0.35f, -0.25f, true,
				ELayer::Ambient, 0.01f * Voice);
		}
		AddVoice(ETimbre::Timpani, 0, 0.040f * Weight * Level(0, 0.0f), 1.6f, 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}

	// The drums: the giant hand drum on the 1 (not in the interlude), the frame drum on 2 and 3, and
	// in the full statements the tambourine on the eighths and snare ghost notes; a crash launching
	// the full A statements; a snare ruff, a tom fill and a timpani roll driving into them.
	if (Unit == 0 && !bInterlude)
	{
		const FHumanTouch Touch = GetHumanTouch(9, 0.004f, 0.08f);
		AddVoice(ETimbre::GiantHandDrum, 0, 0.030f * Level(0, 0.0f) * Touch.Lift, 0.8f, 0.0f, false, ELayer::Ambient, Touch.LateSeconds,
			0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (AcMainThemeFrame[Unit] > 0.0f && !bFill)
	{
		const FHumanTouch Touch = GetHumanTouch(10, 0.004f, 0.12f);
		AddVoice(ETimbre::FrameDrumSmall, 0, 0.028f * AcMainThemeFrame[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.4f, 0.15f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bFull && AcMainThemeTambourine[Unit] > 0.0f)
	{
		const FHumanTouch Touch = GetHumanTouch(11, 0.004f, 0.15f);
		AddVoice(ETimbre::Tambourine, 0, 0.010f * AcMainThemeTambourine[Unit] * Level(Unit, 0.0f) * Touch.Lift, 0.25f, -0.40f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (bFull && !bFill && (Unit == 3 || Unit == 5))
	{
		const FHumanTouch Touch = GetHumanTouch(12, 0.004f, 0.15f);
		AddVoice(ETimbre::SnareDrum, 0, 0.010f * (Unit == 3 ? 0.8f : 1.0f) * Level(Unit, 0.0f) * Touch.Lift, 0.3f, 0.20f, false,
			ELayer::Ambient, Touch.LateSeconds, 0.0f, FAcMusicPitchWobble{}, DrumSend);
	}
	if (Unit == 0 && StatementBar == 0 && (Part == EAcMainThemePart::FullA || Part == EAcMainThemePart::DescantA))
	{
		AddVoice(ETimbre::ClashCymbal, 0, 0.012f * Level(0, 0.0f), 2.0f, 0.30f, false, ELayer::Ambient, 0.0f, 0.0f,
			FAcMusicPitchWobble{}, DrumSend);
	}
	if (bFill)
	{
		if (Unit == 0 && (NextPart == EAcMainThemePart::FullA || NextPart == EAcMainThemePart::DescantA))
		{
			AddVoice(ETimbre::TimpaniRoll, 0, 0.030f * Level(0, 0.0f), 6.0f * EighthSeconds(), 0.0f, false, ELayer::Ambient, 0.0f, 0.0f,
				FAcMusicPitchWobble{}, DrumSend);
		}
		if (Unit >= 3)
		{
			// The snare ruff doubles up on the last three eighths, growing into the downbeat.
			for (int32 Stroke = 0; Stroke < 2; ++Stroke)
			{
				const float Weight = 0.5f + 0.1f * ((Unit - 3) * 2 + Stroke);
				AddVoice(ETimbre::SnareDrum, 0, 0.016f * Weight * Level(Unit, 0.0f), 0.3f, 0.20f, false, ELayer::Ambient,
					Stroke * EighthSeconds() * 0.5f, 0.0f, FAcMusicPitchWobble{}, DrumSend);
			}
		}
		if (Unit >= 2)
		{
			AddVoice(ETimbre::Tom, 0, 0.026f * (Unit == 3 ? 0.9f : 1.0f) * Level(Unit, 0.0f), 0.6f, -0.10f, false, ELayer::Ambient, 0.0f,
				0.0f, FAcMusicPitchWobble{}, DrumSend);
		}
	}
}
