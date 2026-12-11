#include "AcDungeonMode.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterPreviewStage.h"
#include "AcPortalRig.h"
#include "AcSceneExposure.h"
#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

// #7753: the player's Moody/Bright dungeon lighting mode.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonModeSettingsTest,
	"Mattekar.Settings.DungeonMode.TransactionAndPersistence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonModeSettingsTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("dungeon mode defaults to Moody"), Settings->GetDungeonMode() == EAcDungeonMode::Moody);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().DungeonMode = EAcDungeonMode::Bright;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->RestoreDraft();
	TestTrue(TEXT("cancel restores the committed dungeon mode"), Model->GetDraft().DungeonMode == EAcDungeonMode::Moody);
	Model->EditDraft().DungeonMode = EAcDungeonMode::Bright;
	Model->GetDraft().ApplyTo(*Settings);
	TestTrue(TEXT("apply reaches the runtime dungeon mode"), Settings->GetDungeonMode() == EAcDungeonMode::Bright);
	Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic);
	TestTrue(TEXT("a presentation profile leaves dungeon mode"), Settings->GetDungeonMode() == EAcDungeonMode::Bright);

	FMattekarLocalSettingsValues OutOfRange = Model->GetDraft();
	OutOfRange.DungeonMode = static_cast<EAcDungeonMode>(99);
	OutOfRange.Validate();
	TestTrue(TEXT("an invalid dungeon mode validates to Moody"), OutOfRange.DungeonMode == EAcDungeonMode::Moody);

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("DungeonModeTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestTrue(TEXT("dungeon mode round-trips"), Settings->GetDungeonMode() == EAcDungeonMode::Bright);
	Settings->ResetPlayerFacingDefaults();
	Cache.SetFile(Filename, &Empty);
	Settings->LoadConfig(Load);
	TestTrue(TEXT("an older profile without the key reads Moody"), Settings->GetDungeonMode() == EAcDungeonMode::Moody);
	Model->SetDefaultsDraft();
	TestTrue(TEXT("Reset to defaults restores Moody"), Model->GetDraft().DungeonMode == EAcDungeonMode::Moody);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonModePresetTest,
	"Mattekar.Lighting.DungeonMode.PresetLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonModePresetTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	const TCHAR* const Name = TEXT("ac.test.DungeonModePreset");
	IConsoleVariable* Variable = Console.RegisterConsoleVariable(Name, 1.0f, TEXT("test"));
	ON_SCOPE_EXIT { Console.UnregisterConsoleObject(Name, false); };
	if (!TestNotNull(TEXT("test cvar registered"), Variable))
	{
		return false;
	}
	const AcDungeonMode::FPresetValue Preset[] = {{Name, 3.0f}, {TEXT("ac.test.DungeonModeMissing"), 5.0f}};

	// A project setting sets the tuned (Moody) value; Bright overrides it; Moody puts it back.
	Variable->Set(2.0f, ECVF_SetByProjectSetting);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Bright);
	TestEqual(TEXT("Bright overrides the project value"), Variable->GetFloat(), 3.0f);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Moody);
	TestEqual(TEXT("Moody restores the project value"), Variable->GetFloat(), 2.0f);

	// A developer's console value wins over Bright, and Bright is back once the console lets go.
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Bright);
	Variable->Set(7.0f, ECVF_SetByConsole);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Bright);
	TestEqual(TEXT("a console value wins over Bright"), Variable->GetFloat(), 7.0f);
	Variable->Unset(ECVF_SetByConsole);
	TestEqual(TEXT("with the console value gone, Bright is in effect"), Variable->GetFloat(), 3.0f);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Moody);
	TestEqual(TEXT("and Moody still restores the project value"), Variable->GetFloat(), 2.0f);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Moody);
	TestEqual(TEXT("Moody twice changes nothing"), Variable->GetFloat(), 2.0f);

	// A console value set BEFORE Bright is chosen: Bright's write is outranked but still recorded in
	// the priority history, so it takes effect once the console lets go, with no re-apply.
	Variable->Set(9.0f, ECVF_SetByConsole);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Bright);
	TestEqual(TEXT("an earlier console value outranks Bright"), Variable->GetFloat(), 9.0f);
	Variable->Unset(ECVF_SetByConsole);
	TestEqual(TEXT("and Bright is in effect once it is gone"), Variable->GetFloat(), 3.0f);
	AcDungeonMode::ApplyPreset(Preset, EAcDungeonMode::Moody);
	TestEqual(TEXT("Moody restores the project value after it"), Variable->GetFloat(), 2.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonModeTuningTest,
	"Mattekar.Lighting.DungeonMode.LiveTuningAndOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonModeTuningTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	IConsoleVariable* const OverridePtr = Console.FindConsoleVariable(TEXT("ac.DungeonMode"));
	IConsoleVariable* const TuningPtr = Console.FindConsoleVariable(TEXT("ac.DungeonBright.DungeonAmbientScale"));
	IConsoleVariable* const ControlPtr = Console.FindConsoleVariable(TEXT("ac.DungeonAmbientScale"));
	IConsoleVariable* const RetailLightTuningPtr = Console.FindConsoleVariable(TEXT("ac.DungeonBright.DungeonRetailLightLevel"));
	IConsoleVariable* const RetailLightPtr = Console.FindConsoleVariable(TEXT("ac.DungeonRetailLightLevel"));
	IConsoleVariable* const ViewerLightTuningPtr = Console.FindConsoleVariable(TEXT("ac.DungeonBright.DungeonViewerLightIntensity"));
	IConsoleVariable* const ViewerLightPtr = Console.FindConsoleVariable(TEXT("ac.DungeonViewerLightIntensity"));
	if (!TestTrue(TEXT("the dungeon mode cvars are registered"),
		OverridePtr && TuningPtr && ControlPtr && RetailLightTuningPtr && RetailLightPtr && ViewerLightTuningPtr && ViewerLightPtr))
	{
		return false;
	}
	IConsoleVariable& Override = *OverridePtr;
	IConsoleVariable& Tuning = *TuningPtr;
	IConsoleVariable& Control = *ControlPtr;

	const TArray<AcDungeonMode::FPresetValue> InitialPreset = AcDungeonMode::BrightPreset();
	TArray<TPair<IConsoleVariable*, FString>> ConsoleValues;
	const auto SaveIfConsole = [&ConsoleValues](IConsoleVariable* Variable)
	{
		if (Variable && (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole)
		{
			ConsoleValues.Emplace(Variable, Variable->GetString());
		}
	};
	const FConsoleObjectVisitor Collect = FConsoleObjectVisitor::CreateLambda(
		[&SaveIfConsole](const TCHAR*, IConsoleObject* Object)
		{
			SaveIfConsole(Object ? Object->AsVariable() : nullptr);
		});
	for (const TCHAR* Prefix : {TEXT("ac.DungeonMode"), TEXT("ac.DungeonBright.")})
	{
		Console.ForEachConsoleObjectThatStartsWith(Collect, Prefix);
	}
	for (const AcDungeonMode::FPresetValue& Row : InitialPreset)
	{
		SaveIfConsole(Console.FindConsoleVariable(Row.Name));
	}
	ON_SCOPE_EXIT
	{
		for (const TPair<IConsoleVariable*, FString>& Entry : ConsoleValues)
		{
			Entry.Key->Set(*Entry.Value, ECVF_SetByConsole);
		}
	};

	OverridePtr->Unset(ECVF_SetByConsole);
	Console.ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda(
		[](const TCHAR*, IConsoleObject* Object)
		{
			if (IConsoleVariable* Variable = Object ? Object->AsVariable() : nullptr)
			{
				Variable->Unset(ECVF_SetByConsole);
			}
		}), TEXT("ac.DungeonBright."));
	for (const AcDungeonMode::FPresetValue& Row : InitialPreset)
	{
		if (IConsoleVariable* Var = Console.FindConsoleVariable(Row.Name))
		{
			Var->Unset(ECVF_SetByConsole);
		}
	}
	ON_SCOPE_EXIT
	{
		Override.Unset(ECVF_SetByConsole);
		Tuning.Unset(ECVF_SetByConsole);
		Control.Unset(ECVF_SetByConsole);
		RetailLightTuningPtr->Unset(ECVF_SetByConsole);
		RetailLightPtr->Unset(ECVF_SetByConsole);
		AcDungeonMode::ApplyPreset(AcDungeonMode::BrightPreset(),
			AcDungeonMode::EffectiveMode(UMattekarPlayerSettings::Get()->GetDungeonMode()));
	};

	// ac.DungeonMode forces a mode over the player setting; -1 hands it back.
	Override.Set(-1, ECVF_SetByConsole);
	TestTrue(TEXT("-1 follows a Bright player"), AcDungeonMode::EffectiveMode(EAcDungeonMode::Bright) == EAcDungeonMode::Bright);
	TestTrue(TEXT("-1 follows a Moody player"), AcDungeonMode::EffectiveMode(EAcDungeonMode::Moody) == EAcDungeonMode::Moody);
	Override.Set(1, ECVF_SetByConsole);
	TestTrue(TEXT("1 forces Bright"), AcDungeonMode::EffectiveMode(EAcDungeonMode::Moody) == EAcDungeonMode::Bright);
	Override.Set(0, ECVF_SetByConsole);
	TestTrue(TEXT("0 forces Moody"), AcDungeonMode::EffectiveMode(EAcDungeonMode::Bright) == EAcDungeonMode::Moody);

	// Bright lifts dungeon exposure while leaving surface exposure untouched.
	AcDungeonMode::ApplyPreset(AcDungeonMode::BrightPreset(), EAcDungeonMode::Moody);
	FPostProcessSettings SurfaceMoody;
	FPostProcessSettings DungeonMoody;
	AcSceneExposure::ApplyWorld(SurfaceMoody, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	AcSceneExposure::ApplyWorld(DungeonMoody, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);

	const float MoodyAmbient = Control.GetFloat();
	const float MoodyViewerLight = ViewerLightPtr->GetFloat();
	TOptional<EAcDungeonMode> AppliedMode;
	TArray<float> AppliedValues;
	TestTrue(TEXT("the first update applies"), AcDungeonMode::Update(EAcDungeonMode::Bright, AppliedMode, AppliedValues));
	TestEqual(TEXT("Bright puts its tuning value on the control"), Control.GetFloat(), Tuning.GetFloat());
	TestEqual(TEXT("Bright sets the dungeon retail light override"), RetailLightPtr->GetFloat(), RetailLightTuningPtr->GetFloat());
	TestEqual(TEXT("Bright sets the dungeon viewer light"), ViewerLightPtr->GetFloat(), ViewerLightTuningPtr->GetFloat());
	TestTrue(TEXT("Bright strengthens the viewer light over Moody"), ViewerLightPtr->GetFloat() > MoodyViewerLight);

	FPostProcessSettings SurfaceBright;
	FPostProcessSettings DungeonBright;
	AcSceneExposure::ApplyWorld(SurfaceBright, true, EAcExposureZone::Surface, -5.6f, 0.0f, 0.0f);
	AcSceneExposure::ApplyWorld(DungeonBright, true, EAcExposureZone::Dungeon, -5.6f, 0.0f, 0.0f);
	TestNearlyEqual(TEXT("Bright leaves surface exposure bias unchanged"), SurfaceBright.AutoExposureBias, SurfaceMoody.AutoExposureBias);
	TestNearlyEqual(TEXT("Bright leaves surface dark bound unchanged"), SurfaceBright.AutoExposureMinBrightness, SurfaceMoody.AutoExposureMinBrightness);
	TestNearlyEqual(TEXT("Bright leaves surface bright bound unchanged"), SurfaceBright.AutoExposureMaxBrightness, SurfaceMoody.AutoExposureMaxBrightness);
	TestTrue(TEXT("Bright lifts dungeon exposure bias"), DungeonBright.AutoExposureBias > DungeonMoody.AutoExposureBias);

	TestFalse(TEXT("an unchanged Bright does not re-apply"), AcDungeonMode::Update(EAcDungeonMode::Bright, AppliedMode, AppliedValues));
	Tuning.Set(72.0f, ECVF_SetByConsole);
	TestTrue(TEXT("a tuning change re-applies Bright"), AcDungeonMode::Update(EAcDungeonMode::Bright, AppliedMode, AppliedValues));
	TestEqual(TEXT("and the control follows it"), Control.GetFloat(), 72.0f);
	TestTrue(TEXT("Moody applies"), AcDungeonMode::Update(EAcDungeonMode::Moody, AppliedMode, AppliedValues));
	TestEqual(TEXT("Moody leaves the control on its own value"), Control.GetFloat(), MoodyAmbient);
	Tuning.Set(75.0f, ECVF_SetByConsole);
	TestFalse(TEXT("a tuning change in Moody does not re-apply"), AcDungeonMode::Update(EAcDungeonMode::Moody, AppliedMode, AppliedValues));
	TestEqual(TEXT("and Moody's control is untouched"), Control.GetFloat(), MoodyAmbient);
	Tuning.Set(std::numeric_limits<float>::quiet_NaN(), ECVF_SetByConsole);
	AcDungeonMode::Update(EAcDungeonMode::Bright, AppliedMode, AppliedValues);
	TestFalse(TEXT("a NaN tuning value does not re-apply every frame"), AcDungeonMode::Update(EAcDungeonMode::Bright, AppliedMode, AppliedValues));
	TestTrue(TEXT("and the control gets a finite value"), FMath::IsFinite(Control.GetFloat()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonModeTableTest,
	"Mattekar.Lighting.DungeonMode.EveryPresetRowIsARegisteredCVar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonModeTableTest::RunTest(const FString&)
{
	TSet<FString> Seen;
	for (const AcDungeonMode::FPresetValue& Value : AcDungeonMode::BrightPreset())
	{
		// A renamed dungeon cvar would silently drop out of Bright.
		TestNotNull(FString::Printf(TEXT("%s is registered"), Value.Name),
			IConsoleManager::Get().FindConsoleVariable(Value.Name));
		bool bAlreadySeen = false;
		Seen.Add(Value.Name, &bAlreadySeen);
		TestFalse(FString::Printf(TEXT("%s is listed once"), Value.Name), bAlreadySeen);
	}
	TestTrue(TEXT("Bright moves the dungeon controls"), Seen.Num() >= 8);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonModeCaptureIsolationTest,
	"Mattekar.Lighting.DungeonMode.CapturesIsolateShadowGrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonModeCaptureIsolationTest::RunTest(const FString&)
{
	// Both portal space and the character preview render inside the same world as the unbound
	// ExposureGradeVolume, so they must pin neutral shadow-grade and local-exposure overrides to
	// stay unaffected by Dungeon/Night Bright's ac.DungeonLocalExposureShadowScale and shadow gamma.
	auto VerifyNeutral = [this](const TCHAR* Label, const FPostProcessSettings& Settings)
	{
		TestTrue(FString::Printf(TEXT("%s overrides ColorGammaShadows"), Label), Settings.bOverride_ColorGammaShadows != 0);
		TestNearlyEqual(FString::Printf(TEXT("%s pins neutral ColorGammaShadows"), Label),
			static_cast<float>(Settings.ColorGammaShadows.X), 1.0f);
		TestTrue(FString::Printf(TEXT("%s overrides ColorCorrectionShadowsMax"), Label),
			Settings.bOverride_ColorCorrectionShadowsMax != 0);
		TestNearlyEqual(FString::Printf(TEXT("%s pins neutral ColorCorrectionShadowsMax"), Label),
			Settings.ColorCorrectionShadowsMax, 0.09f);
		TestTrue(FString::Printf(TEXT("%s overrides LocalExposureShadowContrastScale"), Label),
			Settings.bOverride_LocalExposureShadowContrastScale != 0);
		TestNearlyEqual(FString::Printf(TEXT("%s pins neutral LocalExposureShadowContrastScale"), Label),
			Settings.LocalExposureShadowContrastScale, 1.0f);
		TestTrue(FString::Printf(TEXT("%s overrides LocalExposureHighlightContrastScale"), Label),
			Settings.bOverride_LocalExposureHighlightContrastScale != 0);
		TestNearlyEqual(FString::Printf(TEXT("%s pins neutral LocalExposureHighlightContrastScale"), Label),
			Settings.LocalExposureHighlightContrastScale, 1.0f);
	};

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>();
	if (!TestNotNull(TEXT("portal rig"), Rig) || !TestNotNull(TEXT("portal capture"), Rig->Capture.Get()))
	{
		return false;
	}
	VerifyNeutral(TEXT("portal rig"), Rig->Capture->PostProcessSettings);

	TStrongObjectPtr<USceneCaptureComponent2D> Preview(NewObject<USceneCaptureComponent2D>(GetTransientPackage()));
	AcCharacterPreview::ConfigureCapture(*Preview);
	VerifyNeutral(TEXT("character preview"), Preview->PostProcessSettings);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
