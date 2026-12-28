#pragma once

#include "CoreTypes.h"

enum class EAcMusicBiome : uint8
{
	Grassland, Forest, Desert, Snow, Interior, Highlands, Marsh, Coast
};

// Append only: console and audition values index this order.
enum class EAcMusicCreature : uint8
{
	None, Drudge, Insect, Beast, Undead, Other, Lugian, Virindi, Banderling, Tusker, Golem,
	Shadow, Grievver, Tumerok, Monouga, Burun, Mosswart, Idol,
	Olthoi, Shreth, Armoredillo, Wisp, Sclavus, Rat, Moarsman, Elemental, HollowMinion, Simulacrum, Touched,
	Niffis, Reedshark, Crystal, Ursuin, Gromnie, ShallowsShark, ViamontianKnight, Slithis, Eater,
	Zefir, Mattekar, Carenzi, Remoran, Ruschk, Mite, Chittick, Thrungus,
	Mukkir, Knath, Fiun, GearKnight, Margul, Siraluun, Harvest,
	Toys, Snowman, FireElemental, FrostElemental, LightningElemental, AcidElemental,
	Outlaw, Anekshay, Gurog
};

// Every family, None included; clamps and name tables follow it as families are appended.
inline constexpr int32 AcMusicCreatureCount = static_cast<int32>(EAcMusicCreature::Gurog) + 1;

// What kind of interior the player is in, from tools/music/build_interior_classes.py: a
// dungeon's tileset class, a friendly hub or housing, a tavern or casino building, the
// training academy a new character starts in, a town's meeting hall, the Marketplace of Dereth, the
// Wedding Hall, an arena, or a culture's great library.
// Append only: console and audition values index this order.
enum class EAcMusicInterior : uint8
{
	Dungeon, Hive, Cavern, Delve, Citadel, Ancient, Sewer, Forge, Housing, Friendly, Tavern, Casino, Academy, MeetingHall,
	Marketplace, WeddingHall, Arena, Library
};

inline constexpr int32 AcMusicInteriorCount = static_cast<int32>(EAcMusicInterior::Library) + 1;

// The named region the player stands in outdoors, from tools/music/build_named_regions.py:
// the named islands and the mainland's Obsidian Plains. When a region carries a score of its
// own, the score resolves interior > town > named region > coast > terrain biome
// (HasAcMusicNamedRegionScore lists the scored regions); the other regions are reported and fall
// through.
// Append only: console and audition values index this order.
enum class EAcMusicNamedRegion : uint8
{
	None, Aerlinthe, DarkIsle, Vissidal, AsheronsIsle, AphusLassel, MaraeLassel, SingularityCaul, VesayenIsles,
	HalaetanIsles, ObsidianPlains, NorthernDirelands
};

inline constexpr int32 AcMusicNamedRegionCount = static_cast<int32>(EAcMusicNamedRegion::NorthernDirelands) + 1;

enum class EAcMusicRegion : uint8
{
	Biome, Sho, Aluvian, Gharundim
};

enum class EAcMusicInstrument : uint8
{
	Off, Lute, Flute, Drum
};

enum class EAcMusicPhrase : uint8
{
	Passage, Development, Release, Rest
};

// The danger drives (card 82): the global pool (cello spiccato, low brass, contrabass and big
// drums) and the regional war drums, tremolo dread and Spanish compas. Append only: audition values name them.
enum class EAcMusicDangerDrive : uint8
{
	None, CelloSpiccato, LowBrass, ContrabassDrums, WarDrums, TremoloDread, SpanishCompas
};

