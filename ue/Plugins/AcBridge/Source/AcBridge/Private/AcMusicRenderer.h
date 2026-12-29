#pragma once

#include "AcMusicDangerDrives.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicParameters.h"
#include "AcMusicReverb.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Templates/SharedPointer.h"

class FAcMusicSampleBank;
class FAcMusicStream;
struct FAcMusicSample;
enum class EAcMusicSampleInstrument : uint8;

// A note's pitch curve: a fixed bend plus a wobble that settles, the jelly "boing", plus a scoop
// that starts ScoopCents away and glides straight onto the note over ScoopSeconds (a flute
// leaning up into a long note). Zero leaves the note exactly as recorded.
struct FAcMusicPitchWobble
{
	float BendCents = 0.0f;
	float DepthCents = 0.0f;
	float RateHz = 0.0f;
	float DecaySeconds = 0.0f;
	float ScoopCents = 0.0f;
	float ScoopSeconds = 0.0f;
};

// The playback-rate multiplier the wobble gives a note Seconds after it starts.
double GetAcMusicPitchWobble(const FAcMusicPitchWobble& Wobble, double Seconds);

// Ends a note within Frames, over its own release or, with bFadeThroughout, over all that is left. A note already fading
// goes on from its level. Remaining over ReleaseFrames, at most 1, is that level.
void EndAcMusicNoteWithin(int32& Remaining, int32& ReleaseFrames, int32 Frames, bool bFadeThroughout = false);

// One turn in radians, for the voices' oscillators and the score's pitch wobble.
inline constexpr double MusicTwoPi = 6.28318530717958647692;

// A note the Vesayen fiddle starts within one eighth: DelayEighths after the step, held for
// LengthEighths, at Semitones above the root before danger darkens it.
struct FAcVesayenFiddleNote
{
	int32 Semitones = 0;
	float DelayEighths = 0.0f;
	float LengthEighths = 0.0f;
	bool bGrace = false;
};

// The fiddle's notes starting in ThemeStep (0-47) of jig Theme (0 the approved one, 1 and 2 its
// alternates): the theme note on its step and, in a grace statement, the grace into the next
// long note, a sixteenth before that note lands. Returns how many it wrote.
int32 GetAcVesayenFiddleNotes(int32 Theme, int32 ThemeStep, bool bGraces, bool bInterlude, FAcVesayenFiddleNote (&OutNotes)[2]);

struct FAcLandscapePosition;

// Whether the harpsichord leads Asheron's Isle's theme at Position of a piece with this
// variation (the trumpet leads the other halves).
bool IsAcAsheronHarpsichordHalf(const FAcLandscapePosition& Position, uint32 PieceVariation);

// The Vissidal harp's note starting at ThemeStep (0-47) of theme Theme (0 the approved one, 1 and
// 2 its alternates), in semitones from the root, and its written length in eighths; false where
// no note starts.
bool GetAcVissidalHarpNote(int32 Theme, int32 ThemeStep, bool bAnswerHalf, int32& OutTone, int32& OutEighths);

// The Aluvian tavern's dynamics, in dB, at Eighth (0-5) of StatementBar (0-15): the 1 loudest
// and the bar sliding down from it, each two-bar phrase opening strong and falling away, the A
// part settled and the B part lifting and building through its last bars.
float GetAcTavernLevelDb(int32 StatementBar, int32 Eighth);

// Whether a kalimba sparkle on Tone at ThemeStep stays a semitone (in any octave) clear of every
// Vissidal harp note of theme Theme still sounding there, the notes ringing past their written
// length included.
bool IsAcVissidalSparkleClear(int32 Theme, int32 ThemeStep, bool bAnswerHalf, bool bDark, int32 Tone);

// Logs the missing notes whose instrument and pitch are not in InOutLogged yet. Never from the audio
// thread, which only keeps them.
void LogAcMusicMissingNotes(const FAcMusicDiagnostics& Diagnostics, TSet<uint32>& InOutLogged);

