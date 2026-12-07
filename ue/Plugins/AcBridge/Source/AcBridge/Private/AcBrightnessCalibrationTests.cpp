#include "AcBrightnessCalibration.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "HAL/IConsoleManager.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

#include <limits>

// #1961 part 2: the first-run brightness calibration's flag, answer, gate and symbol ramp. Every
// settings object here is a NewObject and every save goes to a temporary cache with file operations
// off: nothing touches the class defaults or a MattekarUser.ini on disk.

namespace AcBrightnessCalibrationTests
{
	UMattekarPlayerSettings* MakeSettings()
	{
		UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
		// A new object copies the class defaults, which hold the editor's own profile: start clean.
		Settings->ResetPlayerFacingDefaults();
		Settings->SetBrightnessCalibrated(false);
		return Settings;
	}

	UAcSettingsModel* MakeModel(const UMattekarPlayerSettings& Settings)
	{
		UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
		Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(Settings));
		return Model;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessCalibrationFlagPersistenceTest,
	"Mattekar.Settings.BrightnessCalibration.FlagPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessCalibrationFlagPersistenceTest::RunTest(const FString&)
{
	using namespace AcBrightnessCalibrationTests;
	UMattekarPlayerSettings* Settings = MakeSettings();
	TestFalse(TEXT("a fresh profile is not calibrated"), Settings->IsBrightnessCalibrated());

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	// With file operations off, the save's flush says so instead of writing.
	AddExpectedMessage(TEXT("File Operations are disabled"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 0);
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	const FString Filename(TEXT("BrightnessCalibrationTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;

	Settings->SetBrightnessCalibrated(true);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UMattekarPlayerSettings* Reloaded = MakeSettings();
	Reloaded->LoadConfig(Load);
	TestTrue(TEXT("the answer round-trips"), Reloaded->IsBrightnessCalibrated());

	Settings->SetBrightnessCalibrated(false);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	Reloaded->LoadConfig(Load);
	TestFalse(TEXT("an unanswered profile round-trips too"), Reloaded->IsBrightnessCalibrated());

	Cache.SetFile(Filename, &Empty);
	UMattekarPlayerSettings* Older = MakeSettings();
	Older->LoadConfig(Load);
	TestFalse(TEXT("a profile written before the key is offered the calibration"), Older->IsBrightnessCalibrated());

	// Not a player-facing value: Reset to defaults, the draft and Apply leave it.
	Settings->SetBrightnessCalibrated(true);
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("Reset to defaults keeps the answer"), Settings->IsBrightnessCalibrated());
	UAcSettingsModel* Model = MakeModel(*Settings);
	Model->SetDefaultsDraft();
	Model->RestoreDraft();
	Model->EditDraft().BrightnessEV = 0.4f;
	Model->GetDraft().ApplyTo(*Settings);
	TestTrue(TEXT("an Apply keeps the answer"), Settings->IsBrightnessCalibrated());
	Settings->ValidateValues();
	TestTrue(TEXT("validation keeps the answer"), Settings->IsBrightnessCalibrated());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessCalibrationAnswerTest,
	"Mattekar.Settings.BrightnessCalibration.Answer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessCalibrationAnswerTest::RunTest(const FString&)
{
	using namespace AcBrightnessCalibrationTests;
	// Continue: the flag and the chosen brightness, which Apply then carries to the settings.
	UMattekarPlayerSettings* Settings = MakeSettings();
	UAcSettingsModel* Model = MakeModel(*Settings);
	TestTrue(TEXT("Continue is staged on a clean draft"),
		AcBrightnessCalibration::StageAnswer(*Model, *Settings, true, 0.35f));
	TestTrue(TEXT("Continue marks the calibration answered"), Settings->IsBrightnessCalibrated());
	TestNearlyEqual(TEXT("Continue puts the brightness in the draft"), Model->GetDraft().BrightnessEV, 0.35f);
	TestTrue(TEXT("which is an unapplied change"), Model->IsDirty());
	Model->GetDraft().ApplyTo(*Settings);
	TestNearlyEqual(TEXT("Apply reaches the settings"), Settings->GetBrightnessEV(), 0.35f);

	// Continue beyond the range is clamped; a non-finite EV leaves the draft's.
	UMattekarPlayerSettings* Clamped = MakeSettings();
	UAcSettingsModel* ClampedModel = MakeModel(*Clamped);
	AcBrightnessCalibration::StageAnswer(*ClampedModel, *Clamped, true, 7.0f);
	TestEqual(TEXT("Continue clamps to the Brightness range"), ClampedModel->GetDraft().BrightnessEV,
		FMattekarLocalSettingsValues::MaxBrightnessEV);
	UMattekarPlayerSettings* NotFinite = MakeSettings();
	UAcSettingsModel* NotFiniteModel = MakeModel(*NotFinite);
	AcBrightnessCalibration::StageAnswer(*NotFiniteModel, *NotFinite, true, std::numeric_limits<float>::quiet_NaN());
	TestEqual(TEXT("a non-finite EV keeps the draft's"), NotFiniteModel->GetDraft().BrightnessEV, 0.0f);

	// Skip: only the flag; the draft stays equal to what is saved.
	UMattekarPlayerSettings* Skipped = MakeSettings();
	Skipped->SetBrightnessEV(-0.2f);
	UAcSettingsModel* SkippedModel = MakeModel(*Skipped);
	TestTrue(TEXT("Skip is staged on a clean draft"),
		AcBrightnessCalibration::StageAnswer(*SkippedModel, *Skipped, false, 0.8f));
	TestTrue(TEXT("Skip marks the calibration answered"), Skipped->IsBrightnessCalibrated());
	TestFalse(TEXT("Skip changes nothing in the draft"), SkippedModel->IsDirty());
	TestNearlyEqual(TEXT("and keeps the brightness"), SkippedModel->GetDraft().BrightnessEV, -0.2f);

	// A draft holding the player's own edits refuses, changing nothing.
	UMattekarPlayerSettings* Busy = MakeSettings();
	UAcSettingsModel* BusyModel = MakeModel(*Busy);
	BusyModel->EditDraft().UiScale = 1.25f;
	BusyModel->RefreshDirty();
	TestFalse(TEXT("an unsettled draft refuses the answer"),
		AcBrightnessCalibration::StageAnswer(*BusyModel, *Busy, true, 0.5f));
	TestFalse(TEXT("leaving the flag"), Busy->IsBrightnessCalibrated());
	TestEqual(TEXT("and the draft's brightness"), BusyModel->GetDraft().BrightnessEV, 0.0f);

	// Once answered, character select no longer offers it.
	AcBrightnessCalibration::FGate Gate;
	Gate.Mode = EAcPreWorldPresentationMode::CharacterList;
	Gate.bRosterReady = true;
	Gate.bSettingsIdle = true;
	Gate.bAutoOpenAllowed = true;
	Gate.bCalibrated = Skipped->IsBrightnessCalibrated();
	TestFalse(TEXT("an answered calibration is not offered again"), AcBrightnessCalibration::ShouldOffer(Gate));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessCalibrationGateTest,
	"Mattekar.Settings.BrightnessCalibration.Gate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessCalibrationGateTest::RunTest(const FString&)
{
	AcBrightnessCalibration::FGate Due;
	Due.Mode = EAcPreWorldPresentationMode::CharacterList;
	Due.bRosterReady = true;
	Due.bCalibrated = false;
	Due.bSettingsIdle = true;
	Due.bAutoOpenAllowed = true;
	TestTrue(TEXT("a settled roster, never calibrated, idle settings, a player's run: offered"),
		AcBrightnessCalibration::ShouldOffer(Due));

	struct FCase
	{
		const TCHAR* What;
		TFunction<void(AcBrightnessCalibration::FGate&)> Change;
	};
	const FCase Cases[] = {
		{TEXT("the roster still loading"), [](AcBrightnessCalibration::FGate& Gate) { Gate.bRosterReady = false; }},
		{TEXT("already calibrated"), [](AcBrightnessCalibration::FGate& Gate) { Gate.bCalibrated = true; }},
		{TEXT("a settings change under way"), [](AcBrightnessCalibration::FGate& Gate) { Gate.bSettingsIdle = false; }},
		{TEXT("the editor or an unattended run"), [](AcBrightnessCalibration::FGate& Gate) { Gate.bAutoOpenAllowed = false; }},
	};
	for (const FCase& Case : Cases)
	{
		AcBrightnessCalibration::FGate Gate = Due;
		Case.Change(Gate);
		TestFalse(FString::Printf(TEXT("%s: not offered"), Case.What), AcBrightnessCalibration::ShouldOffer(Gate));
	}
	for (const EAcPreWorldPresentationMode Mode : {EAcPreWorldPresentationMode::Creating,
		EAcPreWorldPresentationMode::Entering, EAcPreWorldPresentationMode::InWorld,
		EAcPreWorldPresentationMode::Unavailable, EAcPreWorldPresentationMode::Disconnected})
	{
		AcBrightnessCalibration::FGate Gate = Due;
		Gate.Mode = Mode;
		TestFalse(FString::Printf(TEXT("mode %d: not offered"), static_cast<int32>(Mode)),
			AcBrightnessCalibration::ShouldOffer(Gate));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessCalibrationSymbolLevelsTest,
	"Mattekar.Settings.BrightnessCalibration.SymbolLevels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessCalibrationSymbolLevelsTest::RunTest(const FString&)
{
	using namespace AcBrightnessCalibration;
	const FTuning Defaults;
	for (const float EV : {-1.0f, 0.0f, 1.0f})
	{
		for (int32 Index = 1; Index < SymbolCount; ++Index)
		{
			TestTrue(FString::Printf(TEXT("EV %.0f: symbol %d is brighter than the one before"), EV, Index),
				SymbolLevel(Index, EV, Defaults) > SymbolLevel(Index - 1, EV, Defaults));
		}
		TestTrue(FString::Printf(TEXT("EV %.0f: the brightest never clips"), EV),
			SymbolLevel(SymbolCount - 1, EV, Defaults) < 1.0f);
	}
	for (int32 Index = 0; Index < SymbolCount; ++Index)
	{
		TestTrue(FString::Printf(TEXT("a higher brightness lifts symbol %d"), Index),
			SymbolLevel(Index, 0.5f, Defaults) > SymbolLevel(Index, 0.0f, Defaults));
	}
	TestNearlyEqual(TEXT("one stop per EV by default"),
		SymbolLevel(0, 1.0f, Defaults), 2.0f * SymbolLevel(0, 0.0f, Defaults), 1e-6f);
	TestNearlyEqual(TEXT("the brightness is clamped to its range"),
		SymbolLevel(2, 5.0f, Defaults), SymbolLevel(2, 1.0f, Defaults));
	TestNearlyEqual(TEXT("a non-finite brightness is neutral"),
		SymbolLevel(2, std::numeric_limits<float>::quiet_NaN(), Defaults), SymbolLevel(2, 0.0f, Defaults));

	FTuning Wild;
	Wild.DarkestLevel = std::numeric_limits<float>::infinity();
	Wild.SymbolRatio = 0.1f;
	Wild.StopsPerEV = -3.0f;
	Wild.Gamma = 0.0f;
	const FTuning Sane = SanitizeTuning(Wild);
	TestEqual(TEXT("a non-finite level is its default"), Sane.DarkestLevel, Defaults.DarkestLevel);
	TestEqual(TEXT("the ratio is at least 1"), Sane.SymbolRatio, 1.0f);
	TestEqual(TEXT("the stops are never negative"), Sane.StopsPerEV, 0.0f);
	TestEqual(TEXT("gamma is at least 0.1"), Sane.Gamma, 0.1f);

	// Each cvar reaches the ramp live; each is put back as it was.
	struct FCvarCase
	{
		const TCHAR* Name;
		float Value;
		TFunction<bool(const FTuning&)> Check;
	};
	const FCvarCase Cases[] = {
		{TEXT("ac.BrightnessCalibration.DarkestLevel"), 0.01f,
			[](const FTuning& Tuning) { return FMath::IsNearlyEqual(Tuning.DarkestLevel, 0.01f); }},
		{TEXT("ac.BrightnessCalibration.SymbolRatio"), 3.0f,
			[](const FTuning& Tuning) { return FMath::IsNearlyEqual(Tuning.SymbolRatio, 3.0f); }},
		{TEXT("ac.BrightnessCalibration.StopsPerEV"), 2.0f,
			[](const FTuning& Tuning) { return FMath::IsNearlyEqual(Tuning.StopsPerEV, 2.0f); }},
		{TEXT("ac.BrightnessCalibration.Gamma"), 2.2f,
			[](const FTuning& Tuning) { return FMath::IsNearlyEqual(Tuning.Gamma, 2.2f); }},
	};
	for (const FCvarCase& Case : Cases)
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Case.Name);
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Case.Name), Variable))
		{
			continue;
		}
		const float Previous = Variable->GetFloat();
		const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
		ON_SCOPE_EXIT { Variable->Set(Previous, SetBy); };
		const FTuning Before = ReadTuning();
		const float LevelBefore = SymbolLevel(1, 0.5f, Before);
		Variable->Set(Case.Value, SetBy);
		const FTuning After = ReadTuning();
		TestTrue(FString::Printf(TEXT("%s reaches the tuning"), Case.Name), Case.Check(After));
		TestFalse(FString::Printf(TEXT("%s changes the painted level"), Case.Name),
			FMath::IsNearlyEqual(SymbolLevel(1, 0.5f, After), LevelBefore));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
