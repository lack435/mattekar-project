#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicAudition.h"
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicStream.h"
#include "AcMusicTestBank.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicStreamMatchesWholeTest,
	"Mattekar.Audio.Music.Stream.StreamedScoreMatchesWholeRecordings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicStreamMatchesWholeTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	struct FCue
	{
		const TCHAR* Timeline = nullptr;
		double ReadDelaySeconds = 0.0;
		bool bIdentical = false;
		FAcMusicAuditionReport Whole{};
		FAcMusicStreamStats Stats{};
	};
	// The scores with the most and longest streamed notes, on a quick disk and on one that takes a
	// third of a second for every read.
	FCue Cues[] = {
		{TEXT("0:biome=highlands,seed=3;15:creature=lugian,danger=0.8"), 0.0},
		{TEXT("0:biome=snow,seed=5"), 0.3},
		{TEXT("0:region=aluvian,town=1,seed=7;20:region=biome,biome=marsh,danger=0.7"), 0.3},
		{TEXT("0:biome=grassland,namedregion=aerlinthe,seed=9"), 0.3},
		{TEXT("0:interior=dungeon,resident=undead,seed=11;15:danger=1"), 0.3}};
	ParallelFor(UE_ARRAY_COUNT(Cues), [&Cues, &Bank](int32 Index)
	{
		FCue& Cue = Cues[Index];
		TArray<FAcMusicAuditionStep> Steps;
		FString Error;
		if (!ParseAcMusicAuditionTimeline(Cue.Timeline, Steps, Error))
		{
			return;
		}
		constexpr double Seconds = 40.0;
		TArray<float> Whole;
		TArray<float> Streamed;
		FAcMusicAuditionReport StreamedReport{};
		RenderAcMusicAudition(Steps, Seconds, 48000, Bank, Whole, Cue.Whole);
		FAcMusicStream Stream(false, Cue.ReadDelaySeconds);
		RenderAcMusicAudition(Steps, Seconds, 48000, Bank, Streamed, StreamedReport, &Stream);
		Cue.bIdentical = Whole == Streamed && Cue.Whole.MissingSamples == StreamedReport.MissingSamples;
		Cue.Stats = Stream.GetStats();
	}, EParallelForFlags::Unbalanced);
	for (const FCue& Cue : Cues)
	{
		AddInfo(FString::Printf(TEXT("%s: %u blocks, tightest margin %.2f s"), Cue.Timeline, Cue.Stats.Blocks, Cue.Stats.TightestMarginSeconds));
		TestTrue(FString(Cue.Timeline) + TEXT(" is audible"), Cue.Whole.PeakDb > -60.0f);
		TestTrue(FString(Cue.Timeline) + TEXT(" streams"), Cue.Stats.Blocks > 0);
		TestTrue(FString(Cue.Timeline) + TEXT(" is the same sample for sample"), Cue.bIdentical);
	}
	return true;
}