struct FAcMusicParameters
{
	bool bActive = false;
	bool bAcoustic = true;
	bool bSamplesOnly = false;
	float Danger = 0.0f;
	float TownActivity = 0.0f;
	EAcMusicBiome Biome = EAcMusicBiome::Grassland;
	// Which interior score plays while Biome is Interior.
	EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
	EAcMusicRegion Region = EAcMusicRegion::Biome;
	// The named region outdoors, None elsewhere: reported, and a scored region plays its own score.
	EAcMusicNamedRegion NamedRegion = EAcMusicNamedRegion::None;
	EAcMusicCreature Creature = EAcMusicCreature::None;
	// A servant family of the leading creature: a thin accent under its cue, never a second cue.
	EAcMusicCreature Servant = EAcMusicCreature::None;
	// The family that lives in this dungeon (tools/music/build_dungeon_residents.py): a rare,
	// quiet hint of its cue while no creature is near and nothing threatens. None elsewhere.
	EAcMusicCreature ResidentCreature = EAcMusicCreature::None;
	// Any hostile contact on the radar, a silent one (a statue, a human) included: Creature
	// stays None for those, but the resident hint still steps aside.
	bool bHostilePresent = false;
	EAcMusicInstrument Instrument = EAcMusicInstrument::Off;
	int32 Melody = 0;
	int32 RootMidi = 50;
	uint32 Seed = 1;
	// An audition's chosen danger drive; None lets the pool choose.
	EAcMusicDangerDrive ForcedDrive = EAcMusicDangerDrive::None;
	// An audition's chosen named-region theme, biome track or venue piece (0 the approved one, 1
	// and 2 its alternates); -1 lets the rotation choose.
	int32 ForcedTheme = -1;
	// Before the world: the character list and creation play the main theme (Music card 92).
	// The domain sets it with Biome Interior, so the theme routes as a venue.
	bool bMainTheme = false;
};

enum class EAcMusicSampleInstrument : uint8;

// A note no recording covers: its instrument and pitch, and what the score was playing.
struct FAcMusicMissingNote
{
	EAcMusicSampleInstrument Instrument{};
	int32 MidiNote = 0;
	const TCHAR* ScorePart = TEXT("");
	double Seconds = 0.0;
	uint64 ScoreBar = 0;
	EAcMusicDangerDrive Drive = EAcMusicDangerDrive::None;
	FAcMusicParameters Score{};
};

struct FAcMusicDiagnostics
{
	static constexpr int32 MaxMissingNotes = 8;
	uint64 RenderedFrames = 0;
	uint64 Bar = 0;
	uint64 ScoreBar = 0;
	int32 MeterNumerator = 6;
	int32 MeterDenominator = 8;
	int32 BeatsPerMinute = 80;
	bool bTransitionPending = false;
	float Peak = 0.0f;
	// The score's own peak before the shared hall: zero while it rests, even as the room rings.
	float DryPeak = 0.0f;
	float TownActivity = 0.0f;
	int32 ActiveVoices = 0;
	int32 AmbientVoices = 0;
	int32 CreatureVoices = 0;
	int32 DangerVoices = 0;
	int32 InstrumentVoices = 0;
	int32 LoadedSamples = 0;
	int32 SampleVoices = 0;
	uint64 MissingSamples = 0;
	// The first notes that had no recording, each instrument and pitch once (LogAcMusicMissingNotes).
	FAcMusicMissingNote MissingNotes[MaxMissingNotes]{};
	int32 MissingNoteCount = 0;
	// The missing samples that were notes faded out early, because the disk was too slow for them (#9629).
	uint64 LateStreams = 0;
	EAcMusicPhrase Phrase = EAcMusicPhrase::Passage;
	// Zero-based position within this phrase, with the current bar included in remaining.
	int32 PhraseBar = 0;
	int32 PhraseBarsRemaining = 4;
	bool bDarkMode = false;
	// Danger alone: a dungeon is always dark, but only a threat adds the creature cues'
	// danger-only voices.
	bool bThreatened = false;
	EAcMusicBiome Biome = EAcMusicBiome::Grassland;
	EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
	EAcMusicRegion Region = EAcMusicRegion::Biome;
	// The key the mix plays in: the requested root plus the playing score's own offset.
	int32 RootMidi = 50;
	// The danger drive playing now; None outside an engagement.
	EAcMusicDangerDrive DangerDrive = EAcMusicDangerDrive::None;
	// The theme a named region's score plays this piece, or the track a rotating biome's piece
	// plays (0 the approved one, 1 and 2 its alternates); -1 while neither plays.
	int32 Theme = -1;
	EAcMusicCreature ResidentCreature = EAcMusicCreature::None;
	// Whether the resident hint sounds in the current bar, and its voices still sounding.
	bool bResidentHint = false;
	int32 ResidentVoices = 0;
};
