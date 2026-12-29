#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicResidentTable.h"
#include "AcMusicSampleBank.h"
#include "AcMusicStream.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicVenuePieces.h"
#include "AcMusicDungeonPiece.h"

#include "Containers/ArrayView.h"

#include "Math/UnrealMathUtility.h"

namespace
{
	// One score's meter, tempo and phrase plan, in bars: passage, development and release
	// end at these bars, and the rest runs to the end of the cycle.
	struct FAcMusicMeter
	{
		int32 EighthsPerBar = 6;
		int32 EighthsPerMinute = 240;
		int32 PassageEnd = 4;
		int32 DevelopmentEnd = 12;
		int32 ReleaseEnd = 16;
		int32 CycleEnd = 24;
		// The reported meter and tempo, for a score stepped on another grid than eighths (a
		// venue's); 0 derives them from EighthsPerBar as before.
		int32 UnitsPerBeat = 0;
		int32 MeterNumerator = 0;
		int32 MeterDenominator = 0;
	};
}

static int32 GetInteriorScore(const FAcMusicParameters& Score);

// Which rotation (EAcMusicRotation) Score's pieces take turns in, or -1 when they don't: Grassland,
// Highlands, Forest, Desert, Snow and Marsh (Music card 104), the Northern Direlands canyon,
// Citadel, Cavern, Delve, Ancient, the generic dungeon and the hive (Music card 105), and the
// three town cultures (Music card 109).
static int32 GetMusicRotation(const FAcMusicParameters& Score)
{
	const EAcMusicScoreSource Source = ResolveAcMusicScoreSource(Score);
	if (Source == EAcMusicScoreSource::Interior)
	{
		if (Score.bMainTheme)
		{
			return -1;
		}
		if (Score.Interior == EAcMusicInterior::Citadel)
		{
			return static_cast<int32>(EAcMusicRotation::Citadel);
		}
		if (Score.Interior == EAcMusicInterior::Cavern)
		{
			return static_cast<int32>(EAcMusicRotation::Cavern);
		}
		if (Score.Interior == EAcMusicInterior::Delve)
		{
			return static_cast<int32>(EAcMusicRotation::Delve);
		}
		if (Score.Interior == EAcMusicInterior::Ancient)
		{
			return static_cast<int32>(EAcMusicRotation::Ancient);
		}
		const int32 Interior = GetInteriorScore(Score);
		return Interior == 0 ? static_cast<int32>(EAcMusicRotation::StoneBelow)
			: Interior == 1 ? static_cast<int32>(EAcMusicRotation::ResinDark) : -1;
	}
	if (Source == EAcMusicScoreSource::Town)
	{
		return static_cast<int32>(Score.Region == EAcMusicRegion::Aluvian ? EAcMusicRotation::Aluvian
			: Score.Region == EAcMusicRegion::Sho ? EAcMusicRotation::Sho : EAcMusicRotation::Gharundim);
	}
	if (Source == EAcMusicScoreSource::NamedRegion && Score.NamedRegion == EAcMusicNamedRegion::NorthernDirelands)
	{
		return static_cast<int32>(EAcMusicRotation::NorthernDirelands);
	}
	if (Source != EAcMusicScoreSource::Biome || GetAcLandscapeTrackCount(Score.Biome) < 2)
	{
		return -1;
	}
	return static_cast<int32>(Score.Biome == EAcMusicBiome::Grassland ? EAcMusicRotation::Grassland
		: Score.Biome == EAcMusicBiome::Forest ? EAcMusicRotation::Forest
		: Score.Biome == EAcMusicBiome::Desert ? EAcMusicRotation::Desert
		: Score.Biome == EAcMusicBiome::Snow ? EAcMusicRotation::Snow
		: Score.Biome == EAcMusicBiome::Marsh ? EAcMusicRotation::Marsh : EAcMusicRotation::Highlands);
}

static FAcMusicMeter GetMusicMeter(const FAcMusicParameters& Score, int32 VenuePiece, int32 LandscapeTrack)
{
	// Holtburg walks in 4/4 at quarter = 96 and Gharu'ndim towns at 88, over sixteen bars.
	// Marsh rocks in 9/8 at dotted-quarter = 50 through a three-minute piece of seven-bar
	// statements. The other landscapes, the named regions and the interiors play three-minute
	// 6/8 pieces; the rest (Sho) keeps 6/8 at dotted-quarter = 80 over twenty-four bars.
	const EAcMusicScoreSource Source = ResolveAcMusicScoreSource(Score);
	if (Source == EAcMusicScoreSource::Interior && !Score.bMainTheme && HasAcMusicDungeonClassScore(Score.Interior)
		&& LandscapeTrack == 0)
	{
		const int32 Statements = GetAcDungeonStatements(Score.Interior);
		const int32 MusicBars = AcDungeonStatementBars * Statements;
		return {6, Score.Interior == EAcMusicInterior::Sewer ? 252 : 288,
			AcDungeonStatementBars, MusicBars - 2 * AcDungeonStatementBars, MusicBars,
			MusicBars + GetAcDungeonRestBars(Score.Interior)};
	}
	if (Source == EAcMusicScoreSource::Town && LandscapeTrack == 0)
	{
		// A town's approved theme keeps its own loop and its quiet bars; its other tracks play
		// their own grid below, like any rotating score's (Music card 109).
		if (Score.Region == EAcMusicRegion::Aluvian || Score.Region == EAcMusicRegion::Gharundim)
		{
			return {8, Score.Region == EAcMusicRegion::Aluvian ? 192 : 176, 2, 10, 12, 16};
		}
		return {};
	}
	if (Source == EAcMusicScoreSource::Biome && Score.Biome == EAcMusicBiome::Marsh && LandscapeTrack == 0)
	{
		return {9, 150, AcMarshStatementBars, AcMarshStatementBars * 5, AcMarshMusicBars, AcMarshPieceBars};
	}
	// A venue plays its piece's own grid and tempo (AcMusicVenuePieces.h); the other friendly
	// interiors bustle at dotted-quarter = 108.
	// The training academy sets out in 4/4 at quarter = 96 (AcMusicAcademyScore.cpp).
	if (Source == EAcMusicScoreSource::Interior && Score.Interior == EAcMusicInterior::Academy)
	{
		return {8, 192, AcAcademyStatementBars, AcAcademyMusicBars - 2 * AcAcademyStatementBars, AcAcademyMusicBars,
			AcAcademyMusicBars + AcAcademyRestBars};
	}
	const EAcMusicVenue Venue = GetAcMusicVenue(Score);
	if (Venue != EAcMusicVenue::None)
	{
		const FAcVenuePiece& Piece = GetAcVenuePiece(Venue, VenuePiece);
		const int32 MusicBars = Piece.StatementBars * Piece.Statements;
		return {Piece.UnitsPerBar, Piece.UnitsPerMinute, Piece.StatementBars, MusicBars - 2 * Piece.StatementBars, MusicBars,
			MusicBars + Piece.RestBars, Piece.UnitsPerBeat, Piece.MeterNumerator, Piece.MeterDenominator};
	}
	if (Source == EAcMusicScoreSource::Interior
		&& (Score.Interior == EAcMusicInterior::Housing || Score.Interior == EAcMusicInterior::Friendly
			|| Score.Interior == EAcMusicInterior::Tavern || Score.Interior == EAcMusicInterior::Casino))
	{
		return {6, 324, AcLandscapeStatementBars, AcFriendlyMusicBars - 2 * AcLandscapeStatementBars, AcFriendlyMusicBars,
			AcFriendlyPieceBars};
	}
	if (const int32 Rotation = GetMusicRotation(Score); Rotation >= 0)
	{
		// A rotating score's piece plays its track's own grid and tempo (Music cards 104, 105 and 109).
		const FAcLandscapeTrack& Track = GetAcRotationTrack(static_cast<EAcMusicRotation>(Rotation), LandscapeTrack);
		const int32 MusicBars = Track.StatementBars * Track.Statements;
		return {Track.UnitsPerBar, Track.UnitsPerMinute, Track.StatementBars, MusicBars - 2 * Track.StatementBars, MusicBars,
			MusicBars + Track.RestBars, Track.UnitsPerBeat, Track.MeterNumerator, Track.MeterDenominator};
	}
	if (Source != EAcMusicScoreSource::Town)
	{
		// A three-minute piece: the opening statement, four that develop it, two that
		// release it, then about ten seconds of rest.
		return {6, 240, AcLandscapeStatementBars, AcLandscapeStatementBars * 5, AcLandscapeMusicBars, AcLandscapePieceBars};
	}
	return {};
}