// Audio-thread-owned, allocation-free score and stereo synthesizer. All timing is
// derived from rendered frames; regional meter changes preserve the sample clock.
class FAcMusicRenderer final
{
public:
	explicit FAcMusicRenderer(int32 InSampleRate, TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> InSampleBank = nullptr);
	void SetParameters(const FAcMusicParameters& InParameters);
	// Adopts a bank that finished loading after the renderer started.
	void SetSampleBank(const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& InSampleBank);
	// Plays recordings past their locked openings from InStream, which must outlive the renderer's
	// last Render. The game always sets one; without it whole recordings are read through their
	// mapping, which can wait on the disk: offline renders and tests only.
	void SetStream(FAcMusicStream* InStream) { Stream = InStream; }
	void Render(float* OutStereo, int32 NumFrames);
	FAcMusicDiagnostics GetDiagnostics() const;

private:
	enum class ETimbre : uint8
	{
		Pad, Pluck, Bell, Flute, Drum, Shaker, Bowed, Reed, Wood, Violin, PizzicatoCello, Harp,
		ConcertFlute, Psaltery, Tambourine, FingerCymbal, Timpani, BassDrum, Gong, Horn,
		WineGlass, BowedVibraphone, Clarinet, CelloTremolo, OceanDrum, Guiro, Tuba, Anvil, CelloSpiccato, CelloSpiccatoSoft,
		ViolinSection, ViolaSection, Oboe, AltoRecorder, MutedHorn, FluteVibrato, Strumstick,
		BassRecorder, Vibraphone, HandChimes, ViolinTremolo, Contrabass, SuspendedCymbal,
		Trombone, Marimba,
		Piano, Organ, ConcertHarp, Xylophone,
		ContrabassPizzicato, ContrabassTremolo, ViolaTremolo, ViolinPizzicato,
		TrumpetHarmon, ContrabassVibrato, ViolinSpiccato, Ratchet, Tom, TrumpetStaccato, ContrabassSpiccato,
		Conga, Ocarina, Claves, BassoonStaccato, SlitDrum, TubularBells,
		Harpsichord, WoodClick, DrumRub, Balafon, Bongo, Mbira, BrakeDrum, Glockenspiel, BellTree, Didgeridoo, Maraca,
		HarpsichordItalian, SnareTap, TenorSax, Bubbles, RenaissanceOrgan, BrakeDrumBowed, VibraRing, Saxello, Cajon,
		MbiraNyunga, Cowbell, Vibraslap,
		Harmonica, Cabasa, TromboneBuzz, Slapstick, TubularGlockenspiel, Triangle, TubaStaccato, RopeSnareOff,
		PiccoloStaccato, Agogo, ViolaPizzicato, ClashCymbal, HornStaccato, RopeSnareOn, ClarinetStaccato,
		Flexatone, GrandPiano, GiantHandDrum,
		OcarinaStaccato, SirenWhistle, TromboneFall, GongScrape, OboeStaccato, TambourineRoll, DanTranhTremolo,
		CymbalBowed, TenorSaxStaccato, GiantStickDrum, BassDrumLarge, HarpsichordLute, HiHat, BalafonHard,
		GuiroScrape, BassRecorderStaccato, CamoShaker,
		TubaSustain, TimpaniRoll, ViolaSpiccato, Zap, SoloViolinTremolo, CymbalBowedSmall, TrumpetStraightMute,
		TimpaniSnare, SaxelloStaccato, GiantMalletDrum, TenorRecorderStaccato, BallWhistle, BalafonTraditional,
		LogDrum, Clavisynth, ToyWhistle, SleighBells, MusicalSawHeld,
		BigCatCello, CelloCluster, CelloSwarm, ViolaHarmony, ClassicalGuitar,
		ButtonAccordion, Hang, SneakyBass, SoloViolinSpiccato,
		BaritoneSaxSubtone, BassDrumCrescendo, ConcertGong, TimpaniCascade, BagpipeDrone, ClarinetChalumeau, GrandPianoStaccato, GrandPianoAccent, OsirisPiano, OsirisPianoPedal, StruckGlass,
		OldTrombone, HarpsichordEnglish, SnareDrum, WarTuba, CelloSectionHigh, TenorSaxVibrato, GrandPianoPedalHigh, ContrabassLow, WarTubaStaccato, ViolinForte, TomMallet, OcarinaSmall, FolkHarpLow, CelloSectionLow, HarpsichordFrench, TrumpetSustain, TubularBells2, BaritoneSax, KalimbaKenya, CongaOpen, TomMalletTuned, KalimbaTanzania, FrameDrumSmall,
		Darbuka, Oud, DanTranh, Claps
	};
	// A player's timing and touch: a few milliseconds late and a little louder or softer.
	struct FHumanTouch
	{
		float LateSeconds = 0.0f;
		float Lift = 1.0f;
	};
	enum class ELayer : uint8 { Ambient, Creature, Danger, Instrument, Transition };
	struct FVoice
	{
		ETimbre Timbre = ETimbre::Pad;
		ELayer Layer = ELayer::Ambient;
		bool bPlaying = false;
		bool bModal = false;
		// Started by a dungeon's resident hint: released as soon as the hint must step aside.
		bool bResident = false;
		bool bQuadraticRelease = false;
		double Phase = 0.0;
		double PhaseStep = 0.0;
		double SecondaryPhase = 0.0;
		double ModulationPhase = 0.0;
		float Partials[8]{};
		float PartialDecays[8]{};
		float NoiseLow = 0.0f;
		float NoiseHigh = 0.0f;
		float Transient = 1.0f;
		float TransientDecay = 0.0f;
		float PitchMultiplier = 1.0f;
		float Envelope = 0.0f;
		float Decay = 0.0f;
		float Attack = 0.0f;
		float AttackStep = 0.0f;
		float Left = 0.0f;
		float Right = 0.0f;
		int32 Remaining = 0;
		int32 ReleaseFrames = 1;
		// Frames of silence before the note starts: places notes between eighth steps.
		int32 DelayFrames = 0;
		// Share of this voice sent to the hall: themes most, percussion and the drive least.
		float Send = 1.0f;
		uint32 Noise = 1;
		const FAcMusicSample* Recording = nullptr;
		double SamplePosition = 0.0;
		double SampleIncrement = 1.0;
		// The pitch curve and the frames the note has sounded, which it follows.
		FAcMusicPitchWobble Wobble{};
		int32 WobbleFrame = 0;
		// Whether the stream took the note, and the frame it may read up to.
		bool bStreamed = false;
		int32 StreamEndFrame = 0;
		// Counts down once the next block is late: the note fades out on what it has.
		int32 LateFramesLeft = 0;
	};
	void AdvanceScore();
	void BeginRegionTransition(int32 EighthsRemaining);
	// Counts a note no recording covers, and keeps each instrument and pitch once for the log.
	void CountMissingSample(EAcMusicSampleInstrument Instrument, int32 MidiNote);
	void AddAmbientScore(uint64 Bar, int32 Eighth);
	void AddGrasslandScore(uint64 Bar, int32 Eighth);
	void AddForestScore(uint64 Bar, int32 Eighth);
	void AddForestOvercastPines(uint64 Bar, int32 Eighth);
	void AddForestQuietSpire(uint64 Bar, int32 Eighth);
	void AddForestDeepwoodStride(uint64 Bar, int32 Eighth);
	void AddForestPineRidge(uint64 Bar, int32 Eighth);
	void AddDesertScore(uint64 Bar, int32 Eighth);
	void AddDesertStarlitOasis(uint64 Bar, int32 Unit);
	void AddDesertCaravanHorizon(uint64 Bar, int32 Unit);
	void AddDesertSandstoneRuins(uint64 Bar, int32 Unit);
	void AddDesertSunwind(uint64 Bar, int32 Unit);
	void AddDesertTownScore(uint64 Bar, int32 Eighth);
	void AddShoScore(uint64 Bar, int32 Eighth);
	void AddAluvianScore(uint64 Bar, int32 Eighth);
	void AddSnowScore(uint64 Bar, int32 Eighth);
	void AddSnowSunlitSnowfield(uint64 Bar, int32 Unit);
	void AddSnowFrozenRidge(uint64 Bar, int32 Unit);
	void AddSnowCrispPass(uint64 Bar, int32 Unit);
	void AddSnowNorthernGale(uint64 Bar, int32 Unit);
	void AddInteriorScore(uint64 Bar, int32 Eighth);
	void AddCitadelScore(uint64 Bar, int32 Eighth);
	void AddCavernScore(uint64 Bar, int32 Eighth);
	void AddDelveScore(uint64 Bar, int32 Eighth);
	void AddAncientScore(uint64 Bar, int32 Eighth);
	void AddSewerScore(uint64 Bar, int32 Eighth);
	void AddForgeScore(uint64 Bar, int32 Eighth);
	enum class EDungeonPart : uint8 { Lead, Answer, Bed, Color, Motion };
	struct FDungeonNote
	{
		float Step = 0.0f;
		ETimbre Timbre = ETimbre::Pluck;
		int32 Semitones = 0;
		float Eighths = 1.0f;
		float Gain = 0.0f;
		float Pan = 0.0f;
		float AttackEighths = 0.0f;
		float ReleaseEighths = 0.0f;
		EDungeonPart Part = EDungeonPart::Lead;
		int32 RecordingRootMidi = 60;
		uint32 RecordingVariation = 0;
	};
	void AddDungeonNotes(uint64 Bar, int32 Eighth, TConstArrayView<FDungeonNote> Notes, float Makeup);
	void AddHiveScore(uint64 Bar, int32 Eighth);
	// The interiors' alternate tracks (Music card 105), one a piece in turn with the approved score:
	// Stone below's "Sunken hall" and "Torchbearers", Resin dark's "Amber" and "Worker lines",
	// Citadel's "Torchlit keep", "Watchman's vault" and "Iron battlements", Cavern's "Crystal
	// grotto", "Dank hollows" and "Deep chasm", Delve's "Vaulted archive", "Lantern prowl",
	// "Sunken cloister" and "Torchlit descent", and Ancient's "Yalain cloister", "Sunken
	// reliquary", "Falatacot procession" and "Obsidian steps".
	void AddStoneSunkenHall(uint64 Bar, int32 Eighth);
	void AddStoneTorchbearers(uint64 Bar, int32 Eighth);
	void AddResinAmber(uint64 Bar, int32 Eighth);
	void AddResinWorkerLines(uint64 Bar, int32 Eighth);
	void AddCitadelTorchlitKeep(uint64 Bar, int32 Eighth);
	void AddCitadelWatchmansVault(uint64 Bar, int32 Eighth);
	void AddCitadelIronBattlements(uint64 Bar, int32 Eighth);
	void AddCavernCrystalGrotto(uint64 Bar, int32 Eighth);
	void AddCavernDankHollows(uint64 Bar, int32 Eighth);
	void AddCavernDeepChasm(uint64 Bar, int32 Eighth);
	void AddDelveVaultedArchive(uint64 Bar, int32 Unit);
	void AddDelveLanternProwl(uint64 Bar, int32 Unit);
	void AddDelveSunkenCloister(uint64 Bar, int32 Unit);
	void AddDelveTorchlitDescent(uint64 Bar, int32 Unit);
	void AddAncientYalainCloister(uint64 Bar, int32 Unit);
	void AddAncientSunkenReliquary(uint64 Bar, int32 Unit);
	void AddAncientFalatacotProcession(uint64 Bar, int32 Unit);
	void AddAncientObsidianSteps(uint64 Bar, int32 Unit);
	void AddFriendlyScore(uint64 Bar, int32 Eighth);
	void AddHighlandsScore(uint64 Bar, int32 Eighth);
	// The biomes' alternate tracks (Music card 104), one a piece in turn with the approved score:
	// Grassland's "Long grass" and "Drover's way", Highlands' "Cairn" and "Ridge march". Bar counts
	// the rotation's pieces on the track's own grid (GetAcLandscapeTrackPosition).
	void AddGrasslandLongGrass(uint64 Bar, int32 Eighth);
	void AddGrasslandDroversWay(uint64 Bar, int32 Eighth);
	void AddHighlandsCairn(uint64 Bar, int32 Eighth);
	void AddHighlandsRidgeMarch(uint64 Bar, int32 Eighth);
	void AddMarshScore(uint64 Bar, int32 Eighth);
	void AddMarshMistyBayou(uint64 Bar, int32 Unit);
	void AddMarshReedAndLantern(uint64 Bar, int32 Unit);
	void AddMarshBoglandTrail(uint64 Bar, int32 Unit);
	void AddCoastScore(uint64 Bar, int32 Eighth);
	void AddObsidianScore(uint64 Bar, int32 Eighth);
	void AddHalaetanScore(uint64 Bar, int32 Eighth);
	void AddAerlintheScore(uint64 Bar, int32 Eighth);
	void AddVissidalScore(uint64 Bar, int32 Eighth);
	void AddAphusScore(uint64 Bar, int32 Eighth);
	void AddDarkIsleScore(uint64 Bar, int32 Eighth);
	void AddAsheronScore(uint64 Bar, int32 Eighth);
	void AddMaraeScore(uint64 Bar, int32 Eighth);
	void AddVesayenScore(uint64 Bar, int32 Eighth);
	void AddCaulScore(uint64 Bar, int32 Eighth);
	// The Northern Direlands canyon / wash around Fort Tethana: three Spanish-style tracks taking turns.
	void AddNorthernDirelandsArroyo(uint64 Bar, int32 Unit);
	void AddNorthernDirelandsTrail(uint64 Bar, int32 Eighth);
	void AddNorthernDirelandsWash(uint64 Bar, int32 Unit);
	void AddGharundimScore(uint64 Bar, int32 Eighth);
	// The heritage towns' tracks (Music card 109), one a piece in turn with the town's approved
	// theme: Aluvian "Lamplight", "Fair Day" and "The Lute-Maker's Walk", Sho "Still Pond",
	// "Rice-Planting Song" and "Paper Boats", Gharu'ndim "Evening Caravanserai", "Spice Road" and
	// "Courtyard Fountain". Each plays its tune and bed everywhere in the culture's area and adds
	// its groove with the town's activity, as the approved themes do. Unit is the track's grid step.
	void AddAluvianLamplight(uint64 Bar, int32 Unit);
	void AddAluvianFairDay(uint64 Bar, int32 Unit);
	void AddAluvianLuteWalk(uint64 Bar, int32 Unit);
	void AddShoStillPond(uint64 Bar, int32 Unit);
	void AddShoRicePlanting(uint64 Bar, int32 Unit);
	void AddShoPaperBoats(uint64 Bar, int32 Unit);
	void AddGharundimCaravanserai(uint64 Bar, int32 Unit);
	void AddGharundimSpiceRoad(uint64 Bar, int32 Unit);
	void AddGharundimCourtyard(uint64 Bar, int32 Unit);
	// What a heritage-town track's groove plays at: the town's activity, eased by danger as the
	// approved themes' accompaniment is.
	float GetTownTrackActivity() const;
	void AddAluvianTavernScore(uint64 Bar, int32 Eighth);
	// The venues with two pieces (Music card 84), each taking turns: the Gharu'ndim tavern's
	// coffee house and dancers' hall, the Sho tavern's teahouse and festival, and the casinos'
	// swing and tango. Bar counts from the playing piece's first bar, Unit is its grid's step.
	void AddGharundimTavernScore(uint64 Bar, int32 Unit);
	void AddGharundimCoffeehouse(uint64 Bar, int32 Unit);
	void AddGharundimKarsilama(uint64 Bar, int32 Unit);
	void AddShoTavernScore(uint64 Bar, int32 Unit);
	void AddShoTeahouse(uint64 Bar, int32 Unit);
	void AddShoFestival(uint64 Bar, int32 Unit);
	void AddCasinoScore(uint64 Bar, int32 Unit);
	void AddCasinoSwing(uint64 Bar, int32 Unit);
	void AddCasinoTango(uint64 Bar, int32 Unit);
	// The meeting halls (Music card 86), two pieces each taking turns: the Aluvian intrada and
	// minuet, the Gharu'ndim sama'i and mehter, the Sho gagaku and ritual bells.
	void AddAluvianHallScore(uint64 Bar, int32 Unit);
	void AddAluvianIntrada(uint64 Bar, int32 Unit);
	void AddAluvianMinuet(uint64 Bar, int32 Unit);
	void AddGharundimHallScore(uint64 Bar, int32 Unit);
	void AddGharundimSamai(uint64 Bar, int32 Unit);
	void AddGharundimMehter(uint64 Bar, int32 Unit);
	void AddShoHallScore(uint64 Bar, int32 Unit);
	void AddShoGagaku(uint64 Bar, int32 Unit);
	void AddShoBells(uint64 Bar, int32 Unit);
	// The main themes at character select, taking turns: The Long Road (Music card 92) and Drums
	// of the Games.
	void AddMainThemeScore(uint64 Bar, int32 Unit);
	void AddMainThemeLongRoad(uint64 Bar, int32 Unit);
	void AddMainThemeDrums(uint64 Bar, int32 Unit);
	// The Marketplace of Dereth (Music card 88): Crossroads and Market Day, taking turns.
	void AddMarketplaceScore(uint64 Bar, int32 Unit);
	void AddMarketCrossroads(uint64 Bar, int32 Unit);
	void AddMarketDay(uint64 Bar, int32 Unit);
	// The Wedding Hall (Music card 90): the organ voluntary and the bell dance, taking turns.
	void AddWeddingScore(uint64 Bar, int32 Unit);
	void AddWeddingVoluntary(uint64 Bar, int32 Unit);
	void AddWeddingBellDance(uint64 Bar, int32 Unit);
	// The arenas (Music card 87): Champions' fanfare, the pit and drums of the games, taking turns.
	// Each plays its wait as its statements and, while the score is dark, its bout (BoutBar counts
	// from the bar the bout began; 0 opens it).
	void AddArenaScore(uint64 Bar, int32 Unit);
	void AddArenaFanfare(uint64 Bar, int32 Unit, int32 BoutBar);
	void AddArenaPit(uint64 Bar, int32 Unit, int32 BoutBar);
	void AddArenaDrums(uint64 Bar, int32 Unit, int32 BoutBar);
	// The great libraries (Music card 91), one piece each by culture: Cragstone's harpsichord study,
	// Zaikhal's ney and qanun, Hebian-to's dan tranh and flute.
	void AddLibraryScore(uint64 Bar, int32 Unit);
	void AddCragstoneLibrary(uint64 Bar, int32 Unit);
	void AddZaikhalLibrary(uint64 Bar, int32 Unit);
	void AddHebiantoLibrary(uint64 Bar, int32 Unit);
	// The training academy (Music card 89): a new character's first interior.
	void AddAcademyScore(uint64 Bar, int32 Eighth);
	// The creature cues: one function per family, dispatched in AcMusicCreatureCues.cpp and grouped
	// by kind in AcMusicCreatureCuesBeasts.cpp, AcMusicCreatureCuesFolk.cpp and AcMusicCreatureCuesUncanny.cpp.
	// The family's cue: the score's creature, or a dungeon's resident heard as a quiet hint.
	void AddCreatureCue(EAcMusicCreature Family, uint64 Bar, int32 Eighth, float GainScale);
	void AddLugianCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddVirindiCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddBanderlingCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddGolemCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddTuskerCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddShadowCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddGrievverCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddTumerokCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMonougaCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddBurunCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMosswartCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddIdolCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddOlthoiCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddShrethCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddArmoredilloCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddWispCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddSclavusCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddRatCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMoarsmanCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddElementalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddFireElementalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddFrostElementalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddLightningElementalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddAcidElementalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddOutlawCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddAnekshayCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddGurogCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddHollowMinionCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddSimulacrumCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddNiffisCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddReedsharkCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddCrystalCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddUrsuinCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddGromnieCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddShallowsSharkCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddViamontianKnightCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddSlithisCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddEaterCue(uint64 Bar, int32 Eighth, float GainScale);
	// A burst of Count Eater stabs starting now, seeded by Figure; the first is struck hard when bAccent.
	void AddEaterBurst(uint32 Figure, int32 Count, float Gain, bool bAccent);
	void AddZefirCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMattekarCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddCarenziCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddRemoranCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddRuschkCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMiteCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddChittickCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddThrungusCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMukkirCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddKnathCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddFiunCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddGearKnightCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddMargulCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddSiraluunCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddHarvestCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddToysCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddSnowmanCue(uint64 Bar, int32 Eighth, float GainScale);
	void AddServantAccent(uint64 Bar, int32 Eighth);
	void AddDangerDrive(int32 Eighth);
	void AddSpanishCompasDrive(int32 Eighth);
	void AdvanceDriveArc();
	float GetDriveIntensity() const;
	// The arc's weight at the current drive bar (0 outside an engagement).
	float GetDriveWeight() const;
	// This engagement's drive: the audition's forced one, or the selector's pick.
	EAcMusicDangerDrive PickDangerDrive();
	void AddEscalationStinger();
	void AddSpanishEscalationStinger();
	// Ends the sounding voices of Layer whose synthesis timbre is Timbre within Seconds (a
	// score re-voicing a held note mid-bow).
	void ReleaseVoices(ELayer Layer, ETimbre Timbre, float Seconds);
	// DelaySeconds starts the note after the current step; SwellSeconds fades it in. SendScale
	// multiplies the voice's share of the hall (a tavern's drums ring wetter).
	FVoice* AddVoice(ETimbre Timbre, int32 Semitones, float Gain, float Seconds, float Pan, bool bModal = false,
		ELayer Layer = ELayer::Ambient, float DelaySeconds = 0.0f, float SwellSeconds = 0.0f,
		const FAcMusicPitchWobble& Wobble = FAcMusicPitchWobble{}, float SendScale = 1.0f);
	int32 DegreeSemitones(int32 Degree) const;
	EAcMusicSampleInstrument SampleInstrument(ETimbre Timbre) const;
	bool UsesDesertPalette() const;
	static ETimbre SynthesisTimbre(ETimbre Timbre);
	float RenderVoice(FVoice& Voice);
	void BeginStream(FVoice& Voice);
	// The gain a late block leaves the note, 1 while everything arrives in time. Step is how far the
	// note moves in the recording per output frame.
	float FadeLateStream(FVoice& Voice, double Step);
	// Tells the stream where each note is and which have ended.
	void UpdateStream();
	// This frame's playback-rate multiplier from the voice's pitch curve; exactly 1 without one.
	double PitchWobble(FVoice& Voice) const;
	uint32 Variation(uint64 Bar) const;
	// The theme a named region's score plays in Piece: the audition's, else the piece's turn
	// in the rotation (GetAcRegionTheme).
	int32 RegionTheme(uint64 Piece) const;
	// The venue piece playing: an audition's forced theme (0 to the venue's piece count less one)
	// wins over the turn.
	int32 GetForcedVenuePiece() const;
	// A rotating biome's place in its tracks (Music card 104): its pieces so far and the bar within
	// the playing one. Both move only while that biome plays, so a walk through a forest picks
	// the road back up where it left it.
	struct FLandscapeRotation
	{
		uint64 Piece = 0;
		uint64 Bar = 0;
	};
	// Which of LandscapeRotations (EAcMusicRotation) Score uses, or -1 when its pieces don't take
	// turns between tracks (a named region, the coast, another biome or interior).
	static int32 GetLandscapeRotationIndex(const FAcMusicParameters& Score);
	// The shape of Track in the rotation at Index.
	static const FAcLandscapeTrack& GetRotationTrack(int32 Index, int32 Track);
	// The bar the playing score counts: in a rotating biome its pieces so far on the playing
	// track's grid plus the bar within this one, else ScoreBar.
	uint64 GetPlayingScoreBar() const;
	// What the next bar line does to the rotations: the biome that played the ending bar moves
	// on a bar (into its next piece when that one and its rest are over), and the next score, if
	// a rotating biome, plays Track (its turn, or an audition's forced one) from its place.
	// AdvanceScore applies it; the diagnostics report a pending bar line by it.
	struct FLandscapeTurn
	{
		FLandscapeRotation Rotations[AcMusicRotations]{};
		// The next score's rotation, -1 when it doesn't rotate (Track is then 0).
		int32 Index = -1;
		int32 Track = 0;
	};
	FLandscapeTurn GetNextLandscapeTurn(const FAcMusicParameters& Next) const;
	// The key Next sounds in after Turn: its root, its score's offset and its track's.
	static int32 GetLandscapeTurnRoot(const FAcMusicParameters& Next, const FLandscapeTurn& Turn);
	// Salt separates notes struck on the same step; Spread is the largest change in level.
	FHumanTouch GetHumanTouch(uint32 Salt, float MaxLateSeconds, float Spread) const;
	// Long-session variety for the town themes: odd cycles answer with an alternate phrase,
	// so the score repeats over two cycles instead of one.
	static bool IsAnswerCycle(uint64 Bar, int32 CycleBars);
	float EighthSeconds() const;
	// Musical eighth-note duration and eighth count per bar, independent of sixteenth-note stepping.
	float NormalizedEighthSeconds() const { return EighthSeconds() * UnitsPerEighth; }
	int32 NormalizedEighthsPerBar() const { return EighthsPerBar / UnitsPerEighth; }
	// Whether the next bar line will turn (or keep) the score threatened, by the same hysteresis.
	bool IsThreatenedNextBar() const;

