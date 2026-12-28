#include "AcMusicAudition.h"

#include "AcMusicInteriorTable.h"
#include "AcMusicLandscapePiece.h"
#include "AcMusicNamedRegionTable.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicStream.h"
#include "AcMusicWorldState.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

template <typename EnumType, int32 Count>
static bool ParseAcMusicAuditionName(const FString& Value, const TCHAR* const (&Names)[Count], EnumType& OutValue)
{
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Value.Equals(Names[Index], ESearchCase::IgnoreCase))
		{
			OutValue = static_cast<EnumType>(Index);
			return true;
		}
	}
	return false;
}

static bool ParseAcMusicAuditionNumber(const FString& Value, float Minimum, float Maximum, float& OutValue)
{
	if (!Value.IsNumeric())
	{
		return false;
	}
	OutValue = FCString::Atof(*Value);
	return FMath::IsFinite(OutValue) && OutValue >= Minimum && OutValue <= Maximum;
}

static bool ApplyAcMusicAuditionSetting(const FString& Key, const FString& Value, FAcMusicParameters& InOutParameters)
{
	// Name tables follow each enum's declaration order.
	static const TCHAR* const Regions[] = {TEXT("biome"), TEXT("sho"), TEXT("aluvian"), TEXT("gharundim")};
	static const TCHAR* const Biomes[] = {TEXT("grassland"), TEXT("forest"), TEXT("desert"), TEXT("snow"),
		TEXT("interior"), TEXT("highlands"), TEXT("marsh"), TEXT("coast")};
	static const TCHAR* const Creatures[] = {TEXT("none"), TEXT("drudge"), TEXT("insect"), TEXT("beast"),
		TEXT("undead"), TEXT("other"), TEXT("lugian"), TEXT("virindi"), TEXT("banderling"), TEXT("tusker"), TEXT("golem"),
		TEXT("shadow"), TEXT("grievver"), TEXT("tumerok"), TEXT("monouga"), TEXT("burun"), TEXT("mosswart"), TEXT("idol"),
		TEXT("olthoi"), TEXT("shreth"), TEXT("armoredillo"), TEXT("wisp"), TEXT("sclavus"), TEXT("rat"), TEXT("moarsman"),
		TEXT("elemental"), TEXT("hollowminion"), TEXT("simulacrum"), TEXT("touched"),
		TEXT("niffis"), TEXT("reedshark"), TEXT("crystal"), TEXT("ursuin"), TEXT("gromnie"), TEXT("shallowsshark"),
		TEXT("viamontianknight"), TEXT("slithis"), TEXT("eater"),
		TEXT("zefir"), TEXT("mattekar"), TEXT("carenzi"), TEXT("remoran"), TEXT("ruschk"), TEXT("mite"),
		TEXT("chittick"), TEXT("thrungus"),
		TEXT("mukkir"), TEXT("knath"), TEXT("fiun"), TEXT("gearknight"), TEXT("margul"), TEXT("siraluun"), TEXT("harvest"),
		TEXT("toys"), TEXT("snowman"), TEXT("fireelemental"), TEXT("frostelemental"),
		TEXT("lightningelemental"), TEXT("acidelemental"),
		TEXT("outlaw"), TEXT("anekshay"), TEXT("gurog")};
	static const TCHAR* const Instruments[] = {TEXT("off"), TEXT("lute"), TEXT("flute"), TEXT("drum")};
	static_assert(UE_ARRAY_COUNT(Regions) == static_cast<int32>(EAcMusicRegion::Gharundim) + 1);
	static_assert(UE_ARRAY_COUNT(Biomes) == static_cast<int32>(EAcMusicBiome::Coast) + 1);
	static_assert(UE_ARRAY_COUNT(Creatures) == AcMusicCreatureCount);
	static_assert(UE_ARRAY_COUNT(Instruments) == static_cast<int32>(EAcMusicInstrument::Drum) + 1);
	float Number = 0.0f;
	if (Key == TEXT("region")) { return ParseAcMusicAuditionName(Value, Regions, InOutParameters.Region); }
	if (Key == TEXT("biome")) { return ParseAcMusicAuditionName(Value, Biomes, InOutParameters.Biome); }
	if (Key == TEXT("select"))
	{
		// The character select screen: the main theme.
		InOutParameters.bMainTheme = Value == TEXT("1");
		if (InOutParameters.bMainTheme)
		{
			InOutParameters.Biome = EAcMusicBiome::Interior;
		}
		return Value == TEXT("1") || Value == TEXT("0");
	}
	if (Key == TEXT("interior") && ParseAcMusicInteriorName(Value, InOutParameters.Interior))
	{
		// Naming an interior auditions it: the score moves inside.
		InOutParameters.Biome = EAcMusicBiome::Interior;
		return true;
	}
	// Reported only for now: a named region changes nothing audible yet.
	if (Key == TEXT("namedregion")) { return ParseAcMusicNamedRegionName(Value, InOutParameters.NamedRegion); }
	if (Key == TEXT("creature")) { return ParseAcMusicAuditionName(Value, Creatures, InOutParameters.Creature); }
	if (Key == TEXT("servant")) { return ParseAcMusicAuditionName(Value, Creatures, InOutParameters.Servant); }
	if (Key == TEXT("resident")) { return ParseAcMusicAuditionName(Value, Creatures, InOutParameters.ResidentCreature); }
	if (Key == TEXT("instrument")) { return ParseAcMusicAuditionName(Value, Instruments, InOutParameters.Instrument); }
	if (Key == TEXT("danger") && ParseAcMusicAuditionNumber(Value, 0.0f, 1.0f, Number))
	{
		InOutParameters.Danger = Number;
		return true;
	}
	if (Key == TEXT("town") && ParseAcMusicAuditionNumber(Value, 0.0f, 1.0f, Number))
	{
		InOutParameters.TownActivity = Number;
		return true;
	}
	if (Key == TEXT("drive"))
	{
		// The pool's letters: a cello spiccato, b low brass, f contrabass and big drums, c war
		// drums, d tremolo dread, e Spanish compas; auto lets the pool choose.
		static const TCHAR* const Drives[] = {TEXT("auto"), TEXT("a"), TEXT("b"), TEXT("f"), TEXT("c"), TEXT("d"), TEXT("e")};
		static_assert(UE_ARRAY_COUNT(Drives) == static_cast<int32>(EAcMusicDangerDrive::SpanishCompas) + 1);
		return ParseAcMusicAuditionName(Value, Drives, InOutParameters.ForcedDrive);
	}
	if (Key == TEXT("theme"))
	{
		// A named region's theme, a rotating score's track or a venue's piece: original, alt1..alt4;
		// auto lets the rotation choose.
		static const TCHAR* const Themes[] = {TEXT("auto"), TEXT("original"), TEXT("alt1"), TEXT("alt2"), TEXT("alt3"), TEXT("alt4")};
		static_assert(UE_ARRAY_COUNT(Themes) == AcMaxRotationTracks + 1);
		int32 Theme = 0;
		if (!ParseAcMusicAuditionName(Value, Themes, Theme))
		{
			return false;
		}
		InOutParameters.ForcedTheme = Theme - 1;
		return true;
	}
	if (Key == TEXT("melody") && ParseAcMusicAuditionNumber(Value, 0.0f, 9.0f, Number))
	{
		InOutParameters.Melody = FMath::FloorToInt32(Number);
		return true;
	}
	if (Key == TEXT("seed"))
	{
		// Whole decimal numbers within uint32, accumulated digit by digit so neither float
		// rounding nor zero padding changes the value.
		uint64 Seed = 0;
		for (const TCHAR Character : Value)
		{
			if (!FChar::IsDigit(Character))
			{
				return false;
			}
			Seed = Seed * 10 + static_cast<uint64>(Character - TEXT('0'));
			if (Seed > MAX_uint32)
			{
				return false;
			}
		}
		if (Value.IsEmpty())
		{
			return false;
		}
		InOutParameters.Seed = static_cast<uint32>(Seed);
		return true;
	}
	return false;
}

