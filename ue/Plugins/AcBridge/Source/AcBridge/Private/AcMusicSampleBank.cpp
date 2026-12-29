#include "AcMusicSampleBank.h"

#include "AcBridgeLog.h"
#include "AcMusicBankResidency.h"
#include "Algo/StableSort.h"
#include "Async/MappedFileHandle.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Audio.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tasks/Task.h"
#include "Templates/Tuple.h"

// Defensive bounds on a manifest, not a budget: the bank is meant to grow to hundreds of
// recordings. Each plays straight from its mapped WAV where the platform maps it (#4807).
static constexpr int32 MaxMusicSamples = 2048;
static constexpr int64 MaxMusicSampleBytes = 32ll * 1024 * 1024;
static constexpr int64 MaxMusicBankBytes = 2048ll * 1024 * 1024;
static constexpr int64 MaxMusicManifestBytes = 4 * 1024 * 1024;
// The intake corrects a take by at most a quarter tone; anything further is the wrong root.
static constexpr double MaxMusicTuneCents = 50.0;

static const TPair<const TCHAR*, EAcMusicSampleInstrument> MusicSampleInstrumentNames[] =
{
	{TEXT("Reed"), EAcMusicSampleInstrument::Reed}, {TEXT("Bowed"), EAcMusicSampleInstrument::Bowed},
	{TEXT("Drum"), EAcMusicSampleInstrument::Drum}, {TEXT("Wood"), EAcMusicSampleInstrument::Wood},
	{TEXT("Flute"), EAcMusicSampleInstrument::Flute}, {TEXT("Pluck"), EAcMusicSampleInstrument::Pluck},
	{TEXT("Shaker"), EAcMusicSampleInstrument::Shaker}, {TEXT("Oud"), EAcMusicSampleInstrument::Oud},
	{TEXT("Darbuka"), EAcMusicSampleInstrument::Darbuka}, {TEXT("DanTranh"), EAcMusicSampleInstrument::DanTranh},
	{TEXT("Violin"), EAcMusicSampleInstrument::Violin}, {TEXT("PizzicatoCello"), EAcMusicSampleInstrument::PizzicatoCello},
	{TEXT("ConcertFlute"), EAcMusicSampleInstrument::ConcertFlute}, {TEXT("Psaltery"), EAcMusicSampleInstrument::Psaltery},
	{TEXT("Tambourine"), EAcMusicSampleInstrument::Tambourine}, {TEXT("FingerCymbal"), EAcMusicSampleInstrument::FingerCymbal},
	{TEXT("Timpani"), EAcMusicSampleInstrument::Timpani}, {TEXT("BassDrum"), EAcMusicSampleInstrument::BassDrum},
	{TEXT("Gong"), EAcMusicSampleInstrument::Gong}, {TEXT("Horn"), EAcMusicSampleInstrument::Horn},
	{TEXT("WineGlass"), EAcMusicSampleInstrument::WineGlass},
	{TEXT("BowedVibraphone"), EAcMusicSampleInstrument::BowedVibraphone},
	{TEXT("Clarinet"), EAcMusicSampleInstrument::Clarinet}, {TEXT("CelloTremolo"), EAcMusicSampleInstrument::CelloTremolo},
	{TEXT("OceanDrum"), EAcMusicSampleInstrument::OceanDrum}, {TEXT("Guiro"), EAcMusicSampleInstrument::Guiro},
	{TEXT("Tuba"), EAcMusicSampleInstrument::Tuba}, {TEXT("Anvil"), EAcMusicSampleInstrument::Anvil},
	{TEXT("CelloSpiccato"), EAcMusicSampleInstrument::CelloSpiccato},
	{TEXT("CelloSpiccatoSoft"), EAcMusicSampleInstrument::CelloSpiccatoSoft},
	{TEXT("ViolinSection"), EAcMusicSampleInstrument::ViolinSection},
	{TEXT("ViolaSection"), EAcMusicSampleInstrument::ViolaSection}, {TEXT("Oboe"), EAcMusicSampleInstrument::Oboe},
	{TEXT("AltoRecorder"), EAcMusicSampleInstrument::AltoRecorder},
	{TEXT("MutedHorn"), EAcMusicSampleInstrument::MutedHorn},
	{TEXT("FluteVibrato"), EAcMusicSampleInstrument::FluteVibrato},
	{TEXT("Strumstick"), EAcMusicSampleInstrument::Strumstick},
	{TEXT("BassRecorder"), EAcMusicSampleInstrument::BassRecorder},
	{TEXT("Vibraphone"), EAcMusicSampleInstrument::Vibraphone}, {TEXT("HandChimes"), EAcMusicSampleInstrument::HandChimes},
	{TEXT("ViolinTremolo"), EAcMusicSampleInstrument::ViolinTremolo},
	{TEXT("Contrabass"), EAcMusicSampleInstrument::Contrabass},
	{TEXT("SuspendedCymbal"), EAcMusicSampleInstrument::SuspendedCymbal},
	{TEXT("Trombone"), EAcMusicSampleInstrument::Trombone}, {TEXT("Marimba"), EAcMusicSampleInstrument::Marimba},
	{TEXT("Piano"), EAcMusicSampleInstrument::Piano},
	{TEXT("Organ"), EAcMusicSampleInstrument::Organ},
	{TEXT("ConcertHarp"), EAcMusicSampleInstrument::ConcertHarp},
	{TEXT("Xylophone"), EAcMusicSampleInstrument::Xylophone},
	{TEXT("ContrabassPizzicato"), EAcMusicSampleInstrument::ContrabassPizzicato},
	{TEXT("ContrabassTremolo"), EAcMusicSampleInstrument::ContrabassTremolo},
	{TEXT("ViolaTremolo"), EAcMusicSampleInstrument::ViolaTremolo},
	{TEXT("ViolinPizzicato"), EAcMusicSampleInstrument::ViolinPizzicato},
	{TEXT("TrumpetHarmon"), EAcMusicSampleInstrument::TrumpetHarmon},
	{TEXT("ContrabassVibrato"), EAcMusicSampleInstrument::ContrabassVibrato},
	{TEXT("ViolinSpiccato"), EAcMusicSampleInstrument::ViolinSpiccato},
	{TEXT("Ratchet"), EAcMusicSampleInstrument::Ratchet},
	{TEXT("Tom"), EAcMusicSampleInstrument::Tom},
	{TEXT("TrumpetStaccato"), EAcMusicSampleInstrument::TrumpetStaccato},
	{TEXT("ContrabassSpiccato"), EAcMusicSampleInstrument::ContrabassSpiccato},
	{TEXT("Conga"), EAcMusicSampleInstrument::Conga},
	{TEXT("Ocarina"), EAcMusicSampleInstrument::Ocarina},
	{TEXT("Claves"), EAcMusicSampleInstrument::Claves},
	{TEXT("BassoonStaccato"), EAcMusicSampleInstrument::BassoonStaccato},
	{TEXT("SlitDrum"), EAcMusicSampleInstrument::SlitDrum},
	{TEXT("TubularBells"), EAcMusicSampleInstrument::TubularBells},
	{TEXT("Harpsichord"), EAcMusicSampleInstrument::Harpsichord},
	{TEXT("WoodClick"), EAcMusicSampleInstrument::WoodClick},
	{TEXT("DrumRub"), EAcMusicSampleInstrument::DrumRub},
	{TEXT("Balafon"), EAcMusicSampleInstrument::Balafon},
	{TEXT("Bongo"), EAcMusicSampleInstrument::Bongo},
	{TEXT("Mbira"), EAcMusicSampleInstrument::Mbira},
	{TEXT("BrakeDrum"), EAcMusicSampleInstrument::BrakeDrum},
	{TEXT("Glockenspiel"), EAcMusicSampleInstrument::Glockenspiel},
	{TEXT("BellTree"), EAcMusicSampleInstrument::BellTree},
	{TEXT("Didgeridoo"), EAcMusicSampleInstrument::Didgeridoo},
	{TEXT("Maraca"), EAcMusicSampleInstrument::Maraca},
	{TEXT("HarpsichordItalian"), EAcMusicSampleInstrument::HarpsichordItalian},
	{TEXT("SnareTap"), EAcMusicSampleInstrument::SnareTap},
	{TEXT("TenorSax"), EAcMusicSampleInstrument::TenorSax},
	{TEXT("Bubbles"), EAcMusicSampleInstrument::Bubbles},
	{TEXT("RenaissanceOrgan"), EAcMusicSampleInstrument::RenaissanceOrgan},
	{TEXT("BrakeDrumBowed"), EAcMusicSampleInstrument::BrakeDrumBowed},
	{TEXT("VibraRing"), EAcMusicSampleInstrument::VibraRing},
	{TEXT("Saxello"), EAcMusicSampleInstrument::Saxello},
	{TEXT("Cajon"), EAcMusicSampleInstrument::Cajon},
	{TEXT("MbiraNyunga"), EAcMusicSampleInstrument::MbiraNyunga},
	{TEXT("Cowbell"), EAcMusicSampleInstrument::Cowbell},
	{TEXT("Vibraslap"), EAcMusicSampleInstrument::Vibraslap},
	{TEXT("Harmonica"), EAcMusicSampleInstrument::Harmonica},
	{TEXT("Cabasa"), EAcMusicSampleInstrument::Cabasa},
	{TEXT("TromboneBuzz"), EAcMusicSampleInstrument::TromboneBuzz},
	{TEXT("Slapstick"), EAcMusicSampleInstrument::Slapstick},
	{TEXT("TubularGlockenspiel"), EAcMusicSampleInstrument::TubularGlockenspiel},
	{TEXT("Triangle"), EAcMusicSampleInstrument::Triangle},
	{TEXT("TubaStaccato"), EAcMusicSampleInstrument::TubaStaccato},
	{TEXT("RopeSnareOff"), EAcMusicSampleInstrument::RopeSnareOff},
	{TEXT("PiccoloStaccato"), EAcMusicSampleInstrument::PiccoloStaccato},
	{TEXT("Agogo"), EAcMusicSampleInstrument::Agogo},
	{TEXT("ViolaPizzicato"), EAcMusicSampleInstrument::ViolaPizzicato},
	{TEXT("ClashCymbal"), EAcMusicSampleInstrument::ClashCymbal},
	{TEXT("HornStaccato"), EAcMusicSampleInstrument::HornStaccato},
	{TEXT("RopeSnareOn"), EAcMusicSampleInstrument::RopeSnareOn},
	{TEXT("ClarinetStaccato"), EAcMusicSampleInstrument::ClarinetStaccato},
	{TEXT("Flexatone"), EAcMusicSampleInstrument::Flexatone},
	{TEXT("GrandPiano"), EAcMusicSampleInstrument::GrandPiano},
	{TEXT("GiantHandDrum"), EAcMusicSampleInstrument::GiantHandDrum},
	{TEXT("OcarinaStaccato"), EAcMusicSampleInstrument::OcarinaStaccato},
	{TEXT("SirenWhistle"), EAcMusicSampleInstrument::SirenWhistle},
	{TEXT("TromboneFall"), EAcMusicSampleInstrument::TromboneFall},
	{TEXT("GongScrape"), EAcMusicSampleInstrument::GongScrape},
	{TEXT("OboeStaccato"), EAcMusicSampleInstrument::OboeStaccato},
	{TEXT("TambourineRoll"), EAcMusicSampleInstrument::TambourineRoll},
	{TEXT("DanTranhTremolo"), EAcMusicSampleInstrument::DanTranhTremolo},
	{TEXT("CymbalBowed"), EAcMusicSampleInstrument::CymbalBowed},
	{TEXT("TenorSaxStaccato"), EAcMusicSampleInstrument::TenorSaxStaccato},
	{TEXT("GiantStickDrum"), EAcMusicSampleInstrument::GiantStickDrum},
	{TEXT("BassDrumLarge"), EAcMusicSampleInstrument::BassDrumLarge},
	{TEXT("HarpsichordLute"), EAcMusicSampleInstrument::HarpsichordLute},
	{TEXT("HiHat"), EAcMusicSampleInstrument::HiHat},
	{TEXT("BalafonHard"), EAcMusicSampleInstrument::BalafonHard},
	{TEXT("GuiroScrape"), EAcMusicSampleInstrument::GuiroScrape},
	{TEXT("BassRecorderStaccato"), EAcMusicSampleInstrument::BassRecorderStaccato},
	{TEXT("CamoShaker"), EAcMusicSampleInstrument::CamoShaker},
	{TEXT("TubaSustain"), EAcMusicSampleInstrument::TubaSustain},
	{TEXT("TimpaniRoll"), EAcMusicSampleInstrument::TimpaniRoll},
	{TEXT("ViolaSpiccato"), EAcMusicSampleInstrument::ViolaSpiccato},
	{TEXT("Zap"), EAcMusicSampleInstrument::Zap},
	{TEXT("SoloViolinTremolo"), EAcMusicSampleInstrument::SoloViolinTremolo},
	{TEXT("CymbalBowedSmall"), EAcMusicSampleInstrument::CymbalBowedSmall},
	{TEXT("TrumpetStraightMute"), EAcMusicSampleInstrument::TrumpetStraightMute},
	{TEXT("TimpaniSnare"), EAcMusicSampleInstrument::TimpaniSnare},
	{TEXT("SaxelloStaccato"), EAcMusicSampleInstrument::SaxelloStaccato},
	{TEXT("GiantMalletDrum"), EAcMusicSampleInstrument::GiantMalletDrum},
	{TEXT("TenorRecorderStaccato"), EAcMusicSampleInstrument::TenorRecorderStaccato},
	{TEXT("BallWhistle"), EAcMusicSampleInstrument::BallWhistle},
	{TEXT("BalafonTraditional"), EAcMusicSampleInstrument::BalafonTraditional},
	{TEXT("LogDrum"), EAcMusicSampleInstrument::LogDrum},
	{TEXT("Clavisynth"), EAcMusicSampleInstrument::Clavisynth},
	{TEXT("ToyWhistle"), EAcMusicSampleInstrument::ToyWhistle},
	{TEXT("SleighBells"), EAcMusicSampleInstrument::SleighBells},
	{TEXT("MusicalSawHeld"), EAcMusicSampleInstrument::MusicalSawHeld},
	{TEXT("BigCatCello"), EAcMusicSampleInstrument::BigCatCello},
	{TEXT("CelloCluster"), EAcMusicSampleInstrument::CelloCluster},
	{TEXT("CelloSwarm"), EAcMusicSampleInstrument::CelloSwarm},
	{TEXT("ViolaHarmony"), EAcMusicSampleInstrument::ViolaHarmony},
	{TEXT("ClassicalGuitar"), EAcMusicSampleInstrument::ClassicalGuitar},
	{TEXT("ButtonAccordion"), EAcMusicSampleInstrument::ButtonAccordion},
	{TEXT("Hang"), EAcMusicSampleInstrument::Hang},
	{TEXT("SneakyBass"), EAcMusicSampleInstrument::SneakyBass},
	{TEXT("SoloViolinSpiccato"), EAcMusicSampleInstrument::SoloViolinSpiccato},
	{TEXT("BaritoneSaxSubtone"), EAcMusicSampleInstrument::BaritoneSaxSubtone},
	{TEXT("BassDrumCrescendo"), EAcMusicSampleInstrument::BassDrumCrescendo},
	{TEXT("ConcertGong"), EAcMusicSampleInstrument::ConcertGong},
	{TEXT("TimpaniCascade"), EAcMusicSampleInstrument::TimpaniCascade},
	{TEXT("BagpipeDrone"), EAcMusicSampleInstrument::BagpipeDrone},
	{TEXT("ClarinetChalumeau"), EAcMusicSampleInstrument::ClarinetChalumeau},
	{TEXT("GrandPianoStaccato"), EAcMusicSampleInstrument::GrandPianoStaccato},
	{TEXT("GrandPianoAccent"), EAcMusicSampleInstrument::GrandPianoAccent},
	{TEXT("OsirisPiano"), EAcMusicSampleInstrument::OsirisPiano},
	{TEXT("OsirisPianoPedal"), EAcMusicSampleInstrument::OsirisPianoPedal},
	{TEXT("StruckGlass"), EAcMusicSampleInstrument::StruckGlass},
	{TEXT("SteelDrum"), EAcMusicSampleInstrument::SteelDrum},
	{TEXT("OldTrombone"), EAcMusicSampleInstrument::OldTrombone},
	{TEXT("HarpsichordEnglish"), EAcMusicSampleInstrument::HarpsichordEnglish},
	{TEXT("SnareDrum"), EAcMusicSampleInstrument::SnareDrum},
	{TEXT("WarTuba"), EAcMusicSampleInstrument::WarTuba},
	{TEXT("CelloSectionHigh"), EAcMusicSampleInstrument::CelloSectionHigh},
	{TEXT("ViolinForte"), EAcMusicSampleInstrument::ViolinForte},
	{TEXT("TenorSaxVibrato"), EAcMusicSampleInstrument::TenorSaxVibrato},
	{TEXT("GrandPianoPedalHigh"), EAcMusicSampleInstrument::GrandPianoPedalHigh},
	{TEXT("TomMallet"), EAcMusicSampleInstrument::TomMallet},
	{TEXT("OcarinaSmall"), EAcMusicSampleInstrument::OcarinaSmall},
	{TEXT("ContrabassLow"), EAcMusicSampleInstrument::ContrabassLow},
	{TEXT("HarpsichordFrench"), EAcMusicSampleInstrument::HarpsichordFrench},
	{TEXT("TrumpetSustain"), EAcMusicSampleInstrument::TrumpetSustain},
	{TEXT("TubularBells2"), EAcMusicSampleInstrument::TubularBells2},
	{TEXT("BaritoneSax"), EAcMusicSampleInstrument::BaritoneSax},
	{TEXT("KalimbaKenya"), EAcMusicSampleInstrument::KalimbaKenya},
	{TEXT("CongaOpen"), EAcMusicSampleInstrument::CongaOpen},
	{TEXT("KalimbaTanzania"), EAcMusicSampleInstrument::KalimbaTanzania},
	{TEXT("FrameDrumSmall"), EAcMusicSampleInstrument::FrameDrumSmall},
	{TEXT("FolkHarpLow"), EAcMusicSampleInstrument::FolkHarpLow},
	{TEXT("CelloSectionLow"), EAcMusicSampleInstrument::CelloSectionLow},
	{TEXT("TomMalletTuned"), EAcMusicSampleInstrument::TomMalletTuned},
	{TEXT("Claps"), EAcMusicSampleInstrument::Claps}
};
static_assert(UE_ARRAY_COUNT(MusicSampleInstrumentNames) == AcMusicSampleInstrumentCount);

