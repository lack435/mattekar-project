#pragma once

#include "AcMusicParameters.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"

// Landscapes that play three-minute pieces: seven statements back to back, then a rest of
// about ten seconds. The 6/8 landscapes (Grassland, Forest, Highlands, Desert and Snow) use
// sixteen-bar statements; Marsh's 9/8 bars last 3.6 s, so its statements run seven bars
// (25.2 s) and its rest three. The interior scores use the 6/8 shape too.
inline constexpr int32 AcLandscapeStatementBars = 16;
inline constexpr int32 AcLandscapeStatements = 7;
inline constexpr int32 AcLandscapeRestBars = 7;
inline constexpr int32 AcLandscapeMusicBars = AcLandscapeStatementBars * AcLandscapeStatements;
inline constexpr int32 AcLandscapePieceBars = AcLandscapeMusicBars + AcLandscapeRestBars;
inline constexpr int32 AcMarshStatementBars = 7;
inline constexpr int32 AcMarshRestBars = 3;
inline constexpr int32 AcMarshMusicBars = AcMarshStatementBars * AcLandscapeStatements;
inline constexpr int32 AcMarshPieceBars = AcMarshMusicBars + AcMarshRestBars;
// The friendly score moves at dotted-quarter = 108, so its piece runs ten sixteen-bar
// statements (about 178 s) and eight rest bars (about 8.9 s) to keep the three-minute shape.
inline constexpr int32 AcFriendlyStatements = 10;
inline constexpr int32 AcFriendlyRestBars = 8;
inline constexpr int32 AcFriendlyMusicBars = AcLandscapeStatementBars * AcFriendlyStatements;
inline constexpr int32 AcFriendlyPieceBars = AcFriendlyMusicBars + AcFriendlyRestBars;
// The training academy walks in 4/4 at quarter = 96 (a bar of 2.5 s): six twelve-bar statements
// (about 180 s), then four rest bars (10 s).
inline constexpr int32 AcAcademyStatementBars = 12;
inline constexpr int32 AcAcademyStatements = 6;
inline constexpr int32 AcAcademyRestBars = 4;
inline constexpr int32 AcAcademyMusicBars = AcAcademyStatementBars * AcAcademyStatements;

// One composed note: the eighth it starts on within its statement, its pitch
// relative to the root (D by default) and its length in eighths.
struct FAcLandscapeNote
{
	int32 Step = 0;
	int32 Semitones = 0;
	int32 Eighths = 0;
};

// What one statement of a piece does with the theme and how full the ensemble is.
struct FAcLandscapeStatement
{
	// The development answers (rises or turns) instead of repeating the statement.
	bool bAnswer = false;
	// Another voice carries the theme over a light bed.
	bool bInterlude = false;
	// The fuller texture plays from the first bar.
	bool bFull = false;
	// The counter-voice adds a descant over the second passage.
	bool bDescant = false;
	float Energy = 1.0f;
};

// Where a bar falls in its piece.
struct FAcLandscapePosition
{
	uint64 Piece = 0;
	int32 PieceBar = 0;
	int32 Statement = 0;
	int32 StatementBar = 0;
	bool bResting = false;
	bool bClosing = false;
};

inline FAcLandscapePosition GetAcLandscapePosition(uint64 Bar, int32 StatementBars = AcLandscapeStatementBars,
	int32 RestBars = AcLandscapeRestBars, int32 Statements = AcLandscapeStatements)
{
	const int32 MusicBars = StatementBars * Statements;
	const int32 PieceBars = MusicBars + RestBars;
	FAcLandscapePosition Position{};
	Position.Piece = Bar / PieceBars;
	Position.PieceBar = static_cast<int32>(Bar % PieceBars);
	Position.bResting = Position.PieceBar >= MusicBars;
	Position.Statement = Position.bResting ? Statements - 1 : Position.PieceBar / StatementBars;
	Position.StatementBar = Position.PieceBar % StatementBars;
	Position.bClosing = Position.Statement == Statements - 1;
	return Position;
}