bool ParseAcMusicAuditionTimeline(const FString& Spec, TArray<FAcMusicAuditionStep>& OutSteps, FString& OutError)
{
	OutSteps.Reset();
	FAcMusicParameters Current{};
	TArray<FString> Steps;
	Spec.ParseIntoArray(Steps, TEXT(";"));
	for (const FString& Step : Steps)
	{
		FString Time;
		FString Settings;
		if (!Step.Split(TEXT(":"), &Time, &Settings))
		{
			OutError = FString::Printf(TEXT("step '%s' needs <seconds>:<key=value,...>"), *Step);
			return false;
		}
		Time.TrimStartAndEndInline();
		float StartSeconds = 0.0f;
		if (!ParseAcMusicAuditionNumber(Time, 0.0f, 3600.0f, StartSeconds)
			|| (!OutSteps.IsEmpty() && StartSeconds <= OutSteps.Last().StartSeconds))
		{
			OutError = FString::Printf(TEXT("step time '%s' must be ascending seconds"), *Time);
			return false;
		}
		TArray<FString> Pairs;
		Settings.ParseIntoArray(Pairs, TEXT(","));
		for (FString Pair : Pairs)
		{
			FString Key;
			FString Value;
			Pair.TrimStartAndEndInline();
			if (!Pair.Split(TEXT("="), &Key, &Value)
				|| !ApplyAcMusicAuditionSetting(Key.TrimStartAndEnd().ToLower(), Value.TrimStartAndEnd(), Current))
			{
				OutError = FString::Printf(TEXT("unknown or out-of-range setting '%s'"), *Pair);
				return false;
			}
		}
		OutSteps.Add({StartSeconds, Current});
	}
	if (OutSteps.IsEmpty() || OutSteps[0].StartSeconds != 0.0)
	{
		OutError = TEXT("the timeline must start with a step at 0 seconds");
		return false;
	}
	return true;
}

