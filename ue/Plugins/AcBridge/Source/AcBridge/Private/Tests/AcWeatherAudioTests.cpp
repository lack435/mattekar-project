#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeSound.h"
#include "AcTestScratch.h"
#include "AcWeatherSoundBank.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ac_bridge_protocol.h"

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
		TestTrue(TEXT("It has close thunder"), !Shipped->GetThunder(EAcThunderRange::Close).IsEmpty());
		TestTrue(TEXT("near thunder"), !Shipped->GetThunder(EAcThunderRange::Near).IsEmpty());
		TestTrue(TEXT("and far thunder"), !Shipped->GetThunder(EAcThunderRange::Far).IsEmpty());
		for (EAcWindBed Bed : { EAcWindBed::Breeze, EAcWindBed::Storm, EAcWindBed::Desert })
		{
			const FAcRuntimeSoundData* Wind = Shipped->GetWind(Bed);
			TestTrue(TEXT("Each shipped wind bed loads and is long enough not to sound loop-y"),
				Wind != nullptr && Wind->FrameCount >= Wind->SampleRate * 15);
		}
	}
	else
	{
		AddError(Error);
	}

	const FString Directory = AcTestScratch::Dir() / TEXT("AcWeatherSoundBank");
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
		TEXT(R"({"sounds": [{"file": "bed.wav", "role": "rain"}, {"file": "bed.wav", "role": "wind_breeze"}, {"file": "bed.wav", "role": "wind_breeze"}, {"file": "crack.wav", "role": "thunder_far"}]})"),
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
	TestEqual(TEXT("The nearest bolt is close"), ClassifyThunder(300.0f), EAcThunderRange::Close);
	TestEqual(TEXT("A mid-distance bolt is near"), ClassifyThunder(700.0f), EAcThunderRange::Near);
	TestEqual(TEXT("The farthest bolt is far"), ClassifyThunder(1400.0f), EAcThunderRange::Far);

	EAcThunderRange Range = EAcThunderRange::Near;
	const int32 First = PickThunderTake(7, 3, 2, 3, 2, EAcThunderRange::Near, 700.0f, Range);
	EAcThunderRange Again = EAcThunderRange::Far;
	TestEqual(TEXT("A strike always picks the same take"),
		PickThunderTake(7, 3, 2, 3, 2, EAcThunderRange::Near, 700.0f, Again), First);
	TestTrue(TEXT("from its own range"), First >= 0 && First < 3 && Range == EAcThunderRange::Near);
	bool bVaries = false;
	for (uint32 Seq = 1; Seq < 32; ++Seq)
	{
		bVaries |= PickThunderTake(7, Seq, 2, 3, 2, EAcThunderRange::Near, 700.0f, Range) != First;
	}
	TestTrue(TEXT("Successive strikes vary the take"), bVaries);
	TestEqual(TEXT("Standard close bolts use the regular close take (index 0)"),
		PickThunderTake(7, 3, 2, 3, 2, EAcThunderRange::Close, 450.0f, Range), 0);
	TestEqual(TEXT("Rare ultra-close bolts unlock the mega-strike take (index 1)"),
		PickThunderTake(7, 3, 2, 3, 2, EAcThunderRange::Close, 320.0f, Range), 1);
	TestTrue(TEXT("An empty close tier falls back to near"),
		PickThunderTake(7, 3, 0, 3, 2, EAcThunderRange::Close, 400.0f, Range) >= 0 && Range == EAcThunderRange::Near);
	TestTrue(TEXT("An empty near tier borrows far"),
		PickThunderTake(7, 3, 0, 0, 2, EAcThunderRange::Near, 700.0f, Range) >= 0 && Range == EAcThunderRange::Far);
	TestEqual(TEXT("No takes at all is silence"),
		PickThunderTake(7, 3, 0, 0, 0, EAcThunderRange::Far, 1200.0f, Range), INDEX_NONE);

	// Cloud-to-ground strikes carry audible thunder matched to visual distance across three tiers:
	// explosive close strikes, snappy near/mid strikes, and distant rumbles / intracloud sheets.
	const FAcThunderVoice Once = ShapeThunder(7, 11, 650.0f, 1.0f, false, false);
	const FAcThunderVoice Twice = ShapeThunder(7, 11, 650.0f, 1.0f, false, false);
	TestTrue(TEXT("A strike always sounds the same"),
		Once.bAudible == Twice.bAudible && Once.Volume == Twice.Volume && Once.Pitch == Twice.Pitch);

	const FAcThunderVoice CloseCg = ShapeThunder(7, 11, 320.0f, 1.0f, false, false);
	const FAcThunderVoice NearCg = ShapeThunder(7, 11, 700.0f, 1.0f, false, false);
	const FAcThunderVoice FarCg = ShapeThunder(7, 11, 1400.0f, 1.0f, false, false);
	const FAcThunderVoice SheetClose = ShapeThunder(7, 11, 450.0f, 1.0f, false, true);
	TestTrue(TEXT("A very close CG bolt uses the close tier with bright headroom"),
		CloseCg.bAudible && CloseCg.Range == EAcThunderRange::Close &&
		CloseCg.Volume > 1.0f && CloseCg.LowPassHz > 14000.0f);
	TestTrue(TEXT("A mid-distance CG bolt uses the near tier"),
		NearCg.bAudible && NearCg.Range == EAcThunderRange::Near &&
		NearCg.Volume < CloseCg.Volume && NearCg.LowPassHz < CloseCg.LowPassHz);
	TestTrue(TEXT("A far CG bolt rolls deeper and quieter than a near strike"),
		FarCg.bAudible && FarCg.Range == EAcThunderRange::Far &&
		FarCg.LowPassHz < NearCg.LowPassHz && FarCg.Volume < NearCg.Volume &&
		FarCg.Volume >= 0.55f);
	TestTrue(TEXT("Intracloud sheet thunder stays a warmer sky rumble clearly above rain"),
		SheetClose.bAudible && SheetClose.Range == EAcThunderRange::Far &&
		SheetClose.Volume < CloseCg.Volume && SheetClose.Volume >= 0.50f);

	int32 SilentFarSheets = 0;
	for (uint32 Seq = 1; Seq <= 200; ++Seq)
	{
		if (!ShapeThunder(7, Seq, 1380.0f, 1.0f, false, true).bAudible)
		{
			++SilentFarSheets;
		}
	}
	TestTrue(TEXT("Only a small share of very distant intracloud sheets flash silently"),
		SilentFarSheets > 15 && SilentFarSheets < 70);

	// Lead-in trimmer strips silent padding before the first strong transient without emptying valid audio.
	FAcRuntimeSoundData Padded;
	Padded.SampleRate = 24000;
	Padded.NumChannels = 1;
	Padded.FrameCount = 24000;
	Padded.Pcm.SetNumZeroed(24000);
	for (int32 i = 4800; i < 24000; ++i)
	{
		Padded.Pcm[i] = 16000;
	}
	const FAcRuntimeSoundData Trimmed = TrimThunderLeadIn(Padded, 0.14f, 0.35f);
	TestTrue(TEXT("Lead-in trimmer removes leading silence"), Trimmed.FrameCount < Padded.FrameCount - 3000);
	TestEqual(TEXT("Trimmed start fades smoothly from zero"), Trimmed.Pcm[0], static_cast<int16>(0));

	TestEqual(TEXT("Full shelter muffles thunder like the rain bed"),
		ShapeThunder(7, 11, 300.0f, 0.18f, false, false).LowPassHz, RainLowPassHz(1.0f));
	TestTrue(TEXT("Reduced flashes keep thunder quieter"),
		ShapeThunder(7, 11, 320.0f, 1.0f, true, false).Volume < CloseCg.Volume);

	// Remastered owns weather sound, so retail's storm-sky rain and thunder are not voiced there.
	TestTrue(TEXT("Remastered drops retail sky rain"), IsReplacedRetailWeather(0x0A00038Bu, AC_SOUND_NONE, false));
	TestTrue(TEXT("and retail sky thunder"), IsReplacedRetailWeather(0x0A0004D2u, AC_SOUND_NONE, false));
	TestFalse(TEXT("Original View still replays it"), IsReplacedRetailWeather(0x0A00038Bu, AC_SOUND_NONE, true));
	TestFalse(TEXT("The server's own thunder plays in both views"),
		IsReplacedRetailWeather(0x0A0004D2u, AC_SOUND_TYPED | AC_SOUND_FROM_CENTER, false));
	TestTrue(TEXT("Terrain ambience does not count as the server's"),
		IsReplacedRetailWeather(0x0A0004D2u, AC_SOUND_TYPED | AC_SOUND_FROM_CENTER | AC_SOUND_AMBIENT, false));
	TestFalse(TEXT("Other world sounds are untouched"), IsReplacedRetailWeather(0x0A000316u, AC_SOUND_NONE, false));
	TestTrue(TEXT("No rain is silent"), RainVolume(0.0f) == 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeatherWindAudioRulesTest,
	"Mattekar.Audio.Weather.WindShapingAndShelter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeatherWindAudioRulesTest::RunTest(const FString&)
{
	using namespace AcWeatherAudio;

	// Calm air stays silent.
	const FAcWindVoiceMix Calm = ShapeWind(FAcWindMixInput{});
	TestEqual(TEXT("Calm breeze silent"), Calm.BreezeVolume, 0.0f);
	TestEqual(TEXT("Calm storm silent"), Calm.StormVolume, 0.0f);
	TestEqual(TEXT("Calm desert silent"), Calm.DesertVolume, 0.0f);

	// Breezy day swells with gust front speed and opens filter/pitch.
	FAcWindMixInput Lull;
	Lull.WindStrength = 0.45f;
	Lull.GustAirSpeedCmPerSec = 90.0f;
	FAcWindMixInput Peak = Lull;
	Peak.GustAirSpeedCmPerSec = 420.0f;
	const FAcWindVoiceMix LullMix = ShapeWind(Lull);
	const FAcWindVoiceMix PeakMix = ShapeWind(Peak);
	TestTrue(TEXT("Gust peak swells breeze louder than lull"), PeakMix.BreezeVolume > LullMix.BreezeVolume);
	TestTrue(TEXT("Gust peak brightens low-pass filter"), PeakMix.LowPassHz > LullMix.LowPassHz);
	TestTrue(TEXT("Gust peak nudges pitch slightly higher"), PeakMix.Pitch > LullMix.Pitch);

	// Shelter muffles volume and low-pass.
	FAcWindMixInput Sheltered = Peak;
	Sheltered.Shelter = 1.0f;
	const FAcWindVoiceMix ShelteredMix = ShapeWind(Sheltered);
	TestTrue(TEXT("Shelter attenuates breeze volume"), ShelteredMix.BreezeVolume < PeakMix.BreezeVolume * 0.35f);
	TestTrue(TEXT("Shelter muffles low-pass to roof cutoff"), ShelteredMix.LowPassHz <= RainLowPassHz(1.0f) + 1.0f);

	// Blizzard brings in storm bed and respects Winter ambience bed ownership.
	FAcWindMixInput Blizzard;
	Blizzard.WindStrength = 0.95f;
	Blizzard.GustAirSpeedCmPerSec = 450.0f;
	Blizzard.SnowIntensity = 0.90f;
	Blizzard.bSnowClimate = true;
	Blizzard.bWinterBedActive = true;
	const FAcWindVoiceMix BlizzardMix = ShapeWind(Blizzard);
	TestEqual(TEXT("Light breeze ducks completely when Winter bed owns snow ambience"), BlizzardMix.BreezeVolume, 0.0f);
	TestTrue(TEXT("Blizzard brings in strong storm gale bed"), BlizzardMix.StormVolume > 0.35f);

	// Desert climate routes to desert bed and swells in dust storms.
	FAcWindMixInput DesertCalm;
	DesertCalm.WindStrength = 0.35f;
	DesertCalm.GustAirSpeedCmPerSec = 150.0f;
	DesertCalm.bDesertClimate = true;
	FAcWindMixInput DustStorm = DesertCalm;
	DustStorm.WindStrength = 0.85f;
	DustStorm.GustAirSpeedCmPerSec = 430.0f;
	DustStorm.DustActivity = 0.85f;
	const FAcWindVoiceMix DesertCalmMix = ShapeWind(DesertCalm);
	const FAcWindVoiceMix DustStormMix = ShapeWind(DustStorm);
	TestEqual(TEXT("Desert climate suppresses temperate breeze bed"), DesertCalmMix.BreezeVolume, 0.0f);
	TestTrue(TEXT("Desert dust storm swells desert wind bed strongly"), DustStormMix.DesertVolume > DesertCalmMix.DesertVolume * 2.0f);

	// Rain in a desert climate ducks dry desert wind and yields to storm wind.
	FAcWindMixInput DesertRain = DesertCalm;
	DesertRain.WindStrength = 0.85f;
	DesertRain.GustAirSpeedCmPerSec = 420.0f;
	DesertRain.RainIntensity = 0.90f;
	DesertRain.bStormCapable = true;
	const FAcWindVoiceMix DesertRainMix = ShapeWind(DesertRain);
	TestEqual(TEXT("Rain in desert ducks dry desert wind bed"), DesertRainMix.DesertVolume, 0.0f);
	TestTrue(TEXT("Desert rainstorm brings in storm wind bed"), DesertRainMix.StormVolume > 0.25f);
	return true;
}
#endif