const TCHAR* GetAcMusicSampleInstrumentName(EAcMusicSampleInstrument Instrument)
{
	for (const TPair<const TCHAR*, EAcMusicSampleInstrument>& Entry : MusicSampleInstrumentNames)
	{
		if (Entry.Value == Instrument)
		{
			return Entry.Key;
		}
	}
	return TEXT("Unknown");
}

static bool ParseAcMusicSampleInstrument(const FString& Name, EAcMusicSampleInstrument& OutInstrument)
{
	for (const TPair<const TCHAR*, EAcMusicSampleInstrument>& Entry : MusicSampleInstrumentNames)
	{
		if (Name.Equals(Entry.Key, ESearchCase::CaseSensitive))
		{
			OutInstrument = Entry.Value;
			return true;
		}
	}
	return false;
}

TArray<float> FAcMusicSample::CopyFloatFrames(int32 MaxFrames) const
{
	TArray<float> Copy;
	Copy.SetNumUninitialized(FMath::Clamp(MaxFrames, 0, Frames.Num()));
	for (int32 Index = 0; Index < Copy.Num(); ++Index)
	{
		Copy[Index] = FrameAt(Index);
	}
	return Copy;
}

bool IsAcMusicPercussion(EAcMusicSampleInstrument Instrument)
{
	switch (Instrument)
	{
	case EAcMusicSampleInstrument::Drum:
	case EAcMusicSampleInstrument::Wood:
	case EAcMusicSampleInstrument::Shaker:
	case EAcMusicSampleInstrument::Darbuka:
	case EAcMusicSampleInstrument::Tambourine:
	case EAcMusicSampleInstrument::FingerCymbal:
	case EAcMusicSampleInstrument::BassDrum:
	case EAcMusicSampleInstrument::Gong:
	case EAcMusicSampleInstrument::OceanDrum:
	case EAcMusicSampleInstrument::Guiro:
	case EAcMusicSampleInstrument::Anvil:
	case EAcMusicSampleInstrument::SuspendedCymbal:
	case EAcMusicSampleInstrument::Ratchet:
	case EAcMusicSampleInstrument::Tom:
	case EAcMusicSampleInstrument::Conga:
	case EAcMusicSampleInstrument::Claves:
	case EAcMusicSampleInstrument::SlitDrum:
	case EAcMusicSampleInstrument::WoodClick:
	case EAcMusicSampleInstrument::DrumRub:
	case EAcMusicSampleInstrument::Bongo:
	case EAcMusicSampleInstrument::BrakeDrum:
	case EAcMusicSampleInstrument::BellTree:
	case EAcMusicSampleInstrument::Maraca:
	case EAcMusicSampleInstrument::SnareTap:
	case EAcMusicSampleInstrument::Bubbles:
	case EAcMusicSampleInstrument::BrakeDrumBowed:
	case EAcMusicSampleInstrument::VibraRing:
	case EAcMusicSampleInstrument::Cajon:
	case EAcMusicSampleInstrument::Cowbell:
	case EAcMusicSampleInstrument::Vibraslap:
	case EAcMusicSampleInstrument::Cabasa:
	case EAcMusicSampleInstrument::Slapstick:
	case EAcMusicSampleInstrument::Triangle:
	case EAcMusicSampleInstrument::RopeSnareOff:
	case EAcMusicSampleInstrument::Agogo:
	case EAcMusicSampleInstrument::ClashCymbal:
	case EAcMusicSampleInstrument::RopeSnareOn:
	case EAcMusicSampleInstrument::Flexatone:
	case EAcMusicSampleInstrument::GiantHandDrum:
	case EAcMusicSampleInstrument::SirenWhistle:
	case EAcMusicSampleInstrument::GongScrape:
	case EAcMusicSampleInstrument::TambourineRoll:
	case EAcMusicSampleInstrument::CymbalBowed:
	case EAcMusicSampleInstrument::GiantStickDrum:
	case EAcMusicSampleInstrument::BassDrumLarge:
	case EAcMusicSampleInstrument::HiHat:
	case EAcMusicSampleInstrument::GuiroScrape:
	case EAcMusicSampleInstrument::CamoShaker:
	case EAcMusicSampleInstrument::TimpaniRoll:
	case EAcMusicSampleInstrument::Zap:
	case EAcMusicSampleInstrument::CymbalBowedSmall:
	case EAcMusicSampleInstrument::TimpaniSnare:
	case EAcMusicSampleInstrument::GiantMalletDrum:
	case EAcMusicSampleInstrument::BallWhistle:
	case EAcMusicSampleInstrument::LogDrum:
	case EAcMusicSampleInstrument::ToyWhistle:
	case EAcMusicSampleInstrument::SleighBells:
	case EAcMusicSampleInstrument::BassDrumCrescendo:
	case EAcMusicSampleInstrument::ConcertGong:
	case EAcMusicSampleInstrument::SnareDrum:
	case EAcMusicSampleInstrument::TomMallet:
	case EAcMusicSampleInstrument::CongaOpen:
	case EAcMusicSampleInstrument::FrameDrumSmall:
	case EAcMusicSampleInstrument::Claps:
		return true;
	default:
		return false;
	}
}

