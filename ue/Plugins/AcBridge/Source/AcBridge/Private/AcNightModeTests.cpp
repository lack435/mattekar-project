#include "AcNightMode.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSceneExposure.h"
#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"
#include "CoreGlobals.h"
#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

#include <limits>

// #1961: the player's Brightness and night mode.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessExposureTest,
	"Mattekar.Lighting.Exposure.Brightness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessExposureTest::RunTest(const FString&)
{
	// Brightness is the last term: whatever the tuning cvars hold, it moves the bias by exactly its
	// stops, everywhere, and never the metering bounds centred on the manual reference.
	for (const bool bAutomatic : {true, false})
	{
		for (const EAcExposureZone Zone : {EAcExposureZone::Surface, EAcExposureZone::Dungeon})
		{
			FPostProcessSettings Neutral;
			FPostProcessSettings Brighter;
			AcSceneExposure::ApplyWorld(Neutral, bAutomatic, Zone, -5.6f, -0.25f, 0.4f);
			AcSceneExposure::ApplyWorld(Brighter, bAutomatic, Zone, -5.6f, -0.25f, 0.4f, 0.5f);
			const FString Where = FString::Printf(TEXT("%s %s"), bAutomatic ? TEXT("automatic") : TEXT("manual"),
				Zone == EAcExposureZone::Surface ? TEXT("surface") : TEXT("dungeon"));
			TestNearlyEqual(*(Where + TEXT(": brightness adds its stops")),
				Brighter.AutoExposureBias - Neutral.AutoExposureBias, 0.5f);
			TestNearlyEqual(*(Where + TEXT(": the dark metering bound stays on the reference")),
				Brighter.AutoExposureMinBrightness, Neutral.AutoExposureMinBrightness);
			TestNearlyEqual(*(Where + TEXT(": the bright metering bound stays on the reference")),
				Brighter.AutoExposureMaxBrightness, Neutral.AutoExposureMaxBrightness);

			FPostProcessSettings Arrival;
			AcSceneExposure::ApplyArrival(Arrival, bAutomatic, Zone, -5.6f, -0.25f, 0.4f, 1.0f, -0.5f);
			TestNearlyEqual(*(Where + TEXT(": the arrival pulse keeps brightness")),
				Arrival.AutoExposureBias, Neutral.AutoExposureBias + 1.0f - 0.5f);
		}
	}
	FPostProcessSettings Invalid;
	FPostProcessSettings Neutral;
	AcSceneExposure::ApplyWorld(Neutral, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	AcSceneExposure::ApplyWorld(Invalid, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f,
		std::numeric_limits<float>::quiet_NaN());
	TestNearlyEqual(TEXT("an invalid brightness is neutral"), Invalid.AutoExposureBias, Neutral.AutoExposureBias);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBrightnessNightModeSettingsTest,
	"Mattekar.Settings.BrightnessNightMode.TransactionAndPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBrightnessNightModeSettingsTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("brightness defaults to neutral"), Settings->GetBrightnessEV(), 0.0f);
	TestTrue(TEXT("night mode defaults to Moody"), Settings->GetNightMode() == EAcNightMode::Moody);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().BrightnessEV = 0.35f;
	Model->EditDraft().NightMode = EAcNightMode::Bright;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->RestoreDraft();
	TestEqual(TEXT("cancel restores the committed brightness"), Model->GetDraft().BrightnessEV, 0.0f);
	TestTrue(TEXT("cancel restores the committed night mode"), Model->GetDraft().NightMode == EAcNightMode::Moody);
	Model->EditDraft().BrightnessEV = 0.35f;
	Model->EditDraft().NightMode = EAcNightMode::Bright;
	Model->GetDraft().ApplyTo(*Settings);
	TestNearlyEqual(TEXT("apply reaches the runtime brightness"), Settings->GetBrightnessEV(), 0.35f);
	TestTrue(TEXT("apply reaches the runtime night mode"), Settings->GetNightMode() == EAcNightMode::Bright);
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	TestNearlyEqual(TEXT("a presentation profile leaves brightness"), Settings->GetBrightnessEV(), 0.35f);
	TestTrue(TEXT("a presentation profile leaves night mode"), Settings->GetNightMode() == EAcNightMode::Bright);

	FMattekarLocalSettingsValues OutOfRange = Model->GetDraft();
	OutOfRange.BrightnessEV = 9.0f;
	OutOfRange.Validate();
	TestEqual(TEXT("brightness is clamped to its range"), OutOfRange.BrightnessEV,
		FMattekarLocalSettingsValues::MaxBrightnessEV);

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("BrightnessNightModeTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestNearlyEqual(TEXT("brightness round-trips"), Settings->GetBrightnessEV(), 0.35f);
	TestTrue(TEXT("night mode round-trips"), Settings->GetNightMode() == EAcNightMode::Bright);
	Settings->ResetPlayerFacingDefaults();
	Cache.SetFile(Filename, &Empty);
	Settings->LoadConfig(Load);
	TestEqual(TEXT("an older profile without the keys reads neutral brightness"), Settings->GetBrightnessEV(), 0.0f);
	TestTrue(TEXT("and the Moody night"), Settings->GetNightMode() == EAcNightMode::Moody);
	Model->SetDefaultsDraft();
	TestEqual(TEXT("Reset to defaults restores neutral brightness"), Model->GetDraft().BrightnessEV, 0.0f);
	TestTrue(TEXT("and Moody"), Model->GetDraft().NightMode == EAcNightMode::Moody);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNightModePresetTest,
	"Mattekar.Lighting.NightMode.PresetLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNightModePresetTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	const TCHAR* const Name = TEXT("ac.test.NightModePreset");
	IConsoleVariable* Variable = Console.RegisterConsoleVariable(Name, 1.0f, TEXT("test"));
	ON_SCOPE_EXIT { Console.UnregisterConsoleObject(Name, false); };
	if (!TestNotNull(TEXT("test cvar registered"), Variable))
	{
		return false;
	}
	const AcNightMode::FPresetValue Preset[] = {{Name, 3.0f}, {TEXT("ac.test.NightModeMissing"), 5.0f}};

	// A project setting sets the tuned (Moody) value; Bright overrides it; Moody puts it back.
	Variable->Set(2.0f, ECVF_SetByProjectSetting);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Bright);
	TestEqual(TEXT("Bright overrides the project value"), Variable->GetFloat(), 3.0f);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Moody);
	TestEqual(TEXT("Moody restores the project value"), Variable->GetFloat(), 2.0f);

	// A developer's console value wins over Bright, and Bright is back once the console lets go.
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Bright);
	Variable->Set(7.0f, ECVF_SetByConsole);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Bright);
	TestEqual(TEXT("a console value wins over Bright"), Variable->GetFloat(), 7.0f);
	Variable->Unset(ECVF_SetByConsole);
	TestEqual(TEXT("with the console value gone, Bright is in effect"), Variable->GetFloat(), 3.0f);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Moody);
	TestEqual(TEXT("and Moody still restores the project value"), Variable->GetFloat(), 2.0f);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Moody);
	TestEqual(TEXT("Moody twice changes nothing"), Variable->GetFloat(), 2.0f);

	// A console value set BEFORE Bright is chosen: Bright's write is outranked but still recorded in
	// the priority history, so it takes effect once the console lets go, with no re-apply.
	Variable->Set(9.0f, ECVF_SetByConsole);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Bright);
	TestEqual(TEXT("an earlier console value outranks Bright"), Variable->GetFloat(), 9.0f);
	Variable->Unset(ECVF_SetByConsole);
	TestEqual(TEXT("and Bright is in effect once it is gone"), Variable->GetFloat(), 3.0f);
	AcNightMode::ApplyPreset(Preset, EAcNightMode::Moody);
	TestEqual(TEXT("Moody restores the project value after it"), Variable->GetFloat(), 2.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNightModeTuningTest,
	"Mattekar.Lighting.NightMode.LiveTuningAndOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNightModeTuningTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	IConsoleVariable* const OverridePtr = Console.FindConsoleVariable(TEXT("ac.NightMode"));
	IConsoleVariable* const TuningPtr = Console.FindConsoleVariable(TEXT("ac.NightBright.MoonLux"));
	IConsoleVariable* const ControlPtr = Console.FindConsoleVariable(TEXT("ac.MoonLux"));
	IConsoleVariable* const FogTuningPtr = Console.FindConsoleVariable(TEXT("ac.NightBright.weather.NightFogDensity"));
	IConsoleVariable* const FogPtr = Console.FindConsoleVariable(TEXT("ac.weather.NightFogDensity"));
	if (!TestTrue(TEXT("the night mode cvars are registered"),
		OverridePtr && TuningPtr && ControlPtr && FogTuningPtr && FogPtr))
	{
		return false;
	}
	IConsoleVariable& Override = *OverridePtr;
	IConsoleVariable& Tuning = *TuningPtr;
	IConsoleVariable& Control = *ControlPtr;
	IConsoleVariable& FogTuning = *FogTuningPtr;
	IConsoleVariable& Fog = *FogPtr;
	// The cleanup below and the weather reset clear console values: put back any a developer had set
	// in this editor session. Declared first, so it runs after the cleanup.
	TArray<TPair<IConsoleVariable*, FString>> ConsoleWeatherValues;
	const FConsoleObjectVisitor Collect = FConsoleObjectVisitor::CreateLambda(
		[&ConsoleWeatherValues](const TCHAR*, IConsoleObject* Object)
		{
			IConsoleVariable* Variable = Object ? Object->AsVariable() : nullptr;
			if (Variable && (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole)
			{
				ConsoleWeatherValues.Emplace(Variable, Variable->GetString());
			}
		});
	for (const TCHAR* Prefix : {TEXT("ac.weather."), TEXT("ac.Clouds"), TEXT("ac.CloudCoverage"), TEXT("ac.NightMode"),
		TEXT("ac.NightBright."), TEXT("ac.MoonLux")})
	{
		Console.ForEachConsoleObjectThatStartsWith(Collect, Prefix);
	}
	ON_SCOPE_EXIT
	{
		for (const TPair<IConsoleVariable*, FString>& Entry : ConsoleWeatherValues)
		{
			Entry.Key->Set(*Entry.Value, ECVF_SetByConsole);
		}
	};
	// A console value outranks Bright, so start from none on the cvars under test.
	for (IConsoleVariable* Variable : {OverridePtr, TuningPtr, ControlPtr, FogTuningPtr, FogPtr})
	{
		Variable->Unset(ECVF_SetByConsole);
	}
	ON_SCOPE_EXIT
	{
		Override.Unset(ECVF_SetByConsole);
		Tuning.Unset(ECVF_SetByConsole);
		Control.Unset(ECVF_SetByConsole);
		FogTuning.Unset(ECVF_SetByConsole);
		Fog.Unset(ECVF_SetByConsole);
		// Leave the night as the player's setting would have it.
		AcNightMode::ApplyPreset(AcNightMode::BrightPreset(),
			AcNightMode::EffectiveMode(UMattekarPlayerSettings::Get()->GetNightMode()));
	};

	// ac.NightMode forces a mode over the player setting; -1 hands it back.
	Override.Set(-1, ECVF_SetByConsole);
	TestTrue(TEXT("-1 follows a Bright player"), AcNightMode::EffectiveMode(EAcNightMode::Bright) == EAcNightMode::Bright);
	TestTrue(TEXT("-1 follows a Moody player"), AcNightMode::EffectiveMode(EAcNightMode::Moody) == EAcNightMode::Moody);
	Override.Set(1, ECVF_SetByConsole);
	TestTrue(TEXT("1 forces Bright"), AcNightMode::EffectiveMode(EAcNightMode::Moody) == EAcNightMode::Bright);
	Override.Set(0, ECVF_SetByConsole);
	TestTrue(TEXT("0 forces Moody"), AcNightMode::EffectiveMode(EAcNightMode::Bright) == EAcNightMode::Moody);

	// Bright follows its tuning cvars live, and only a real change re-applies.
	AcNightMode::ApplyPreset(AcNightMode::BrightPreset(), EAcNightMode::Moody);
	const float MoodyMoonLux = Control.GetFloat();
	TOptional<EAcNightMode> AppliedMode;
	TArray<float> AppliedValues;
	TestTrue(TEXT("the first update applies"), AcNightMode::Update(EAcNightMode::Bright, AppliedMode, AppliedValues));
	TestEqual(TEXT("Bright puts its tuning value on the control"), Control.GetFloat(), Tuning.GetFloat());
	TestFalse(TEXT("an unchanged Bright does not re-apply"), AcNightMode::Update(EAcNightMode::Bright, AppliedMode, AppliedValues));
	Tuning.Set(123.0f, ECVF_SetByConsole);
	TestTrue(TEXT("a tuning change re-applies Bright"), AcNightMode::Update(EAcNightMode::Bright, AppliedMode, AppliedValues));
	TestEqual(TEXT("and the control follows it"), Control.GetFloat(), 123.0f);
	TestTrue(TEXT("Moody applies"), AcNightMode::Update(EAcNightMode::Moody, AppliedMode, AppliedValues));
	TestEqual(TEXT("Moody leaves the control on its own value"), Control.GetFloat(), MoodyMoonLux);
	Tuning.Set(124.0f, ECVF_SetByConsole);
	TestFalse(TEXT("a tuning change in Moody does not re-apply"), AcNightMode::Update(EAcNightMode::Moody, AppliedMode, AppliedValues));
	TestEqual(TEXT("and Moody's control is untouched"), Control.GetFloat(), MoodyMoonLux);
	Tuning.Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	AcNightMode::Update(EAcNightMode::Bright, AppliedMode, AppliedValues);
	TestFalse(TEXT("a NaN tuning value does not re-apply every frame"), AcNightMode::Update(EAcNightMode::Bright, AppliedMode, AppliedValues));
	TestTrue(TEXT("and the control gets a finite value"), FMath::IsFinite(Control.GetFloat()));

	// Regression: ac.weather.ResetOverrides used to write the night fog's Moody default at console
	// priority, pinning Bright's fog back to Moody until the editor restarted.
	Fog.Set(0.07f, ECVF_SetByConsole);
	IConsoleObject* Reset = IConsoleManager::Get().FindConsoleObject(TEXT("ac.weather.ResetOverrides"));
	if (TestNotNull(TEXT("ac.weather.ResetOverrides is registered"), Reset) && Reset->AsCommand())
	{
		Reset->AsCommand()->Execute(TArray<FString>(), nullptr, *GLog);
	}
	TestEqual(TEXT("a weather reset clears the console value and keeps Bright's fog"), Fog.GetFloat(), FogTuning.GetFloat());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNightModeTableTest,
	"Mattekar.Lighting.NightMode.EveryPresetRowIsARegisteredCVar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNightModeTableTest::RunTest(const FString&)
{
	TSet<FString> Seen;
	for (const AcNightMode::FPresetValue& Value : AcNightMode::BrightPreset())
	{
		// A renamed night cvar would silently drop out of Bright.
		TestNotNull(FString::Printf(TEXT("%s is registered"), Value.Name),
			IConsoleManager::Get().FindConsoleVariable(Value.Name));
		bool bAlreadySeen = false;
		Seen.Add(Value.Name, &bAlreadySeen);
		TestFalse(FString::Printf(TEXT("%s is listed once"), Value.Name), bAlreadySeen);
	}
	TestTrue(TEXT("Bright moves the night controls"), Seen.Num() >= 6);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
