#include "AcMusicAuditionCommandlet.h"

#include "AcBridgeLog.h"
#include "AcMusicAudition.h"
#include "AcMusicSampleBank.h"
#include "AcMusicStream.h"
#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

static const TCHAR* AcMusicAuditionInstrumentName(EAcMusicSampleInstrument Instrument)
{
	static const TCHAR* const Names[] =
	{
		TEXT("Reed"), TEXT("Bowed"), TEXT("Drum"), TEXT("Wood"), TEXT("Flute"), TEXT("Pluck"), TEXT("Shaker"),
		TEXT("Oud"), TEXT("Darbuka"), TEXT("DanTranh"), TEXT("Violin"), TEXT("PizzicatoCello"), TEXT("ConcertFlute"),
		TEXT("Psaltery"), TEXT("Tambourine"), TEXT("FingerCymbal"), TEXT("Timpani"), TEXT("BassDrum"), TEXT("Gong"),
		TEXT("Horn"), TEXT("WineGlass"), TEXT("BowedVibraphone"), TEXT("Clarinet"), TEXT("CelloTremolo"),
		TEXT("OceanDrum"), TEXT("Guiro"), TEXT("Tuba"), TEXT("Anvil"), TEXT("CelloSpiccato"), TEXT("CelloSpiccatoSoft"),
		TEXT("ViolinSection"), TEXT("ViolaSection"), TEXT("Oboe"), TEXT("AltoRecorder"),
		TEXT("MutedHorn"), TEXT("FluteVibrato"), TEXT("Strumstick"), TEXT("BassRecorder"),
		TEXT("Vibraphone"), TEXT("HandChimes"), TEXT("ViolinTremolo"), TEXT("Contrabass"), TEXT("SuspendedCymbal"),
		TEXT("Trombone"), TEXT("Marimba"),
		TEXT("Piano"), TEXT("Organ"), TEXT("ConcertHarp"), TEXT("Xylophone"),
		TEXT("ContrabassPizzicato"), TEXT("ContrabassTremolo"), TEXT("ViolaTremolo"), TEXT("ViolinPizzicato"),
		TEXT("TrumpetHarmon"), TEXT("ContrabassVibrato"), TEXT("ViolinSpiccato"), TEXT("Ratchet"), TEXT("Tom"),
		TEXT("TrumpetStaccato"), TEXT("ContrabassSpiccato"), TEXT("Conga"), TEXT("Ocarina"), TEXT("Claves"),
		TEXT("BassoonStaccato"), TEXT("SlitDrum"), TEXT("TubularBells"),
		TEXT("Harpsichord"), TEXT("WoodClick"), TEXT("DrumRub"), TEXT("Balafon"), TEXT("Bongo"), TEXT("Mbira"),
		TEXT("BrakeDrum"), TEXT("Glockenspiel"), TEXT("BellTree"), TEXT("Didgeridoo"), TEXT("Maraca"),
		TEXT("HarpsichordItalian"), TEXT("SnareTap"), TEXT("TenorSax"), TEXT("Bubbles"), TEXT("RenaissanceOrgan"),
		TEXT("BrakeDrumBowed"), TEXT("VibraRing"), TEXT("Saxello"), TEXT("Cajon"), TEXT("MbiraNyunga"), TEXT("Cowbell"),
		TEXT("Vibraslap"),
		TEXT("Harmonica"), TEXT("Cabasa"), TEXT("TromboneBuzz"), TEXT("Slapstick"), TEXT("TubularGlockenspiel"),
		TEXT("Triangle"), TEXT("TubaStaccato"), TEXT("RopeSnareOff"), TEXT("PiccoloStaccato"), TEXT("Agogo"),
		TEXT("ViolaPizzicato"), TEXT("ClashCymbal"), TEXT("HornStaccato"), TEXT("RopeSnareOn"),
		TEXT("ClarinetStaccato"), TEXT("Flexatone"), TEXT("GrandPiano"), TEXT("GiantHandDrum"),
		TEXT("OcarinaStaccato"), TEXT("SirenWhistle"), TEXT("TromboneFall"), TEXT("GongScrape"),
		TEXT("OboeStaccato"), TEXT("TambourineRoll"), TEXT("DanTranhTremolo"), TEXT("CymbalBowed"),
		TEXT("TenorSaxStaccato"), TEXT("GiantStickDrum"), TEXT("BassDrumLarge"), TEXT("HarpsichordLute"),
		TEXT("HiHat"), TEXT("BalafonHard"), TEXT("GuiroScrape"), TEXT("BassRecorderStaccato"), TEXT("CamoShaker"),
		TEXT("TubaSustain"), TEXT("TimpaniRoll"), TEXT("ViolaSpiccato"), TEXT("Zap"), TEXT("SoloViolinTremolo"),
		TEXT("CymbalBowedSmall"), TEXT("TrumpetStraightMute"), TEXT("TimpaniSnare"), TEXT("SaxelloStaccato"),
		TEXT("GiantMalletDrum"), TEXT("TenorRecorderStaccato"), TEXT("BallWhistle"), TEXT("BalafonTraditional"),
		TEXT("LogDrum"), TEXT("Clavisynth"), TEXT("ToyWhistle"), TEXT("SleighBells"), TEXT("MusicalSawHeld"),
		TEXT("BigCatCello"), TEXT("CelloCluster"), TEXT("CelloSwarm"), TEXT("ViolaHarmony"), TEXT("ClassicalGuitar"),
		TEXT("ButtonAccordion"), TEXT("Hang"), TEXT("SneakyBass"), TEXT("SoloViolinSpiccato"),
		TEXT("BaritoneSaxSubtone"), TEXT("BassDrumCrescendo"), TEXT("ConcertGong"), TEXT("TimpaniCascade"), TEXT("BagpipeDrone"), TEXT("ClarinetChalumeau"), TEXT("GrandPianoStaccato"), TEXT("GrandPianoAccent"),
		TEXT("OsirisPiano"), TEXT("OsirisPianoPedal"), TEXT("StruckGlass"),
		TEXT("SteelDrum"), TEXT("OldTrombone"), TEXT("HarpsichordEnglish"), TEXT("SnareDrum"),
		TEXT("WarTuba"), TEXT("CelloSectionHigh"), TEXT("ViolinForte"), TEXT("TenorSaxVibrato"), TEXT("GrandPianoPedalHigh"), TEXT("TomMallet"), TEXT("OcarinaSmall"), TEXT("ContrabassLow"), TEXT("HarpsichordFrench"), TEXT("TrumpetSustain"), TEXT("TubularBells2"),
		TEXT("BaritoneSax"), TEXT("KalimbaKenya"), TEXT("CongaOpen"), TEXT("KalimbaTanzania"), TEXT("FrameDrumSmall"),
		TEXT("FolkHarpLow"), TEXT("CelloSectionLow"),
		TEXT("TomMalletTuned"),
		TEXT("Claps")
	};
	static_assert(UE_ARRAY_COUNT(Names) == AcMusicSampleInstrumentCount);
	return Names[static_cast<int32>(Instrument)];
}