double GetAcMusicPlaybackRatio(const FAcMusicSample& Sample, int32 MidiNote)
{
	if (IsAcMusicPercussion(Sample.Instrument))
	{
		return 1.0;
	}
	// A take that sounds TuneCents sharp of its root is lowered by as much.
	return FMath::Pow(2.0, (MidiNote - Sample.RootMidi) / 12.0 - Sample.TuneCents / 1200.0);
}

// The last reference can drop on the audio mixer thread, which destroys sound generators and so the
// renderer's reference. Unmapping every view and giving back the working-set quota must not stall it,
// so a release off the game thread finishes on a background task. The game thread (and the tests,
// which rewrite a WAV right after releasing its bank) releases at once. Each task is tracked so the
// module can wait for them before it unloads (WaitForAcMusicSampleBankReleases).
static FCriticalSection GAcMusicBankReleaseMutex;
static TArray<UE::Tasks::FTask> GAcMusicBankReleases;
static bool bAcMusicBankReleasesClosed = false;
// Count of shipped FAcMusicSampleBank instances whose destructors have not yet finished
// unmapping and unpinning. Unlike a TWeakPtr alone, this stays > 0 through the window between
// the last shared reference dropping and ~FAcMusicSampleBank() completing on a release task.
static TAtomic<int32> GAcMusicLiveShippedBanks(0);

