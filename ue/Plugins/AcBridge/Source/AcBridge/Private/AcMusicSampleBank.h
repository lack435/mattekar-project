#pragma once

#include "Async/MappedFileHandle.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class IMappedFileHandle;
class IMappedFileRegion;

enum class EAcMusicSampleInstrument : uint8
{
	Reed, Bowed, Drum, Wood, Flute, Pluck, Shaker, Oud, Darbuka, DanTranh, Violin, PizzicatoCello,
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
	PiccoloStaccato, Agogo, ViolaPizzicato, ClashCymbal, HornStaccato, RopeSnareOn, ClarinetStaccato, Flexatone,
	GrandPiano, GiantHandDrum,
	OcarinaStaccato, SirenWhistle, TromboneFall, GongScrape, OboeStaccato, TambourineRoll, DanTranhTremolo,
	CymbalBowed, TenorSaxStaccato, GiantStickDrum, BassDrumLarge, HarpsichordLute, HiHat, BalafonHard,
	GuiroScrape, BassRecorderStaccato, CamoShaker,
	TubaSustain, TimpaniRoll, ViolaSpiccato, Zap, SoloViolinTremolo, CymbalBowedSmall, TrumpetStraightMute,
	TimpaniSnare, SaxelloStaccato, GiantMalletDrum, TenorRecorderStaccato, BallWhistle, BalafonTraditional,
	LogDrum, Clavisynth, ToyWhistle, SleighBells, MusicalSawHeld,
	BigCatCello, CelloCluster, CelloSwarm, ViolaHarmony, ClassicalGuitar,
	ButtonAccordion, Hang, SneakyBass, SoloViolinSpiccato,
	BaritoneSaxSubtone, BassDrumCrescendo, ConcertGong, TimpaniCascade, BagpipeDrone, ClarinetChalumeau, GrandPianoStaccato, GrandPianoAccent, OsirisPiano, OsirisPianoPedal, StruckGlass,
	SteelDrum, OldTrombone, HarpsichordEnglish, SnareDrum,
	WarTuba, CelloSectionHigh, ViolinForte, TenorSaxVibrato, GrandPianoPedalHigh, TomMallet, OcarinaSmall, ContrabassLow, HarpsichordFrench, TrumpetSustain, TubularBells2,
	BaritoneSax, KalimbaKenya, CongaOpen, KalimbaTanzania, FrameDrumSmall,
	FolkHarpLow, CelloSectionLow,
	TomMalletTuned,
	Claps
};

// Unpitched recordings play at their original pitch; any take may serve any note.
bool IsAcMusicPercussion(EAcMusicSampleInstrument Instrument);

inline constexpr int32 AcMusicSampleInstrumentCount = static_cast<int32>(EAcMusicSampleInstrument::Claps) + 1;
// The instrument's name, as the bank's manifest spells it.
const TCHAR* GetAcMusicSampleInstrumentName(EAcMusicSampleInstrument Instrument);

// A recording's little-endian PCM16 frames, read a byte pair at a time: a WAV mapped from inside a
// pak starts its PCM wherever the entry header ends, which need not be 2-byte aligned (#4807).
struct FAcMusicPcm16View
{
	const uint8* Bytes = nullptr;
	int32 NumFrames = 0;

	int32 Num() const
	{
		return NumFrames;
	}
	int16 operator[](int32 Index) const
	{
		check(Index >= 0 && Index < NumFrames);
		const uint8* Frame = Bytes + static_cast<SIZE_T>(Index) * 2;
		return static_cast<int16>(static_cast<uint16>(Frame[0] | (Frame[1] << 8)));
	}
};

struct FAcMusicSample
{
	EAcMusicSampleInstrument Instrument = EAcMusicSampleInstrument::Reed;
	int32 RootMidi = 60;
	// How many cents the recording sounds above RootMidi; playback lowers it by as much.
	float TuneCents = 0.0f;
	int32 SampleRate = 44100;
	// The recording's own PCM16 frames, half the memory of float; FrameAt scales one. A view the
	// bank owns: straight over the mapped WAV where the platform maps it, else over a copy of it.
	FAcMusicPcm16View Frames;
	// How many frames from the start stay in RAM: all of a copied or short recording, else the first
	// AcMusicResidentSeconds. The game streams the rest (FAcMusicStream); reading them through Frames
	// may wait on the disk, which only offline renders and tests may do.
	int32 ResidentFrames = 0;
	// Where the stream reads them: the WAV, and the byte its first frame starts at.
	FString File;
	int64 DataOffset = 0;