// The piece: an opening, an answer, an interlude, a return, a second answer, the climax and
// a closing statement that thins into the rest. Some pieces (PieceVariation's low bit)
// swap the interlude and the return.
inline const FAcLandscapeStatement& GetAcLandscapeStatement(const FAcLandscapePosition& Position, uint32 PieceVariation)
{
	static constexpr FAcLandscapeStatement Plan[AcLandscapeStatements] =
	{
		{false, false, false, false, 0.85f},
		{true, false, false, true, 0.92f},
		{false, true, false, false, 0.78f},
		{false, false, false, true, 0.95f},
		{true, false, true, false, 1.00f},
		{false, false, true, true, 1.00f},
		{true, false, false, false, 0.88f}
	};
	const bool bSwap = (PieceVariation & 1u) != 0 && (Position.Statement == 2 || Position.Statement == 3);
	return Plan[bSwap ? 5 - Position.Statement : Position.Statement];
}

// Whether this statement is the piece's return, wherever the piece puts it: the third
// statement when the interlude and the return swap, else the fourth. A score picks a role
// by this (or by the plan's fields), never by a statement index.
inline bool IsAcLandscapeReturn(const FAcLandscapePosition& Position, uint32 PieceVariation)
{
	return (Position.Statement == 2 || Position.Statement == 3) && !GetAcLandscapeStatement(Position, PieceVariation).bInterlude;
}

// A score's own dynamic shape (Music card 85): the level in dB at each eighth of the bar and at
// each bar of a four-bar phrase. The default is the jig's, measured from the listener's reference
// and approved in the Aluvian tavern (Music card 84): the 1 loudest and the bar sliding down from
// it, each two-bar phrase opening strong and falling away. One shape on every score made them
// feel alike, so a march, a barcarolle or a temple dance carries its own.
struct FAcShapedProfile
{
	float WithinBarDb[6] = {0.0f, -1.5f, -1.8f, -2.4f, -3.0f, -3.2f};
	float PhraseDb[4] = {0.0f, -2.0f, 0.0f, -2.0f};
};

// Shaped dynamics for a sixteen-bar 6/8 statement, in dB at Eighth (0-5) of StatementBar (0-15):
// the profile's bar and phrase, under a section shape every score shares, the first half settled
// and the second lifting and building through its last bars.
inline float GetAcShapedLevelDb(int32 StatementBar, int32 Eighth, const FAcShapedProfile& Profile = FAcShapedProfile{})
{
	const float Section = StatementBar < 8 ? -0.5f : 0.5f + 0.75f * FMath::Max(0, StatementBar - 12);
	return Profile.WithinBarDb[FMath::Clamp(Eighth, 0, 5)] + Profile.PhraseDb[StatementBar % 4] + Section;
}

// The same as a gain, scaled by Depth (1 is the approved "matched" size; the Obsidian Plains'
// slow lament took 1.75), with an accent on top.
inline float GetAcShapedLevel(int32 StatementBar, int32 Eighth, float AccentDb = 0.0f, float Depth = 1.0f,
	const FAcShapedProfile& Profile = FAcShapedProfile{})
{
	return FMath::Pow(10.0f, (Depth * GetAcShapedLevelDb(StatementBar, Eighth, Profile) + AccentDb) / 20.0f);
}

// A named region's themes (Music card 83): its approved theme and two approved alternates on
// the same palette, one theme a piece.
inline constexpr int32 AcRegionThemes = 3;
// The most tracks a rotating score takes turns between: Forest's five tracks.
inline constexpr int32 AcMaxRotationTracks = 5;

