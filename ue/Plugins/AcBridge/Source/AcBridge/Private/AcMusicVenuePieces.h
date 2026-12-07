#pragma once

#include "AcMusicLandscapePiece.h"
#include "AcMusicScoreRouting.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"

// One venue piece's grid, tempo and shape (Music card 84). A venue score is stepped on its own
// grid, a unit at a time (an eighth, or a sixteenth where the groove needs one); the meter and
// tempo it reports count beats of UnitsPerBeat units. Each piece runs its statements back to
// back, about three minutes, then rests about ten seconds.
struct FAcVenuePiece
{
	int32 UnitsPerBar = 6;
	int32 UnitsPerMinute = 360;
	int32 UnitsPerBeat = 3;
	int32 MeterNumerator = 6;
	int32 MeterDenominator = 8;
	int32 StatementBars = AcLandscapeStatementBars;
	int32 Statements = AcFriendlyStatements;
	int32 RestBars = AcFriendlyRestBars;
};

// The Aluvian tavern's jig, 6/8 at dotted-quarter = 120, over the friendly score's piece shape.
inline constexpr FAcVenuePiece AcAluvianTavernPiece{};
// The Gharu'ndim tavern. The coffee house: 4/4 at quarter = 104 on sixteenths, eight-bar
// statements (the tune's A and B parts, four bars each). The dancers' hall: a karsilama in 9/8
// (2+2+2+3) at an eighth of 0.19 s, sixteen-bar statements (A, A again, B, A).
inline constexpr FAcVenuePiece AcGharundimCoffeehousePiece{16, 416, 4, 4, 4, 8, 10, 4};
inline constexpr FAcVenuePiece AcGharundimKarsilamaPiece{9, 316, 2, 9, 8, 16, 7, 6};
// The Sho tavern. The teahouse: 4/4 at quarter = 84 on eighths, eight-bar statements (A, B).
// The festival: 2/4 at quarter = 132 on sixteenths, sixteen-bar statements (A, B).
inline constexpr FAcVenuePiece AcShoTeahousePiece{8, 168, 2, 4, 4, 8, 8, 3};
inline constexpr FAcVenuePiece AcShoFestivalPiece{8, 528, 4, 2, 4, 16, 12, 10};
// The casinos. The gypsy-jazz swing: 4/4 at quarter = 144 on (swung) eighths, sixteen-bar
// statements (A, B). The tango: 4/4 at quarter = 112 on sixteenths, eight-bar statements (A, B).
inline constexpr FAcVenuePiece AcCasinoSwingPiece{8, 288, 2, 4, 4, 16, 7, 6};
inline constexpr FAcVenuePiece AcCasinoTangoPiece{16, 448, 4, 4, 4, 8, 10, 4};
// The meeting halls (Music card 86), civic and ceremonial. Aluvian: an intrada for brass consort,
// 4/4 at quarter = 104 on eighths, eight-bar statements (A, B); a minuet for violin and
// harpsichord, 3/4 at quarter = 104 on eighths, twelve-bar statements (A, B, the close).
inline constexpr FAcVenuePiece AcAluvianIntradaPiece{8, 208, 2, 4, 4, 8, 10, 4};
inline constexpr FAcVenuePiece AcAluvianMinuetPiece{6, 208, 2, 3, 4, 12, 9, 6};
// Gharu'ndim: a court sama'i in 10/8 at an eighth of 0.24 s, eight-bar statements (the hane, the
// teslim); a mehter march, 4/4 at quarter = 92 on eighths, ten-bar statements (A, B).
inline constexpr FAcVenuePiece AcGharundimSamaiPiece{10, 250, 2, 10, 8, 8, 9, 4};
inline constexpr FAcVenuePiece AcGharundimMehterPiece{8, 184, 2, 4, 4, 10, 7, 4};
// Sho: court music after gagaku, 4/4 at quarter = 54 on eighths, eight-bar statements; ritual
// bells, 4/4 at quarter = 60 on eighths, eight-bar statements.
inline constexpr FAcVenuePiece AcShoGagakuPiece{8, 108, 2, 4, 4, 8, 5, 2};
inline constexpr FAcVenuePiece AcShoBellsPiece{8, 120, 2, 4, 4, 8, 6, 2};
// The main theme (Music card 92), "The Long Road": 3/4 at quarter = 138 on eighths, twelve
// eight-bar statements (an introduction, then the A and B tunes in turn), then ten bars after the
// music: a two-bar tag landing C then D, and a rest.
inline constexpr FAcVenuePiece AcMainThemePiece{6, 276, 2, 3, 4, 8, 12, 10};
inline constexpr int32 AcMainThemeTagBars = 2;
// The second main theme, "Drums of the Games": the arena's drum corps as a full piece, 4/4 at
// quarter = 112 on eighths, eight eight-bar statements, then a closing stroke and a rest.
inline constexpr FAcVenuePiece AcMainThemeDrumsPiece{8, 224, 2, 4, 4, 8, 8, 6};
// The Marketplace of Dereth (Music card 88). Crossroads: a walking tune the cultures trade, 6/8
// at dotted-quarter = 96 on eighths, eight-bar statements. Market Day: percussion and a balafon
// hook, 4/4 at quarter = 116 on eighths, eight-bar statements.
inline constexpr FAcVenuePiece AcMarketCrossroadsPiece{6, 288, 3, 6, 8, 8, 12, 5};
inline constexpr FAcVenuePiece AcMarketDayPiece{8, 232, 2, 4, 4, 8, 11, 5};
// The Wedding Hall (Music card 90), both in D major. The voluntary: the organ's tune with handbells
// an octave above and tubular-bell peals, 4/4 at quarter = 112 on eighths, eight-bar statements.
// The bell dance: an oboe's dance tune over pizzicato strings, a running harpsichord and hand chimes,
// 4/4 at quarter = 120 on eighths, eight-bar statements.
inline constexpr FAcVenuePiece AcWeddingVoluntaryPiece{8, 224, 2, 4, 4, 8, 10, 5};
inline constexpr FAcVenuePiece AcWeddingBellDancePiece{8, 240, 2, 4, 4, 8, 11, 5};
// The arenas (Music card 87), three pieces whose statements are the wait before a bout (the bout
// itself plays on its own bars while danger lasts, AcMusicArenaScore.cpp). Champions' fanfare: 4/4 at
// quarter = 100 on eighths, twelve-bar statements (the call, its answer, both). The pit: 6/8 at
// dotted-quarter = 84, eight-bar statements. Drums of the games: 4/4 at quarter = 112 on eighths,
// eight-bar statements.
inline constexpr FAcVenuePiece AcArenaFanfarePiece{8, 200, 2, 4, 4, 12, 6, 4};
inline constexpr FAcVenuePiece AcArenaPitPiece{6, 252, 3, 6, 8, 8, 16, 7};
inline constexpr FAcVenuePiece AcArenaDrumsPiece{8, 224, 2, 4, 4, 8, 10, 5};
// The great libraries (Music card 91), one quiet piece each. Cragstone: solo harpsichord, 3/4 at
// quarter = 84 on eighths, twelve-bar statements. Zaikhal: the ney and the qanun, 4/4 at
// quarter = 66 on eighths, eight-bar statements. Hebian-to: the dan tranh and a flute, 4/4 at
// quarter = 60 on eighths, eight-bar statements.
inline constexpr FAcVenuePiece AcCragstoneLibraryPiece{6, 168, 2, 3, 4, 12, 7, 5};
inline constexpr FAcVenuePiece AcZaikhalLibraryPiece{8, 132, 2, 4, 4, 8, 6, 3};
inline constexpr FAcVenuePiece AcHebiantoLibraryPiece{8, 120, 2, 4, 4, 8, 6, 3};