// Friendly interiors (housing, the hubs, taverns, casinos, the training academy, the meeting halls,
// the Marketplace, the Wedding Hall, the arenas and the libraries) are safe: they darken only under
// threat. Every other interior is a dungeon.
static bool IsFriendlyInterior(EAcMusicInterior Interior)
{
	return Interior == EAcMusicInterior::Housing || Interior == EAcMusicInterior::Friendly
		|| Interior == EAcMusicInterior::Tavern || Interior == EAcMusicInterior::Casino
		|| Interior == EAcMusicInterior::Academy || Interior == EAcMusicInterior::MeetingHall
		|| Interior == EAcMusicInterior::Marketplace || Interior == EAcMusicInterior::WeddingHall
		|| Interior == EAcMusicInterior::Arena || Interior == EAcMusicInterior::Library;
}

// Which interior score plays: 0 the generic dungeon, 1 the hive, 2 the friendly score, 3 to 6
// the taverns' and casinos' (2 plus their EAcMusicVenue), 7 the training academy, 8 to 10 the
// meeting halls', 11 the main theme, 12 the Marketplace, 13 the Wedding Hall, 14 the arenas and 15
// to 17 the libraries (3 plus their EAcMusicVenue).
static int32 GetInteriorScore(const FAcMusicParameters& Score)
{
	const EAcMusicVenue Venue = GetAcMusicVenue(Score);
	if (Venue != EAcMusicVenue::None)
	{
		return static_cast<int32>(Venue) + (Venue >= EAcMusicVenue::AluvianHall ? 3 : 2);
	}
	if (HasAcMusicDungeonClassScore(Score.Interior))
	{
		// Separate from the venue dispatch indices used below.
		return 100 + static_cast<int32>(Score.Interior);
	}
	return Score.Interior == EAcMusicInterior::Academy ? 7
		: Score.Interior == EAcMusicInterior::Hive ? 1 : IsFriendlyInterior(Score.Interior) ? 2 : 0;
}

static EAcMusicPhrase GetMusicPhrase(uint64 Bar, const FAcMusicMeter& Meter, int32& OutPhraseBar, int32& OutBarsRemaining)
{
	const int32 PassageEnd = Meter.PassageEnd;
	const int32 DevelopmentEnd = Meter.DevelopmentEnd;
	const int32 ReleaseEnd = Meter.ReleaseEnd;
	const int32 CycleEnd = Meter.CycleEnd;
	const int32 CycleBar = static_cast<int32>(Bar % CycleEnd);
	const int32 Start = CycleBar < PassageEnd ? 0 : CycleBar < DevelopmentEnd ? PassageEnd : CycleBar < ReleaseEnd ? DevelopmentEnd : ReleaseEnd;
	const int32 End = CycleBar < PassageEnd ? PassageEnd : CycleBar < DevelopmentEnd ? DevelopmentEnd : CycleBar < ReleaseEnd ? ReleaseEnd : CycleEnd;
	OutPhraseBar = CycleBar - Start;
	OutBarsRemaining = End - CycleBar;
	return CycleBar < PassageEnd ? EAcMusicPhrase::Passage : CycleBar < DevelopmentEnd ? EAcMusicPhrase::Development
		: CycleBar < ReleaseEnd ? EAcMusicPhrase::Release : EAcMusicPhrase::Rest;
}

// Original pentatonic cells. -1 is a rest; instrument registration and sparse
// entries leave space for creature calls and the other sections of the score.
static constexpr int32 MusicCells[10][6] =
{
	{0, -1, 2, 3, -1, 2}, {3, -1, 4, 2, -1, 0},
	{0, 1, -1, 3, -1, -1}, {2, -1, 1, 0, -1, 3},
	{4, -1, 3, -1, 2, -1}, {0, -1, -1, 2, 1, -1},
	{3, 2, -1, 0, -1, -1}, {1, -1, 2, 4, -1, 3},
	{2, -1, -1, 3, -1, 0}, {0, -1, 3, -1, 4, 2}
};

FAcMusicRenderer::FAcMusicRenderer(int32 InSampleRate, TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> InSampleBank)
	: Reverb(FMath::Clamp(InSampleRate, 8000, 192000)), SampleBank(MoveTemp(InSampleBank)),
	  SampleRate(FMath::Clamp(InSampleRate, 8000, 192000))
{
	GainSlew = 1.0f - FMath::Exp(-1.0f / (SampleRate * 0.12f));
	DangerSlew = 1.0f - FMath::Exp(-1.0f / (SampleRate * 0.6f));
	NoiseLowSlew = 1.0f - FMath::Exp(-static_cast<float>(MusicTwoPi) * 450.0f / SampleRate);
	NoiseHighSlew = 1.0f - FMath::Exp(-static_cast<float>(MusicTwoPi) * 2200.0f / SampleRate);
	NoiseGain = FMath::Sqrt(SampleRate / 48000.0f);
	PitchSlew = 1.0f - FMath::Exp(-1.0f / (SampleRate * 0.035f));
	ModulationStep = MusicTwoPi * 4.7 / SampleRate;
}

void FAcMusicRenderer::SetSampleBank(const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& InSampleBank)
{
	// Voices hold raw pointers into the bank, so a bank is only swapped in while silent of
	// recordings: the first one arrives after startup, and a replacement waits for its turn.
	if (SampleBank == InSampleBank)
	{
		return;
	}
	for (const FVoice& Voice : Voices)
	{
		if (Voice.bPlaying && Voice.Recording)
		{
			return;
		}
	}
	SampleBank = InSampleBank;
}