void RenderAcMusicAudition(const TArray<FAcMusicAuditionStep>& Steps, double Seconds, int32 SampleRate,
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe>& Bank, TArray<float>& OutStereo,
	FAcMusicAuditionReport& OutReport, FAcMusicStream* Stream)
{
	OutReport = FAcMusicAuditionReport{};
	const int64 TotalFrames = FMath::Max<int64>(0, FMath::FloorToInt64(Seconds * SampleRate));
	OutStereo.SetNumZeroed(TotalFrames * 2);
	OutReport.Seconds = static_cast<double>(TotalFrames) / SampleRate;
	if (Steps.IsEmpty() || TotalFrames == 0)
	{
		return;
	}
	// Callback-sized blocks; the renderer's timing is independent of block size.
	constexpr int32 BlockFrames = 256;
	FAcMusicRenderer Renderer(SampleRate, Bank);
	Renderer.SetStream(Stream);
	// The live domain resets both to zero and eases toward its targets.
	float Danger = 0.0f;
	float Town = 0.0f;
	int32 StepIndex = 0;
	for (int64 Frame = 0; Frame < TotalFrames; Frame += BlockFrames)
	{
		const double Now = static_cast<double>(Frame) / SampleRate;
		while (StepIndex + 1 < Steps.Num() && Steps[StepIndex + 1].StartSeconds <= Now)
		{
			++StepIndex;
		}
		const int32 Count = static_cast<int32>(FMath::Min<int64>(BlockFrames, TotalFrames - Frame));
		const float Delta = static_cast<float>(Count) / SampleRate;
		FAcMusicParameters Parameters = Steps[StepIndex].Parameters;
		Danger = SmoothAcMusicDanger(Danger, Parameters.Danger, Delta);
		Town = SmoothAcMusicTownActivity(Town, Parameters.TownActivity, Delta);
		Parameters.bActive = true;
		Parameters.bAcoustic = true;
		Parameters.bSamplesOnly = true;
		Parameters.Danger = Danger;
		Parameters.TownActivity = Town;
		Renderer.SetParameters(Parameters);
		if (Stream)
		{
			Stream->Pump(Now);
		}
		Renderer.Render(OutStereo.GetData() + Frame * 2, Count);
		OutReport.MaxVoices = FMath::Max(OutReport.MaxVoices, Renderer.GetDiagnostics().ActiveVoices);
	}
	const FAcMusicDiagnostics Diagnostics = Renderer.GetDiagnostics();
	OutReport.MissingSamples = Diagnostics.MissingSamples;
	TSet<uint32> LoggedMissingNotes;
	LogAcMusicMissingNotes(Diagnostics, LoggedMissingNotes);
	AnalyzeAcMusicAudition(OutStereo, SampleRate, OutReport);
}

