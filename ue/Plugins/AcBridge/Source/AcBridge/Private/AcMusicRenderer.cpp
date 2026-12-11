#include "AcMusicRenderer.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicResidentTable.h"
#include "AcMusicSampleBank.h"
#include "AcMusicScoreRouting.h"
#include "AcMusicVenuePieces.h"
#include "AcMusicDungeonPiece.h"

#include "Containers/ArrayView.h"

#include "Math/UnrealMathUtility.h"

static constexpr double MusicTwoPi = 6.28318530717958647692;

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
// Highlands and Forest (Music card 104), the Northern Direlands canyon, Citadel, the generic dungeon
// and the hive (Music card 105), and the three town cultures (Music card 109).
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
		: Score.Biome == EAcMusicBiome::Forest ? EAcMusicRotation::Forest : EAcMusicRotation::Highlands);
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
	if (Source == EAcMusicScoreSource::Biome && Score.Biome == EAcMusicBiome::Marsh)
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
			Voice.Remaining = FMath::Min(Voice.Remaining, ReleaseFrames);
			Voice.ReleaseFrames = FMath::Min(Voice.ReleaseFrames, Voice.Remaining);
		}
	}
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

double GetAcMusicPitchWobble(const FAcMusicPitchWobble& Wobble, double Seconds)
{
	const double Settling = Wobble.DecaySeconds > 0.0f ? FMath::Exp(-Seconds / Wobble.DecaySeconds) : 0.0;
	const double Scoop = Wobble.ScoopSeconds > 0.0f && Seconds < Wobble.ScoopSeconds
		? Wobble.ScoopCents * (1.0 - Seconds / Wobble.ScoopSeconds) : 0.0;
	const double Cents = Wobble.BendCents + Scoop + Wobble.DepthCents * Settling * FMath::Sin(MusicTwoPi * Wobble.RateHz * Seconds);
	return FMath::Pow(2.0, Cents / 1200.0);
}

