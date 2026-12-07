#include "MattekarSettingsRenditionCause.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	// Every case changes a value away from whatever the baseline holds, so the
	// mapping is exercised no matter which tier a fresh profile defaults to.
	template <typename EnumType>
	EnumType AcDifferentEnumValue(EnumType Value)
	{
		return static_cast<EnumType>(static_cast<uint8>(Value) == 0 ? 1 : 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsRenditionCauseTest,
	"Mattekar.Rendition.P1C.SettingsCauseMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsRenditionCauseTest::RunTest(const FString&)
{
	FMattekarLocalSettingsValues Local;
	FMattekarEngineSettingsValues Engine;
	TestEqual(TEXT("unchanged settings map to no cause"),
		static_cast<uint8>(AcClassifyRenditionCause(Local, Local, Engine, Engine)),
		static_cast<uint8>(EMattekarRenditionCause::None));

	struct FRenditionChildCase
	{
		const TCHAR* Name;
		EMattekarRendition FMattekarRenditionSelection::* Child;
	};
	const FRenditionChildCase RenditionChildCases[] = {
		{TEXT("world art"), &FMattekarRenditionSelection::WorldArt},
		{TEXT("characters"), &FMattekarRenditionSelection::Characters},
		{TEXT("animation"), &FMattekarRenditionSelection::Animation},
		{TEXT("effects"), &FMattekarRenditionSelection::Effects},
		{TEXT("interface art"), &FMattekarRenditionSelection::InterfaceArt},
		{TEXT("audio sources"), &FMattekarRenditionSelection::AudioSources},
		{TEXT("environment"), &FMattekarRenditionSelection::Environment},
		{TEXT("water"), &FMattekarRenditionSelection::Water},
	};
	FMattekarLocalSettingsValues ChangedLocal;
	for (const FRenditionChildCase& ChildCase : RenditionChildCases)
	{
		ChangedLocal = Local;
		EMattekarRendition& Child = ChangedLocal.Renditions.*ChildCase.Child;
		Child = AcDifferentEnumValue(Child);
		TestEqual(FString::Printf(
			TEXT("%s rendition child maps to rendition cause only"), ChildCase.Name),
			static_cast<uint8>(
				AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine)),
			static_cast<uint8>(EMattekarRenditionCause::Rendition));
	}

	ChangedLocal = Local;
	ChangedLocal.WeatherQuality = AcDifferentEnumValue(Local.WeatherQuality);
	TestTrue(TEXT("weather quality maps to quality cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
		EMattekarRenditionCause::Quality));

	ChangedLocal = Local;
	ChangedLocal.BiomeDressingQuality = AcDifferentEnumValue(Local.BiomeDressingQuality);
	TestTrue(TEXT("biome dressing quality maps to quality cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
		EMattekarRenditionCause::Quality));

	ChangedLocal = Local;
	ChangedLocal.WaterQuality = AcDifferentEnumValue(Local.WaterQuality);
	TestTrue(TEXT("water quality maps to quality cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
		EMattekarRenditionCause::Quality));

	ChangedLocal = Local;
	ChangedLocal.bSurfaceDetailEnabled = !Local.bSurfaceDetailEnabled;
	TestTrue(TEXT("Surface Detail maps to quality cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
		EMattekarRenditionCause::Quality));

	FMattekarEngineSettingsValues ChangedEngine = Engine;
	ChangedEngine.TextureQuality = Engine.TextureQuality == 0 ? 1 : 0;
	TestTrue(TEXT("graphics scalability maps to quality cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, Local, Engine, ChangedEngine),
		EMattekarRenditionCause::Quality));

	ChangedLocal = Local;
	ChangedLocal.bReduceEnvironmentalMotion = !Local.bReduceEnvironmentalMotion;
	TestTrue(TEXT("environmental motion maps to accessibility cause"), EnumHasAnyFlags(
		AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
		EMattekarRenditionCause::Accessibility));

	struct FAccessibilityCase
	{
		const TCHAR* Name;
		TFunction<void(FMattekarLocalSettingsValues&)> Mutate;
	};
	const FAccessibilityCase AccessibilityCases[] = {
		{TEXT("lightning flashes"), [](FMattekarLocalSettingsValues& V)
			{ V.bReduceLightningFlashes = !V.bReduceLightningFlashes; }},
		{TEXT("high contrast"), [](FMattekarLocalSettingsValues& V)
			{ V.bHighContrastUi = !V.bHighContrastUi; }},
		{TEXT("text scale"), [](FMattekarLocalSettingsValues& V)
			{ V.TextScale += 0.25f; }},
		{TEXT("cursor size"), [](FMattekarLocalSettingsValues& V)
			{ V.CursorSizePercent += 25; }},
		{TEXT("mono downmix"), [](FMattekarLocalSettingsValues& V)
			{ V.bMonoDownmix = !V.bMonoDownmix; }},
		{TEXT("reduced dynamics"), [](FMattekarLocalSettingsValues& V)
			{ V.bReducedDynamics = !V.bReducedDynamics; }},
	};
	for (const FAccessibilityCase& AccessibilityCase : AccessibilityCases)
	{
		ChangedLocal = Local;
		AccessibilityCase.Mutate(ChangedLocal);
		TestTrue(AccessibilityCase.Name, EnumHasAnyFlags(
			AcClassifyRenditionCause(Local, ChangedLocal, Engine, Engine),
			EMattekarRenditionCause::Accessibility));
	}
	return true;
}

#endif