// One round of a theme bag of Count (2 to AcMaxRotationTracks) themes: every theme in a shuffled
// order from the seed.
inline void GetAcThemeRound(uint32 Seed, uint64 Round, int32 Count, int32 (&OutOrder)[AcMaxRotationTracks])
{
	uint32 Shuffle = Seed * 0x9e3779b9u ^ (static_cast<uint32>(Round) + 0x632be5abu);
	Shuffle ^= Shuffle >> 16;
	Shuffle *= 0x7feb352du;
	Shuffle ^= Shuffle >> 15;
	Shuffle *= 0x846ca68bu;
	Shuffle ^= Shuffle >> 16;
	uint32 Extra = Shuffle ^ 0x85ebca6bu;
	Extra ^= Extra >> 16;
	Extra *= 0xc2b2ae35u;
	Extra ^= Extra >> 16;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		OutOrder[Index] = Index;
	}
	for (int32 Index = Count - 1; Index > 0; --Index)
	{
		const uint32 Draw = Index < 4 ? (Shuffle >> (8 * Index)) : (Extra >> (8 * (Index - 4)));
		const int32 Pick = static_cast<int32>((Draw & 0xffu) % static_cast<uint32>(Index + 1));
		const int32 Held = OutOrder[Index];
		OutOrder[Index] = OutOrder[Pick];
		OutOrder[Pick] = Held;
	}
}

// The theme Piece plays in a bag of Count themes. Consecutive pieces go round the themes like the
// danger bag: each round of Count pieces plays every theme once in a seeded order, and a round
// that would open on the theme the last round closed on plays its first two the other way round,
// so no theme plays twice in a row. That swap never moves a round's last theme, so the rule
// needs only this round and the one before: a piece's theme follows from its index and the seed.
inline int32 GetAcThemeTurn(uint64 Piece, uint32 Seed, int32 Count)
{
	const uint64 Round = Piece / Count;
	int32 Order[AcMaxRotationTracks]{};
	GetAcThemeRound(Seed, Round, Count, Order);
	if (Round > 0)
	{
		int32 Previous[AcMaxRotationTracks]{};
		GetAcThemeRound(Seed, Round - 1, Count, Previous);
		if (Order[0] == Previous[Count - 1])
		{
			const int32 Held = Order[0];
			Order[0] = Order[1];
			Order[1] = Held;
		}
	}
	return Order[Piece % Count];
}

// The theme a named region's piece plays: a bag of its three themes.
inline int32 GetAcRegionTheme(uint64 Piece, uint32 Seed)
{
	return GetAcThemeTurn(Piece, Seed, AcRegionThemes);
}

// A rotating score's tracks (Music card 104): an approved score and its alternate tracks of the
// same land (two alternates for Grassland and Highlands, four for Forest, plus the three-track
// interior/region and four-track Citadel and town rotations) with an energy and character of their
// own. A piece plays one track, and pieces take turns like a named region's themes (GetAcRegionTheme).
// Each track keeps its own grid, tempo and key, as a venue's pieces do, so its piece still runs
// about three minutes with about ten seconds of rest. Scores are written in D; RootOffset is the
// key a track sounds in.
// UnitsPerBar is the grid a bar steps: six for 6/8 and 3/4, eight for 4/4 in eighths or 2/4 in
// sixteenths, seven for 7/8.
struct FAcLandscapeTrack
{
	int32 UnitsPerMinute = 240;
	int32 UnitsPerBeat = 3;
	int32 MeterNumerator = 6;
	int32 MeterDenominator = 8;
	int32 StatementBars = AcLandscapeStatementBars;
	int32 Statements = AcLandscapeStatements;
	int32 RestBars = AcLandscapeRestBars;
	int32 RootOffset = 0;
	int32 UnitsPerBar = 6;
};

// How long a track's piece lasts, its rest included, in bars and in seconds.
inline int32 GetAcTrackPieceBars(const FAcLandscapeTrack& Track)
{
	return Track.StatementBars * Track.Statements + Track.RestBars;
}

inline float GetAcTrackPieceSeconds(const FAcLandscapeTrack& Track)
{
	return GetAcTrackPieceBars(Track) * Track.UnitsPerBar * 60.0f / Track.UnitsPerMinute;
}