	static float ToFloat(int16 Frame)
	{
		return Frame * (1.0f / 32768.0f);
	}
	float FrameAt(int32 Index) const
	{
		return ToFloat(Frames[Index]);
	}
	// The first MaxFrames as floats, for offline analysis.
	TArray<float> CopyFloatFrames(int32 MaxFrames) const;
};

// Seconds of each recording locked in RAM. A stream's first read is due that long after its note is
// written: over 200 measured timelines of the score, no note was late with every read taking 0.35 s.
inline constexpr double AcMusicResidentSeconds = 2.5;

// Runs Release on a tracked background task, so the audio render thread can let go of something that
// takes a while to free; inline once the module is closing.
void RunAcMusicRelease(TUniqueFunction<void()>&& Release);

// Waits for every release still finishing on a background task, and makes later releases finish
// inline, so none runs after the module unloads. Called from the module's shutdown.
void WaitForAcMusicSampleBankReleases();

// The rate at which the recording plays to sound MidiNote: transposed from its root and
// corrected by its tuning. Percussion plays at its original rate.
double GetAcMusicPlaybackRatio(const FAcMusicSample& Sample, int32 MidiNote);

// Loaded off the game thread and handed to the generator whole. Generators retain
// immutable ownership, so sample reads need neither UObject access, file I/O, locks nor
// allocation on the mixer.
enum class EAcMusicBankLoadFailure : uint8
{
	None,
	// A manifest recording is absent. The recordings are fetched, not tracked (ADR 0048), so
	// this is a local bank behind its manifest rather than a broken one.
	NotFetched,
	// The manifest or a recording is present but malformed.
	Invalid,
};

class FAcMusicSampleBank final
{
public:
	// Returns the cached shipped bank immediately when already resident in this session
	// and manifest.json is unchanged; returns null otherwise without performing file I/O beyond a stat.
	static TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> FindCachedShipped();
	static TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> LoadShipped(FString& OutError,
		EAcMusicBankLoadFailure* OutFailure = nullptr);
	// Loads the shipped bank on a tracked background task (drained by WaitForAcMusicSampleBankReleases)
	// and invokes OnComplete with the bank, error text, elapsed seconds, and whether it was a cache hit.
	static void LaunchShippedLoad(
		TFunction<void(TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>, const FString&, double, bool)> OnComplete);
	// Releases the shipped bank cache so mapped WAV files can be replaced on disk.
	// Returns true when no live consumer still holds a previous shipped bank reference and all
	// queued bank unmaps have completed.
	static bool ClearShippedCache();
	static TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Load(const FString& Directory, FString& OutError,
		EAcMusicBankLoadFailure* OutFailure = nullptr);
	const FAcMusicSample* Find(EAcMusicSampleInstrument Instrument, int32 MidiNote, uint32 Variation) const;
	int32 Num() const { return Samples.Num(); }
	// Read-only view for the offline audition and its brightness gate.
	TConstArrayView<FAcMusicSample> GetSamples() const { return Samples; }
	// How many recordings play straight from their mapped file rather than a copy.
	int32 NumMapped() const { return MappedRegions.Num(); }
	// Why the first recording that was copied could not be mapped; empty when every one mapped.
	const FString& GetFirstMapFailure() const { return FirstMapFailure; }
	// The bytes of the recordings' openings locked in RAM; 0 where the platform or its quota refused.
	int64 GetPinnedBytes() const { return PinnedBytes; }

	FAcMusicSampleBank() = default;
	~FAcMusicSampleBank();
	FAcMusicSampleBank(const FAcMusicSampleBank&) = delete;
	FAcMusicSampleBank& operator=(const FAcMusicSampleBank&) = delete;

private:
	// Grouped by instrument, each group in manifest order: an instrument's recordings are
	// Samples[InstrumentStart[I], InstrumentStart[I + 1]).
	TArray<FAcMusicSample> Samples;
	int32 InstrumentStart[AcMusicSampleInstrumentCount + 1]{};
	// #4807: the frames every sample views. A mapped WAV is file-backed: it adds nothing to the commit
	// charge and the OS may drop its pages, where a copy of the whole bank held about 800 MB of PCM
	// from the music synth's registration on. Declared handles first so the regions go first.
	TArray<TUniquePtr<IMappedFileHandle>> MappedFiles;
	TArray<TUniquePtr<IMappedFileRegion>> MappedRegions;
	TArray<TArray<uint8>> CopiedFiles;
	FString FirstMapFailure;
	int64 PinnedBytes = 0;
	mutable bool bTrackedShipped = false;
	friend void MarkAcMusicSampleBankShipped(const FAcMusicSampleBank& Bank);
};
