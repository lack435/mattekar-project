#include "AcMusicRenderer.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicVenuePieces.h"

#include "Math/UnrealMathUtility.h"

// The great libraries (Music card 91): Cragstone's (Aluvian), Zaikhal's (Gharu'ndim) and
// Hebian-to's (Sho), each a quiet study piece in its culture's colour for one or two instruments,
// set under the other venues so it stays out of the way. Each is the listener-approved clip
// (out/handoffs/music-2026-10-07-scratch/library_clips.py), written against the default root (D3);
// every other statement varies it lightly so a long visit is not one loop. A venue: no danger.

static constexpr float LibraryClosingFade[4] = {0.85f, 0.72f, 0.62f, 0.55f};
static constexpr float LibraryThreeFourUnitDb[6] = {0.0f, -3.0f, -1.5f, -3.0f, -1.0f, -3.5f};
static constexpr float LibraryFourFourUnitDb[8] = {0.0f, -3.0f, -1.5f, -3.0f, -0.8f, -3.0f, -1.8f, -3.5f};
static constexpr float LibraryPhraseDb[4] = {0.0f, -1.5f, -0.5f, -2.0f};
// Each piece's make-up, matching it to its approved clip's audible level (about -40.5 dBFS, 2 dB
// under the venues).
static constexpr float LibraryCragstoneMakeUp = 1.25f;
static constexpr float LibraryZaikhalMakeUp = 0.69f;
static constexpr float LibraryHebiantoMakeUp = 1.58f;

void FAcMusicRenderer::AddLibraryScore(uint64 Bar, int32 Unit)
{
	switch (GetAcMusicVenue(ScoreParameters))
	{
	case EAcMusicVenue::GharundimLibrary: AddZaikhalLibrary(Bar, Unit); break;
	case EAcMusicVenue::ShoLibrary: AddHebiantoLibrary(Bar, Unit); break;
	default: AddCragstoneLibrary(Bar, Unit); break;
	}
}

// ---- Cragstone: solo harpsichord ---------------------------------------------------------------

// The right hand's tune, twelve bars of eighths in 3/4, D Mixolydian, D4 = 12.
static constexpr FAcLandscapeNote LibraryCragstoneTune[] =
{
	{0, 19, 2}, {2, 21, 1}, {3, 19, 1}, {4, 17, 2},
	{6, 16, 3}, {9, 14, 1}, {10, 16, 2},
	{12, 12, 2}, {14, 14, 1}, {15, 16, 1}, {16, 17, 1}, {17, 19, 1},
	{18, 21, 4}, {22, 19, 2},
	{24, 22, 2}, {26, 21, 1}, {27, 19, 1}, {28, 21, 2},
	{30, 19, 3}, {33, 17, 1}, {34, 16, 2},
	{36, 14, 2}, {38, 17, 2}, {40, 16, 1}, {41, 14, 1},
	{42, 12, 6},
	{48, 24, 2}, {50, 22, 1}, {51, 21, 1}, {52, 19, 2},
	{54, 17, 3}, {57, 16, 1}, {58, 17, 2},
	{60, 19, 2}, {62, 10, 2}, {64, 14, 2},
	{66, 12, 6}
};
// The left hand's root each bar: D D D G C D A D D G C D.
static constexpr int32 LibraryCragstoneRoots[12] = {0, 0, 0, -7, -2, 0, -5, 0, 0, -7, -2, 0};

void FAcMusicRenderer::AddCragstoneLibrary(uint64 Bar, int32 Unit)
{
	// Original study for solo English harpsichord in D Mixolydian, 3/4 at quarter = 84 on eighths.
	// The right hand's tune over a light left hand: the root on the 1, a fifth and an octave
	// answering on 2 and 3, never a bass on every beat. Every other statement lifts the tune an
	// octave and the left hand keeps only its roots.
	const FAcVenuePiece& Piece = AcCragstoneLibraryPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const bool bHigh = Position.Statement % 2 == 1;
	const float Closing = Position.bClosing && StatementBar >= 8 ? LibraryClosingFade[StatementBar - 8] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(LibraryThreeFourUnitDb, LibraryPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Closing * LibraryCragstoneMakeUp;
	};
	const float UnitSeconds = EighthSeconds();
	const int32 Step = StatementBar * 6 + Unit;
	for (const FAcLandscapeNote& Note : LibraryCragstoneTune)
	{
		if (Note.Step == Step)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.08f);
			AddVoice(ETimbre::HarpsichordEnglish, Note.Semitones + (bHigh ? 12 : 0), 0.060f * (bHigh ? 0.8f : 1.0f)
				* Level(Unit, Note.Semitones >= 24 ? 1.5f : 0.0f) * Touch.Lift, Note.Eighths * UnitSeconds * 0.95f, 0.0f, true,
				ELayer::Ambient, Touch.LateSeconds);
			break;
		}
	}
	// The left hand: the root on the 1, the fifth on 2 and the octave on its off-beat; the high
	// statements keep only the root.
	const int32 Root = LibraryCragstoneRoots[StatementBar];
	const bool bRoot = Unit == 0;
	const bool bAnswer = !bHigh && (Unit == 3 || Unit == 4);
	if (bRoot || bAnswer)
	{
		const FHumanTouch Touch = GetHumanTouch(2, 0.006f, 0.08f);
		const int32 Tone = Unit == 0 ? Root : Unit == 3 ? Root + 7 : Root + 12;
		const float Weight = Unit == 0 ? 1.0f : Unit == 3 ? 0.6f : 0.55f;
		AddVoice(ETimbre::HarpsichordEnglish, Tone, 0.065f * Weight * Level(Unit, 0.0f) * Touch.Lift,
			(Unit == 0 ? 2.0f : 1.2f) * UnitSeconds, -0.20f, true, ELayer::Ambient, Touch.LateSeconds);
	}
	// The piece ends on a low D under the last note.
	if (Position.bClosing && StatementBar == Piece.StatementBars - 1 && Unit == 0)
	{
		AddVoice(ETimbre::HarpsichordEnglish, -12, 0.065f * 0.8f * Level(0, 0.0f), 6.0f * UnitSeconds, -0.20f, true);
	}
}