// The approved scores' shape: 6/8 at dotted-quarter = 80, seven sixteen-bar statements.
inline constexpr FAcLandscapeTrack AcApprovedLandscapeTrack{};
// Grassland's "Long grass": a slow air in 3/4 at quarter = 69, eight eight-bar statements (about
// 167 s) and four rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcGrasslandLongGrassTrack{138, 2, 3, 4, 8, 8, 4, 0};
// Grassland's "Drover's way": 6/8 at dotted-quarter = 96, eight sixteen-bar statements (160 s) and
// eight rest bars (10 s).
inline constexpr FAcLandscapeTrack AcGrasslandDroversWayTrack{288, 3, 6, 8, 16, 8, 8, 0};
// Highlands' "Cairn": G Dorian (a fourth above D), 6/8 at dotted-quarter = 56, ten eight-bar
// statements (about 171 s) and five rest bars (about 11 s).
inline constexpr FAcLandscapeTrack AcHighlandsCairnTrack{168, 3, 6, 8, 8, 10, 5, 5};
// Highlands' "Ridge march": 6/8 at dotted-quarter = 92, eight sixteen-bar statements (about 167 s)
// and eight rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcHighlandsRidgeMarchTrack{276, 3, 6, 8, 16, 8, 8, 0};
// Forest's four alternate tracks joining "Under the canopy" for a five-track conifer rotation:
// "Overcast pines": G Dorian (a fourth above D), 3/4 at quarter = 60, five twelve-bar statements
// (180 s) and three rest bars (9 s).
inline constexpr FAcLandscapeTrack AcForestOvercastPinesTrack{120, 2, 3, 4, 12, 5, 3, 5, 6};
// "Quiet spire": D Aeolian, 4/4 at quarter = 62, four ten-bar statements (about 155 s) and three
// rest bars (about 12 s).
inline constexpr FAcLandscapeTrack AcForestQuietSpireTrack{124, 2, 4, 4, 10, 4, 3, 0, 8};
// "Deepwood stride": D Dorian, 4/4 at quarter = 104, five sixteen-bar statements (about 185 s)
// and four rest bars (about 9 s).
inline constexpr FAcLandscapeTrack AcForestDeepwoodStrideTrack{208, 2, 4, 4, 16, 5, 4, 0, 8};
// "Pine ridge": D Dorian, 6/8 at dotted-quarter = 96, six twenty-four-bar statements (180 s) and
// eight rest bars (10 s).
inline constexpr FAcLandscapeTrack AcForestPineRidgeTrack{288, 3, 6, 8, 24, 6, 8, 0, 6};

// How many tracks a biome's pieces take turns between: five for Forest, three for Grassland and
// Highlands (the approved score first), one elsewhere.
inline int32 GetAcLandscapeTrackCount(EAcMusicBiome Biome)
{
	return Biome == EAcMusicBiome::Forest ? 5
		: (Biome == EAcMusicBiome::Grassland || Biome == EAcMusicBiome::Highlands) ? AcRegionThemes : 1;
}

inline const FAcLandscapeTrack& GetAcLandscapeTrack(EAcMusicBiome Biome, int32 Track)
{
	if (Biome == EAcMusicBiome::Grassland)
	{
		return Track == 1 ? AcGrasslandLongGrassTrack : Track == 2 ? AcGrasslandDroversWayTrack : AcApprovedLandscapeTrack;
	}
	if (Biome == EAcMusicBiome::Highlands)
	{
		return Track == 1 ? AcHighlandsCairnTrack : Track == 2 ? AcHighlandsRidgeMarchTrack : AcApprovedLandscapeTrack;
	}
	if (Biome == EAcMusicBiome::Forest)
	{
		return Track == 1 ? AcForestOvercastPinesTrack : Track == 2 ? AcForestQuietSpireTrack
			: Track == 3 ? AcForestDeepwoodStrideTrack : Track == 4 ? AcForestPineRidgeTrack : AcApprovedLandscapeTrack;
	}
	return AcApprovedLandscapeTrack;
}