void FAcMusicRenderer::SetParameters(const FAcMusicParameters& InParameters)
{
	Parameters = InParameters;
	Parameters.bAcoustic |= Parameters.bSamplesOnly;
	Parameters.Danger = FMath::IsFinite(Parameters.Danger) ? FMath::Clamp(Parameters.Danger, 0.0f, 1.0f) : 0.0f;
	Parameters.TownActivity = FMath::IsFinite(Parameters.TownActivity) ? FMath::Clamp(Parameters.TownActivity, 0.0f, 1.0f) : 0.0f;
	Parameters.Melody = FMath::Clamp(Parameters.Melody, 0, 9);
	Parameters.RootMidi = FMath::Clamp(Parameters.RootMidi, 36, 60);
	if (static_cast<uint8>(Parameters.Region) > static_cast<uint8>(EAcMusicRegion::Gharundim))
	{
		Parameters.Region = EAcMusicRegion::Biome;
	}
	if (static_cast<uint8>(Parameters.Biome) > static_cast<uint8>(EAcMusicBiome::Coast))
	{
		Parameters.Biome = EAcMusicBiome::Grassland;
	}
	if (static_cast<int32>(Parameters.Interior) >= AcMusicInteriorCount)
	{
		Parameters.Interior = EAcMusicInterior::Dungeon;
	}
	if (static_cast<int32>(Parameters.NamedRegion) >= AcMusicNamedRegionCount)
	{
		Parameters.NamedRegion = EAcMusicNamedRegion::None;
	}
	if (static_cast<int32>(Parameters.Servant) >= AcMusicCreatureCount)
	{
		Parameters.Servant = EAcMusicCreature::None;
	}
}

float FAcMusicRenderer::EighthSeconds() const
{
	return 60.0f / EighthsPerMinute;
}

void FAcMusicRenderer::ReleaseVoices(ELayer Layer, ETimbre Timbre, float Seconds)
{
	const int32 ReleaseFrames = FMath::Max(1, FMath::RoundToInt(Seconds * SampleRate));
	for (FVoice& Voice : Voices)
	{
		if (Voice.bPlaying && Voice.Layer == Layer && Voice.Timbre == Timbre)
		{
			EndAcMusicNoteWithin(Voice.Remaining, Voice.ReleaseFrames, ReleaseFrames);
		}
	}
}

void EndAcMusicNoteWithin(int32& Remaining, int32& ReleaseFrames, int32 Frames, bool bFadeThroughout)
{
	const int32 End = FMath::Min(Remaining, Frames);
	if (End > 0 && Remaining < ReleaseFrames)
	{
		// The level is Remaining over ReleaseFrames: shorten both alike, or the note jumps back up to full level.
		ReleaseFrames = static_cast<int32>(FMath::DivideAndRoundUp<int64>(static_cast<int64>(End) * ReleaseFrames, Remaining));
	}
	else
	{
		ReleaseFrames = bFadeThroughout ? End : FMath::Min(ReleaseFrames, End);
	}
	Remaining = End;
}

uint32 FAcMusicRenderer::Variation(uint64 Bar) const
{
	uint32 Value = static_cast<uint32>(Bar) ^ ScoreParameters.Seed ^ 0x9e3779b9u;
	Value ^= Value >> 16;
	Value *= 0x7feb352du;
	Value ^= Value >> 15;
	Value *= 0x846ca68bu;
	return Value ^ (Value >> 16);
}

int32 FAcMusicRenderer::RegionTheme(uint64 Piece) const
{
	return ScoreParameters.ForcedTheme >= 0 ? FMath::Min(ScoreParameters.ForcedTheme, AcRegionThemes - 1)
		: GetAcRegionTheme(Piece, ScoreParameters.Seed);
}

int32 FAcMusicRenderer::GetForcedVenuePiece() const
{
	return ScoreParameters.ForcedTheme >= 0
		? FMath::Min(ScoreParameters.ForcedTheme, FMath::Max(1, GetAcVenuePieceCount(GetAcMusicVenue(ScoreParameters))) - 1)
		: VenuePiece;
}

int32 FAcMusicRenderer::GetLandscapeRotationIndex(const FAcMusicParameters& Score)
{
	return GetMusicRotation(Score);
}

const FAcLandscapeTrack& FAcMusicRenderer::GetRotationTrack(int32 Index, int32 Track)
{
	return GetAcRotationTrack(static_cast<EAcMusicRotation>(Index), Track);
}

uint64 FAcMusicRenderer::GetPlayingScoreBar() const
{
	const int32 Index = GetLandscapeRotationIndex(ScoreParameters);
	if (Index < 0)
	{
		return ScoreBar;
	}
	const uint64 PieceBars = static_cast<uint64>(GetAcTrackPieceBars(GetRotationTrack(Index, LandscapeTrack)));
	return LandscapeRotations[Index].Piece * PieceBars + LandscapeRotations[Index].Bar;
}

FAcMusicRenderer::FLandscapeTurn FAcMusicRenderer::GetNextLandscapeTurn(const FAcMusicParameters& Next) const
{
	FLandscapeTurn Turn{};
	for (int32 Index = 0; Index < AcMusicRotations; ++Index)
	{
		Turn.Rotations[Index] = LandscapeRotations[Index];
	}
	// The rotating score that played the bar ending on this line moves on a bar, and into its
	// next piece when the playing one and its rest are over. Bars with the music off don't count.
	const int32 Played = bClockStarted && ScoreParameters.bActive ? GetLandscapeRotationIndex(ScoreParameters) : -1;
	if (Played >= 0
		&& ++Turn.Rotations[Played].Bar >= static_cast<uint64>(GetAcTrackPieceBars(GetRotationTrack(Played, LandscapeTrack))))
	{
		Turn.Rotations[Played].Bar = 0;
		++Turn.Rotations[Played].Piece;
	}
	Turn.Index = GetLandscapeRotationIndex(Next);
	if (Turn.Index < 0)
	{
		return Turn;
	}
	FLandscapeRotation& Rotation = Turn.Rotations[Turn.Index];
	// A biome or named region picks its piece up where the player left it, but entering a dungeon,
	// a hive or a town starts a piece from its top: the next one in turn, if the last visit left one unfinished.
	if (DoesAcRotationRestartOnEntry(static_cast<EAcMusicRotation>(Turn.Index))
		&& Turn.Index != GetLandscapeRotationIndex(ScoreParameters) && Rotation.Bar > 0)
	{
		Rotation.Bar = 0;
		++Rotation.Piece;
	}
	// The piece plays its turn in the rotation; an audition's forced theme wins.
	const int32 TrackCount = GetAcRotationTrackCount(static_cast<EAcMusicRotation>(Turn.Index));
	Turn.Track = Next.ForcedTheme >= 0 ? FMath::Min(Next.ForcedTheme, TrackCount - 1)
		: GetAcLandscapeTrackTurn(Rotation.Piece, Next.Seed, TrackCount);
	// An audition forcing another track mid-piece starts it from its top, as does a resumed bar
	// past the end of a (forced) shorter track; the rotation's own turns change track only
	// between pieces, on bar zero.
	const FAcLandscapeTrack& Track = GetRotationTrack(Turn.Index, Turn.Track);
	if ((GetLandscapeRotationIndex(ScoreParameters) == Turn.Index && Turn.Track != LandscapeTrack)
		|| Rotation.Bar >= static_cast<uint64>(GetAcTrackPieceBars(Track)))
	{
		Rotation.Bar = 0;
	}
	return Turn;
}

int32 FAcMusicRenderer::GetLandscapeTurnRoot(const FAcMusicParameters& Next, const FLandscapeTurn& Turn)
{
	return Next.RootMidi + GetAcMusicScoreRootOffset(Next)
		+ (Turn.Index < 0 ? 0 : GetRotationTrack(Turn.Index, Turn.Track).RootOffset);
}

FAcMusicRenderer::FHumanTouch FAcMusicRenderer::GetHumanTouch(uint32 Salt, float MaxLateSeconds, float Spread) const
{
	const uint32 Human = Variation(Frames + static_cast<uint64>(Salt) * 7919u);
	FHumanTouch Touch{};
	Touch.LateSeconds = (Human & 1023u) / 1023.0f * MaxLateSeconds;
	Touch.Lift = 1.0f - Spread + ((Human >> 10) & 1023u) / 1023.0f * 2.0f * Spread;
	return Touch;
}