// How many pieces a venue takes turns with: one for the Aluvian tavern and the libraries, three
// for the arenas, two for the rest (the main theme's two included).
inline int32 GetAcVenuePieceCount(EAcMusicVenue Venue)
{
	return Venue == EAcMusicVenue::None || Venue == EAcMusicVenue::AluvianTavern || Venue == EAcMusicVenue::AluvianLibrary || Venue == EAcMusicVenue::GharundimLibrary || Venue == EAcMusicVenue::ShoLibrary ? 1
		: Venue == EAcMusicVenue::Arena ? 3 : 2;
}

// The venue's piece Piece (0 to its piece count less one).
inline const FAcVenuePiece& GetAcVenuePiece(EAcMusicVenue Venue, int32 Piece)
{
	switch (Venue)
	{
	case EAcMusicVenue::GharundimTavern: return Piece == 0 ? AcGharundimCoffeehousePiece : AcGharundimKarsilamaPiece;
	case EAcMusicVenue::ShoTavern: return Piece == 0 ? AcShoTeahousePiece : AcShoFestivalPiece;
	case EAcMusicVenue::Casino: return Piece == 0 ? AcCasinoSwingPiece : AcCasinoTangoPiece;
	case EAcMusicVenue::AluvianHall: return Piece == 0 ? AcAluvianIntradaPiece : AcAluvianMinuetPiece;
	case EAcMusicVenue::GharundimHall: return Piece == 0 ? AcGharundimSamaiPiece : AcGharundimMehterPiece;
	case EAcMusicVenue::ShoHall: return Piece == 0 ? AcShoGagakuPiece : AcShoBellsPiece;
	case EAcMusicVenue::MainTheme: return Piece == 0 ? AcMainThemePiece : AcMainThemeDrumsPiece;
	case EAcMusicVenue::Marketplace: return Piece == 0 ? AcMarketCrossroadsPiece : AcMarketDayPiece;
	case EAcMusicVenue::WeddingHall: return Piece == 0 ? AcWeddingVoluntaryPiece : AcWeddingBellDancePiece;
	case EAcMusicVenue::Arena: return Piece == 0 ? AcArenaFanfarePiece : Piece == 1 ? AcArenaPitPiece : AcArenaDrumsPiece;
	case EAcMusicVenue::AluvianLibrary: return AcCragstoneLibraryPiece;
	case EAcMusicVenue::GharundimLibrary: return AcZaikhalLibraryPiece;
	case EAcMusicVenue::ShoLibrary: return AcHebiantoLibraryPiece;
	default: return AcAluvianTavernPiece;
	}
}

inline bool HasAcVenueAlternatePiece(EAcMusicVenue Venue)
{
	return GetAcVenuePieceCount(Venue) > 1;
}

// A venue piece's shaped dynamics (Music card 85), in dB: its own bar shape (UnitDb, one entry
// per unit of the bar), its own four-bar phrase (PhraseDb), and the section shape every score
// shares, the first half settled and the second lifting and building through its last bars.
inline float GetAcVenueLevelDb(const float* UnitDb, const float (&PhraseDb)[4], int32 Unit, int32 StatementBar,
	int32 StatementBars)
{
	const float Section = StatementBar < StatementBars / 2 ? -0.5f
		: 0.5f + 0.75f * FMath::Max(0, StatementBar - (StatementBars - 4));
	return UnitDb[Unit] + PhraseDb[StatementBar % 4] + Section;
}

// Where a bar falls in a venue piece.
inline FAcLandscapePosition GetAcVenuePosition(uint64 Bar, const FAcVenuePiece& Piece)
{
	return GetAcLandscapePosition(Bar, Piece.StatementBars, Piece.RestBars, Piece.Statements);
}