UAcMusicAuditionCommandlet::UAcMusicAuditionCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UAcMusicAuditionCommandlet::Main(const FString& Params)
{
	FString Timeline;
	if (!FParse::Value(*Params, TEXT("Timeline="), Timeline, false))
	{
		UE_LOG(LogAcAudio, Error, TEXT("AC_MUSIC_AUDITION provide -Timeline=\"0:biome=highlands;20:creature=lugian,danger=0.3\""));
		return 1;
	}
	TArray<FAcMusicAuditionStep> Steps;
	FString Error;
	if (!ParseAcMusicAuditionTimeline(Timeline, Steps, Error))
	{
		UE_LOG(LogAcAudio, Error, TEXT("AC_MUSIC_AUDITION bad timeline: %s"), *Error);
		return 1;
	}
	float Seconds = 60.0f;
	FParse::Value(*Params, TEXT("Seconds="), Seconds);
	Seconds = FMath::Clamp(Seconds, 1.0f, 600.0f);
	FString OutPath;
	if (!FParse::Value(*Params, TEXT("Out="), OutPath))
	{
		OutPath = FPaths::ProjectSavedDir() / TEXT("Music") / FString::Printf(TEXT("Audition-%s.wav"),
			*FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")));
	}
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::LoadShipped(Error);
	if (!Bank)
	{
		UE_LOG(LogAcAudio, Error, TEXT("AC_MUSIC_AUDITION shipped sample bank failed to load: %s"), *Error);
		return 1;
	}

	constexpr int32 SampleRate = 48000;
	TArray<float> Stereo;
	FAcMusicAuditionReport Report{};
	// -Streamed plays past the recordings' openings from disk, as the game does, with every read
	// held back -ReadDelayMs.
	TUniquePtr<FAcMusicStream> Stream;
	if (FParse::Param(*Params, TEXT("Streamed")))
	{
		float ReadDelayMs = 0.0f;
		FParse::Value(*Params, TEXT("ReadDelayMs="), ReadDelayMs);
		Stream = MakeUnique<FAcMusicStream>(false, ReadDelayMs / 1000.0);
	}
	RenderAcMusicAudition(Steps, Seconds, SampleRate, Bank, Stereo, Report, Stream.Get());
	if (Stream)
	{
		const FAcMusicStreamStats Stats = Stream->GetStats();
		UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_AUDITION streamed blocks=%u failed_reads=%u tightest_margin_s=%.2f"),
			Stats.Blocks, Stats.FailedReads, Stats.Blocks > 0 ? Stats.TightestMarginSeconds : 0.0f);
	}
	if (!WriteAcMusicAuditionWav(OutPath, Stereo, SampleRate))
	{
		UE_LOG(LogAcAudio, Error, TEXT("AC_MUSIC_AUDITION could not write %s"), *OutPath);
		return 1;
	}

	// The bank gate: any pitched recording brighter than the limit grates when looped.
	TArray<TSharedPtr<FJsonValue>> BrightRecordings;
	for (const FAcMusicSample& Sample : Bank->GetSamples())
	{
		const int32 Frames = FMath::Min(Sample.Frames.Num(), FMath::RoundToInt32(Sample.SampleRate * 2.5f));
		const float Share = MeasureAcMusicHighShareDb(Sample.CopyFloatFrames(Frames), Sample.SampleRate);
		if (!IsAcMusicPercussion(Sample.Instrument) && Share > AcMusicPitchedBrightnessLimitDb)
		{
			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("instrument"), AcMusicAuditionInstrumentName(Sample.Instrument));
			Entry->SetNumberField(TEXT("root_midi"), Sample.RootMidi);
			Entry->SetNumberField(TEXT("high_share_db"), Share);
			BrightRecordings.Add(MakeShared<FJsonValueObject>(Entry));
			UE_LOG(LogAcAudio, Error, TEXT("AC_MUSIC_AUDITION too bright: %s root %d at %.1f dB above 2.5 kHz (limit %.1f)"),
				AcMusicAuditionInstrumentName(Sample.Instrument), Sample.RootMidi, Share, AcMusicPitchedBrightnessLimitDb);
		}
	}

	const TSharedRef<FJsonObject> Json = MakeAcMusicAuditionReportJson(Report, OutPath);
	Json->SetStringField(TEXT("timeline"), Timeline);
	Json->SetArrayField(TEXT("bright_recordings"), BrightRecordings);
	const FString ReportText = SerializeAcMusicAuditionReportJson(Json);
	const FString ReportPath = FPaths::ChangeExtension(OutPath, TEXT("json"));
	FFileHelper::SaveStringToFile(ReportText, *ReportPath);

	FString GapText;
	for (const FAcMusicAuditionGap& Gap : Report.SilenceGaps)
	{
		GapText += FString::Printf(TEXT(" %.1fs+%.1fs"), Gap.StartSeconds, Gap.Seconds);
	}
	UE_LOG(LogAcAudio, Display, TEXT("AC_MUSIC_AUDITION wav=%s report=%s seconds=%.1f peak_db=%.1f missing_samples=%llu max_voices=%d gaps=[%s ] brightest_window_db=%.1f bright_recordings=%d"),
		*OutPath, *ReportPath, Report.Seconds, Report.PeakDb, Report.MissingSamples, Report.MaxVoices, *GapText,
		Report.BrightWindows.IsEmpty() ? -144.0f : Report.BrightWindows[0].HighShareDb, BrightRecordings.Num());
	return Report.MissingSamples == 0 && BrightRecordings.IsEmpty() ? 0 : 1;
}