	static constexpr int32 MaxVoices = 32;
	FVoice Voices[MaxVoices]{};
	FAcMusicReverb Reverb;
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> SampleBank = nullptr;
	FAcMusicParameters Parameters{};
	FAcMusicParameters ScoreParameters{};
	int32 SampleRate = 48000;
	uint64 Frames = 0;
	uint64 ClockBar = 0;
	uint64 ScoreBar = 0;
	// A venue's playing piece (0 to its piece count less one), how many venues have been entered
	// (visits take turns starting with each piece) and a count of pieces begun, which seeds each
	// one's arrangement.
	int32 VenuePiece = 0;
	uint32 VenueVisits = 0;
	// Visits to character select, which take the main themes in turn.
	uint32 MainThemeVisits = 0;
	uint32 VenueRound = 0;
	// Bars into an arena's bout; -1 while the arena waits.
	int32 ArenaBoutBar = -1;
	// The rotating scores' places (EAcMusicRotation), and the track the playing one's piece plays
	// (0 its approved score, and 0 outside the rotating scores).
	FLandscapeRotation LandscapeRotations[AcMusicRotations]{};
	int32 LandscapeTrack = 0;
	// Whether the playing grid counts three quarter-note beats to its six eighths (3/4), not two
	// dotted quarters (6/8): where the beat layers fall.
	bool bQuarterBeats = false;
	// Danger escalation state: the tempo push, the drive's arc and the once-per-turn stinger.
	float TempoPush = 0.0f;
	// Bars into the current danger drive arc; -1 when no threat drives it.
	int32 DriveBar = -1;
	uint64 LastStingerBar = 0;
	bool bStingerPlayed = false;
	bool bStingerPending = false;
	// The drive this engagement plays, chosen once when its arc (or its stinger) starts.
	FAcMusicDangerDriveSelector DriveSelector;
	EAcMusicDangerDrive ActiveDrive = EAcMusicDangerDrive::CelloSpiccato;
	bool bDrivePrepicked = false;
	// The region score a stinger's pick was made for; a pick outlives neither its threat nor it.
	EAcMusicNamedRegion PrepickedRegion = EAcMusicNamedRegion::None;
	uint64 NextStepFrame = 0;
	uint64 TimingAnchorFrame = 0;
	uint64 TimingNumerator = 0;
	int32 NextEighth = 0;
	int32 EighthsPerBar = 6;
	// Score steps per eighth: 2 for a venue piece on sixteenths, else 1.
	int32 UnitsPerEighth = 1;
	int32 EighthsPerMinute = 240;
	bool bClockStarted = false;
	bool bTransitionStarted = false;
	float MasterGain = 0.0f;
	float SmoothedDanger = 0.0f;
	float GainSlew = 0.0f;
	float DangerSlew = 0.0f;
	float NoiseLowSlew = 0.0f;
	float NoiseHighSlew = 0.0f;
	float NoiseGain = 0.0f;
	float PitchSlew = 0.0f;
	double ModulationStep = 0.0;
	float Peak = 0.0f;
	float DryPeak = 0.0f;
	uint64 MissingSamples = 0;
	FAcMusicMissingNote MissingNotes[FAcMusicDiagnostics::MaxMissingNotes]{};
	int32 MissingNoteCount = 0;
	// The part of the score now adding voices, named in the log of a note without a recording.
	const TCHAR* ScorePart = TEXT("ambient score");
	uint64 LateStreams = 0;
	FAcMusicStream* Stream = nullptr;
	bool bDarkMode = false;
	// Danger alone, without the dungeon's standing dark palette: what a creature cue's
	// danger-only additions follow, so a quiet dungeon keeps them silent.
	bool bThreatened = false;
	// Whether a heavy creature arrived or left on this bar line (IsAcMusicHeavyCreatureNear).
	bool bHeavyChanged = false;
	bool bRestAlert = false;
	bool bRestPresence = false;
	bool bResidentHint = false;
	// Set while the resident hint adds its voices, so AddVoice tags them.
	bool bAddingResidentVoices = false;
};