void MarkAcMusicSampleBankShipped(const FAcMusicSampleBank& Bank)
{
	if (!Bank.bTrackedShipped)
	{
		Bank.bTrackedShipped = true;
		++GAcMusicLiveShippedBanks;
	}
}

namespace
{
	struct FShippedMusicBankStamp
	{
		FString Directory;
		bool bValid = false;
		int64 FileSize = -1;
		FDateTime ModificationTime;

		bool operator==(const FShippedMusicBankStamp& Other) const
		{
			return bValid == Other.bValid && FileSize == Other.FileSize &&
				ModificationTime == Other.ModificationTime && Directory == Other.Directory;
		}
	};

	struct FShippedMusicBankCache
	{
		FCriticalSection Mutex;
		// Serializes cold/revalidation LoadShipped calls so concurrent PIE cycles never double-map
		// or double-pin the recordings at once.
		FCriticalSection LoadMutex;
		bool bClosed = false;
		FShippedMusicBankStamp Stamp;
		TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> StrongBank;
		TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> WeakBank;
		// Previously cached shipped banks that were invalidated or cleared. A replacement load waits
		// for every retiring bank to expire and finish unmapping before pinning a second bank.
		TArray<TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>> RetiringBanks;
		TArray<UE::Tasks::FTask> ActiveLoadTasks;
	};
}