bool FAcMusicRenderer::IsAnswerCycle(uint64 Bar, int32 CycleBars)
{
	return (Bar / CycleBars) % 2 == 1;
}

float FAcMusicRenderer::GetTownTrackActivity() const
{
	return ScoreParameters.TownActivity * (1.0f - 0.75f * ScoreParameters.Danger);
}

int32 FAcMusicRenderer::DegreeSemitones(int32 Degree) const
{
	static constexpr int32 Light[5] = {0, 2, 4, 7, 9};
	static constexpr int32 Dark[5] = {0, 2, 3, 7, 10};
	static constexpr int32 GrasslandThreat[5] = {0, 1, 3, 7, 10};
	static constexpr int32 DesertLight[5] = {0, 1, 4, 7, 10};
	// Harmonic minor's second, third, fifth and sixth; danger lowers the second.
	static constexpr int32 GharundimLight[5] = {0, 2, 3, 7, 8};
	static constexpr int32 GharundimDark[5] = {0, 1, 3, 7, 8};
	if (ScoreParameters.Region == EAcMusicRegion::Gharundim)
	{
		return (bDarkMode ? GharundimDark : GharundimLight)[Degree % 5] + 12 * (Degree / 5);
	}
	if (ScoreParameters.Region == EAcMusicRegion::Aluvian)
	{
		return (bDarkMode ? GrasslandThreat : Dark)[Degree % 5] + 12 * (Degree / 5);
	}
	if (ScoreParameters.Region == EAcMusicRegion::Sho)
	{
		return (bDarkMode ? Dark : Light)[Degree % 5] + 12 * (Degree / 5);
	}
	if (ResolveAcMusicScoreSource(ScoreParameters) == EAcMusicScoreSource::Biome && ScoreParameters.Biome == EAcMusicBiome::Desert)
	{
		// Match the plucked lead's lowered second and its major/minor third.
		return (bDarkMode ? GrasslandThreat : DesertLight)[Degree % 5] + 12 * (Degree / 5);
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Grassland || ScoreParameters.Biome == EAcMusicBiome::Forest)
	{
		// Player figures share the composed themes' minor third and lowered second.
		return (bDarkMode ? GrasslandThreat : Dark)[Degree % 5] + 12 * (Degree / 5);
	}
	return (bDarkMode ? GrasslandThreat : Dark)[Degree % 5] + 12 * (Degree / 5);
}

bool FAcMusicRenderer::UsesDesertPalette() const
{
	const EAcMusicScoreSource Source = ResolveAcMusicScoreSource(ScoreParameters);
	return (Source == EAcMusicScoreSource::Town && ScoreParameters.Region == EAcMusicRegion::Gharundim)
		|| (Source == EAcMusicScoreSource::Biome && ScoreParameters.Biome == EAcMusicBiome::Desert);
}

void FAcMusicRenderer::AddDesertTownScore(uint64 Bar, int32 Eighth)
{
	// A town can be safe and animated. Its accompaniment fills the wilderness piece and
	// most of its rest, but still takes a two-bar breath before the next piece begins.
	const int32 CycleBar = GetAcLandscapePosition(Bar).PieceBar;
	const float Activity = ScoreParameters.TownActivity * (1.0f - 0.75f * ScoreParameters.Danger);
	if (Activity < 0.001f || CycleBar >= AcLandscapePieceBars - 2)
	{
		return;
	}
	static constexpr int32 Replies[4][2] = {{-5, 0}, {0, 5}, {-2, -5}, {4, 0}};
	if (Eighth == 1 || Eighth == 4)
	{
		const int32 Note = Replies[CycleBar % 4][Eighth == 1 ? 0 : 1];
		AddVoice(ETimbre::Pluck, Note - (bDarkMode && Note == 4 ? 1 : 0),
			0.042f * Activity, 0.85f, 0.32f, true);
	}
	if (Eighth == 0 || Eighth == 3 || (Eighth == 5 && CycleBar % 2 == 1))
	{
		const float Accent = Eighth == 0 ? 0.026f : Eighth == 3 ? 0.016f : 0.008f;
		AddVoice(ETimbre::Drum, 0, Accent * Activity, 0.35f, -0.25f);
	}
}