namespace
{
	// Every string voice of a score on one long low sine, so a cut note is a step no fade makes.
	struct FMusicSineBank
	{
		FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/Music") / FGuid::NewGuid().ToString();
		TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank;
		FString Error;
		FMusicSineBank()
		{
			IFileManager::Get().MakeDirectory(*Directory, true);
			constexpr int32 Rate = 16000;
			constexpr int32 Frames = Rate * 16;
			TArray<uint8> Bytes{'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ',
				16,0,0,0, 1,0, 1,0, 128,62,0,0, 0,125,0,0, 2,0,16,0, 'd','a','t','a', 0,0,0,0};
			const uint32 DataSize = Frames * 2;
			const uint32 RiffSize = DataSize + 36;
			FMemory::Memcpy(&Bytes[4], &RiffSize, 4);
			FMemory::Memcpy(&Bytes[40], &DataSize, 4);
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				const int16 Sample = static_cast<int16>(12000 * FMath::Sin(UE_DOUBLE_TWO_PI * 80.0 * Frame / Rate));
				Bytes.Append(reinterpret_cast<const uint8*>(&Sample), 2);
			}
			FFileHelper::SaveArrayToFile(Bytes, *(Directory / TEXT("sine.wav")));
			FString Entries;
			for (const TCHAR* Instrument : {TEXT("ViolinSection"), TEXT("ViolaSection"), TEXT("CelloTremolo"), TEXT("Contrabass"), TEXT("Bowed")})
			{
				for (int32 Root = 28; Root <= 92; Root += 8)
				{
					Entries += FString::Printf(TEXT("%s{\"file\":\"sine.wav\",\"instrument\":\"%s\",\"root_midi\":%d}"),
						Entries.IsEmpty() ? TEXT("") : TEXT(","), Instrument, Root);
				}
			}
			FFileHelper::SaveStringToFile(TEXT("{\"samples\":[") + Entries + TEXT("]}"), *(Directory / TEXT("manifest.json")));
			Bank = FAcMusicSampleBank::Load(Directory, Error);
		}
		~FMusicSineBank()
		{
			Bank.Reset();
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicStreamLateTest,
	"Mattekar.Audio.Music.Stream.LateBlockFadesTheNoteAndIsCounted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicStreamLateTest::RunTest(const FString&)
{
	const FMusicSineBank Sine{};
	if (!TestTrue(TEXT("The sine bank loads: ") + Sine.Error, Sine.Bank.IsValid()))
	{
		return false;
	}
	TArray<FAcMusicAuditionStep> Steps;
	FString Error;
	TestTrue(TEXT("The timeline parses"), ParseAcMusicAuditionTimeline(TEXT("0:biome=grassland,seed=1"), Steps, Error));
	constexpr int32 Rate = 16000;
	TArray<float> Whole;
	TArray<float> Late;
	FAcMusicAuditionReport WholeReport{};
	FAcMusicAuditionReport LateReport{};
	RenderAcMusicAudition(Steps, 40.0, Rate, Sine.Bank, Whole, WholeReport);
	// A disk that never answers in time.
	FAcMusicStream Stream(false, 1000.0);
	RenderAcMusicAudition(Steps, 40.0, Rate, Sine.Bank, Late, LateReport, &Stream);
	TestTrue(TEXT("Every note faded for its late block is counted as lost"), LateReport.MissingSamples > WholeReport.MissingSamples);
	// What the late notes took away starts from nothing and grows as slowly as the sine moves.
	float LargestStep = 0.0f;
	float LargestLoss = 0.0f;
	float Previous = 0.0f;
	for (int32 Index = 0; Index < Whole.Num(); Index += 2)
	{
		const float Lost = Whole[Index] - Late[Index];
		LargestStep = FMath::Max(LargestStep, FMath::Abs(Lost - Previous));
		LargestLoss = FMath::Max(LargestLoss, FMath::Abs(Lost));
		Previous = Lost;
	}
	AddInfo(FString::Printf(TEXT("late notes %llu, largest loss %.5f, largest step %.5f"),
		LateReport.MissingSamples - WholeReport.MissingSamples, LargestLoss, LargestStep));
	TestTrue(TEXT("The late notes are gone"), LargestLoss > 0.001f);
	TestTrue(TEXT("A late note fades without a click"), LargestStep < LargestLoss * 0.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicStreamThreadTest,
	"Mattekar.Audio.Music.Stream.ReaderThreadFillsBlocksAndLetsTheBankGo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicStreamThreadTest::RunTest(const FString&)
{
	FMusicSineBank Sine{};
	if (!TestTrue(TEXT("The sine bank loads: ") + Sine.Error, Sine.Bank.IsValid()))
	{
		return false;
	}
	const FAcMusicSample& Sample = *Sine.Bank->Find(EAcMusicSampleInstrument::Bowed, 60, 0);
	TestTrue(TEXT("Only the opening is resident"), Sample.ResidentFrames > 0 && Sample.ResidentFrames < Sample.Frames.Num());
	FAcMusicStream Stream(true);
	const auto WaitFor = [](TFunctionRef<bool()> IsDone)
	{
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			if (IsDone())
			{
				return true;
			}
			FPlatformProcess::Sleep(0.001f);
		}
		return false;
	};
	// The same voice twice: the second note never gets the first one's block.
	for (int32 Note = 0; Note < 2; ++Note)
	{
		TestTrue(TEXT("The reader takes the note"), WaitFor([&]()
		{
			return Stream.Begin(3, Sine.Bank, Sample, Sample.Frames.Num(), Sample.SampleRate);
		}));
		TestTrue(TEXT("The first block arrives"), WaitFor([&]() { return Stream.IsReady(3, Sample, Sample.ResidentFrames); }));
		bool bSame = true;
		for (int32 Frame = 0; Frame < Sample.Frames.Num(); ++Frame)
		{
			// Playing on lets the reader replace the block behind.
			if (!Stream.IsReady(3, Sample, Frame))
			{
				Stream.Advance(3, Frame - 1);
				if (!WaitFor([&]() { return Stream.IsReady(3, Sample, Frame); }))
				{
					AddError(TEXT("A later block never arrived"));
					return false;
				}
			}
			bSame &= Stream.FrameAt(3, Sample, Frame) == Sample.FrameAt(Frame);
		}
		TestTrue(TEXT("The streamed frames are the recording's"), bSame);
	}
	Stream.End(3);
	const TWeakPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Weak = Sine.Bank;
	Sine.Bank.Reset();
	TestTrue(TEXT("A note that ended no longer holds the bank"), WaitFor([&]() { return !Weak.IsValid(); }));
	WaitFor([&]() { return IFileManager::Get().Delete(*(Sine.Directory / TEXT("sine.wav")), false, false, true); });
	TestFalse(TEXT("A finished note leaves its file free to replace"), IFileManager::Get().FileExists(*(Sine.Directory / TEXT("sine.wav"))));
	return true;
}
#endif