// The interior scores' tracks (Music card 105), on the same rotation: the generic dungeon's "Stone
// below" and the hive's "Resin dark", each with a stiller and a busier track of its own.
// Stone below's "Sunken hall": 3/4 at quarter = 56, four fourteen-bar statements (180 s) and three
// rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcStoneSunkenHallTrack{112, 2, 3, 4, 14, 4, 3, 0};
// Stone below's "Torchbearers": 6/8 at dotted-quarter = 100, five 26-bar statements (156 s) and
// eight rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcStoneTorchbearersTrack{300, 3, 6, 8, 26, 5, 8, 0};
// Resin dark's "Amber": 6/8 at dotted-quarter = 60, five sixteen-bar statements (160 s) and five
// rest bars (10 s).
inline constexpr FAcLandscapeTrack AcResinAmberTrack{180, 3, 6, 8, 16, 5, 5, 0};
// Resin dark's "Worker lines": 6/8 at dotted-quarter = 96, five 28-bar statements (175 s) and eight
// rest bars (10 s).
inline constexpr FAcLandscapeTrack AcResinWorkerLinesTrack{288, 3, 6, 8, 28, 5, 8, 0};

// The heritage towns' tracks (Music card 109): each town culture's approved theme and three more
// with a new tune and an energy of their own (A calmer, B livelier, C between).
// The approved town themes loop a cycle with its own quiet bars, so their piece is a run of
// cycles with no rest added: Holtburg market's four sixteen-bar cycles in 4/4 at quarter = 96
// (160 s), Market of the dunes' four at quarter = 88 (about 175 s) and Sho courtyard's five
// 24-bar cycles of 6/8 at dotted-quarter = 80 (180 s).
inline constexpr FAcLandscapeTrack AcAluvianMarketTrack{192, 2, 4, 4, 16, 4, 0, 0, 8};
inline constexpr FAcLandscapeTrack AcGharundimMarketTrack{176, 2, 4, 4, 16, 4, 0, 0, 8};
inline constexpr FAcLandscapeTrack AcShoCourtyardTrack{240, 3, 6, 8, 24, 5, 0, 0, 6};
// Aluvian "Lamplight": 4/4 at quarter = 66, six eight-bar statements (about 175 s) and three rest
// bars (about 11 s).
inline constexpr FAcLandscapeTrack AcAluvianLamplightTrack{132, 2, 4, 4, 8, 6, 3, 0, 8};
// Aluvian "Fair Day": 4/4 at quarter = 120, five sixteen-bar statements (160 s) and five rest bars
// (10 s).
inline constexpr FAcLandscapeTrack AcAluvianFairDayTrack{240, 2, 4, 4, 16, 5, 5, 0, 8};
// Aluvian "The Lute-Maker's Walk": 6/8 at dotted-quarter = 80, the landscapes' seven sixteen-bar
// statements and seven rest bars.
inline constexpr FAcLandscapeTrack AcAluvianLuteWalkTrack{240, 3, 6, 8, 16, 7, 7, 0, 6};
// Sho "Still Pond": 4/4 at quarter = 56, five eight-bar statements (about 171 s) and two rest bars
// (about 9 s).
inline constexpr FAcLandscapeTrack AcShoStillPondTrack{112, 2, 4, 4, 8, 5, 2, 0, 8};
// Sho "Rice-Planting Song": 4/4 at quarter = 112, five sixteen-bar statements (about 171 s) and
// four rest bars (about 9 s).
inline constexpr FAcLandscapeTrack AcShoRicePlantingTrack{224, 2, 4, 4, 16, 5, 4, 0, 8};
// Sho "Paper Boats": 3/4 at quarter = 92, five sixteen-bar statements (about 157 s) and five rest
// bars (about 10 s).
inline constexpr FAcLandscapeTrack AcShoPaperBoatsTrack{184, 2, 3, 4, 16, 5, 5, 0, 6};
// Gharu'ndim "Evening Caravanserai": 4/4 at quarter = 66, six eight-bar statements and three rest
// bars, Lamplight's shape.
inline constexpr FAcLandscapeTrack AcGharundimCaravanseraiTrack{132, 2, 4, 4, 8, 6, 3, 0, 8};
// Gharu'ndim "Spice Road": an ayoub in 2/4 at quarter = 132 stepping sixteenths, six 32-bar
// statements (about 175 s) and eleven rest bars (10 s).
inline constexpr FAcLandscapeTrack AcGharundimSpiceRoadTrack{528, 4, 2, 4, 32, 6, 11, 0, 8};
// Gharu'ndim "Courtyard Fountain": 7/8 (3+2+2) at an eighth of about 0.22 s, seven sixteen-bar
// statements (about 174 s) and six rest bars (about 9 s).
inline constexpr FAcLandscapeTrack AcGharundimCourtyardTrack{270, 1, 7, 8, 16, 7, 6, 0, 7};
// The Northern Direlands canyon / wash around Fort Tethana: three Spanish-style tracks taking turns.
// "Redrock Arroyo": 4/4 at quarter = 118 stepping sixteenths, five sixteen-bar statements (about
// 163 s) and five rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcNorthernDirelandsArroyoTrack{472, 4, 4, 4, 16, 5, 5, 0, 16};
// "Tethana Trail": 6/8 with Spanish hemiola at dotted-quarter = 104, six 24-bar statements (about
// 166 s) and nine rest bars (about 10 s).
inline constexpr FAcLandscapeTrack AcNorthernDirelandsTrailTrack{312, 3, 6, 8, 24, 6, 9, 0, 6};
// "Sunbaked Wash": 4/4 at quarter = 104 stepping sixteenths, five sixteen-bar statements (about
// 185 s) and four rest bars (about 9 s).
inline constexpr FAcLandscapeTrack AcNorthernDirelandsWashTrack{416, 4, 4, 4, 16, 5, 4, 0, 16};
// Citadel dungeon rotation: the approved 6/8 trumpet/snare track plus three contrasting fortress tracks.
// Approved Citadel: 6/8 at dotted-quarter = 96, seven twenty-bar statements (175 s) and eight rest bars (10 s).
inline constexpr FAcLandscapeTrack AcCitadelApprovedTrack{288, 3, 6, 8, 20, 7, 8, 0, 6};
// "Torchlit Keep": 3/4 at quarter = 60, five twelve-bar statements (180 s) and three rest bars (9 s).
inline constexpr FAcLandscapeTrack AcCitadelTorchlitKeepTrack{120, 2, 3, 4, 12, 5, 3, 0, 6};
// "Watchman's Vault": 4/4 at quarter = 78, five twelve-bar statements (about 185 s) and three rest bars (9 s).
inline constexpr FAcLandscapeTrack AcCitadelWatchmansVaultTrack{156, 2, 4, 4, 12, 5, 3, 0, 8};
// "Iron Battlements": 4/4 at quarter = 108, five sixteen-bar statements (about 178 s) and four rest bars (9 s).
inline constexpr FAcLandscapeTrack AcCitadelIronBattlementsTrack{216, 2, 4, 4, 16, 5, 4, 0, 8};