static FShippedMusicBankCache& ShippedMusicBankCache()
{
	static FShippedMusicBankCache Cache;
	return Cache;
}

static FString GetShippedMusicBankDirectory()
{
#if WITH_EDITOR
	return FPaths::ProjectDir() / TEXT("SourceArt/Mattekar/Audio/Music");
#else
	return FPaths::ProjectContentDir() / TEXT("Mattekar/Audio/Music");
#endif
}

// The world and character select each make their own music component and both play from the bank, so
// a game keeps the one it has instead of unmapping, remapping and relocking it at every change
// between them (#10168). It costs no more than either already holds.
static bool ShouldRetainShippedMusicBankCache()
{
	return !IsRunningCommandlet();
}

static FShippedMusicBankStamp CaptureShippedMusicBankStamp(const FString& Directory)
{
	FShippedMusicBankStamp Stamp;
	Stamp.Directory = Directory;
	const FString ManifestPath = Directory / TEXT("manifest.json");
	const FFileStatData Stat = IFileManager::Get().GetStatData(*ManifestPath);
	Stamp.bValid = Stat.bIsValid && !Stat.bIsDirectory;
	if (Stamp.bValid)
	{
		Stamp.FileSize = Stat.FileSize;
		Stamp.ModificationTime = Stat.ModificationTime;
	}
	return Stamp;
}

static FAutoConsoleCommand GAcMusicClearSampleCacheCommand(
	TEXT("ac.Music.ClearSampleCache"),
	TEXT("Release the cached adaptive music sample bank (unmaps WAV handles and returns pinned quota)."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bUnmapped = FAcMusicSampleBank::ClearShippedCache();
		UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_SAMPLES cache cleared (%s)"),
			bUnmapped ? TEXT("all handles unmapped") : TEXT("waiting for active audio consumer to stop"));
	}));

void RunAcMusicRelease(TUniqueFunction<void()>&& Release)
{
	if (FTaskGraphInterface::IsRunning())
	{
		FScopeLock Lock(&GAcMusicBankReleaseMutex);
		if (!bAcMusicBankReleasesClosed)
		{
			GAcMusicBankReleases.RemoveAllSwap([](const UE::Tasks::FTask& Task) { return Task.IsCompleted(); });
			GAcMusicBankReleases.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Release)));
			return;
		}
	}
	Release();
}

static void DeleteAcMusicSampleBank(FAcMusicSampleBank* Bank)
{
	if (IsInGameThread())
	{
		delete Bank;
		return;
	}
	RunAcMusicRelease([Bank]() { delete Bank; });
}

static void WaitForPendingAcMusicBankReleasesOnly()
{
	// A stream's release drops its references to the bank, which may queue the bank's own.
	while (true)
	{
		TArray<UE::Tasks::FTask> Pending;
		{
			FScopeLock Lock(&GAcMusicBankReleaseMutex);
			Pending = MoveTemp(GAcMusicBankReleases);
			GAcMusicBankReleases.Reset();
		}
		if (Pending.IsEmpty())
		{
			return;
		}
		UE::Tasks::Wait(Pending);
	}
}

void WaitForAcMusicSampleBankReleases()
{
	FShippedMusicBankCache& Cache = ShippedMusicBankCache();
	TArray<UE::Tasks::FTask> PendingLoads;
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.bClosed = true;
		PendingLoads = MoveTemp(Cache.ActiveLoadTasks);
	}
	UE::Tasks::Wait(PendingLoads);
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> ReleasedStrong;
	{
		FScopeLock LoadLock(&Cache.LoadMutex);
		FScopeLock Lock(&Cache.Mutex);
		ReleasedStrong = MoveTemp(Cache.StrongBank);
		Cache.WeakBank.Reset();
		Cache.RetiringBanks.Reset();
		Cache.Stamp = {};
	}
	ReleasedStrong.Reset();
	TArray<UE::Tasks::FTask> Pending;
	{
		FScopeLock Lock(&GAcMusicBankReleaseMutex);
		bAcMusicBankReleasesClosed = true;
		Pending = MoveTemp(GAcMusicBankReleases);
	}
	UE::Tasks::Wait(Pending);
}

FAcMusicSampleBank::~FAcMusicSampleBank()
{
	// Unmapping drops the page locks, so the quota they took is given back only after it.
	MappedRegions.Empty();
	MappedFiles.Empty();
	UnpinAcMusicBankPages(PinnedBytes);
	if (bTrackedShipped)
	{
		--GAcMusicLiveShippedBanks;
	}
}

TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> FAcMusicSampleBank::FindCachedShipped()
{
	const FString Directory = GetShippedMusicBankDirectory();
	const FShippedMusicBankStamp Stamp = CaptureShippedMusicBankStamp(Directory);
	if (!Stamp.bValid)
	{
		return nullptr;
	}
	FShippedMusicBankCache& Cache = ShippedMusicBankCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Cache.bClosed || !(Cache.Stamp == Stamp))
	{
		return nullptr;
	}
	if (Cache.StrongBank.IsValid())
	{
		return Cache.StrongBank;
	}
	return Cache.WeakBank.Pin();
}

static void RecordRetiringShippedBankLocked(
	FShippedMusicBankCache& Cache,
	const TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Weak)
{
	if (!Weak.IsValid())
	{
		return;
	}
	Cache.RetiringBanks.RemoveAllSwap([](const TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Entry)
	{
		return !Entry.IsValid();
	});
	for (const TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Entry : Cache.RetiringBanks)
	{
		if (Entry == Weak)
		{
			return;
		}
	}
	Cache.RetiringBanks.Add(Weak);
}

