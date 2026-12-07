#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeSound.h"
#include "AcWeatherSoundBank.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// A stereo PCM16 WAV of FrameCount frames, enough for the bank's structural checks.
static TArray<uint8> MakeAcTestStereoWave(int32 FrameCount)
{
	const uint32 DataBytes = static_cast<uint32>(FrameCount) * 4;
	TArray<uint8> Bytes;
	const auto Put32 = [&Bytes](uint32 Value)
	{
		for (int32 Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.Add(static_cast<uint8>(Value >> Shift));
		}
	};
	const auto Put16 = [&Bytes](uint16 Value)
	{
		Bytes.Add(static_cast<uint8>(Value));
		Bytes.Add(static_cast<uint8>(Value >> 8));
	};
	Bytes.Append(reinterpret_cast<const uint8*>("RIFF"), 4);
	Put32(36 + DataBytes);
	Bytes.Append(reinterpret_cast<const uint8*>("WAVEfmt "), 8);
	Put32(16);
	Put16(1);
	Put16(2);
	Put32(32000);
	Put32(32000 * 4);
	Put16(4);
	Put16(16);
	Bytes.Append(reinterpret_cast<const uint8*>("data"), 4);
	Put32(DataBytes);
	Bytes.AddZeroed(DataBytes);
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeatherSoundBankTest,
	"Mattekar.Audio.Weather.SoundBankLoadsAndRejects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeatherSoundBankTest::RunTest(const FString&)
{
	FString Error;
	const TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> Shipped = FAcWeatherSoundBank::LoadShipped(Error);
	if (TestTrue(TEXT("The shipped weather bank loads"), Shipped.IsValid()))
	{
		const FAcRuntimeSoundData& Rain = Shipped->GetRain();
		TestTrue(TEXT("The rain bed is long enough not to sound like a loop"),
			Rain.FrameCount >= Rain.SampleRate * 15);
		TestTrue(TEXT("It has near thunder"), !Shipped->GetThunder(EAcThunderRange::Near).IsEmpty());
		TestTrue(TEXT("and far thunder"), !Shipped->GetThunder(EAcThunderRange::Far).IsEmpty());
	}
	else
	{
		AddError(Error);
	}

	const FString Directory = FPaths::AutomationTransientDir() / TEXT("AcWeatherSoundBank");
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	// Every fixture write is checked, so a rejection below can only come from the manifest itself.
	TestTrue(TEXT("The fixture directory exists"), IFileManager::Get().MakeDirectory(*Directory, true));
	TestTrue(TEXT("The bed fixture is written"),
		FFileHelper::SaveArrayToFile(MakeAcTestStereoWave(64), *(Directory / TEXT("bed.wav"))));
	TestTrue(TEXT("The thunder fixture is written"),
		FFileHelper::SaveArrayToFile(MakeAcTestStereoWave(16), *(Directory / TEXT("crack.wav"))));
	const auto LoadWith = [this, &Directory, &Error](const TCHAR* Manifest)
	{
		TestTrue(TEXT("The manifest fixture is written"),
			FFileHelper::SaveStringToFile(Manifest, *(Directory / TEXT("manifest.json"))));
		return FAcWeatherSoundBank::Load(Directory, Error);
	};

	const TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> Minimal = LoadWith(TEXT(
		R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "crack.wav", "role": "thunder_near"}]})"));
	if (TestTrue(TEXT("A bed and one thunder take are enough"), Minimal.IsValid()))
	{
		TestEqual(TEXT("The bed keeps its frames"), Minimal->GetRain().FrameCount, 64);
		TestEqual(TEXT("and its channels"), Minimal->GetRain().NumChannels, 2);
		TestTrue(TEXT("A range may be empty"), Minimal->GetThunder(EAcThunderRange::Far).IsEmpty());
	}
	for (const TCHAR* Broken : {
		TEXT(R"({"sounds": [{"file": "crack.wav", "role": "thunder_near"}]})"),
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}]})"),
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "bed.wav", "role": "rain"}, {"file": "crack.wav", "role": "thunder_far"}]})"),
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "crack.wav", "role": "hail"}]})"),
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "gone.wav", "role": "thunder_far"}]})"),
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "../crack.wav", "role": "thunder_far"}]})"),
		TEXT(R"({"sounds": []})")})
	{
		TestFalse(FString::Printf(TEXT("Rejects %s"), Broken), LoadWith(Broken).IsValid());
	}
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSoundLoopTest,
	"Mattekar.Audio.Weather.RuntimeWaveLoops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSoundLoopTest::RunTest(const FString&)
{
	const TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> Pcm =
		MakeShared<const TArray<int16>, ESPMode::ThreadSafe>(TArray<int16>({0, 16384, -16384}));
	float Out[7] = {};

	FAcRuntimeSoundGenerator Loop(Pcm, 1, EAcRuntimeSoundPlayback::Loop);
	TestEqual(TEXT("A loop fills the whole request"), Loop.OnGenerateAudio(Out, 7), 7);
	TestEqual(TEXT("wrapping to the first sample"), Out[3], 0.0f);
	TestEqual(TEXT("and on through the buffer again"), Out[4], 0.5f);
	TestFalse(TEXT("A loop never finishes on its own"), Loop.IsFinished());

	FAcRuntimeSoundGenerator OneShot(Pcm, 1);
	TestEqual(TEXT("A one-shot stops at its end"), OneShot.OnGenerateAudio(Out, 7), 3);
	TestTrue(TEXT("and finishes"), OneShot.IsFinished());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeatherThunderRulesTest,
	"Mattekar.Audio.Weather.ThunderFollowsDistance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeatherThunderRulesTest::RunTest(const FString&)
{
	using namespace AcWeatherAudio;
	TestEqual(TEXT("The nearest bolt is near"), ClassifyThunder(300.0f), EAcThunderRange::Near);
	TestEqual(TEXT("The farthest bolt is far"), ClassifyThunder(1400.0f), EAcThunderRange::Far);

	EAcThunderRange Range = EAcThunderRange::Near;
	const int32 First = PickThunderTake(7, 3, 3, 2, EAcThunderRange::Near, Range);
	EAcThunderRange Again = EAcThunderRange::Far;
	TestEqual(TEXT("A strike always picks the same take"), PickThunderTake(7, 3, 3, 2, EAcThunderRange::Near, Again), First);
	TestTrue(TEXT("from its own range"), First >= 0 && First < 3 && Range == EAcThunderRange::Near);
	bool bVaries = false;
	for (uint32 Seq = 1; Seq < 32; ++Seq)
	{
		bVaries |= PickThunderTake(7, Seq, 3, 2, EAcThunderRange::Near, Range) != First;
	}
	TestTrue(TEXT("Successive strikes vary the take"), bVaries);
	TestTrue(TEXT("An empty range borrows the other"),
		PickThunderTake(7, 3, 0, 2, EAcThunderRange::Near, Range) >= 0 && Range == EAcThunderRange::Far);
	TestEqual(TEXT("No takes at all is silence"), PickThunderTake(7, 3, 0, 0, EAcThunderRange::Far, Range), INDEX_NONE);

	// Most strikes are silent or a faint rumble; the loud ones are the occasional event.
	int32 Silent = 0;
	int32 Distant = 0;
	int32 Loud = 0;
	float LoudestDistant = 0.0f;
	float QuietestLoud = 1.0f;
	for (uint32 Seq = 1; Seq <= 400; ++Seq)
	{
		const FAcThunderVoice Voice = ShapeThunder(7, Seq, 1000.0f, 1.0f, false);
		if (!Voice.bAudible)
		{
			++Silent;
		}
		else if (Voice.LowPassHz > 2000.0f)
		{
			++Loud;
			QuietestLoud = FMath::Min(QuietestLoud, Voice.Volume);
		}
		else
		{
			++Distant;
			LoudestDistant = FMath::Max(LoudestDistant, Voice.Volume);
		}
	}
	// 67.5 / 25 / 7.5% of 400 seeded strikes (263 / 97 / 40 with this hash). Each bound fails if a
	// share drifts by a few points, so the faint-to-loud ratio is pinned too.
	TestTrue(TEXT("About two thirds of lightning is too far to hear"), Silent > 245 && Silent < 285);
	TestTrue(TEXT("A quarter is a faint rumble"), Distant > 90 && Distant < 110);
	TestTrue(TEXT("Loud thunder is the rare case"), Loud > 25 && Loud < 48);
	TestTrue(TEXT("and always louder than a distant rumble"), QuietestLoud > LoudestDistant);
	const FAcThunderVoice Once = ShapeThunder(7, 11, 500.0f, 1.0f, false);
	const FAcThunderVoice Twice = ShapeThunder(7, 11, 500.0f, 1.0f, false);
	TestTrue(TEXT("A strike always sounds the same"), Once.bAudible == Twice.bAudible && Once.Volume == Twice.Volume);

	uint32 LoudSeq = 0;
	for (uint32 Seq = 1; Seq <= 400 && LoudSeq == 0; ++Seq)
	{
		const FAcThunderVoice Voice = ShapeThunder(7, Seq, 300.0f, 1.0f, false);
		LoudSeq = Voice.bAudible && Voice.LowPassHz > 2000.0f ? Seq : 0;
	}
	const FAcThunderVoice Near = ShapeThunder(7, LoudSeq, 300.0f, 1.0f, false);
	const FAcThunderVoice Far = ShapeThunder(7, LoudSeq, 1400.0f, 1.0f, false);
	TestEqual(TEXT("A loud near bolt plays a crack"), Near.Range, EAcThunderRange::Near);
	TestTrue(TEXT("Distance dulls and quiets a loud bolt"), Far.LowPassHz < Near.LowPassHz && Far.Volume < Near.Volume);
	TestEqual(TEXT("Full shelter muffles it like the rain bed"),
		ShapeThunder(7, LoudSeq, 300.0f, 0.18f, false).LowPassHz, RainLowPassHz(1.0f));
	TestTrue(TEXT("Reduced flashes keep thunder quieter"),
		ShapeThunder(7, LoudSeq, 300.0f, 1.0f, true).Volume < Near.Volume);

	// Remastered owns weather sound, so retail's storm-sky rain and thunder are not voiced there.
	TestTrue(TEXT("Remastered drops retail sky rain"), IsReplacedRetailWeather(0x0A00038Bu, false));
	TestTrue(TEXT("and retail sky thunder"), IsReplacedRetailWeather(0x0A0004D2u, false));
	TestFalse(TEXT("Original View still replays it"), IsReplacedRetailWeather(0x0A00038Bu, true));
	TestFalse(TEXT("Other world sounds are untouched"), IsReplacedRetailWeather(0x0A000316u, false));
	TestTrue(TEXT("No rain is silent"), RainVolume(0.0f) == 0.0f);
	return true;
}
#endif