// The scores whose pieces take turns between tracks, each with its own place in its pieces.
enum class EAcMusicRotation : int32
{
	Grassland, Highlands, StoneBelow, ResinDark, Aluvian, Sho, Gharundim, NorthernDirelands, Forest, Citadel, Count
};
inline constexpr int32 AcMusicRotations = static_cast<int32>(EAcMusicRotation::Count);

// Entering a dungeon, hive or town starts a piece from its top; an outdoor biome or named region
// resumes its piece where the player left off.
inline bool DoesAcRotationRestartOnEntry(EAcMusicRotation Rotation)
{
	return Rotation == EAcMusicRotation::StoneBelow || Rotation == EAcMusicRotation::ResinDark
		|| Rotation == EAcMusicRotation::Citadel
		|| Rotation == EAcMusicRotation::Aluvian || Rotation == EAcMusicRotation::Sho
		|| Rotation == EAcMusicRotation::Gharundim;
}

// How many tracks a rotation's pieces take turns between: five for Forest, four for Citadel and
// each town culture, else three.
inline int32 GetAcRotationTrackCount(EAcMusicRotation Rotation)
{
	return Rotation == EAcMusicRotation::Forest ? 5
		: (Rotation == EAcMusicRotation::Citadel || Rotation == EAcMusicRotation::Aluvian
			|| Rotation == EAcMusicRotation::Sho || Rotation == EAcMusicRotation::Gharundim)
		? 4 : AcRegionThemes;
}