static bool HasLiveRetiringShippedBank(FShippedMusicBankCache& Cache)
{
	{
		FScopeLock Lock(&Cache.Mutex);
		Cache.RetiringBanks.RemoveAllSwap([](const TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Entry)
		{
			return !Entry.IsValid();
		});
		if (!Cache.RetiringBanks.IsEmpty())
		{
			return true;
		}
	}
	return GAcMusicLiveShippedBanks.Load() > 0;
}

static bool WaitForRetiringShippedBanksToExpire(FShippedMusicBankCache& Cache)
{
	// Off the game thread (PIE's async LaunchShippedLoad), wait briefly for an audio mixer thread
	// tearing down a previous PIE generator to drop its shared reference and finish unmapping/unpinning
	// before pinning a replacement bank. On the game thread we drain any already-queued release tasks
	// without sleeping so a caller holding a bank itself cannot deadlock.
	if (!IsInGameThread() && HasLiveRetiringShippedBank(Cache))
	{
		constexpr double MaxWaitSeconds = 5.0;
		const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;
		while (HasLiveRetiringShippedBank(Cache))
		{
			{
				FScopeLock Lock(&Cache.Mutex);
				if (Cache.bClosed)
				{
					return false;
				}
			}
			WaitForPendingAcMusicBankReleasesOnly();
			if (!HasLiveRetiringShippedBank(Cache))
			{
				break;
			}
			if (IsEngineExitRequested() || FPlatformTime::Seconds() >= Deadline)
			{
				break;
			}
			FPlatformProcess::Sleep(0.01f);
		}
	}
	WaitForPendingAcMusicBankReleasesOnly();
	return !HasLiveRetiringShippedBank(Cache);
}

bool FAcMusicSampleBank::ClearShippedCache()
{
	FShippedMusicBankCache& Cache = ShippedMusicBankCache();
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> ReleasedStrong;
	{
		FScopeLock LoadLock(&Cache.LoadMutex);
		FScopeLock Lock(&Cache.Mutex);
		if (Cache.StrongBank.IsValid())
		{
			RecordRetiringShippedBankLocked(Cache, Cache.StrongBank);
		}
		else if (Cache.WeakBank.IsValid())
		{
			RecordRetiringShippedBankLocked(Cache, Cache.WeakBank);
		}
		ReleasedStrong = MoveTemp(Cache.StrongBank);
		Cache.WeakBank.Reset();
		Cache.Stamp = {};
	}
	ReleasedStrong.Reset();
	return WaitForRetiringShippedBanksToExpire(Cache);
}

static TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> LoadShippedInternal(
	FString& OutError, EAcMusicBankLoadFailure* OutFailure, bool& bOutCached)
{
	bOutCached = false;
	OutError.Reset();
	const FString Directory = GetShippedMusicBankDirectory();
	const FShippedMusicBankStamp Stamp = CaptureShippedMusicBankStamp(Directory);
	FShippedMusicBankCache& Cache = ShippedMusicBankCache();
	if (Stamp.bValid)
	{
		FScopeLock Lock(&Cache.Mutex);
		if (Cache.bClosed || IsEngineExitRequested())
		{
			OutError = TEXT("shipped sample bank cache is closing");
			if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::Invalid; }
			return nullptr;
		}
		if (Cache.Stamp == Stamp)
		{
			TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Hit =
				Cache.StrongBank.IsValid() ? Cache.StrongBank : Cache.WeakBank.Pin();
			if (Hit.IsValid())
			{
				if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::None; }
				bOutCached = true;
				return Hit;
			}
		}
	}

	FScopeLock LoadLock(&Cache.LoadMutex);
	// Re-check after acquiring LoadMutex so concurrent PIE starts share the bank just loaded
	// and queued loads bail out immediately once engine shutdown closes the cache.
	const FShippedMusicBankStamp LockedStamp = CaptureShippedMusicBankStamp(Directory);
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> StaleStrong;
	{
		FScopeLock Lock(&Cache.Mutex);
		if (Cache.bClosed || IsEngineExitRequested())
		{
			OutError = TEXT("shipped sample bank cache is closing");
			if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::Invalid; }
			return nullptr;
		}
		if (LockedStamp.bValid && Cache.Stamp == LockedStamp)
		{
			TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Hit =
				Cache.StrongBank.IsValid() ? Cache.StrongBank : Cache.WeakBank.Pin();
			if (Hit.IsValid())
			{
				if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::None; }
				bOutCached = true;
				return Hit;
			}
		}
		// Track any displaced bank by weak reference and release the cache's strong reference first
		// so we never map and pin a second bank while a previous bank is still alive.
		if (Cache.StrongBank.IsValid())
		{
			RecordRetiringShippedBankLocked(Cache, Cache.StrongBank);
		}
		else if (Cache.WeakBank.IsValid())
		{
			RecordRetiringShippedBankLocked(Cache, Cache.WeakBank);
		}
		StaleStrong = MoveTemp(Cache.StrongBank);
		Cache.WeakBank.Reset();
		Cache.Stamp = {};
	}
	StaleStrong.Reset();
	if (!WaitForRetiringShippedBanksToExpire(Cache))
	{
		OutError = TEXT("previous shipped sample bank is still held by an active audio consumer; refusing overlapping pinned load");
		if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::Invalid; }
		return nullptr;
	}
	{
		FScopeLock Lock(&Cache.Mutex);
		if (Cache.bClosed || IsEngineExitRequested())
		{
			OutError = TEXT("shipped sample bank cache is closing");
			if (OutFailure) { *OutFailure = EAcMusicBankLoadFailure::Invalid; }
			return nullptr;
		}
	}

	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Loaded =
		FAcMusicSampleBank::Load(Directory, OutError, OutFailure);
	if (Loaded.IsValid())
	{
		MarkAcMusicSampleBankShipped(*Loaded);
		if (LockedStamp.bValid)
		{
			FScopeLock Lock(&Cache.Mutex);
			if (!Cache.bClosed)
			{
				Cache.Stamp = LockedStamp;
				Cache.WeakBank = Loaded;
				if (ShouldRetainShippedMusicBankCache())
				{
					Cache.StrongBank = Loaded;
				}
			}
		}
	}
	return Loaded;
}

TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> FAcMusicSampleBank::LoadShipped(FString& OutError,
	EAcMusicBankLoadFailure* OutFailure)
{
	bool bCached = false;
	return LoadShippedInternal(OutError, OutFailure, bCached);
}

