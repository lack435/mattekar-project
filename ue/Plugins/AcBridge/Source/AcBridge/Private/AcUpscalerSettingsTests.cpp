#include "AcSettingsModel.h"
#include "AcUpscalerPolicy.h"
#include "MattekarGameUserSettings.h"
#include "MattekarPlayerSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

namespace
{
	/** Every upscaler field moved off its default, so a copy that drops one shows. */
	void SetNonDefaultUpscalerFields(UMattekarPlayerSettings& Settings)
	{
		Settings.SetUpscaler(EAcUpscaler::FSR);
		Settings.SetLowLatencyMode(EAcLowLatencyMode::Boost);
		Settings.SetDlssFrameGeneration(EAcDlssFrameGeneration::X3);
		Settings.SetFsrFrameGeneration(EAcFsrFrameGeneration::On);
	}

	/** The shipped default layer's value for Key, resolved through the enum like config load. */
	template <typename TEnum>
	bool ReadShippedDefault(const FConfigFile& DefaultLayer, const TCHAR* Key, TEnum& OutValue)
	{
		FString Text;
		if (!DefaultLayer.GetString(TEXT("/Script/AcBridge.MattekarPlayerSettings"), Key, Text))
		{
			return false;
		}
		const int64 Value = StaticEnum<TEnum>()->GetValueByNameString(Text);
		if (Value == INDEX_NONE)
		{
			return false;
		}
		OutValue = static_cast<TEnum>(Value);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerSettingsValuesTest,
	"Mattekar.Upscaler.SettingsValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerSettingsValuesTest::RunTest(const FString&)
{
	// Reset restores the player-facing defaults: Auto, Low Latency On, both generators Off
	// (frame generation is opt-in because generated frames add latency, ADR 0042).
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	SetNonDefaultUpscalerFields(*Settings);
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("reset upscaler"), Settings->GetUpscaler(), EAcUpscaler::Auto);
	TestEqual(TEXT("reset low latency"), Settings->GetLowLatencyMode(), EAcLowLatencyMode::On);
	TestEqual(TEXT("reset DLSS-FG"), Settings->GetDlssFrameGeneration(), EAcDlssFrameGeneration::Off);
	TestEqual(TEXT("reset FSR-FG"), Settings->GetFsrFrameGeneration(), EAcFsrFrameGeneration::Off);

	// The shipped default layer (what a fresh profile loads) agrees with Reset, so a new
	// player and one who pressed Defaults start from the same place.
	FConfigFile DefaultLayer;
	DefaultLayer.Read(FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultMattekarUser.ini")));
	EAcUpscaler ShippedUpscaler = EAcUpscaler::TSR;
	EAcLowLatencyMode ShippedLatency = EAcLowLatencyMode::Off;
	EAcDlssFrameGeneration ShippedDlssFg = EAcDlssFrameGeneration::X4;
	EAcFsrFrameGeneration ShippedFsrFg = EAcFsrFrameGeneration::On;
	if (TestTrue(TEXT("shipped Upscaler resolves"),
		ReadShippedDefault(DefaultLayer, TEXT("Upscaler"), ShippedUpscaler)))
	{
		TestEqual(TEXT("shipped upscaler = reset"), ShippedUpscaler, Settings->GetUpscaler());
	}
	if (TestTrue(TEXT("shipped LowLatencyMode resolves"),
		ReadShippedDefault(DefaultLayer, TEXT("LowLatencyMode"), ShippedLatency)))
	{
		TestEqual(TEXT("shipped low latency = reset"), ShippedLatency, Settings->GetLowLatencyMode());
	}
	if (TestTrue(TEXT("shipped DlssFrameGeneration resolves"),
		ReadShippedDefault(DefaultLayer, TEXT("DlssFrameGeneration"), ShippedDlssFg)))
	{
		TestEqual(TEXT("shipped DLSS-FG = reset"), ShippedDlssFg, Settings->GetDlssFrameGeneration());
	}
	if (TestTrue(TEXT("shipped FsrFrameGeneration resolves"),
		ReadShippedDefault(DefaultLayer, TEXT("FsrFrameGeneration"), ShippedFsrFg)))
	{
		TestEqual(TEXT("shipped FSR-FG = reset"), ShippedFsrFg, Settings->GetFsrFrameGeneration());
	}

	// A hand-edited or future-version profile with out-of-range values repairs to the defaults.
	Settings->SetUpscaler(static_cast<EAcUpscaler>(200));
	Settings->SetLowLatencyMode(static_cast<EAcLowLatencyMode>(200));
	Settings->SetDlssFrameGeneration(static_cast<EAcDlssFrameGeneration>(200));
	Settings->SetFsrFrameGeneration(static_cast<EAcFsrFrameGeneration>(200));
	Settings->ValidateValues();
	TestEqual(TEXT("invalid upscaler repairs"), Settings->GetUpscaler(), EAcUpscaler::Auto);
	TestEqual(TEXT("invalid low latency repairs"), Settings->GetLowLatencyMode(), EAcLowLatencyMode::On);
	TestEqual(TEXT("invalid DLSS-FG repairs"), Settings->GetDlssFrameGeneration(), EAcDlssFrameGeneration::Off);
	TestEqual(TEXT("invalid FSR-FG repairs"), Settings->GetFsrFrameGeneration(), EAcFsrFrameGeneration::Off);

	// The settings transaction carries all four fields both ways...
	SetNonDefaultUpscalerFields(*Settings);
	const FMattekarLocalSettingsValues Values = FMattekarLocalSettingsValues::FromSettings(*Settings);
	TestEqual(TEXT("captured upscaler"), Values.Upscaler, EAcUpscaler::FSR);
	TestEqual(TEXT("captured low latency"), Values.LowLatencyMode, EAcLowLatencyMode::Boost);
	TestEqual(TEXT("captured DLSS-FG"), Values.DlssFrameGeneration, EAcDlssFrameGeneration::X3);
	TestEqual(TEXT("captured FSR-FG"), Values.FsrFrameGeneration, EAcFsrFrameGeneration::On);
	UMattekarPlayerSettings* Target = NewObject<UMattekarPlayerSettings>();
	Target->ResetPlayerFacingDefaults();
	Values.ApplyTo(*Target);
	TestEqual(TEXT("applied upscaler"), Target->GetUpscaler(), EAcUpscaler::FSR);
	TestEqual(TEXT("applied low latency"), Target->GetLowLatencyMode(), EAcLowLatencyMode::Boost);
	TestEqual(TEXT("applied DLSS-FG"), Target->GetDlssFrameGeneration(), EAcDlssFrameGeneration::X3);
	TestEqual(TEXT("applied FSR-FG"), Target->GetFsrFrameGeneration(), EAcFsrFrameGeneration::On);

	// ...and a change to any one of them is a change (the draft goes dirty, Apply runs).
	TestTrue(TEXT("identical values are equal"), Values.Equals(Values));
	FMattekarLocalSettingsValues Changed = Values;
	Changed.Upscaler = EAcUpscaler::DLSS;
	TestFalse(TEXT("upscaler compares"), Values.Equals(Changed));
	Changed = Values;
	Changed.LowLatencyMode = EAcLowLatencyMode::Off;
	TestFalse(TEXT("low latency compares"), Values.Equals(Changed));
	Changed = Values;
	Changed.DlssFrameGeneration = EAcDlssFrameGeneration::X2;
	TestFalse(TEXT("DLSS-FG compares"), Values.Equals(Changed));
	Changed = Values;
	Changed.FsrFrameGeneration = EAcFsrFrameGeneration::Off;
	TestFalse(TEXT("FSR-FG compares"), Values.Equals(Changed));

	// The fields are additive to schema v7: a presentation-profile batch leaves them alone.
	TestTrue(TEXT("named profile applies"),
		Settings->ApplyNamedPresentationProfile(EMattekarPresentationProfile::Classic));
	TestEqual(TEXT("profile keeps upscaler"), Settings->GetUpscaler(), EAcUpscaler::FSR);
	TestEqual(TEXT("profile keeps low latency"), Settings->GetLowLatencyMode(), EAcLowLatencyMode::Boost);
	TestEqual(TEXT("profile keeps DLSS-FG"), Settings->GetDlssFrameGeneration(), EAcDlssFrameGeneration::X3);
	TestEqual(TEXT("profile keeps FSR-FG"), Settings->GetFsrFrameGeneration(), EAcFsrFrameGeneration::On);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerOverallPresetScaleTest,
	"Mattekar.Upscaler.OverallPresetScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerOverallPresetScaleTest::RunTest(const FString&)
{
	using AcUpscalerPolicy::TierResolutionPercent;
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues());

	// An Overall Quality tier moves the resolution scale to the fraction the upscaler that
	// will run asks for: the vendor row when Auto resolves to DLSS or FSR, the engine's row
	// under TSR (ADR 0042). The model resolves Auto with the machine facts it was given.
	struct FCase { bool bDlss; bool bFsr; EAcUpscaler Upscaler; bool bVendor; const TCHAR* Name; };
	const FCase Cases[] = {
		{true, false, EAcUpscaler::Auto, true, TEXT("Auto on a DLSS machine")},
		{false, true, EAcUpscaler::Auto, true, TEXT("Auto on an FSR machine")},
		{false, false, EAcUpscaler::Auto, false, TEXT("Auto with no vendor")},
		{true, true, EAcUpscaler::TSR, false, TEXT("explicit TSR on a vendor machine")},
	};
	for (const FCase& Case : Cases)
	{
		Model->SetUpscalerSupport(Case.bDlss, Case.bFsr);
		Model->EditDraft().Upscaler = Case.Upscaler;
		TestEqual(FString::Printf(TEXT("%s: vendor resolution"), Case.Name),
			Model->DraftUsesVendorUpscaler(), Case.bVendor);
		for (int32 Tier = 0; Tier <= 3; ++Tier)
		{
			Model->SetDraftOverallPreset(Tier);
			TestEqual(FString::Printf(TEXT("%s: tier %d scale"), Case.Name, Tier),
				Model->GetDraftEngine().ResolutionScale,
				MattekarResolutionScale::Normalize(TierResolutionPercent(Tier, Case.bVendor)));
			TestEqual(FString::Printf(TEXT("%s: tier %d reads back"), Case.Name, Tier),
				Model->GetDraftOverallPreset(), Tier);
		}
	}

	// The scale is a free override afterwards: moving the slider does not report Custom.
	Model->SetUpscalerSupport(true, false);
	Model->EditDraft().Upscaler = EAcUpscaler::Auto;
	Model->SetDraftOverallPreset(1);
	Model->EditDraftEngine().ResolutionScale = 91.0f;
	Model->RefreshDirty();
	TestEqual(TEXT("slider override keeps the tier"), Model->GetDraftOverallPreset(), 1);
	return true;
}

#endif