FAcMusicRenderer::FVoice* FAcMusicRenderer::AddVoice(ETimbre RequestedTimbre, int32 Semitones, float Gain, float Seconds, float Pan, bool bModal,
	ELayer Layer, float DelaySeconds, float SwellSeconds, const FAcMusicPitchWobble& Wobble, float SendScale)
{
	if (Gain < 0.0001f)
	{
		return nullptr;
	}
	FVoice* Available = nullptr;
	for (FVoice& Voice : Voices)
	{
		if (!Voice.bPlaying)
		{
			Available = &Voice;
			break;
		}
	}
	// Dropping a decorative note is preferable to stealing a voice mid-wave.
	if (!Available)
	{
		return nullptr;
	}
	FVoice& Voice = *Available;
	const ETimbre Timbre = SynthesisTimbre(RequestedTimbre);
	Voice = FVoice{};
	Voice.bPlaying = true;
	Voice.bModal = bModal;
	Voice.bResident = bAddingResidentVoices;
	Voice.Wobble = Wobble;
	Voice.Timbre = Timbre;
	Voice.Layer = Layer;
	const double Frequency = 440.0 * FMath::Pow(2.0, (ScoreParameters.RootMidi + Semitones - 69) / 12.0);
	Voice.PhaseStep = MusicTwoPi * Frequency / SampleRate;
	Voice.Envelope = Gain;
	const bool bSustained = Timbre == ETimbre::Pad || Timbre == ETimbre::Flute || Timbre == ETimbre::Bowed || Timbre == ETimbre::Reed || Timbre == ETimbre::Violin;
	const float DecaySeconds = Timbre == ETimbre::Wood ? 0.035f : bSustained ? Seconds * 1.5f : Seconds * 0.4f;
	Voice.Decay = FMath::Exp(-1.0f / (SampleRate * DecaySeconds));
	const float AttackSeconds = Timbre == ETimbre::Pad ? 0.7f : Timbre == ETimbre::Bowed ? 0.26f : Timbre == ETimbre::Violin ? 0.09f
		: Timbre == ETimbre::Flute || Timbre == ETimbre::Reed ? 0.07f : 0.003f;
	Voice.AttackStep = 1.0f / (SampleRate * AttackSeconds);
	Voice.Remaining = FMath::Max(1, FMath::RoundToInt(Seconds * SampleRate));
	const float ReleaseSeconds = Timbre == ETimbre::Pad ? 0.6f : Timbre == ETimbre::Bowed ? 0.35f : Timbre == ETimbre::Violin ? 0.16f
		: Timbre == ETimbre::Flute || Timbre == ETimbre::Reed ? 0.12f : 0.04f;
	Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * ReleaseSeconds));
	Voice.Left = FMath::Sqrt((1.0f - Pan) * 0.5f);
	Voice.Right = FMath::Sqrt((1.0f + Pan) * 0.5f);
	Voice.Noise = Variation(Frames) | 1u;
	Voice.DelayFrames = FMath::Max(0, FMath::RoundToInt(DelaySeconds * SampleRate));
	const bool bPercussive = Timbre == ETimbre::Drum || Timbre == ETimbre::Shaker || Timbre == ETimbre::Wood;
	Voice.Send = (Layer == ELayer::Danger ? 0.45f : Layer == ELayer::Ambient || Layer == ELayer::Transition ? 1.0f : 0.8f)
		* (bPercussive ? 0.5f : 1.0f) * SendScale;
	const float SwellStep = SwellSeconds > 0.0f ? 1.0f / (SampleRate * SwellSeconds) : 0.0f;
	Voice.TransientDecay = FMath::Exp(-1.0f / (SampleRate * (Timbre == ETimbre::Drum ? 0.018f : Timbre == ETimbre::Bell ? 0.35f : 0.04f)));
	Voice.PitchMultiplier = Timbre == ETimbre::Drum ? 1.9f : 1.0f;
	if (SampleBank && ScoreParameters.bAcoustic && RequestedTimbre != ETimbre::Pad && RequestedTimbre != ETimbre::Bell)
	{
		const EAcMusicSampleInstrument Instrument = SampleInstrument(RequestedTimbre);
		const int32 MidiNote = ScoreParameters.RootMidi + Semitones;
		Voice.Recording = SampleBank->Find(Instrument, MidiNote, Variation(Frames));
		if (Voice.Recording)
		{
			Voice.SampleIncrement = GetAcMusicPlaybackRatio(*Voice.Recording, MidiNote) * Voice.Recording->SampleRate / SampleRate;
			// Preserve recorded attacks; soften the recorder's tonguing so adjacent
			// sustained notes can blend through their short overlap.
			Voice.AttackStep = 1.0f / (SampleRate * (Timbre == ETimbre::Flute ? 0.035f : Timbre == ETimbre::Violin ? 0.025f : 0.003f));
			if (Timbre == ETimbre::Flute)
			{
				Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * 0.18f));
			}
			// Glass, struck and bowed metal, tremolo, the water and cymbal washes, the string
			// sections, the brass and the mallets fade rather than stop; staccato and the newer
			// hand percussion get a short tail so a cut note never clicks.
			// The vibraphone's melody is damped sooner so its steps do not smear.
			const float RingRelease = RequestedTimbre == ETimbre::WineGlass || RequestedTimbre == ETimbre::BowedVibraphone
					|| RequestedTimbre == ETimbre::HandChimes ? 0.9f
				: RequestedTimbre == ETimbre::OceanDrum || RequestedTimbre == ETimbre::SuspendedCymbal ? 1.2f
				: RequestedTimbre == ETimbre::CelloTremolo || RequestedTimbre == ETimbre::Contrabass ? 0.5f
				: RequestedTimbre == ETimbre::Vibraphone ? 0.4f
				: RequestedTimbre == ETimbre::ViolinSection || RequestedTimbre == ETimbre::ViolaSection
					|| RequestedTimbre == ETimbre::ViolinTremolo ? 0.6f
				: RequestedTimbre == ETimbre::Clarinet || RequestedTimbre == ETimbre::Oboe || RequestedTimbre == ETimbre::MutedHorn ? 0.2f
				: RequestedTimbre == ETimbre::Trombone || RequestedTimbre == ETimbre::Organ ? 0.3f
				: RequestedTimbre == ETimbre::Marimba ? 0.25f
				: RequestedTimbre == ETimbre::Piano ? 0.3f : RequestedTimbre == ETimbre::ConcertHarp ? 0.2f
				: RequestedTimbre == ETimbre::ContrabassTremolo || RequestedTimbre == ETimbre::ViolaTremolo ? 0.6f
				: RequestedTimbre == ETimbre::ContrabassPizzicato ? 0.2f
				: RequestedTimbre == ETimbre::Xylophone || RequestedTimbre == ETimbre::ViolinPizzicato ? 0.15f
				: RequestedTimbre == ETimbre::CelloSpiccato || RequestedTimbre == ETimbre::CelloSpiccatoSoft ? 0.15f
				: RequestedTimbre == ETimbre::TubularBells || RequestedTimbre == ETimbre::MusicalSawHeld ? 1.2f
				: RequestedTimbre == ETimbre::BigCatCello || RequestedTimbre == ETimbre::CelloCluster
					|| RequestedTimbre == ETimbre::CelloSwarm || RequestedTimbre == ETimbre::ViolaHarmony ? 0.6f
				: RequestedTimbre == ETimbre::ClassicalGuitar ? 0.3f
				: RequestedTimbre == ETimbre::SleighBells ? 0.4f
				: RequestedTimbre == ETimbre::Hang ? 0.8f
				: RequestedTimbre == ETimbre::SneakyBass ? 0.3f
				: RequestedTimbre == ETimbre::ButtonAccordion ? 0.2f
				: RequestedTimbre == ETimbre::Clavisynth || RequestedTimbre == ETimbre::ToyWhistle ? 0.3f
				: RequestedTimbre == ETimbre::TubaSustain || RequestedTimbre == ETimbre::TimpaniRoll
					|| RequestedTimbre == ETimbre::SoloViolinTremolo ? 0.6f
				: RequestedTimbre == ETimbre::CymbalBowedSmall ? 0.4f
				: RequestedTimbre == ETimbre::TrumpetStraightMute || RequestedTimbre == ETimbre::GiantMalletDrum
					|| RequestedTimbre == ETimbre::BallWhistle ? 0.3f
				: RequestedTimbre == ETimbre::BalafonTraditional || RequestedTimbre == ETimbre::LogDrum
					|| RequestedTimbre == ETimbre::TimpaniSnare || RequestedTimbre == ETimbre::Zap ? 0.2f
				: RequestedTimbre == ETimbre::ViolaSpiccato || RequestedTimbre == ETimbre::SaxelloStaccato
					|| RequestedTimbre == ETimbre::TenorRecorderStaccato ? 0.15f
				: RequestedTimbre == ETimbre::GongScrape || RequestedTimbre == ETimbre::CymbalBowed
					|| RequestedTimbre == ETimbre::SirenWhistle ? 0.6f
				: RequestedTimbre == ETimbre::DanTranhTremolo ? 0.4f
				// The venues' plucked strings ring past the note: the oud a little, the zither long.
				: RequestedTimbre == ETimbre::Oud ? 0.3f
				: RequestedTimbre == ETimbre::DanTranh ? 0.6f
				: RequestedTimbre == ETimbre::TromboneFall || RequestedTimbre == ETimbre::BassDrumLarge ? 0.3f
				: RequestedTimbre == ETimbre::HarpsichordLute || RequestedTimbre == ETimbre::BalafonHard
					|| RequestedTimbre == ETimbre::GiantStickDrum
					|| RequestedTimbre == ETimbre::TambourineRoll || RequestedTimbre == ETimbre::GuiroScrape ? 0.2f
				: RequestedTimbre == ETimbre::OcarinaStaccato || RequestedTimbre == ETimbre::OboeStaccato
					|| RequestedTimbre == ETimbre::TenorSaxStaccato
					|| RequestedTimbre == ETimbre::BassRecorderStaccato ? 0.15f
				: RequestedTimbre == ETimbre::HiHat || RequestedTimbre == ETimbre::CamoShaker ? 0.1f
				: RequestedTimbre == ETimbre::TubularGlockenspiel ? 0.9f
				: RequestedTimbre == ETimbre::Triangle ? 0.6f
				: RequestedTimbre == ETimbre::ClashCymbal ? 0.4f
				: RequestedTimbre == ETimbre::TromboneBuzz || RequestedTimbre == ETimbre::GrandPiano
					|| RequestedTimbre == ETimbre::Flexatone ? 0.3f
				: RequestedTimbre == ETimbre::Harmonica || RequestedTimbre == ETimbre::GiantHandDrum ? 0.2f
				: RequestedTimbre == ETimbre::TubaStaccato || RequestedTimbre == ETimbre::PiccoloStaccato
					|| RequestedTimbre == ETimbre::HornStaccato
					|| RequestedTimbre == ETimbre::ClarinetStaccato
					|| RequestedTimbre == ETimbre::ViolaPizzicato ? 0.15f
				: RequestedTimbre == ETimbre::Cabasa || RequestedTimbre == ETimbre::Slapstick
					|| RequestedTimbre == ETimbre::RopeSnareOff || RequestedTimbre == ETimbre::RopeSnareOn
					|| RequestedTimbre == ETimbre::Agogo ? 0.1f
				: RequestedTimbre == ETimbre::Glockenspiel ? 0.9f
				: RequestedTimbre == ETimbre::DrumRub || RequestedTimbre == ETimbre::Bubbles || RequestedTimbre == ETimbre::BellTree
					|| RequestedTimbre == ETimbre::BrakeDrumBowed || RequestedTimbre == ETimbre::VibraRing ? 1.2f
				: RequestedTimbre == ETimbre::Didgeridoo || RequestedTimbre == ETimbre::BaritoneSaxSubtone
					|| RequestedTimbre == ETimbre::BagpipeDrone ? 0.5f
				: RequestedTimbre == ETimbre::ConcertGong ? 1.2f
				: RequestedTimbre == ETimbre::ClarinetChalumeau ? 0.4f
				// A pianist's staccato: the dampers fall on the string soon after the key lifts.
				: RequestedTimbre == ETimbre::GrandPianoStaccato || RequestedTimbre == ETimbre::GrandPianoAccent ? 0.15f
				// The Obsidian Plains: the theme's notes stop cleanly, the pedalled strikes and the glass ring on.
				: RequestedTimbre == ETimbre::OsirisPiano ? 0.2f
				: RequestedTimbre == ETimbre::OsirisPianoPedal ? 0.5f
				: RequestedTimbre == ETimbre::StruckGlass ? 0.4f
				// The Halaetan Isles: the trombone's notes fade like the brass, the harpsichord's
				// quills damp quickly, the snare's head gets a short tail.
				: RequestedTimbre == ETimbre::OldTrombone ? 0.3f
				// The low-brass drive's staccato war tuba stops short.
				: RequestedTimbre == ETimbre::WarTubaStaccato ? 0.15f
				: RequestedTimbre == ETimbre::HarpsichordEnglish ? 0.2f
				: RequestedTimbre == ETimbre::SnareDrum ? 0.1f
				// Aerlinthe: the war tuba's notes fade like the clip's, the high cello like the section.
				: RequestedTimbre == ETimbre::WarTuba ? 0.4f
				: RequestedTimbre == ETimbre::CelloSectionHigh ? 0.5f
				// Vissidal: the kalimba's tines ring, the small frame drum gets a short tail.
				: RequestedTimbre == ETimbre::KalimbaTanzania ? 0.6f
				: RequestedTimbre == ETimbre::FrameDrumSmall ? 0.1f
				// Aphus Lassel: the bear sax breathes off, the kalimba's tines ring, the open conga and the tuned tom get a short tail.
				: RequestedTimbre == ETimbre::BaritoneSax ? 0.3f
				: RequestedTimbre == ETimbre::KalimbaKenya ? 0.5f
				: RequestedTimbre == ETimbre::CongaOpen ? 0.1f
				: RequestedTimbre == ETimbre::TomMalletTuned ? 0.1f
				// Asheron's Isle: the harpsichord's quills damp, the trumpet fades, the distant bells ring on.
				: RequestedTimbre == ETimbre::HarpsichordFrench ? 0.2f
				: RequestedTimbre == ETimbre::TrumpetSustain ? 0.4f
				: RequestedTimbre == ETimbre::TubularBells2 ? 1.0f
				// Marae Lassel: the ocarina breathes off, the low harp and cello ring like their sets.
				: RequestedTimbre == ETimbre::OcarinaSmall ? 0.3f
				: RequestedTimbre == ETimbre::FolkHarpLow ? 0.2f
				: RequestedTimbre == ETimbre::CelloSectionLow ? 0.6f
				// The Vesayen Isles: the forte fiddle stops crisply, the mallet tom gets a short tail.
				: RequestedTimbre == ETimbre::ViolinForte ? 0.2f
				: RequestedTimbre == ETimbre::TomMallet ? 0.1f
				// The Singularity Caul: the vibrato sax breathes off, the pedalled piano and the low bass ring.
				: RequestedTimbre == ETimbre::TenorSaxVibrato ? 0.4f
				: RequestedTimbre == ETimbre::GrandPianoPedalHigh ? 0.3f
				: RequestedTimbre == ETimbre::ContrabassLow ? 0.5f
				: RequestedTimbre == ETimbre::BassDrumCrescendo || RequestedTimbre == ETimbre::TimpaniCascade ? 0.3f
				: RequestedTimbre == ETimbre::RenaissanceOrgan || RequestedTimbre == ETimbre::BrakeDrum
					|| RequestedTimbre == ETimbre::Cowbell || RequestedTimbre == ETimbre::Vibraslap ? 0.3f
				: RequestedTimbre == ETimbre::Mbira || RequestedTimbre == ETimbre::MbiraNyunga ? 0.25f
				: RequestedTimbre == ETimbre::Harpsichord || RequestedTimbre == ETimbre::HarpsichordItalian
					|| RequestedTimbre == ETimbre::Balafon || RequestedTimbre == ETimbre::TenorSax
					|| RequestedTimbre == ETimbre::Saxello ? 0.2f
				: RequestedTimbre == ETimbre::WoodClick || RequestedTimbre == ETimbre::Bongo || RequestedTimbre == ETimbre::SnareTap
					|| RequestedTimbre == ETimbre::Cajon || RequestedTimbre == ETimbre::Maraca ? 0.1f
				: RequestedTimbre == ETimbre::ContrabassVibrato ? 0.5f
				: RequestedTimbre == ETimbre::TrumpetHarmon ? 0.3f
				: RequestedTimbre == ETimbre::ViolinSpiccato || RequestedTimbre == ETimbre::SoloViolinSpiccato
					|| RequestedTimbre == ETimbre::ContrabassSpiccato
					|| RequestedTimbre == ETimbre::TrumpetStaccato || RequestedTimbre == ETimbre::BassoonStaccato ? 0.15f
				: RequestedTimbre == ETimbre::Tom || RequestedTimbre == ETimbre::Conga || RequestedTimbre == ETimbre::SlitDrum
					|| RequestedTimbre == ETimbre::Ratchet || RequestedTimbre == ETimbre::Claves
					|| RequestedTimbre == ETimbre::Claps ? 0.1f : 0.0f;
			if (RingRelease > 0.0f)
			{
				Voice.ReleaseFrames = FMath::Max(1, FMath::RoundToInt(SampleRate * RingRelease));
			}
			Voice.Decay = 1.0f;
			Voice.Remaining = FMath::Min(Voice.Remaining,
				FMath::FloorToInt((Voice.Recording->Frames.Num() - 1) / Voice.SampleIncrement));
			if (SwellStep > 0.0f)
			{
				Voice.AttackStep = SwellStep;
			}
			return &Voice;
		}
		++MissingSamples;
	}
	if (ScoreParameters.bSamplesOnly)
	{
		Voice.bPlaying = false;
		return nullptr;
	}
	if (SwellStep > 0.0f)
	{
		Voice.AttackStep = SwellStep;
	}
	// A plucked string's upper modes lose energy faster than its fundamental.
	// Omit modes above the device's useful bandwidth, including at test rates.
	for (int32 Partial = 0; Partial < 8; ++Partial)
	{
		const int32 Harmonic = Partial + 1;
		if (Frequency * Harmonic < SampleRate * 0.45)
		{
			const float Position = FMath::Sin(Harmonic * 0.73f);
			Voice.Partials[Partial] = Partial == 0 ? 0.72f : 0.55f * Position * Position / Harmonic;
			if (Timbre == ETimbre::Bowed || Timbre == ETimbre::Violin || Timbre == ETimbre::Reed)
			{
				// Softened saw-like string modes; the reed favors odd harmonics.
				const float Color = Timbre == ETimbre::Reed && Harmonic % 2 == 0 ? 0.55f : 1.0f;
				Voice.Partials[Partial] = 0.7f * Color * FMath::Exp(-0.12f * Partial) / Harmonic;
			}
		}
		Voice.PartialDecays[Partial] = FMath::Exp(-static_cast<float>(Partial * Partial) / (SampleRate * 0.65f));
	}
	return &Voice;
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
		case EAcMusicInterior::Cavern: AddCavernScore(Bar, Eighth); return;
		case EAcMusicInterior::Delve: AddDelveScore(Bar, Eighth); return;
		case EAcMusicInterior::Ancient: AddAncientScore(Bar, Eighth); return;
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
		AddDesertScore(Bar, Eighth);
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
		AddMarshScore(Bar, Eighth);
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Snow)
	{
		AddSnowScore(Bar, Eighth);
		return;
	}
	if (ScoreParameters.Biome == EAcMusicBiome::Coast)
	{
		AddCoastScore(Bar, Eighth);
	}
}