void FAcMusicSampleBank::LaunchShippedLoad(
	TFunction<void(TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>, const FString&, double, bool)> OnComplete)
{
	FShippedMusicBankCache& Cache = ShippedMusicBankCache();
	FScopeLock Lock(&Cache.Mutex);
	if (Cache.bClosed)
	{
		return;
	}
	Cache.ActiveLoadTasks.RemoveAllSwap([](const UE::Tasks::FTask& Task) { return Task.IsCompleted(); });
	Cache.ActiveLoadTasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
		[Callback = MoveTemp(OnComplete)]() mutable
		{
			const double Started = FPlatformTime::Seconds();
			FString Error;
			bool bCached = false;
			TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank =
				LoadShippedInternal(Error, nullptr, bCached);
			const double Elapsed = FPlatformTime::Seconds() - Started;
			if (Callback)
			{
				Callback(MoveTemp(Bank), Error, Elapsed, bCached);
			}
		}));
}

TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> FAcMusicSampleBank::Load(const FString& Directory, FString& OutError,
	EAcMusicBankLoadFailure* OutFailure)
{
	OutError.Reset();
	EAcMusicBankLoadFailure Ignored = EAcMusicBankLoadFailure::None;
	EAcMusicBankLoadFailure& Failure = OutFailure ? *OutFailure : Ignored;
	// Every early return below is a malformed bank unless it says otherwise.
	Failure = EAcMusicBankLoadFailure::Invalid;
	const FString ManifestPath = Directory / TEXT("manifest.json");
	FString Json;
	TSharedPtr<FJsonObject> Manifest;
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (IFileManager::Get().FileSize(*ManifestPath) > MaxMusicManifestBytes
		|| !FFileHelper::LoadFileToString(Json, *ManifestPath)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Manifest)
		|| !Manifest || !Manifest->TryGetArrayField(TEXT("samples"), Entries)
		|| Entries->IsEmpty() || Entries->Num() > MaxMusicSamples)
	{
		OutError = TEXT("missing or invalid sample manifest");
		return nullptr;
	}

	struct FManifestSampleSpec
	{
		FString File;
		FString Path;
		EAcMusicSampleInstrument Instrument = EAcMusicSampleInstrument::Reed;
		int32 RootMidi = 60;
		float TuneCents = 0.0f;
		int64 Size = -1;
	};
	TArray<FManifestSampleSpec> Specs;
	Specs.Reserve(Entries->Num());
	for (const TSharedPtr<FJsonValue>& Entry : *Entries)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString File;
		FString Instrument;
		double Root = 0.0;
		if (!Entry || !Entry->TryGetObject(Object) || !Object || !Object->IsValid()
			|| !(*Object)->TryGetStringField(TEXT("file"), File)
			|| !(*Object)->TryGetStringField(TEXT("instrument"), Instrument)
			|| !(*Object)->TryGetNumberField(TEXT("root_midi"), Root)
			|| !FMath::IsFinite(Root) || Root < 0.0 || Root > 127.0 || Root != FMath::FloorToDouble(Root)
			|| File.IsEmpty() || File.Contains(TEXT("..")) || File.Contains(TEXT("/"))
			|| File.Contains(TEXT("\\")) || File.Contains(TEXT(":")) || !File.EndsWith(TEXT(".wav")))
		{
			OutError = TEXT("invalid sample entry; expected a local WAV filename and MIDI root");
			return nullptr;
		}
		double TuneCents = 0.0;
		if ((*Object)->HasField(TEXT("tune_cents"))
			&& (!(*Object)->TryGetNumberField(TEXT("tune_cents"), TuneCents) || !FMath::IsFinite(TuneCents)
				|| FMath::Abs(TuneCents) > MaxMusicTuneCents))
		{
			OutError = TEXT("invalid sample tune_cents; expected cents within +/-50");
			return nullptr;
		}
		FManifestSampleSpec Spec;
		Spec.TuneCents = static_cast<float>(TuneCents);
		if (!ParseAcMusicSampleInstrument(Instrument, Spec.Instrument))
		{
			OutError = TEXT("unknown sample instrument");
			return nullptr;
		}
		Spec.RootMidi = static_cast<int32>(Root);
		Spec.Path = Directory / File;
		Spec.File = MoveTemp(File);
		Specs.Add(MoveTemp(Spec));
	}

	// Stat all recording sizes first (in parallel for large banks) so defensive missing-file and
	// total-byte limits fail closed before opening or mapping any file handles.
	const EParallelForFlags ParallelFlags = Specs.Num() < 8
		? EParallelForFlags::ForceSingleThread : EParallelForFlags::None;
	ParallelFor(Specs.Num(), [&Specs](int32 Index)
	{
		Specs[Index].Size = IFileManager::Get().FileSize(*Specs[Index].Path);
	}, ParallelFlags);

	int64 TotalBytes = 0;
	for (const FManifestSampleSpec& Spec : Specs)
	{
		if (Spec.Size < 0)
		{
			// The recordings are fetched, not tracked (ADR 0048).
			OutError = FString::Printf(TEXT("music bank not fetched: %s is missing (run py -m tools.music.fetch_bank)"), *Spec.File);
			Failure = EAcMusicBankLoadFailure::NotFetched;
			return nullptr;
		}
		TotalBytes += Spec.Size;
		if (Spec.Size < 44 || Spec.Size > MaxMusicSampleBytes || TotalBytes > MaxMusicBankBytes)
		{
			OutError = FString::Printf(TEXT("invalid or oversized mono PCM16 WAV: %s"), *Spec.File);
			return nullptr;
		}
	}

	// Open, map (or fallback-read), and validate each WAV header in parallel.
	struct FLoadedSampleEntry
	{
		TUniquePtr<IMappedFileHandle> MappedFile;
		TUniquePtr<IMappedFileRegion> MappedRegion;
		TArray<uint8> CopiedBytes;
		FString MapFailure;
		FAcMusicSample Sample{};
		bool bValid = false;
	};
	TArray<FLoadedSampleEntry> LoadedEntries;
	LoadedEntries.SetNum(Specs.Num());
	ParallelFor(Specs.Num(), [&Specs, &LoadedEntries](int32 Index)
	{
		const FManifestSampleSpec& Spec = Specs[Index];
		FLoadedSampleEntry& Entry = LoadedEntries[Index];
		const uint8* FileData = nullptr;
		int64 FileBytes = 0;
		FString MapFailure;
		if (FOpenMappedResult Opened = FPlatformFileManager::Get().GetPlatformFile().OpenMappedEx2(*Spec.Path); Opened.HasValue())
		{
			Entry.MappedFile = Opened.StealValue();
			Entry.MappedRegion.Reset(Entry.MappedFile->MapRegion(0, Spec.Size, FFileMappingFlags(true)));
			if (!Entry.MappedRegion || Entry.MappedRegion->GetMappedSize() != Spec.Size)
			{
				MapFailure = TEXT("the mapped region is short");
			}
		}
		else
		{
			MapFailure = Opened.StealError().GetMessage();
		}
		if (MapFailure.IsEmpty())
		{
			FileData = Entry.MappedRegion->GetMappedPtr();
			FileBytes = Spec.Size;
		}
		else if (FFileHelper::LoadFileToArray(Entry.CopiedBytes, *Spec.Path))
		{
			Entry.MapFailure = Spec.File + TEXT(": ") + MapFailure;
			Entry.MappedRegion.Reset();
			Entry.MappedFile.Reset();
			FileData = Entry.CopiedBytes.GetData();
			FileBytes = Entry.CopiedBytes.Num();
		}
		FWaveModInfo Wave{};
		if (!FileData
			|| !Wave.ReadWaveInfo(FileData, static_cast<uint32>(FileBytes))
			|| !Wave.pFormatTag || *Wave.pFormatTag != 1
			|| !Wave.pChannels || *Wave.pChannels != 1
			|| !Wave.pBitsPerSample || *Wave.pBitsPerSample != 16
			|| !Wave.pSamplesPerSec || *Wave.pSamplesPerSec < 8000 || *Wave.pSamplesPerSec > 96000
			|| !Wave.SampleDataStart || Wave.SampleDataSize < 4 || Wave.SampleDataSize % 2 != 0
			|| Wave.SampleDataStart < FileData
			|| Wave.SampleDataStart + Wave.SampleDataSize > FileData + FileBytes)
		{
			return;
		}
		Entry.Sample.Instrument = Spec.Instrument;
		Entry.Sample.TuneCents = Spec.TuneCents;
		Entry.Sample.RootMidi = Spec.RootMidi;
		Entry.Sample.SampleRate = static_cast<int32>(*Wave.pSamplesPerSec);
		const int32 NumFrames = static_cast<int32>(Wave.SampleDataSize / 2);
		Entry.Sample.Frames = FAcMusicPcm16View{Wave.SampleDataStart, NumFrames};
		Entry.Sample.File = Spec.Path;
		Entry.Sample.DataOffset = Wave.SampleDataStart - FileData;
		Entry.Sample.ResidentFrames = Entry.MappedRegion
			? FMath::Min(NumFrames, FMath::CeilToInt32(AcMusicResidentSeconds * Entry.Sample.SampleRate)) : NumFrames;
		Entry.bValid = true;
	}, ParallelFlags);

	TSharedRef<FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = MakeShareable(new FAcMusicSampleBank(),
		[](FAcMusicSampleBank* Released) { DeleteAcMusicSampleBank(Released); });
	Bank->Samples.Reserve(Specs.Num());
	Bank->MappedFiles.Reserve(Specs.Num());
	Bank->MappedRegions.Reserve(Specs.Num());
	for (int32 Index = 0; Index < Specs.Num(); ++Index)
	{
		FLoadedSampleEntry& Entry = LoadedEntries[Index];
		if (!Entry.bValid)
		{
			OutError = FString::Printf(TEXT("invalid or oversized mono PCM16 WAV: %s"), *Specs[Index].File);
			return nullptr;
		}
		if (Bank->FirstMapFailure.IsEmpty() && !Entry.MapFailure.IsEmpty())
		{
			Bank->FirstMapFailure = MoveTemp(Entry.MapFailure);
		}
		if (Entry.MappedRegion)
		{
			Bank->MappedFiles.Add(MoveTemp(Entry.MappedFile));
			Bank->MappedRegions.Add(MoveTemp(Entry.MappedRegion));
		}
		else
		{
			// Moving the TArray keeps its heap block, so the view stays valid as CopiedFiles grows.
			Bank->CopiedFiles.Add(MoveTemp(Entry.CopiedBytes));
		}
		Bank->Samples.Add(MoveTemp(Entry.Sample));
	}
	// A stable sort keeps manifest order within each instrument, so a variation still
	// chooses the same take among equally near roots.
	Algo::StableSortBy(Bank->Samples, [](const FAcMusicSample& Sample) { return static_cast<int32>(Sample.Instrument); });
	int32 Next = 0;
	for (int32 Instrument = 0; Instrument <= AcMusicSampleInstrumentCount; ++Instrument)
	{
		while (Next < Bank->Samples.Num() && static_cast<int32>(Bank->Samples[Next].Instrument) < Instrument)
		{
			++Next;
		}
		Bank->InstrumentStart[Instrument] = Next;
	}
	// The audio render thread must never wait on the disk for a note (PinAcMusicBankPages).
	if (!Bank->MappedRegions.IsEmpty())
	{
		TArray<TConstArrayView<uint8>> Openings;
		Openings.Reserve(Bank->Samples.Num());
		for (const FAcMusicSample& Sample : Bank->Samples)
		{
			Openings.Emplace(Sample.Frames.Bytes, Sample.ResidentFrames * 2);
		}
		Bank->PinnedBytes = PinAcMusicBankPages(Openings);
	}
	Failure = EAcMusicBankLoadFailure::None;
	return Bank;
}