// ---- Zaikhal: the ney and the qanun ------------------------------------------------------------

// The ney's slow song (the bass recorder), eight bars of eighths in 4/4, D Kurd, D4 = 12; the
// qanun's (concert harp's) falling answer in the fifth bar.
static constexpr FAcLandscapeNote LibraryZaikhalSong[] =
{
	{0, 12, 4}, {4, 13, 2}, {6, 15, 2},
	{8, 13, 3}, {11, 12, 1}, {12, 10, 4},
	{16, 12, 2}, {18, 15, 2}, {20, 17, 2}, {22, 19, 2},
	{24, 17, 3}, {27, 15, 1}, {28, 13, 4},
	{40, 19, 3}, {43, 20, 1}, {44, 19, 2}, {46, 17, 2},
	{48, 15, 2}, {50, 13, 2}, {52, 15, 1}, {53, 13, 1}, {54, 12, 2},
	{56, 12, 8}
};
static constexpr int32 LibraryZaikhalRun[8] = {19, 17, 15, 13, 12, 10, 8, 7};

void FAcMusicRenderer::AddZaikhalLibrary(uint64 Bar, int32 Unit)
{
	// Original song in D Kurd, 4/4 at quarter = 66 on eighths: the bass recorder as the ney, the
	// concert harp as the qanun plucking D and A on each bar and answering the first phrase with a
	// falling run. Every other statement the qanun plucks the song's first phrase itself and the ney
	// waits for the second.
	const FAcVenuePiece& Piece = AcZaikhalLibraryPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const bool bQanunLeads = Position.Statement % 2 == 1;
	const float Closing = Position.bClosing && StatementBar >= 4 ? LibraryClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit)
	{
		return FMath::Pow(10.0f, GetAcVenueLevelDb(LibraryFourFourUnitDb, LibraryPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) / 20.0f) * Closing * LibraryZaikhalMakeUp;
	};
	const float UnitSeconds = EighthSeconds();
	const int32 Step = StatementBar * 8 + Unit;
	for (const FAcLandscapeNote& Note : LibraryZaikhalSong)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		if (bQanunLeads && StatementBar < 4)
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.006f, 0.08f);
			AddVoice(ETimbre::ConcertHarp, Note.Semitones, 0.050f * 0.7f * Level(Unit) * Touch.Lift, Note.Eighths * UnitSeconds * 1.2f,
				0.25f, true, ELayer::Ambient, Touch.LateSeconds);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.06f);
			const float Seconds = FMath::Min(Note.Eighths * UnitSeconds * 0.92f, 2.4f * (Note.Eighths >= 6 ? 2.0f : 1.0f));
			AddVoice(ETimbre::BassRecorder, Note.Semitones, 0.060f * Level(Unit) * Touch.Lift, Seconds, 0.0f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.06f);
		}
		break;
	}
	if (StatementBar == 4)
	{
		const FHumanTouch Touch = GetHumanTouch(2, 0.005f, 0.10f);
		AddVoice(ETimbre::ConcertHarp, LibraryZaikhalRun[Unit], 0.050f * 0.7f * Level(Unit) * Touch.Lift, 1.2f * UnitSeconds, 0.25f, true,
			ELayer::Ambient, Touch.LateSeconds);
	}
	// The qanun's D and A on each bar; the piece ends on a low D.
	if (Unit == 0)
	{
		const bool bLast = Position.bClosing && StatementBar == Piece.StatementBars - 1;
		AddVoice(ETimbre::ConcertHarp, 0, 0.026f * Level(0), 8.0f * UnitSeconds * 0.9f, -0.15f, true);
		AddVoice(ETimbre::ConcertHarp, 7, 0.026f * 0.7f * Level(0), 8.0f * UnitSeconds * 0.9f, -0.15f, true, ELayer::Ambient, 0.03f);
		if (bLast)
		{
			AddVoice(ETimbre::ConcertHarp, -12, 0.026f * 0.9f * Level(0), 8.0f * UnitSeconds, -0.15f, true);
		}
	}
}