void FAcMusicRenderer::BeginRegionTransition(int32 EighthsRemaining)
{
	if (bTransitionStarted || !Parameters.bActive)
	{
		return;
	}
	bTransitionStarted = true;
	for (FVoice& Voice : Voices)
	{
		if (Voice.Layer == ELayer::Ambient || Voice.Layer == ELayer::Instrument)
		{
			Voice.Remaining = FMath::Min(Voice.Remaining, FMath::RoundToInt(SampleRate * 0.18f));
			Voice.ReleaseFrames = FMath::Min(Voice.ReleaseFrames, Voice.Remaining);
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
			// Danger alone recolors the same key: a sounding melody note finishes within one
			// beat instead of being cut, so the darker harmony layers in. A new key, region or
			// root still clears modal notes promptly.
			// A beat in the playing grid's steps: a quarter (two eighths) in 4/4, 2/4 and 3/4, a dotted
			// quarter otherwise, counted in sixteenths on a sixteenth grid.
			const int32 BarEighths = EighthsPerBar / UnitsPerEighth;
			const int32 BeatEighths = (BarEighths == 8 || BarEighths == 4 || bQuarterBeats ? 2 : 3) * UnitsPerEighth;
			const int32 BeatFrames = FMath::Max(1, BeatEighths * 60 * SampleRate / EighthsPerMinute);
			for (FVoice& Voice : Voices)
			{
				const bool bCarryTonic = Voice.Layer == ELayer::Transition && ScoreParameters.RootMidi == NextRoot;
				const bool bModalClash = bHarmonyChanged && !bCarryTonic
					&& (Voice.bModal || bRegionChanged || ScoreParameters.RootMidi != NextRoot);
				if (bModalClash || (bSamplesOnlyChanged && !Voice.Recording))
				{
					const bool bFinishNote = bModalClash && !bKeyChanged && !(bSamplesOnlyChanged && !Voice.Recording);
					Voice.Remaining = FMath::Min(Voice.Remaining, bFinishNote ? BeatFrames : SampleRate / 25);
					Voice.ReleaseFrames = FMath::Min(Voice.ReleaseFrames, Voice.Remaining);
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
				Voice.Remaining = FMath::Min(Voice.Remaining, SampleRate / 25);
				Voice.ReleaseFrames = FMath::Min(Voice.ReleaseFrames, Voice.Remaining);
			}
		}
	}
	if (bResidentHint && bOnEighth)
	{
		bAddingResidentVoices = true;
		AddCreatureCue(ScoreParameters.ResidentCreature, Bar, EighthOfBar, 0.5f);
		bAddingResidentVoices = false;
	}
	if ((bEnvironment || bRestPresence) && bOnEighth && ScoreParameters.Creature != EAcMusicCreature::None
		&& !IsAcMusicVenue(ScoreParameters))
	{
		AddCreatureCue(ScoreParameters.Creature, Bar, EighthOfBar, bEnvironment ? 1.0f : 0.6f);
		// Servants fall silent in the rests; only the leader keeps watch there.
		if (bEnvironment && ScoreParameters.Servant != ScoreParameters.Creature)
		{
			AddServantAccent(Bar, EighthOfBar);
		}
	}
	if (bStingerPending && Eighth == 0)
	{
		bStingerPending = false;
		bStingerPlayed = true;
		LastStingerBar = ClockBar;
		AddEscalationStinger();
	}
	if (bOnEighth)
	{
		AddDangerDrive(EighthOfBar);
	}
	// In 4/4, the six-slot local figure follows a full bar with two breath slots.
	// Every layer uses this conductor's downbeats, never a second free-running clock.
	const int32 PlayerDegree = bOnEighth && EighthOfBar < 6 ? MusicCells[ScoreParameters.Melody][EighthOfBar] : -1;
	if (PlayerDegree >= 0 && !bTransitionStarted)
	{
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

double FAcMusicRenderer::PitchWobble(FVoice& Voice) const
{
	if (Voice.Wobble.DepthCents == 0.0f && Voice.Wobble.BendCents == 0.0f && Voice.Wobble.ScoopCents == 0.0f)
	{
		return 1.0;
	}
	const double Seconds = static_cast<double>(Voice.WobbleFrame++) / SampleRate;
	// Long settled and past its scoop, a wobble without a bend stops costing anything.
	if (Voice.Wobble.BendCents == 0.0f && Seconds > 8.0 * Voice.Wobble.DecaySeconds && Seconds > Voice.Wobble.ScoopSeconds)
	{
		Voice.Wobble.DepthCents = 0.0f;
		Voice.Wobble.ScoopCents = 0.0f;
		return 1.0;
	}
	return GetAcMusicPitchWobble(Voice.Wobble, Seconds);
}

float FAcMusicRenderer::RenderVoice(FVoice& Voice)
{
	if (Voice.DelayFrames > 0)
	{
		--Voice.DelayFrames;
		return 0.0f;
	}
	if (Voice.Recording)
	{
		const FAcMusicSample& Recording = *Voice.Recording;
		const int32 Index = static_cast<int32>(Voice.SamplePosition);
		if (Index + 1 >= Recording.Frames.Num() || Voice.Remaining <= 0)
		{
			Voice.bPlaying = false;
			return 0.0f;
		}
		const float Fraction = static_cast<float>(Voice.SamplePosition - Index);
		const float Sample = FMath::Lerp(Recording.FrameAt(Index), Recording.FrameAt(Index + 1), Fraction);
		Voice.SamplePosition += Voice.SampleIncrement * PitchWobble(Voice);
		Voice.Attack = FMath::Min(1.0f, Voice.Attack + Voice.AttackStep);
		const float Release = FMath::Min(1.0f, static_cast<float>(Voice.Remaining) / Voice.ReleaseFrames);
		if (--Voice.Remaining <= 0)
		{
			Voice.bPlaying = false;
		}
		return Sample * Voice.Envelope * Voice.Attack * (Voice.bQuadraticRelease ? Release * Release : Release);
	}
	const double Phase = Voice.Phase;
	const float Fundamental = static_cast<float>(FMath::Sin(Phase));
	Voice.Noise ^= Voice.Noise << 13;
	Voice.Noise ^= Voice.Noise >> 17;
	Voice.Noise ^= Voice.Noise << 5;
	const float White = static_cast<float>(Voice.Noise & 65535u) / 32768.0f - 1.0f;
	Voice.NoiseLow += (White - Voice.NoiseLow) * NoiseLowSlew;
	Voice.NoiseHigh += (White - Voice.NoiseHigh) * NoiseHighSlew;
	// Compensate white-noise energy per Hz when the device sample rate changes.
	const float Breath = (Voice.NoiseHigh - Voice.NoiseLow) * NoiseGain;
	float Sample = Fundamental;
	switch (Voice.Timbre)
	{
	case ETimbre::Pad:
		Sample = Fundamental * 0.60f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.3f
			+ static_cast<float>(FMath::Sin(Phase * 2.0)) * 0.07f;
		break;
	case ETimbre::Pluck:
	case ETimbre::Harp:
	case ETimbre::PizzicatoCello:
	case ETimbre::Bowed:
	case ETimbre::Violin:
	case ETimbre::Reed:
		{
			// Harmonic recurrence avoids eight separate oscillator evaluations.
			const float TwiceCosine = 2.0f * static_cast<float>(FMath::Cos(Phase));
			float Previous = 0.0f;
			float Current = Fundamental;
			Sample = 0.0f;
			for (int32 Partial = 0; Partial < 8; ++Partial)
			{
				Sample += Current * Voice.Partials[Partial];
				if (Voice.Timbre == ETimbre::Pluck || Voice.Timbre == ETimbre::Harp || Voice.Timbre == ETimbre::PizzicatoCello)
				{
					Voice.Partials[Partial] *= Voice.PartialDecays[Partial];
				}
				if (Voice.Partials[Partial] < 0.000001f)
				{
					Voice.Partials[Partial] = 0.0f;
				}
				const float Next = TwiceCosine * Current - Previous;
				Previous = Current;
				Current = Next;
			}
			if (Voice.Timbre == ETimbre::Bowed || Voice.Timbre == ETimbre::Violin)
			{
				Sample = Sample * 0.83f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.12f
					+ Breath * 0.085f;
				Sample *= 0.93f + 0.07f * static_cast<float>(FMath::Sin(Voice.ModulationPhase * 2.0));
			}
			else if (Voice.Timbre == ETimbre::Reed)
			{
				Sample += Breath * (0.16f + Voice.Transient * 0.10f);
			}
			else
			{
				Sample += Breath * Voice.Transient * 0.12f;
			}
		}
		break;
	case ETimbre::Bell:
		Sample = Fundamental * 0.8f;
		if (Voice.Partials[3] > 0.0f)
		{
			Sample += static_cast<float>(FMath::Sin(Phase * 4.0)) * 0.20f * Voice.Transient;
		}
		break;
	case ETimbre::Flute:
		Sample = Fundamental * 0.82f + Breath * 0.18f;
		if (Voice.Partials[1] > 0.0f)
		{
			Sample += static_cast<float>(FMath::Sin(Phase * 2.0)) * 0.10f;
		}
		Sample *= 0.97f + 0.03f * static_cast<float>(FMath::Sin(Voice.ModulationPhase));
		break;
	case ETimbre::Drum:
		Sample = Fundamental * 0.78f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.15f
			+ Breath * Voice.Transient * 0.6f;
		Voice.PitchMultiplier += (1.0f - Voice.PitchMultiplier) * PitchSlew;
		break;
	case ETimbre::Shaker:
		Sample = Breath * 1.6f;
		break;
	case ETimbre::Wood:
		Sample = Fundamental * 0.45f + static_cast<float>(FMath::Sin(Voice.SecondaryPhase)) * 0.30f
			+ Breath * Voice.Transient * 0.65f;
		break;
	}
	const double VibratoDepth = Voice.Timbre == ETimbre::Flute ? 0.0025 : Voice.Timbre == ETimbre::Bowed ? 0.0018
		: Voice.Timbre == ETimbre::Reed ? 0.0012 : 0.0;
	const double Vibrato = VibratoDepth > 0.0
		? 1.0 + VibratoDepth * Voice.Attack * FMath::Sin(Voice.ModulationPhase) : Voice.PitchMultiplier;
	Voice.Phase += Voice.PhaseStep * Vibrato * PitchWobble(Voice);
	if (Voice.Phase >= MusicTwoPi)
	{
		Voice.Phase -= MusicTwoPi;
	}
	Voice.SecondaryPhase += Voice.PhaseStep * (Voice.Timbre == ETimbre::Drum ? 1.59 * Voice.PitchMultiplier
		: Voice.Timbre == ETimbre::Wood ? 2.73 : 1.0025);
	if (Voice.SecondaryPhase >= MusicTwoPi)
	{
		Voice.SecondaryPhase -= MusicTwoPi;
	}
	Voice.ModulationPhase += ModulationStep;
	if (Voice.ModulationPhase >= MusicTwoPi)
	{
		Voice.ModulationPhase -= MusicTwoPi;
	}
	Voice.Transient *= Voice.TransientDecay;
	Voice.Attack = FMath::Min(1.0f, Voice.Attack + Voice.AttackStep);
	const float Release = FMath::Min(1.0f, static_cast<float>(Voice.Remaining) / Voice.ReleaseFrames);
	Sample *= Voice.Envelope * Voice.Attack * Release;
	Voice.Envelope *= Voice.Decay;
	if (--Voice.Remaining <= 0)
	{
		Voice.bPlaying = false;
	}
	return Sample;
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