inline const FAcLandscapeTrack& GetAcRotationTrack(EAcMusicRotation Rotation, int32 Track)
{
	switch (Rotation)
	{
	case EAcMusicRotation::Grassland: return GetAcLandscapeTrack(EAcMusicBiome::Grassland, Track);
	case EAcMusicRotation::Highlands: return GetAcLandscapeTrack(EAcMusicBiome::Highlands, Track);
	case EAcMusicRotation::Forest: return GetAcLandscapeTrack(EAcMusicBiome::Forest, Track);
	case EAcMusicRotation::StoneBelow:
		return Track == 1 ? AcStoneSunkenHallTrack : Track == 2 ? AcStoneTorchbearersTrack : AcApprovedLandscapeTrack;
	case EAcMusicRotation::ResinDark:
		return Track == 1 ? AcResinAmberTrack : Track == 2 ? AcResinWorkerLinesTrack : AcApprovedLandscapeTrack;
	case EAcMusicRotation::Citadel:
		return Track == 1 ? AcCitadelTorchlitKeepTrack : Track == 2 ? AcCitadelWatchmansVaultTrack
			: Track == 3 ? AcCitadelIronBattlementsTrack : AcCitadelApprovedTrack;
	case EAcMusicRotation::Aluvian:
		return Track == 1 ? AcAluvianLamplightTrack : Track == 2 ? AcAluvianFairDayTrack
			: Track == 3 ? AcAluvianLuteWalkTrack : AcAluvianMarketTrack;
	case EAcMusicRotation::Sho:
		return Track == 1 ? AcShoStillPondTrack : Track == 2 ? AcShoRicePlantingTrack
			: Track == 3 ? AcShoPaperBoatsTrack : AcShoCourtyardTrack;
	case EAcMusicRotation::Gharundim:
		return Track == 1 ? AcGharundimCaravanseraiTrack : Track == 2 ? AcGharundimSpiceRoadTrack
			: Track == 3 ? AcGharundimCourtyardTrack : AcGharundimMarketTrack;
	case EAcMusicRotation::NorthernDirelands:
		return Track == 1 ? AcNorthernDirelandsTrailTrack : Track == 2 ? AcNorthernDirelandsWashTrack
			: AcNorthernDirelandsArroyoTrack;
	default: return AcApprovedLandscapeTrack;
	}
}

// The track a rotating score's Piece plays among Count: the named regions' rotation (every track
// once in each round, never one twice in a row), relabelled so a session's first piece in the
// score plays its approved one.
inline int32 GetAcLandscapeTrackTurn(uint64 Piece, uint32 Seed, int32 Count = AcRegionThemes)
{
	return (GetAcThemeTurn(Piece, Seed, Count) - GetAcThemeTurn(0, Seed, Count) + Count) % Count;
}