void FAcMusicRenderer::AddAmbientScore(uint64 Bar, int32 Eighth)
{
	// One order for every score: an interior's, a town's, a named region's, then the coast's
	// or the terrain biome's (ResolveAcMusicScoreSource).
	const EAcMusicScoreSource Source = ResolveAcMusicScoreSource(ScoreParameters);
	if (Source == EAcMusicScoreSource::Interior)
	{
		switch (ScoreParameters.bMainTheme ? EAcMusicInterior::Dungeon : ScoreParameters.Interior)
		{
		case EAcMusicInterior::Citadel:
			switch (LandscapeTrack)
			{
			case 1: AddCitadelTorchlitKeep(Bar, Eighth); break;
			case 2: AddCitadelWatchmansVault(Bar, Eighth); break;
			case 3: AddCitadelIronBattlements(Bar, Eighth); break;
			default: AddCitadelScore(Bar, Eighth); break;
			}
			return;
		case EAcMusicInterior::Cavern:
			switch (LandscapeTrack)
			{
			case 1: AddCavernCrystalGrotto(Bar, Eighth); break;
			case 2: AddCavernDankHollows(Bar, Eighth); break;
			case 3: AddCavernDeepChasm(Bar, Eighth); break;
			default: AddCavernScore(Bar, Eighth); break;
			}
			return;
		case EAcMusicInterior::Delve:
			switch (LandscapeTrack)
			{
			case 1: AddDelveVaultedArchive(Bar, Eighth); break;
			case 2: AddDelveLanternProwl(Bar, Eighth); break;
			case 3: AddDelveSunkenCloister(Bar, Eighth); break;
			case 4: AddDelveTorchlitDescent(Bar, Eighth); break;
			default: AddDelveScore(Bar, Eighth); break;
			}
			return;
		case EAcMusicInterior::Ancient:
			switch (LandscapeTrack)
			{
			case 1: AddAncientYalainCloister(Bar, Eighth); break;
			case 2: AddAncientSunkenReliquary(Bar, Eighth); break;
			case 3: AddAncientFalatacotProcession(Bar, Eighth); break;
			case 4: AddAncientObsidianSteps(Bar, Eighth); break;
			default: AddAncientScore(Bar, Eighth); break;
			}
			return;
		case EAcMusicInterior::Sewer: AddSewerScore(Bar, Eighth); return;
		case EAcMusicInterior::Forge: AddForgeScore(Bar, Eighth); return;
		default: break;
		}
		switch (GetInteriorScore(ScoreParameters))
		{
		case 1:
			switch (LandscapeTrack)
			{
			case 1: AddResinAmber(Bar, Eighth); break;
			case 2: AddResinWorkerLines(Bar, Eighth); break;
			default: AddHiveScore(Bar, Eighth); break;
			}
			break;
		case 2: AddFriendlyScore(Bar, Eighth); break;
		case 3: AddAluvianTavernScore(Bar, Eighth); break;
		case 4: AddGharundimTavernScore(Bar, Eighth); break;
		case 5: AddShoTavernScore(Bar, Eighth); break;
		case 6: AddCasinoScore(Bar, Eighth); break;
		case 7: AddAcademyScore(Bar, Eighth); break;
		case 8: AddAluvianHallScore(Bar, Eighth); break;
		case 9: AddGharundimHallScore(Bar, Eighth); break;
		case 10: AddShoHallScore(Bar, Eighth); break;
		case 11: AddMainThemeScore(Bar, Eighth); break;
		case 12: AddMarketplaceScore(Bar, Eighth); break;
		case 13: AddWeddingScore(Bar, Eighth); break;
		case 14: AddArenaScore(Bar, Eighth); break;
		case 15:
		case 16:
		case 17: AddLibraryScore(Bar, Eighth); break;
		default:
			switch (LandscapeTrack)
			{
			case 1: AddStoneSunkenHall(Bar, Eighth); break;
			case 2: AddStoneTorchbearers(Bar, Eighth); break;
			default: AddInteriorScore(Bar, Eighth); break;
			}
			break;
		}
		return;
	}
	if (Source == EAcMusicScoreSource::NamedRegion)
	{
		if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::HalaetanIsles)
		{
			AddHalaetanScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::Aerlinthe)
		{
			AddAerlintheScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::SingularityCaul)
		{
			AddCaulScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::VesayenIsles)
		{
			AddVesayenScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::MaraeLassel)
		{
			AddMaraeScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::AsheronsIsle)
		{
			AddAsheronScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::DarkIsle)
		{
			AddDarkIsleScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::AphusLassel)
		{
			AddAphusScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::Vissidal)
		{
			AddVissidalScore(Bar, Eighth);
		}
		else if (ScoreParameters.NamedRegion == EAcMusicNamedRegion::NorthernDirelands)
		{
			switch (LandscapeTrack)
			{
			case 1: AddNorthernDirelandsTrail(Bar, Eighth); break;
			case 2: AddNorthernDirelandsWash(Bar, Eighth); break;
			default: AddNorthernDirelandsArroyo(Bar, Eighth); break;
			}
		}
		else
		{
			AddObsidianScore(Bar, Eighth);
		}
		return;
	}
	if (ScoreParameters.Region == EAcMusicRegion::Gharundim)
	{
		switch (LandscapeTrack)
		{
		case 1: AddGharundimCaravanserai(Bar, Eighth); break;
		case 2: AddGharundimSpiceRoad(Bar, Eighth); break;
		case 3: AddGharundimCourtyard(Bar, Eighth); break;
		default: AddGharundimScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Region == EAcMusicRegion::Aluvian)
	{
		switch (LandscapeTrack)
		{
		case 1: AddAluvianLamplight(Bar, Eighth); break;
		case 2: AddAluvianFairDay(Bar, Eighth); break;
		case 3: AddAluvianLuteWalk(Bar, Eighth); break;
		default: AddAluvianScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Region == EAcMusicRegion::Sho)
	{
		switch (LandscapeTrack)
		{
		case 1: AddShoStillPond(Bar, Eighth); break;
		case 2: AddShoRicePlanting(Bar, Eighth); break;
		case 3: AddShoPaperBoats(Bar, Eighth); break;
		default: AddShoScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Grassland)
	{
		switch (LandscapeTrack)
		{
		case 1: AddGrasslandLongGrass(Bar, Eighth); break;
		case 2: AddGrasslandDroversWay(Bar, Eighth); break;
		default: AddGrasslandScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Forest)
	{
		switch (LandscapeTrack)
		{
		case 1: AddForestOvercastPines(Bar, Eighth); break;
		case 2: AddForestQuietSpire(Bar, Eighth); break;
		case 3: AddForestDeepwoodStride(Bar, Eighth); break;
		case 4: AddForestPineRidge(Bar, Eighth); break;
		default: AddForestScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Desert)
	{
		switch (LandscapeTrack)
		{
		case 1: AddDesertStarlitOasis(Bar, Eighth); break;
		case 2: AddDesertCaravanHorizon(Bar, Eighth); break;
		case 3: AddDesertSandstoneRuins(Bar, Eighth); break;
		case 4: AddDesertSunwind(Bar, Eighth); break;
		default: AddDesertScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Highlands)
	{
		switch (LandscapeTrack)
		{
		case 1: AddHighlandsCairn(Bar, Eighth); break;
		case 2: AddHighlandsRidgeMarch(Bar, Eighth); break;
		default: AddHighlandsScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Marsh)
	{
		switch (LandscapeTrack)
		{
		case 1: AddMarshMistyBayou(Bar, Eighth); break;
		case 2: AddMarshReedAndLantern(Bar, Eighth); break;
		case 3: AddMarshBoglandTrail(Bar, Eighth); break;
		default: AddMarshScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Snow)
	{
		switch (LandscapeTrack)
		{
		case 1: AddSnowSunlitSnowfield(Bar, Eighth); break;
		case 2: AddSnowFrozenRidge(Bar, Eighth); break;
		case 3: AddSnowCrispPass(Bar, Eighth); break;
		case 4: AddSnowNorthernGale(Bar, Eighth); break;
		default: AddSnowScore(Bar, Eighth); break;
		}
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Coast)
	{
		AddCoastScore(Bar, Eighth);
	}
}

void FAcMusicRenderer::BeginRegionTransition(int32 EighthsRemaining)
{
	ScorePart = TEXT("region transition");
	if (bTransitionStarted || !Parameters.bActive)
	{
		return;
	}
	bTransitionStarted = true;
	for (FVoice& Voice : Voices)
	{
		if (Voice.Layer == ELayer::Ambient || Voice.Layer == ELayer::Instrument)
		{
			EndAcMusicNoteWithin(Voice.Remaining, Voice.ReleaseFrames, FMath::RoundToInt(SampleRate * 0.18f));
		}
	}
	// A common recorded cello tonic bridges the last two eighths and the new downbeat.
	// It carries no rhythmic figure and is compatible with every regional mode.
	AddVoice(ETimbre::Bowed, 0, 0.028f, EighthsRemaining * 60.0f / EighthsPerMinute + 0.45f,
		0.0f, false, ELayer::Transition);
}

bool FAcMusicRenderer::IsThreatenedNextBar() const
{
	return Parameters.Danger > (bThreatened ? 0.3f : 0.55f);
}

void FAcMusicRenderer::AdvanceScore()
{
	const int32 Eighth = NextEighth;
	if (Eighth == 0)
	{
		// The rotating scores' places and the next bar's track (GetNextLandscapeTurn).
		const FLandscapeTurn LandscapeTurn = GetNextLandscapeTurn(Parameters);
		for (int32 Index = 0; Index < AcMusicRotations; ++Index)
		{
			LandscapeRotations[Index] = LandscapeTurn.Rotations[Index];
		}
		if (bClockStarted)
		{
			++ClockBar;
			++ScoreBar;
		}
		bClockStarted = true;
		// A dungeon is always dark; a friendly interior only under threat, as outdoors. A venue
		// never darkens, but for the arenas, whose own score fights.
		const bool bDarkInterior = Parameters.Biome == EAcMusicBiome::Interior && !IsFriendlyInterior(Parameters.Interior);
		const bool bNextThreatened = IsThreatenedNextBar();
		const bool bNextDark = (!IsAcMusicVenue(Parameters) || DoesAcMusicVenueAnswerDanger(GetAcMusicVenue(Parameters)))
			&& (Parameters.Danger > (bDarkMode ? 0.3f : 0.55f) || bDarkInterior);
		const bool bSamplesOnlyChanged = Parameters.bSamplesOnly && !ScoreParameters.bSamplesOnly;
		const bool bRegionChanged = ScoreParameters.Region != Parameters.Region;
		if (bRegionChanged && Frames > 0)
		{
			BeginRegionTransition(0);
			ScoreBar = 0;
		}
		// Moving between interiors with different scores (a dungeon into a tavern) is a new score.
		const bool bInteriorChanged = Parameters.Biome == EAcMusicBiome::Interior
			&& GetInteriorScore(ScoreParameters) != GetInteriorScore(Parameters);
		if (bInteriorChanged)
		{
			ScoreBar = 0;
		}
		const EAcMusicVenue NextVenue = GetAcMusicVenue(Parameters);
		if (ScoreParameters.bMainTheme && !Parameters.bMainTheme)
		{
			// Entering the world from character select: the world's score starts from its top,
			// even where it shares the theme's bar grid and region (a 6/8 landscape).
			ScoreBar = 0;
		}
		if (NextVenue != EAcMusicVenue::None && NextVenue != GetAcMusicVenue(ScoreParameters))
		{
			// Walking into a venue, the band starts a piece from the top; where the venue has more
			// than one, visits take turns starting with each.
			ScoreBar = 0;
			// The main themes keep their own turns, The Long Road first: a session's first character
			// select plays it, the next one Drums of the Games.
			const uint32 Turn = NextVenue == EAcMusicVenue::MainTheme ? MainThemeVisits++ : Parameters.Seed + VenueVisits;
			VenuePiece = static_cast<int32>(Turn % static_cast<uint32>(GetAcVenuePieceCount(NextVenue)));
			ArenaBoutBar = -1;
			++VenueVisits;
			++VenueRound;
		}
		const int32 NextTrack = LandscapeTurn.Track;
		// A named region's score switching on or off is a new score too, on this bar line, and
		// the score's own key (GetAcMusicScoreRootOffset, or a track's) moves the whole mix with it.
		const int32 NextRoot = GetLandscapeTurnRoot(Parameters, LandscapeTurn);
		const bool bKeyChanged = ScoreParameters.Biome != Parameters.Biome || bRegionChanged || bInteriorChanged
			|| GetAcMusicRegionScore(ScoreParameters) != GetAcMusicRegionScore(Parameters)
			|| ScoreParameters.RootMidi != NextRoot || NextTrack != LandscapeTrack;
		const bool bHarmonyChanged = bNextDark != bDarkMode || bKeyChanged
			|| (Parameters.Biome == EAcMusicBiome::Interior && HasAcMusicDungeonClassScore(Parameters.Interior)
				&& bNextThreatened != bThreatened);
		if (bHarmonyChanged || bSamplesOnlyChanged)
		{
			// Danger alone recolors the same key: a sounding melody note fades out over one beat
			// (capped at a third of a second) instead of being cut, so bright leading tones clear
			// cleanly as the darker harmony and stinger layer in. A new key, region or root still
			// clears modal notes promptly.
			// A beat in the playing grid's steps: a quarter (two eighths) in 4/4, 2/4 and 3/4, a dotted
			// quarter otherwise, counted in sixteenths on a sixteenth grid.
			const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
			const int32 BeatEighths = (BarEighths == 8 || BarEighths == 4 || bQuarterBeats ? 2 : 3) * UnitsPerEighth;
			const int32 BeatFrames = FMath::Max(1, BeatEighths * 60 * SampleRate / EighthsPerMinute);
			const int32 FinishFrames = FMath::Min(BeatFrames, FMath::Max(1, SampleRate / 3));
			for (FVoice& Voice : Voices)
			{
				const bool bCarryTonic = Voice.Layer == ELayer::Transition && ScoreParameters.RootMidi == NextRoot;
				const bool bModalClash = bHarmonyChanged && !bCarryTonic
					&& (Voice.bModal || bRegionChanged || ScoreParameters.RootMidi != NextRoot);
				if (bModalClash || (bSamplesOnlyChanged && !Voice.Recording))
				{
					const bool bFinishNote = bModalClash && !bKeyChanged && !(bSamplesOnlyChanged && !Voice.Recording);
					EndAcMusicNoteWithin(Voice.Remaining, Voice.ReleaseFrames, bFinishNote ? FinishFrames : SampleRate / 25, bFinishNote);
				}
			}
		}
		// A dungeon is always dark; only a threat turning the score dark earns the stinger,
		// and at most once every sixteen bars however danger wavers around the threshold. An
		// arena's bout opens with its own.
		if (bNextDark && !bDarkMode && !bDarkInterior && !IsAcMusicVenue(Parameters)
			&& Parameters.Region == EAcMusicRegion::Biome && (!bStingerPlayed || ClockBar >= LastStingerBar + 16))
		{
			bStingerPending = true;
		}
		bDarkMode = bNextDark;
		bThreatened = bNextThreatened;
		bHeavyChanged = IsAcMusicHeavyCreatureNear(Parameters) != IsAcMusicHeavyCreatureNear(ScoreParameters);
		ScoreParameters = Parameters;
		ScoreParameters.RootMidi = NextRoot;
		LandscapeTrack = NextTrack;
		bTransitionStarted = false;
		// An arena's bout holds its piece: the next one waits for the fight to end.
		if (HasAcVenueAlternatePiece(NextVenue) && ScoreBar > 0 && !(bDarkMode && DoesAcMusicVenueAnswerDanger(NextVenue))
			&& ScoreBar % GetMusicMeter(ScoreParameters, GetForcedVenuePiece(), LandscapeTrack).CycleEnd == 0)
		{
			// A piece and its rest are over: the venue's next piece starts from the top.
			VenuePiece = (VenuePiece + 1) % GetAcVenuePieceCount(NextVenue);
			ScoreBar = 0;
			++VenueRound;
		}
		const FAcMusicMeter Meter = GetMusicMeter(ScoreParameters, GetForcedVenuePiece(), LandscapeTrack);
		if (Meter.EighthsPerBar != EighthsPerBar)
		{
			// A score in another meter starts from its own first bar, as a new region does.
			ScoreBar = 0;
		}
		EighthsPerBar = Meter.EighthsPerBar;
		bQuarterBeats = Meter.EighthsPerBar == 6 && Meter.UnitsPerBeat == 2 && Meter.MeterDenominator == 4;
		// A venue piece stepping sixteenths (a quarter beat of four units) still counts the
		// beat layers and the player's overlay in eighths.
		UnitsPerEighth = Meter.MeterDenominator == 4 && Meter.UnitsPerBeat > 2 ? Meter.UnitsPerBeat / 2 : 1;
		// The drive's arc advances on the bar line; the tempo push follows it, rising toward
		// each climax (up to fifteen percent), easing in the breath and relaxing after.
		AdvanceDriveArc();
		const float PushTarget = DriveBar >= 0 ? FMath::Clamp(GetDriveWeight() - 0.15f, 0.0f, 1.0f) : 0.0f;
		TempoPush += (PushTarget - TempoPush) * (PushTarget > TempoPush ? 0.5f : 0.2f);
		if (ScoreParameters.Region != EAcMusicRegion::Biome || IsAcMusicVenue(ScoreParameters))
		{
			// A town starts at its own walking tempo, and a venue at its dance, not the
			// landscape's lingering push (a tavern of no culture has the landscapes' region).
			TempoPush = 0.0f;
		}
		const int32 Tempo = Meter.EighthsPerMinute + FMath::RoundToInt(Meter.EighthsPerMinute * 0.15f * TempoPush);
		if (EighthsPerMinute != Tempo)
		{
			EighthsPerMinute = Tempo;
			TimingAnchorFrame = Frames;
			TimingNumerator = 0;
		}
	}
	if (!Parameters.bActive)
	{
		return;
	}
	const bool bRegionPending = Parameters.Region != ScoreParameters.Region;
	if (!bRegionPending)
	{
		bTransitionStarted = false;
	}
	if (bRegionPending && Eighth >= EighthsPerBar - 2)
	{
		BeginRegionTransition(EighthsPerBar - Eighth);
	}
	const uint64 Bar = GetPlayingScoreBar();
	if (!bTransitionStarted)
	{
		ScorePart = TEXT("ambient score");
		AddAmbientScore(Bar, Eighth);
	}
	int32 PhraseBar = 0;
	int32 BarsRemaining = 0;
	const bool bRest = GetMusicPhrase(Bar, GetMusicMeter(ScoreParameters, GetForcedVenuePiece(), LandscapeTrack), PhraseBar,
		BarsRemaining) == EAcMusicPhrase::Rest;
	// Nearby low-level tension must not fill the quiet passages. A substantial
	// threat can interrupt them, with hysteresis to avoid flutter at the threshold.
	bRestAlert = Parameters.Danger >= (bRestAlert ? 0.3f : 0.45f);
	// A creature close enough to watch keeps a softer cue through the rest, so rising
	// danger layers onto it instead of arriving after silence. Distant ones still rest.
	bRestPresence = Parameters.Danger >= (bRestPresence ? 0.2f : 0.25f);
	// A venue answers no danger: its band plays on.
	const bool bEnvironment = (!bRest || bRestAlert) && !IsAcMusicVenue(ScoreParameters);
	const bool bOnEighth = Eighth % UnitsPerEighth == 0;
	const int32 EighthOfBar = Eighth / UnitsPerEighth;
	const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
	// Quarter-note beats in 4/4, 2/4 and 3/4; dotted quarters in the eighth meters.
	// 7/8 groups its eighths 3+2+2 (the Gharu'ndim courtyard): beats on 0, 3 and 5, each group's
	// last eighth off the beat.
	const bool bFourFour = BarEighths == 8 || BarEighths == 4 || bQuarterBeats;
	const bool bSevenEight = BarEighths == 7;
	const bool bMainBeat = bOnEighth && (bSevenEight ? EighthOfBar == 0 || EighthOfBar == 3 || EighthOfBar == 5
		: bFourFour ? EighthOfBar % 2 == 0 : EighthOfBar % 3 == 0);
	const bool bOffBeat = bOnEighth && (bSevenEight ? EighthOfBar == 2 || EighthOfBar == 4 || EighthOfBar == 6
		: bFourFour ? EighthOfBar % 2 == 1 : EighthOfBar % 3 == 2);
	const bool bSpanishCanyon = ScoreParameters.Region == EAcMusicRegion::Biome
		&& GetAcMusicRegionScore(ScoreParameters) == EAcMusicNamedRegion::NorthernDirelands;
	ScorePart = TEXT("danger beat");
	if (bEnvironment && bMainBeat)
	{
		AddVoice(bSpanishCanyon ? ETimbre::Cajon : ETimbre::Drum, bSpanishCanyon ? 0 : -18,
			(bSpanishCanyon ? 0.042f : 0.095f) * SmoothedDanger, 0.45f, 0.0f, false, ELayer::Danger);
	}
	if (bEnvironment && bOffBeat)
	{
		const bool bSho = ScoreParameters.Region == EAcMusicRegion::Sho;
		const bool bDesert = UsesDesertPalette();
		AddVoice(bSho ? ETimbre::Wood : bSpanishCanyon ? ETimbre::Claps : bDesert ? ETimbre::Drum : ETimbre::Shaker, 0,
			(bSho ? 0.018f : bSpanishCanyon ? 0.022f : bDesert ? 0.013f : 0.028f) * SmoothedDanger * SmoothedDanger,
			bDesert ? 0.3f : 0.12f, 0.4f, false, ELayer::Danger);
	}
	// A dungeon's resident: its family's cue, about 6 dB down, in one four-bar window of every
	// twelve, never in a rest, and only while no creature is near and nothing threatens (so
	// never its danger-only voices). A real creature's cue always takes its place.
	// Any hostile contact, even a silent one with no cue of its own, also sends it away.
	const bool bResidentAllowed = !bThreatened && !ScoreParameters.bHostilePresent
		&& ScoreParameters.Creature == EAcMusicCreature::None && ScoreParameters.ResidentCreature != EAcMusicCreature::None
		&& ScoreParameters.Biome == EAcMusicBiome::Interior && CanAcMusicInteriorHaveResident(ScoreParameters.Interior);
	bResidentHint = bResidentAllowed && !bRest && Bar % 12 < 4;
	if (!bResidentAllowed)
	{
		// Notes the hint left ringing fade out as a key change cuts them, so they never
		// overlap the real creature's cue; a note still waiting to start never starts.
		for (FVoice& Voice : Voices)
		{
			if (Voice.bPlaying && Voice.bResident)
			{
				Voice.bPlaying = Voice.DelayFrames == 0;
				EndAcMusicNoteWithin(Voice.Remaining, Voice.ReleaseFrames, SampleRate / 25);
			}
		}
	}
	if (bResidentHint && bOnEighth)
	{
		bAddingResidentVoices = true;
		ScorePart = TEXT("resident hint");
		AddCreatureCue(ScoreParameters.ResidentCreature, Bar, EighthOfBar, 0.5f);
		bAddingResidentVoices = false;
	}
	if ((bEnvironment || bRestPresence) && bOnEighth && ScoreParameters.Creature != EAcMusicCreature::None
		&& !IsAcMusicVenue(ScoreParameters))
	{
		ScorePart = TEXT("creature cue");
		AddCreatureCue(ScoreParameters.Creature, Bar, EighthOfBar, bEnvironment ? 1.0f : 0.6f);
		// Servants fall silent in the rests; only the leader keeps watch there.
		if (bEnvironment && ScoreParameters.Servant != ScoreParameters.Creature)
		{
			ScorePart = TEXT("servant accent");
			AddServantAccent(Bar, EighthOfBar);
		}
	}
	if (bStingerPending && Eighth == 0)
	{
		bStingerPending = false;
		bStingerPlayed = true;
		LastStingerBar = ClockBar;
		ScorePart = TEXT("danger stinger");
		AddEscalationStinger();
	}
	if (bOnEighth)
	{
		ScorePart = TEXT("danger drive");
		AddDangerDrive(EighthOfBar);
	}
	// In 4/4, the six-slot local figure follows a full bar with two breath slots.
	// Every layer uses this conductor's downbeats, never a second free-running clock.
	const int32 PlayerDegree = bOnEighth && EighthOfBar < 6 ? MusicCells[ScoreParameters.Melody][EighthOfBar] : -1;
	if (PlayerDegree >= 0 && !bTransitionStarted)
	{
		ScorePart = TEXT("player instrument");
		switch (ScoreParameters.Instrument)
		{
		case EAcMusicInstrument::Lute:
			AddVoice(ETimbre::Pluck, DegreeSemitones(PlayerDegree) - (UsesDesertPalette() ? 12 : 0),
				0.065f, 1.2f, 0.25f, true, ELayer::Instrument);
			break;
		case EAcMusicInstrument::Flute:
			AddVoice(ETimbre::Flute, DegreeSemitones(PlayerDegree) + 12, 0.048f, 0.7f, 0.25f, true, ELayer::Instrument);
			break;
		case EAcMusicInstrument::Drum:
			AddVoice(ETimbre::Drum, bMainBeat ? -12 : -5, 0.08f, 0.35f, 0.25f, false, ELayer::Instrument);
			break;
		default:
			break;
		}
	}
}


void FAcMusicRenderer::Render(float* OutStereo, int32 NumFrames)
{
	Peak = 0.0f;
	DryPeak = 0.0f;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		if (Frames >= NextStepFrame)
		{
			AdvanceScore();
			NextEighth = (NextEighth + 1) % EighthsPerBar;
			// Rational timing retains fractional frames (e.g. 44.1 kHz at 96 BPM).
			// Round each onset up once; never accumulate rounded step durations.
			TimingNumerator += static_cast<uint64>(SampleRate) * 60;
			NextStepFrame = TimingAnchorFrame + (TimingNumerator + EighthsPerMinute - 1) / EighthsPerMinute;
		}
		MasterGain += ((Parameters.bActive ? 1.0f : 0.0f) - MasterGain) * GainSlew;
		SmoothedDanger += (Parameters.Danger - SmoothedDanger) * DangerSlew;
		float Left = 0.0f;
		float Right = 0.0f;
		float Send = 0.0f;
		for (FVoice& Voice : Voices)
		{
			if (Voice.bPlaying)
			{
				const float Sample = RenderVoice(Voice);
				Left += Sample * Voice.Left;
				Right += Sample * Voice.Right;
				Send += Sample * Voice.Send;
			}
		}
		DryPeak = FMath::Max(DryPeak, MasterGain * FMath::Max(FMath::Abs(Left), FMath::Abs(Right)));
		// The shared hall sits about 6 dB under the dry score (chosen by listening).
		float WetLeft = 0.0f;
		float WetRight = 0.0f;
		Reverb.Process(Send, WetLeft, WetRight);
		Left += WetLeft * 1.4f;
		Right += WetRight * 1.4f;
		Left *= MasterGain;
		Right *= MasterGain;
		// Soft, continuous limiting with plenty of normal operating headroom.
		Left = Left / (1.0f + FMath::Abs(Left));
		Right = Right / (1.0f + FMath::Abs(Right));
		OutStereo[Frame * 2] = Left;
		OutStereo[Frame * 2 + 1] = Right;
		Peak = FMath::Max(Peak, FMath::Max(FMath::Abs(Left), FMath::Abs(Right)));
		++Frames;
	}
	if (Stream)
	{
		UpdateStream();
	}
}

FAcMusicDiagnostics FAcMusicRenderer::GetDiagnostics() const
{
	FAcMusicDiagnostics Result{};
	Result.RenderedFrames = Frames;
	const uint64 Boundary = bClockStarted && NextEighth == 0 && Frames >= NextStepFrame ? 1 : 0;
	Result.Bar = ClockBar + Boundary;
	Result.ScoreBar = GetPlayingScoreBar() + Boundary;
	// In a rotating score the pending bar line's turn (a new piece, or an audition's forced track)
	// is reported as the bar line will play it: its track, bar, key and tempo together.
	int32 Track = LandscapeTrack;
	bool bPendingTurn = false;
	Result.RootMidi = ScoreParameters.RootMidi;
	const int32 RotationIndex = GetLandscapeRotationIndex(ScoreParameters);
	if (Boundary > 0 && RotationIndex >= 0 && GetLandscapeRotationIndex(Parameters) == RotationIndex)
	{
		const FLandscapeTurn Turn = GetNextLandscapeTurn(Parameters);
		const FAcLandscapeTrack& Next = GetRotationTrack(RotationIndex, Turn.Track);
		Track = Turn.Track;
		Result.ScoreBar = Turn.Rotations[RotationIndex].Piece * static_cast<uint64>(Next.StatementBars * Next.Statements + Next.RestBars)
			+ Turn.Rotations[RotationIndex].Bar;
		Result.RootMidi = GetLandscapeTurnRoot(Parameters, Turn);
		bPendingTurn = true;
	}
	const FAcMusicMeter Meter = GetMusicMeter(ScoreParameters, GetForcedVenuePiece(), Track);
	// The incoming track's tempo, pushed as the danger push now stands (exact while no drive moves it).
	const int32 ReportedEighthsPerMinute = bPendingTurn
		? Meter.EighthsPerMinute + FMath::RoundToInt(Meter.EighthsPerMinute * 0.15f * TempoPush) : EighthsPerMinute;
	const bool bOwnMeter = Meter.UnitsPerBeat > 0 && Meter.EighthsPerBar == EighthsPerBar;
	Result.MeterNumerator = bOwnMeter ? Meter.MeterNumerator : EighthsPerBar == 8 ? 4 : EighthsPerBar;
	Result.MeterDenominator = bOwnMeter ? Meter.MeterDenominator : EighthsPerBar == 8 ? 4 : 8;
	Result.BeatsPerMinute = bOwnMeter ? ReportedEighthsPerMinute / Meter.UnitsPerBeat
		: EighthsPerBar == 8 ? ReportedEighthsPerMinute / 2 : ReportedEighthsPerMinute / 3;
	Result.bTransitionPending = Parameters.Region != ScoreParameters.Region;
	Result.Peak = Peak;
	Result.DryPeak = DryPeak;
	Result.TownActivity = ScoreParameters.TownActivity;
	Result.bDarkMode = bDarkMode;
	Result.bThreatened = bThreatened;
	Result.ResidentCreature = ScoreParameters.ResidentCreature;
	Result.bResidentHint = bResidentHint;
	Result.Biome = ScoreParameters.Biome;
	Result.Interior = ScoreParameters.Interior;
	Result.Region = ScoreParameters.Region;
	Result.DangerDrive = DriveBar >= 0 ? ActiveDrive : EAcMusicDangerDrive::None;
	// Rotating tracks report their track index; the other named regions report their theme.
	Result.Theme = GetLandscapeRotationIndex(ScoreParameters) >= 0 ? Track
		: GetAcMusicRegionScore(ScoreParameters) != EAcMusicNamedRegion::None
			? RegionTheme(GetAcLandscapePosition(Result.ScoreBar).Piece) : -1;
	Result.LoadedSamples = SampleBank ? SampleBank->Num() : 0;
	Result.MissingSamples = MissingSamples;
	for (int32 Index = 0; Index < MissingNoteCount; ++Index)
	{
		Result.MissingNotes[Index] = MissingNotes[Index];
	}
	Result.MissingNoteCount = MissingNoteCount;
	Result.LateStreams = LateStreams;
	Result.Phrase = GetMusicPhrase(Result.ScoreBar, Meter, Result.PhraseBar, Result.PhraseBarsRemaining);
	for (const FVoice& Voice : Voices)
	{
		if (Voice.bPlaying)
		{
			Result.SampleVoices += Voice.Recording ? 1 : 0;
			Result.ResidentVoices += Voice.bResident ? 1 : 0;
			++Result.ActiveVoices;
			switch (Voice.Layer)
			{
			case ELayer::Ambient:
			case ELayer::Transition:
				++Result.AmbientVoices;
				break;
			case ELayer::Creature:
				++Result.CreatureVoices;
				break;
			case ELayer::Danger:
				++Result.DangerVoices;
				break;
			case ELayer::Instrument:
				++Result.InstrumentVoices;
				break;
			}
		}
	}
	return Result;
}