static float AcMusicAuditionDb(double Energy)
{
	return static_cast<float>(10.0 * FMath::LogX(10.0, FMath::Max(Energy, 1.0e-15)));
}

float MeasureAcMusicHighShareDb(TConstArrayView<float> Mono, int32 SampleRate)
{
	// Two cascaded one-pole high-passes at 2.5 kHz (12 dB/octave below the corner).
	const double Pole = FMath::Exp(-2.0 * UE_DOUBLE_PI * 2500.0 / FMath::Max(SampleRate, 8000));
	double FirstInput = 0.0;
	double FirstOutput = 0.0;
	double SecondOutput = 0.0;
	double Total = 0.0;
	double High = 0.0;
	for (const float Sample : Mono)
	{
		const double First = Pole * (FirstOutput + Sample - FirstInput);
		const double Second = Pole * (SecondOutput + First - FirstOutput);
		FirstInput = Sample;
		FirstOutput = First;
		SecondOutput = Second;
		Total += static_cast<double>(Sample) * Sample;
		High += Second * Second;
	}
	return Total > 0.0 ? AcMusicAuditionDb(High / Total) : -144.0f;
}

void AnalyzeAcMusicAudition(TConstArrayView<float> Stereo, int32 SampleRate, FAcMusicAuditionReport& InOutReport)
{
	InOutReport.SilenceGaps.Reset();
	InOutReport.BrightWindows.Reset();
	const int32 Frames = Stereo.Num() / 2;
	TArray<float> Mono;
	Mono.SetNumUninitialized(Frames);
	float Peak = 0.0f;
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		Mono[Frame] = 0.5f * (Stereo[Frame * 2] + Stereo[Frame * 2 + 1]);
		Peak = FMath::Max(Peak, FMath::Max(FMath::Abs(Stereo[Frame * 2]), FMath::Abs(Stereo[Frame * 2 + 1])));
	}
	InOutReport.PeakDb = AcMusicAuditionDb(static_cast<double>(Peak) * Peak);

	// Silence: runs of at least one second where every sample is below -70 dBFS.
	const float SilentAmplitude = FMath::Pow(10.0f, -70.0f / 20.0f);
	int32 RunStart = INDEX_NONE;
	for (int32 Frame = 0; Frame <= Frames; ++Frame)
	{
		const bool bSilent = Frame < Frames && FMath::Abs(Mono[Frame]) < SilentAmplitude;
		if (bSilent && RunStart == INDEX_NONE)
		{
			RunStart = Frame;
		}
		else if (!bSilent && RunStart != INDEX_NONE)
		{
			if (Frame - RunStart >= SampleRate)
			{
				InOutReport.SilenceGaps.Add({static_cast<double>(RunStart) / SampleRate,
					static_cast<double>(Frame - RunStart) / SampleRate});
			}
			RunStart = INDEX_NONE;
		}
	}

	// Brightness of audible half-second windows (within 12 dB of the loudest).
	const int32 HalfFrames = FMath::Max(1, SampleRate / 2);
	TArray<FAcMusicAuditionBrightWindow> Windows;
	float Loudest = -144.0f;
	for (int32 Start = 0; Start + HalfFrames <= Frames; Start += HalfFrames)
	{
		const TConstArrayView<float> Window(Mono.GetData() + Start, HalfFrames);
		double Energy = 0.0;
		for (const float Sample : Window)
		{
			Energy += static_cast<double>(Sample) * Sample;
		}
		const float Level = AcMusicAuditionDb(Energy / HalfFrames);
		Loudest = FMath::Max(Loudest, Level);
		Windows.Add({static_cast<double>(Start) / SampleRate, MeasureAcMusicHighShareDb(Window, SampleRate), Level});
	}
	Windows.RemoveAll([Loudest](const FAcMusicAuditionBrightWindow& Window)
	{
		return Window.LevelDb < Loudest - 12.0f || Window.LevelDb < -70.0f;
	});
	Windows.Sort([](const FAcMusicAuditionBrightWindow& Left, const FAcMusicAuditionBrightWindow& Right)
	{
		return Left.HighShareDb > Right.HighShareDb;
	});
	Windows.SetNum(FMath::Min(Windows.Num(), 5));
	InOutReport.BrightWindows = MoveTemp(Windows);
}

