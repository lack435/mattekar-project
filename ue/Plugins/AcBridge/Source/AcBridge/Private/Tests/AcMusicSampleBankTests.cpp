#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicSampleBank.h"
#include "AcMusicRenderer.h"
#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
	struct FMusicBankFixture
	{
		FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/Music") / FGuid::NewGuid().ToString();
		FMusicBankFixture()
		{
			IFileManager::Get().MakeDirectory(*Directory, true);
			// One quarter second of mono PCM16, 16 kHz. Enough to test file-end
			// release and resampling without relying on privately staged assets.
			TArray<uint8> Bytes{'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ',
				16,0,0,0, 1,0, 1,0, 128,62,0,0, 0,125,0,0, 2,0,16,0, 'd','a','t','a', 64,31,0,0};
			Bytes[4] = 100;
			Bytes[5] = 31;
			for (int32 Frame = 0; Frame < 4000; ++Frame)
			{
				const int16 Sample = static_cast<int16>(12000 * FMath::Sin(6.283185307179586 * 130.812783 * Frame / 16000));
				Bytes.Add(static_cast<uint8>(Sample & 255));
				Bytes.Add(static_cast<uint8>((static_cast<uint16>(Sample) >> 8) & 255));
			}
			FFileHelper::SaveArrayToFile(Bytes, *(Directory / TEXT("note.wav")));
			WriteManifest(TEXT("note.wav"));
		}
		~FMusicBankFixture()
		{
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}
		void WriteManifest(const FString& File)
		{
			FFileHelper::SaveStringToFile(FString::Printf(
				TEXT("{\"samples\":[{\"file\":\"%s\",\"instrument\":\"Reed\",\"root_midi\":48}]}"), *File),
				*(Directory / TEXT("manifest.json")));
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicSampleLoadTest,
	"Mattekar.Audio.Music.Samples.ValidateAndRejectBrokenBanks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicSampleLoadTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	FString Error;
	EAcMusicBankLoadFailure Failure = EAcMusicBankLoadFailure::Invalid;
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error, &Failure);
	if (!TestTrue(TEXT("Mono PCM16 bank loads"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("A loaded bank reports no failure"), Failure == EAcMusicBankLoadFailure::None);
	TestEqual(TEXT("Exactly one sample is retained"), Bank->Num(), 1);
	// #4807: a loose WAV plays from its mapping, not a copy.
	TestEqual(TEXT("A loose WAV is mapped"), Bank->NumMapped(), 1);
#if PLATFORM_WINDOWS
	TestTrue(TEXT("A mapped bank is locked in RAM"), Bank->GetPinnedBytes() > 0);
#endif
	const FAcMusicSample* Sample = Bank->Find(EAcMusicSampleInstrument::Reed, 50, 17);
	if (TestNotNull(TEXT("Nearest root is selected for transposition"), Sample))
	{
		TestEqual(TEXT("Source root is preserved"), Sample->RootMidi, 48);
		TestEqual(TEXT("PCM frames are decoded"), Sample->Frames.Num(), 4000);
		TestTrue(TEXT("Signed PCM retains the negative half wave"), Sample->Frames[100] < 0.0f);
	}
	TestNull(TEXT("Absent instruments use the synthesis fallback"), Bank->Find(EAcMusicSampleInstrument::Bowed, 48, 0));
	TestNull(TEXT("Extreme transposition uses the synthesis fallback"), Bank->Find(EAcMusicSampleInstrument::Reed, 24, 0));
	// A loaded bank maps its WAVs, and Windows refuses to rewrite a mapped file: release it before
	// the broken-WAV case below overwrites note.wav.
	Bank.Reset();
	Fixture.WriteManifest(TEXT("missing.wav"));
	TestFalse(TEXT("A missing WAV rejects the bank"), FAcMusicSampleBank::Load(Fixture.Directory, Error, &Failure).IsValid());
	TestTrue(TEXT("A missing WAV is a bank not yet fetched"), Failure == EAcMusicBankLoadFailure::NotFetched);
	Fixture.WriteManifest(TEXT("../note.wav"));
	TestFalse(TEXT("A filename cannot escape the bank directory"), FAcMusicSampleBank::Load(Fixture.Directory, Error, &Failure).IsValid());
	TestTrue(TEXT("An escaping filename is a malformed bank"), Failure == EAcMusicBankLoadFailure::Invalid);
	Fixture.WriteManifest(TEXT("note.wav"));
	TestTrue(TEXT("A released bank leaves its WAVs writable"),
		FFileHelper::SaveStringToFile(TEXT("truncated"), *(Fixture.Directory / TEXT("note.wav"))));
	TestFalse(TEXT("A broken WAV rejects the bank"), FAcMusicSampleBank::Load(Fixture.Directory, Error, &Failure).IsValid());
	TestTrue(TEXT("A present but broken WAV is a malformed bank, not a missing one"),
		Failure == EAcMusicBankLoadFailure::Invalid);
	FAcMusicRenderer Fallback(16000, nullptr);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Fallback.SetParameters(Parameters);
	float Buffer[2048]{};
	Fallback.Render(Buffer, 1024);
	TestTrue(TEXT("Missing-bank synthesis still produces sound"), Fallback.GetDiagnostics().Peak > 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicSampleTuningTest,
	"Mattekar.Audio.Music.Samples.TuneCentsCorrectsPitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicSampleTuningTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	const FString Manifest = Fixture.Directory / TEXT("manifest.json");
	// The same recording three times: a reed corrected 30 cents flat, its untuned bowed
	// twin, and a drum whose tuning must not move it.
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":["
		"{\"file\":\"note.wav\",\"instrument\":\"Reed\",\"root_midi\":48,\"tune_cents\":30},"
		"{\"file\":\"note.wav\",\"instrument\":\"Bowed\",\"root_midi\":48},"
		"{\"file\":\"note.wav\",\"instrument\":\"Drum\",\"root_midi\":48,\"tune_cents\":30}]}"), *Manifest);
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("A bank with tuned samples loads"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	const FAcMusicSample* Tuned = Bank->Find(EAcMusicSampleInstrument::Reed, 55, 0);
	const FAcMusicSample* Untuned = Bank->Find(EAcMusicSampleInstrument::Bowed, 55, 0);
	const FAcMusicSample* Drum = Bank->Find(EAcMusicSampleInstrument::Drum, 55, 0);
	if (!TestNotNull(TEXT("Tuned take"), Tuned) || !TestNotNull(TEXT("Untuned twin"), Untuned) || !TestNotNull(TEXT("Drum"), Drum))
	{
		return false;
	}
	TestEqual(TEXT("tune_cents is parsed"), Tuned->TuneCents, 30.0f);
	TestEqual(TEXT("tune_cents defaults to zero"), Untuned->TuneCents, 0.0f);
	TestEqual(TEXT("An untuned take keeps its plain transposition"),
		GetAcMusicPlaybackRatio(*Untuned, 55), FMath::Pow(2.0, 7.0 / 12.0), 1e-12);
	TestEqual(TEXT("A sharp take plays 2^(-cents/1200) slower than its untuned twin"),
		GetAcMusicPlaybackRatio(*Tuned, 55) / GetAcMusicPlaybackRatio(*Untuned, 55), FMath::Pow(2.0, -30.0 / 1200.0), 1e-12);
	TestEqual(TEXT("Percussion ignores tuning"), GetAcMusicPlaybackRatio(*Drum, 55), 1.0);
	for (const TCHAR* Value : {TEXT("-50"), TEXT("50"), TEXT("-12.5")})
	{
		FFileHelper::SaveStringToFile(FString::Printf(
			TEXT("{\"samples\":[{\"file\":\"note.wav\",\"instrument\":\"Reed\",\"root_midi\":48,\"tune_cents\":%s}]}"), Value), *Manifest);
		TestTrue(FString::Printf(TEXT("tune_cents %s is accepted"), Value), FAcMusicSampleBank::Load(Fixture.Directory, Error).IsValid());
	}
	for (const TCHAR* Value : {TEXT("50.5"), TEXT("-60"), TEXT("\"sharp\""), TEXT("null")})
	{
		FFileHelper::SaveStringToFile(FString::Printf(
			TEXT("{\"samples\":[{\"file\":\"note.wav\",\"instrument\":\"Reed\",\"root_midi\":48,\"tune_cents\":%s}]}"), Value), *Manifest);
		TestFalse(FString::Printf(TEXT("tune_cents %s rejects the bank"), Value), FAcMusicSampleBank::Load(Fixture.Directory, Error).IsValid());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicSampleRenderTest,
	"Mattekar.Audio.Music.Samples.RenderReleaseAndCompare",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicSampleRenderTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("Fixture bank loads"), Bank.IsValid()))
	{
		return false;
	}
	for (const int32 Rate : {16000, 48000})
	{
		FAcMusicRenderer Whole(Rate, Bank);
		FAcMusicRenderer Chunked(Rate, Bank);
		FAcMusicRenderer Synthesized(Rate, Bank);
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Whole.SetParameters(Parameters);
		Chunked.SetParameters(Parameters);
		Parameters.bAcoustic = false;
		Synthesized.SetParameters(Parameters);
		TArray<float> Expected;
		TArray<float> Actual;
		TArray<float> Original;
		Expected.SetNumZeroed(Rate);
		Actual.SetNumZeroed(Rate);
		Original.SetNumZeroed(Rate);
		Whole.Render(Expected.GetData(), 100);
		TestEqual(TEXT("The score starts one recorded reed"), Whole.GetDiagnostics().SampleVoices, 1);
		Whole.Render(Expected.GetData() + 200, Rate / 2 - 100);
		for (int32 Offset = 0; Offset < Rate / 2;)
		{
			const int32 Count = FMath::Min(113, Rate / 2 - Offset);
			Chunked.Render(Actual.GetData() + Offset * 2, Count);
			Offset += Count;
		}
		Synthesized.Render(Original.GetData(), Rate / 2);
		bool bIdentical = true;
		bool bFinite = true;
		double Difference = 0.0;
		for (int32 Index = 0; Index < Actual.Num(); ++Index)
		{
			bIdentical &= Actual[Index] == Expected[Index];
			bFinite &= FMath::IsFinite(Actual[Index]) && FMath::Abs(Actual[Index]) < 1.0f;
			Difference += FMath::Square(Actual[Index] - Original[Index]);
		}
		TestTrue(TEXT("Sample playback ignores callback boundaries"), bIdentical);
		TestTrue(TEXT("Playback remains finite and bounded"), bFinite);
		TestTrue(TEXT("The acoustic switch changes the rendered sound"), Difference > 0.01);
		TestEqual(TEXT("A short source releases before any out-of-bounds read"), Whole.GetDiagnostics().SampleVoices, 0);
		TestEqual(TEXT("The comparison setting starts no sample voices"), Synthesized.GetDiagnostics().SampleVoices, 0);
		TestEqual(TEXT("The comparison preserves the shared clock"), Whole.GetDiagnostics().RenderedFrames, Synthesized.GetDiagnostics().RenderedFrames);
	}
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicSamplesOnlyTest,
	"Mattekar.Audio.Music.Samples.ForestNeverFallsBackInSamplesOnlyMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicSamplesOnlyTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	// A deliberately incomplete bank covers forest parts but omits bells and
	// several plucked pitches. Those notes must be silent, not synthesized.
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":[")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Flute\",\"root_midi\":64},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"ConcertFlute\",\"root_midi\":64},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Pluck\",\"root_midi\":50},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Bowed\",\"root_midi\":38},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Drum\",\"root_midi\":60},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Shaker\",\"root_midi\":60},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Wood\",\"root_midi\":60}]}"),
		*(Fixture.Directory / TEXT("manifest.json")));
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("Forest instruments load"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bAcoustic = false;
	Parameters.bSamplesOnly = true;
	Parameters.Biome = EAcMusicBiome::Forest;
	Parameters.Danger = 0.8f;
	Parameters.Creature = EAcMusicCreature::Insect;
	Parameters.Instrument = EAcMusicInstrument::Lute;
	FAcMusicRenderer Forest(16000, Bank);
	FAcMusicRenderer Missing(16000, nullptr);
	Forest.SetParameters(Parameters);
	Missing.SetParameters(Parameters);
	float Buffer[512]{};
	bool bOnlySamples = true;
	bool bMissingIsSilent = true;
	bool bMissingCreatureIsSilent = true;
	double Energy = 0.0;
	for (int32 Offset = 0; Offset < 36 * 16000; Offset += 256)
	{
		Forest.Render(Buffer, 256);
		const FAcMusicDiagnostics State = Forest.GetDiagnostics();
		bOnlySamples &= State.ActiveVoices == State.SampleVoices;
		bMissingCreatureIsSilent &= State.CreatureVoices == 0;
		for (const float Sample : Buffer)
		{
			Energy += Sample * Sample;
		}
		Missing.Render(Buffer, 256);
		for (const float Sample : Buffer)
		{
			bMissingIsSilent &= Sample == 0.0f;
		}
	}
	TestTrue(TEXT("Every forest, danger and player voice is recorded across the full cycle"), bOnlySamples);
	TestTrue(TEXT("The forest bank produces audible passages"), Energy > 0.1);
	TestTrue(TEXT("An unsupported creature timbre never falls back"), bMissingCreatureIsSilent);
	TestTrue(TEXT("Samples-only with no bank remains exactly silent"), bMissingIsSilent);

	FAcMusicRenderer Transition(16000, Bank);
	Parameters.bSamplesOnly = false;
	Parameters.Danger = 0.0f;
	Parameters.Creature = EAcMusicCreature::None;
	Parameters.Instrument = EAcMusicInstrument::Off;
	Transition.SetParameters(Parameters);
	Transition.Render(Buffer, 256);
	TestTrue(TEXT("Comparison starts with synthesized voices"), Transition.GetDiagnostics().ActiveVoices > 0);
	TestEqual(TEXT("Comparison has no sample voices"), Transition.GetDiagnostics().SampleVoices, 0);
	Parameters.bSamplesOnly = true;
	Transition.SetParameters(Parameters);
	for (int32 Frame = 256; Frame < 25600; Frame += 256)
	{
		Transition.Render(Buffer, 256);
	}
	TestEqual(TEXT("Switching to samples-only fades existing synthesis at the bar"),
		Transition.GetDiagnostics().ActiveVoices, Transition.GetDiagnostics().SampleVoices);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicDesertSamplesTest,
	"Mattekar.Audio.Music.Samples.DesertUsesItsOwnStringsAndPercussion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicDesertSamplesTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":[")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Oud\",\"root_midi\":50},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Darbuka\",\"root_midi\":60}]}"),
		*(Fixture.Directory / TEXT("manifest.json")));
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("Oud and darbuka recordings load"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	TestNotNull(TEXT("Darbuka ignores pitched root distance"), Bank->Find(EAcMusicSampleInstrument::Darbuka, 1, 0));
	TestNull(TEXT("Oud still bounds pitch stretching"), Bank->Find(EAcMusicSampleInstrument::Oud, 80, 0));
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bSamplesOnly = true;
	Parameters.Biome = EAcMusicBiome::Desert;
	Parameters.TownActivity = 1.0f;
	Parameters.Danger = 0.8f;
	FAcMusicRenderer Desert(16000, Bank);
	Desert.SetParameters(Parameters);
	float Buffer[512]{};
	bool bOnlySamples = true;
	bool bHeardStrings = false;
	bool bHeardPercussion = false;
	for (int32 Offset = 0; Offset < 36 * 16000; Offset += 256)
	{
		Desert.Render(Buffer, 256);
		const FAcMusicDiagnostics State = Desert.GetDiagnostics();
		bOnlySamples &= State.ActiveVoices == State.SampleVoices;
		bHeardStrings |= Offset < 16000 && State.AmbientVoices > 0 && State.Peak > 0.0001f;
		bHeardPercussion |= State.DangerVoices > 0 && State.Peak > 0.0001f;
	}
	TestTrue(TEXT("Desert plays the oud statement"), bHeardStrings);
	TestTrue(TEXT("Desert plays recorded danger percussion"), bHeardPercussion);
	TestTrue(TEXT("Every desert voice remains a recording"), bOnlySamples);

	// The former shared palette must remain available to Forest, but must not
	// silently substitute its harp, flutes or frame drum for Desert's palette.
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":[")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Pluck\",\"root_midi\":50},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Flute\",\"root_midi\":64},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"ConcertFlute\",\"root_midi\":64},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Drum\",\"root_midi\":60}]}"),
		*(Fixture.Directory / TEXT("manifest.json")));
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> ForestBank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("The original palette still loads"), ForestBank.IsValid()))
	{
		return false;
	}
	Parameters.Danger = 0.0f;
	FAcMusicRenderer MissingDesert(16000, ForestBank);
	MissingDesert.SetParameters(Parameters);
	bool bSilent = true;
	for (int32 Offset = 0; Offset < 36 * 16000; Offset += 256)
	{
		MissingDesert.Render(Buffer, 256);
		bSilent &= MissingDesert.GetDiagnostics().Peak == 0.0f;
	}
	TestTrue(TEXT("Desert never substitutes the forest palette when its samples are missing"), bSilent);
	Parameters.Biome = EAcMusicBiome::Forest;
	FAcMusicRenderer Forest(16000, ForestBank);
	Forest.SetParameters(Parameters);
	// The harp's opening arpeggio may start above this bank's one harp root; listen through
	// the first bar.
	int32 ForestSampleVoices = 0;
	for (int32 Offset = 0; Offset < 24000; Offset += 256)
	{
		Forest.Render(Buffer, 256);
		ForestSampleVoices = FMath::Max(ForestSampleVoices, Forest.GetDiagnostics().SampleVoices);
	}
	TestTrue(TEXT("Forest retains its original recorded instruments"), ForestSampleVoices > 0);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicShoSamplesTest,
	"Mattekar.Audio.Music.Samples.ShoIdentityOverridesTerrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicShoSamplesTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":[")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"DanTranh\",\"root_midi\":50},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"DanTranh\",\"root_midi\":62},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"DanTranh\",\"root_midi\":71},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Wood\",\"root_midi\":60},")
		TEXT("{\"file\":\"note.wav\",\"instrument\":\"Drum\",\"root_midi\":60}]}"),
		*(Fixture.Directory / TEXT("manifest.json")));
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("The regional bank loads"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	TestNull(TEXT("Dan tranh transposition is bounded"), Bank->Find(EAcMusicSampleInstrument::DanTranh, 90, 0));
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bSamplesOnly = true;
	Parameters.Region = EAcMusicRegion::Sho;
	Parameters.Biome = EAcMusicBiome::Desert;
	Parameters.TownActivity = 1.0f;
	FAcMusicRenderer DesertTerrain(8000, Bank);
	DesertTerrain.SetParameters(Parameters);
	Parameters.Biome = EAcMusicBiome::Forest;
	FAcMusicRenderer ForestTerrain(8000, Bank);
	ForestTerrain.SetParameters(Parameters);
	float DesertBuffer[512]{};
	float ForestBuffer[512]{};
	bool bIdentical = true;
	bool bOnlySamples = true;
	bool bHeardTown = false;
	bool bRested = true;
	for (int32 Offset = 0; Offset < 36 * 8000; Offset += 256)
	{
		DesertTerrain.Render(DesertBuffer, 256);
		ForestTerrain.Render(ForestBuffer, 256);
		const FAcMusicDiagnostics State = DesertTerrain.GetDiagnostics();
		bOnlySamples &= State.ActiveVoices == State.SampleVoices;
		bHeardTown |= Offset > 25 * 8000 && State.Peak > 0.0001f;
		if (Offset >= 34 * 8000 && Offset + 256 < 36 * 8000)
		{
			bRested &= State.DryPeak == 0.0f;
		}
		for (int32 Index = 0; Index < 512; ++Index)
		{
			bIdentical &= DesertBuffer[Index] == ForestBuffer[Index];
		}
	}
	TestTrue(TEXT("Sho arrangement and palette survive underlying terrain changes"), bIdentical);
	TestTrue(TEXT("Town remains audible during the lead's rest"), bHeardTown);
	TestTrue(TEXT("The town still takes its final breath"), bRested);
	TestTrue(TEXT("All regional voices are samples"), bOnlySamples);
	TestFalse(TEXT("Town activity does not cause threat coloring"), DesertTerrain.GetDiagnostics().bDarkMode);
	Parameters.Region = EAcMusicRegion::Biome;
	Parameters.Biome = EAcMusicBiome::Desert;
	DesertTerrain.SetParameters(Parameters);
	for (int32 Frame = 0; Frame < 2 * 8000; Frame += 256)
	{
		DesertTerrain.Render(DesertBuffer, 256);
	}
	TestEqual(TEXT("Region change joins without resetting the clock"), DesertTerrain.GetDiagnostics().Region, EAcMusicRegion::Biome);
	TestEqual(TEXT("Desert cannot substitute dan tranh for missing oud"), DesertTerrain.GetDiagnostics().Peak, 0.0f);
	Parameters.Region = EAcMusicRegion::Sho;
	Parameters.Danger = 0.8f;
	DesertTerrain.SetParameters(Parameters);
	bool bHeardDanger = false;
	for (int32 Frame = 0; Frame < 4 * 8000; Frame += 256)
	{
		DesertTerrain.Render(DesertBuffer, 256);
		const FAcMusicDiagnostics State = DesertTerrain.GetDiagnostics();
		bHeardDanger |= State.DangerVoices > 0;
		bOnlySamples &= State.ActiveVoices == State.SampleVoices;
	}
	TestTrue(TEXT("Sho threat uses the recorded frame drum and wood"), bHeardDanger && bOnlySamples);
	TestTrue(TEXT("Sho danger changes the mode"), DesertTerrain.GetDiagnostics().bDarkMode);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicSampleLateBankTest,
	"Mattekar.Audio.Music.Samples.LateBankAndGroupedLookup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicSampleLateBankTest::RunTest(const FString&)
{
	FMusicBankFixture Fixture{};
	// Instruments interleaved in the manifest; lookups group them, keeping manifest order.
	FFileHelper::SaveStringToFile(TEXT("{\"samples\":["
		"{\"file\":\"note.wav\",\"instrument\":\"Reed\",\"root_midi\":48},"
		"{\"file\":\"note.wav\",\"instrument\":\"Bowed\",\"root_midi\":48},"
		"{\"file\":\"note.wav\",\"instrument\":\"Reed\",\"root_midi\":48}]}"),
		*(Fixture.Directory / TEXT("manifest.json")));
	FString Error;
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = FAcMusicSampleBank::Load(Fixture.Directory, Error);
	if (!TestTrue(TEXT("Interleaved bank loads"), Bank.IsValid()))
	{
		AddError(Error);
		return false;
	}
	const FAcMusicSample* First = Bank->Find(EAcMusicSampleInstrument::Reed, 48, 0);
	const FAcMusicSample* Second = Bank->Find(EAcMusicSampleInstrument::Reed, 48, 1);
	const FAcMusicSample* Bowed = Bank->Find(EAcMusicSampleInstrument::Bowed, 48, 0);
	if (!TestNotNull(TEXT("Both reed takes are found"), First) || !TestNotNull(TEXT("A second take exists"), Second)
		|| !TestNotNull(TEXT("The bowed take is found"), Bowed))
	{
		return false;
	}
	TestTrue(TEXT("Variations choose between the instrument's own takes"), First != Second
		&& First->Instrument == EAcMusicSampleInstrument::Reed && Second->Instrument == EAcMusicSampleInstrument::Reed);
	TestEqual(TEXT("Another instrument's take is never chosen"), Bowed->Instrument, EAcMusicSampleInstrument::Bowed);
	TestTrue(TEXT("Takes keep manifest order"), First < Second);

	// A renderer that starts before the bank has loaded plays recordings once it arrives.
	FAcMusicRenderer Renderer(16000, nullptr);
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bSamplesOnly = true;
	Renderer.SetParameters(Parameters);
	float Buffer[800]{};
	int32 SampleVoices = 0;
	for (int32 Chunk = 0; Chunk < 40; ++Chunk)
	{
		Renderer.Render(Buffer, 400);
		SampleVoices = FMath::Max(SampleVoices, Renderer.GetDiagnostics().SampleVoices);
	}
	TestEqual(TEXT("Without a bank no recording plays"), SampleVoices, 0);
	Renderer.SetSampleBank(Bank);
	for (int32 Chunk = 0; Chunk < 200; ++Chunk)
	{
		Renderer.Render(Buffer, 400);
		SampleVoices = FMath::Max(SampleVoices, Renderer.GetDiagnostics().SampleVoices);
	}
	TestTrue(TEXT("A bank that arrives later is adopted"), SampleVoices > 0);
	TestEqual(TEXT("The adopted bank is reported"), Renderer.GetDiagnostics().LoadedSamples, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicShippedCacheTest,
	"Mattekar.Audio.Music.Samples.ShippedCacheReusesAndInvalidates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicShippedCacheTest::RunTest(const FString&)
{
	FAcMusicSampleBank::ClearShippedCache();
	TestNull(TEXT("Cleared shipped bank cache starts empty"), FAcMusicSampleBank::FindCachedShipped().Get());

	FString Error;
	EAcMusicBankLoadFailure Failure = EAcMusicBankLoadFailure::None;
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> First =
		FAcMusicSampleBank::LoadShipped(Error, &Failure);
	if (Failure == EAcMusicBankLoadFailure::NotFetched)
	{
		AddWarning(TEXT("Skipped: ") + Error);
		return true;
	}
	if (!TestTrue(TEXT("First shipped bank load succeeds"), First.IsValid()))
	{
		AddError(Error);
		return false;
	}
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Cached =
		FAcMusicSampleBank::FindCachedShipped();
	TestTrue(TEXT("FindCachedShipped returns the exact shared bank instance"), Cached == First);
	TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Second =
		FAcMusicSampleBank::LoadShipped(Error, &Failure);
	TestTrue(TEXT("Second LoadShipped reuses the exact cached bank instance"), Second == First);
	const int32 ExpectedCount = First->Num();

	// While a live consumer still holds the previous bank after ClearShippedCache, a replacement
	// LoadShipped refuses to overlap two 808 MB pinned banks.
	Cached.Reset();
	Second.Reset();
	TestFalse(TEXT("ClearShippedCache reports active consumer while First is still held"),
		FAcMusicSampleBank::ClearShippedCache());
	TestNull(TEXT("FindCachedShipped returns null after clearing cache"), FAcMusicSampleBank::FindCachedShipped().Get());
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> BlockedReload =
		FAcMusicSampleBank::LoadShipped(Error, &Failure);
	TestFalse(TEXT("LoadShipped refuses overlapping pinned bank while previous bank is still alive"),
		BlockedReload.IsValid());

	// Once the consumer releases its reference, ClearShippedCache reports unmapped and LoadShipped succeeds.
	First.Reset();
	TestTrue(TEXT("ClearShippedCache reports all handles unmapped once consumer releases"),
		FAcMusicSampleBank::ClearShippedCache());
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Reloaded =
		FAcMusicSampleBank::LoadShipped(Error, &Failure);
	TestTrue(TEXT("Reload after consumer release succeeds"), Reloaded.IsValid());
	TestEqual(TEXT("Reloaded bank preserves sample count"), Reloaded ? Reloaded->Num() : 0, ExpectedCount);
	return true;
}

#endif