const FAcMusicSample* FAcMusicSampleBank::Find(EAcMusicSampleInstrument Instrument, int32 MidiNote, uint32 Variation) const
{
	const int32 Index = static_cast<int32>(Instrument);
	if (Index < 0 || Index >= AcMusicSampleInstrumentCount)
	{
		return nullptr;
	}
	const TConstArrayView<FAcMusicSample> Takes(Samples.GetData() + InstrumentStart[Index],
		InstrumentStart[Index + 1] - InstrumentStart[Index]);
	const bool bPercussion = IsAcMusicPercussion(Instrument);
	int32 BestDistance = 8;
	int32 Candidates = 0;
	for (const FAcMusicSample& Sample : Takes)
	{
		const int32 Distance = bPercussion ? 0 : FMath::Abs(Sample.RootMidi - MidiNote);
		if (Distance <= BestDistance)
		{
			Candidates = Distance < BestDistance ? 1 : Candidates + 1;
			BestDistance = Distance;
		}
	}
	if (Candidates == 0)
	{
		return nullptr;
	}
	int32 Selection = static_cast<int32>(Variation % static_cast<uint32>(Candidates));
	for (const FAcMusicSample& Sample : Takes)
	{
		if ((bPercussion || FMath::Abs(Sample.RootMidi - MidiNote) == BestDistance) && Selection-- == 0)
		{
			return &Sample;
		}
	}
	return nullptr;
}