// A town culture's tracks darken under threat as its approved theme does. Aluvian turns
// Phrygian (E, F-sharp and B fall a semitone, the training academy's rule, so the Mixolydian
// tracks' chords turn minor too); Gharu'ndim lowers only the second; Sho's major pentatonic
// becomes its minor one (F-sharp falls to F, B rises to C).
inline int32 GetAcTownDarkPitch(EAcMusicRegion Region, int32 Semitones, bool bDark)
{
	if (!bDark)
	{
		return Semitones;
	}
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	switch (Region)
	{
	case EAcMusicRegion::Aluvian: return Semitones - (PitchClass == 2 || PitchClass == 4 || PitchClass == 9 ? 1 : 0);
	case EAcMusicRegion::Gharundim: return Semitones - (PitchClass == 2 ? 1 : 0);
	case EAcMusicRegion::Sho: return Semitones + (PitchClass == 4 ? -1 : PitchClass == 9 ? 1 : 0);
	default: return Semitones;
	}
}

// Where a bar falls in a track's piece.
inline FAcLandscapePosition GetAcLandscapeTrackPosition(uint64 Bar, const FAcLandscapeTrack& Track)
{
	return GetAcLandscapePosition(Bar, Track.StatementBars, Track.RestBars, Track.Statements);
}

// A heavy creature (Lugian, Golem, Tusker, Monouga, Ursuin, Mukkir), leading or serving, owns the low register: the
// mountain landscapes (Highlands, Snow) take their low strings out while one is near.
inline bool IsAcMusicHeavyCreatureNear(const FAcMusicParameters& Score)
{
	const auto IsHeavy = [](EAcMusicCreature Creature)
	{
		return Creature == EAcMusicCreature::Lugian || Creature == EAcMusicCreature::Golem || Creature == EAcMusicCreature::Tusker
			|| Creature == EAcMusicCreature::Monouga || Creature == EAcMusicCreature::Ursuin
			|| Creature == EAcMusicCreature::Mukkir || Creature == EAcMusicCreature::Gurog;
	};
	return IsHeavy(Score.Creature) || IsHeavy(Score.Servant);
}

// The triad (root, third, fifth) of a seven-note Scale built on Bass, in semitones from the root.
inline void GetAcLandscapeTriad(const int32 (&Scale)[7], int32 Bass, int32 (&OutTones)[3])
{
	const int32 PitchClass = (Bass % 12 + 12) % 12;
	int32 Index = 0;
	while (Index < 6 && Scale[Index] != PitchClass)
	{
		++Index;
	}
	for (int32 Voice = 0; Voice < 3; ++Voice)
	{
		const int32 Step = Index + 2 * Voice;
		OutTones[Voice] = Bass - PitchClass + Scale[Step % 7] + 12 * (Step / 7);
	}
}

// The tuned mallet tom's own pitch (MIDI): the low tom the region clips retuned bar by bar.
inline constexpr float AcMusicTunedTomMidi = 41.3f;

// The tone a pitched drum plays under a chord, in semitones from RootMidi: the chord tone, in
// whichever octave, nearest the drum's own pitch, so it never rubs against a moving bass and is
// never stretched far from how it was recorded (a triad leaves at most a few semitones).
inline int32 GetAcMusicTunedDrumTone(int32 RootMidi, const int32 (&ChordTones)[3], float NativeMidi)
{
	int32 Best = ChordTones[0];
	float BestDistance = 1000.0f;
	for (const int32 Tone : ChordTones)
	{
		const int32 Candidate = Tone + 12 * FMath::RoundToInt((NativeMidi - (RootMidi + Tone)) / 12.0f);
		const float Distance = FMath::Abs(RootMidi + Candidate - NativeMidi);
		if (Distance < BestDistance)
		{
			Best = Candidate;
			BestDistance = Distance;
		}
	}
	return Best;
}

// Dorian becomes Phrygian under threat: E -> Eb and B -> Bb in every octave.
inline int32 AcLandscapeDarkPitch(int32 Semitones, bool bDark)
{
	const int32 PitchClass = (Semitones % 12 + 12) % 12;
	return Semitones - (bDark && (PitchClass == 2 || PitchClass == 9) ? 1 : 0);
}