bool WriteAcMusicAuditionWav(const FString& Path, TConstArrayView<float> Stereo, int32 SampleRate)
{
	// 16-bit stereo PCM with a canonical 44-byte header.
	const uint32 DataBytes = static_cast<uint32>(Stereo.Num()) * 2;
	TArray<uint8> Bytes;
	Bytes.Reserve(44 + DataBytes);
	const auto Append32 = [&Bytes](uint32 Value)
	{
		for (int32 Shift = 0; Shift < 32; Shift += 8) { Bytes.Add(static_cast<uint8>(Value >> Shift)); }
	};
	const auto Append16 = [&Bytes](uint16 Value)
	{
		Bytes.Add(static_cast<uint8>(Value));
		Bytes.Add(static_cast<uint8>(Value >> 8));
	};
	const auto AppendTag = [&Bytes](const char* Tag)
	{
		for (int32 Index = 0; Index < 4; ++Index) { Bytes.Add(static_cast<uint8>(Tag[Index])); }
	};
	AppendTag("RIFF");
	Append32(36 + DataBytes);
	AppendTag("WAVE");
	AppendTag("fmt ");
	Append32(16);
	Append16(1);
	Append16(2);
	Append32(static_cast<uint32>(SampleRate));
	Append32(static_cast<uint32>(SampleRate) * 4);
	Append16(4);
	Append16(16);
	AppendTag("data");
	Append32(DataBytes);
	for (const float Sample : Stereo)
	{
		Append16(static_cast<uint16>(static_cast<int16>(FMath::RoundToInt32(FMath::Clamp(Sample, -1.0f, 1.0f) * 32767.0f))));
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	return FFileHelper::SaveArrayToFile(Bytes, *Path);
}

TSharedRef<FJsonObject> MakeAcMusicAuditionReportJson(const FAcMusicAuditionReport& Report, const FString& WavPath)
{
	TArray<TSharedPtr<FJsonValue>> Gaps;
	for (const FAcMusicAuditionGap& Gap : Report.SilenceGaps)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetNumberField(TEXT("start_seconds"), Gap.StartSeconds);
		Entry->SetNumberField(TEXT("seconds"), Gap.Seconds);
		Gaps.Add(MakeShared<FJsonValueObject>(Entry));
	}
	TArray<TSharedPtr<FJsonValue>> Windows;
	for (const FAcMusicAuditionBrightWindow& Window : Report.BrightWindows)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetNumberField(TEXT("start_seconds"), Window.StartSeconds);
		Entry->SetNumberField(TEXT("high_share_db"), Window.HighShareDb);
		Entry->SetNumberField(TEXT("level_db"), Window.LevelDb);
		Windows.Add(MakeShared<FJsonValueObject>(Entry));
	}
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("wav"), WavPath);
	Json->SetNumberField(TEXT("seconds"), Report.Seconds);
	Json->SetNumberField(TEXT("peak_db"), Report.PeakDb);
	Json->SetNumberField(TEXT("missing_samples"), static_cast<double>(Report.MissingSamples));
	Json->SetNumberField(TEXT("max_voices"), Report.MaxVoices);
	Json->SetArrayField(TEXT("silence_gaps"), Gaps);
	Json->SetArrayField(TEXT("bright_windows"), Windows);
	return Json;
}

FString SerializeAcMusicAuditionReportJson(const TSharedRef<FJsonObject>& Json)
{
	FString Text;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
	return Text;
}