// ---- Hebian-to: the dan tranh and a flute ------------------------------------------------------

// The zither's melody, eight bars of eighths in 4/4, D yu (D F G A C), D4 = 12, its long notes
// pressed up into place; the flute's answer in bars 4-5.
static constexpr FAcLandscapeNote LibraryHebiantoZither[] =
{
	{0, 19, 2}, {2, 22, 1}, {3, 19, 1}, {4, 17, 4},
	{8, 15, 2}, {10, 17, 2}, {12, 19, 4},
	{16, 22, 2}, {18, 24, 2}, {20, 22, 1}, {21, 19, 1}, {22, 17, 2},
	{24, 19, 8},
	{48, 12, 2}, {50, 15, 2}, {52, 17, 2}, {54, 19, 2},
	{56, 17, 2}, {58, 15, 2}, {60, 12, 4}
};
static constexpr FAcLandscapeNote LibraryHebiantoAnswer[] = {{32, 24, 4}, {36, 22, 2}, {38, 19, 2}, {40, 17, 6}, {46, 15, 2}};

void FAcMusicRenderer::AddHebiantoLibrary(uint64 Bar, int32 Unit)
{
	// Original melody for the dan tranh in D yu, 4/4 at quarter = 60 on eighths: a long note now and
	// then pressed up a semitone into place, a low D plucked on the bars around the answer. A concert
	// flute answers once in the middle; every other statement the zither plays the answer itself.
	const FAcVenuePiece& Piece = AcHebiantoLibraryPiece;
	const FAcLandscapePosition Position = GetAcVenuePosition(Bar, Piece);
	if (Position.bResting)
	{
		return;
	}
	const int32 StatementBar = Position.StatementBar;
	const bool bZitherAnswers = Position.Statement % 2 == 1;
	const float Closing = Position.bClosing && StatementBar >= 4 ? LibraryClosingFade[StatementBar - 4] : 1.0f;
	const auto Level = [&](int32 AtUnit, float AccentDb)
	{
		return FMath::Pow(10.0f, (GetAcVenueLevelDb(LibraryFourFourUnitDb, LibraryPhraseDb, AtUnit, StatementBar,
			Piece.StatementBars) + AccentDb) / 20.0f) * Closing * LibraryHebiantoMakeUp;
	};
	const float UnitSeconds = EighthSeconds();
	FAcMusicPitchWobble Press{};
	Press.ScoopCents = -100.0f;
	Press.ScoopSeconds = 0.11f;
	const int32 Step = StatementBar * 8 + Unit;
	const auto Zither = [&](const FAcLandscapeNote& Note)
	{
		const FHumanTouch Touch = GetHumanTouch(1, 0.008f, 0.08f);
		AddVoice(ETimbre::DanTranh, Note.Semitones, 0.060f * Level(Unit, Note.Semitones >= 24 ? 1.5f : 0.0f) * Touch.Lift,
			Note.Eighths * UnitSeconds, 0.0f, true, ELayer::Ambient, Touch.LateSeconds, 0.0f,
			Note.Eighths >= 4 ? Press : FAcMusicPitchWobble{});
	};
	for (const FAcLandscapeNote& Note : LibraryHebiantoZither)
	{
		if (Note.Step == Step)
		{
			Zither(Note);
			break;
		}
	}
	for (const FAcLandscapeNote& Note : LibraryHebiantoAnswer)
	{
		if (Note.Step != Step)
		{
			continue;
		}
		if (bZitherAnswers)
		{
			Zither(Note);
		}
		else
		{
			const FHumanTouch Touch = GetHumanTouch(2, 0.008f, 0.06f);
			AddVoice(ETimbre::ConcertFlute, Note.Semitones, 0.060f * 0.45f * Level(Unit, 0.0f) * Touch.Lift,
				FMath::Min(Note.Eighths * UnitSeconds * 0.9f, 2.0f * (Note.Eighths >= 6 ? 2.0f : 1.0f)), 0.25f, true, ELayer::Ambient,
				Touch.LateSeconds, 0.08f);
		}
		break;
	}
	// The low D on the bars around the answer.
	if (Unit == 0 && (StatementBar < 4 || StatementBar >= 6))
	{
		AddVoice(ETimbre::DanTranh, 0, 0.040f * Level(0, 0.0f), 8.0f * UnitSeconds * 0.8f, -0.20f, true);
	}
}
