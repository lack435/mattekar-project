#include "CoreMinimal.h"
#include <cmath>
#include "AcClimateGust.ush"
#include "AcSnowWeather.ush"
#include "Util/AcPrecipitationCycle.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcWeatherMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClimateGustTest, "AcBridge.Weather.ClimateGust",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcClimateGustTest::RunTest(const FString& Parameters)
{
	float MinSpeed = 1000;
	float MaxSpeed = -1000;
	for (float Strength : {0.0f, 0.35f, 1.0f})
	{
		for (int32 Index = 0; Index < 300; ++Index)
		{
			const float Time = Index * 0.02f;
			const float Offset = AcClimateGustDisplacement(1200, -500, Time, Strength, false);
			const float Side = AcClimateGustDisplacement(1200, -500, Time, Strength, true);
			TestTrue(TEXT("Offset remains bounded even for long-lived particles"),
				FMath::Abs(Offset) <= 1.125f * Strength && FMath::Abs(Side) <= 0.4f * Strength);
			if (Strength == 0.0f) { TestEqual(TEXT("No gust displacement in calm"), Offset + Side, 0.0f); }
			if (Strength == 0.35f)
			{
				const float Speed = 130 * (AcClimateGustDisplacement(1200, -500, Time + 0.001f, Strength, false) - Offset) / 0.001f;
				MinSpeed = FMath::Min(MinSpeed, Speed);
				MaxSpeed = FMath::Max(MaxSpeed, Speed);
			}
		}
	}
	TestTrue(TEXT("Light breeze has readable surges and lulls"), MaxSpeed - MinSpeed > 150.0f);
	TestTrue(TEXT("Gust travels with the shared 36 m / 3 s breeze front"),
		FMath::IsNearlyEqual(AcClimateGustDisplacement(1200, -500, 1, 0.35f, false),
			AcClimateGustDisplacement(4800, -500, 4, 0.35f, false), 0.0001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSnowFlowTest, "AcBridge.Weather.SnowFlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSnowFlowTest::RunTest(const FString& Parameters)
{
	for (float Strength : {0.0f, 0.35f, 0.9f, 1.0f})
	{
		for (int32 Index = 0; Index < 1200; ++Index)
		{
			const float Time = Index * 0.02f;
			// Include slower drag-aged flakes and the authored speed variation.
			const float VelocityScale = Index % 3 == 0 ? 0.45f : (Index % 3 == 1 ? 1.0f : 1.3f);
			const float Speed = 700.0f * Strength * VelocityScale;
			const float Along = 12345.0f + Speed * Time;
			const float Offset = AcSnowGustDisplacement(Along, -5432, Time, Strength, false);
			const float Side = AcSnowGustDisplacement(Along, -5432, Time, Strength, true);
			const float Pressure = AcWindSnowDrive(Along, -5432, Time);
			TestTrue(TEXT("Snow foliage pressure stays downwind"), Pressure >= 0.3039f && Pressure <= 1.1361f);
			// A stationary plant feels the same front that accelerates passing snow.
			const float Derivative = (AcSnowGustDisplacement(Along, -5432, Time + 0.01f, 1.0f, false) -
				AcSnowGustDisplacement(Along, -5432, Time - 0.01f, 1.0f, false)) / 0.02f;
			TestTrue(TEXT("Foliage pressure tracks the snow velocity swell"),
				FMath::Abs(Pressure - (0.72f + 0.32f * Derivative / 0.7853982f)) < 0.001f);
			TestTrue(TEXT("Snow swells and crosswind eddies stay bounded"),
				FMath::Abs(Offset) <= 1.15f * Strength + 0.0001f && FMath::Abs(Side) <= 0.45f * Strength + 0.0001f);
			if (Strength == 0.0f)
			{
				TestEqual(TEXT("Calm has no snow gust displacement"), Offset + Side, 0.0f);
			}
			else
			{
				const float Next = AcSnowGustDisplacement(Along + Speed * 0.01f, -5432, Time + 0.01f, Strength, false);
				TestTrue(TEXT("Snow gust modulation preserves forward travel"), Speed + 300.0f * (Next - Offset) / 0.01f > 0.0f);
			}
		}
	}
	TestTrue(TEXT("Snow has no storm-threshold discontinuity"),
		FMath::Abs(AcSnowGustDisplacement(12345, -5432, 7, 0.8999f, false) -
			AcSnowGustDisplacement(12345, -5432, 7, 0.9001f, false)) < 0.001f);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSnowWeatherLevelsTest, "AcBridge.Weather.SnowLevels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSnowWeatherLevelsTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Clear weather has no minimum snowfall"), AcSnowIntensity(0.0f, false), 0.0f);
	TestTrue(TEXT("Ordinary precipitation resolves light snow"), AcSnowIntensity(0.72f, false) < 0.4f);
	TestEqual(TEXT("Storm retains full snowfall"), AcSnowIntensity(1.0f, true), 1.0f);
	TestTrue(TEXT("Light snow drifts more downward than sideways"), AcSnowWindStrength(0.4f) * 700.0f < 150.0f);
	TestTrue(TEXT("Moderate snow wind stays below the fall speed"), AcSnowWindStrength(0.6f) * 700.0f < 150.0f);
	TestEqual(TEXT("Blizzard retains full wind"), AcSnowWindStrength(1.0f), 1.0f);
	for (int32 Quality : {1, 2, 3})
	{
		for (float Intensity : {0.0f, 0.4f, 0.6f, 0.6933f, 0.6935f, 0.8735f, 0.8737f, 1.0f})
		{
			float Total = 0.0f;
			for (int32 Layer = 0; Layer < Quality; ++Layer)
			{
				Total += AcSnowLayerDensity(Intensity, Quality, Layer);
			}
			TestTrue(TEXT("Density is continuous across layer boundaries and quality tiers"),
				FMath::IsNearlyEqual(Total / Quality, Intensity * Intensity * Intensity));
		}
	}
	float Visible = 0.0f;
	for (int32 Index = 0; Index <= 1000; ++Index)
	{
		const float Random = Index / 1000.0f;
		TestEqual(TEXT("Clear hides all random ranks"), AcSnowFlakeVisibility(Random, 0.0f), 0.0f);
		TestEqual(TEXT("Blizzard retains all random ranks"), AcSnowFlakeVisibility(Random, 1.0f), 1.0f);
		Visible += AcSnowFlakeVisibility(Random, 0.2f);
	}
	TestTrue(TEXT("Thinning leaves sparse opaque flakes rather than a uniformly faint field"),
		Visible > 180.0f && Visible < 210.0f);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrecipitationCycleTest, "AcBridge.Weather.PrecipitationCycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrecipitationCycleTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Light plateau"), AcPrecipitationCycle::Sample(800, true).Light, 1.0f);
	TestEqual(TEXT("Heavy plateau"), AcPrecipitationCycle::Sample(1500, true).Heavy, 1.0f);
	TestEqual(TEXT("Invalid clock is clear"), AcPrecipitationCycle::Sample(-1, true).Light + AcPrecipitationCycle::Sample(-1, true).Heavy, 0.0f);
	for (double Time : {300.0, 1380.0, 1440.0, 1500.0, 1740.0, 1800.0})
	{
		const auto Dry = AcPrecipitationCycle::Sample(Time, false);
		TestEqual(TEXT("Retail clearing stops rain and snow even during our heavy phase"), Dry.Light + Dry.Heavy, 0.0f);
		const auto Before = AcPrecipitationCycle::Sample(Time - 0.001, true);
		const auto After = AcPrecipitationCycle::Sample(Time + 0.001, true);
		TestTrue(TEXT("Weather is continuous at every segment and cycle boundary"),
			FMath::Abs(Before.Light - After.Light) + FMath::Abs(Before.Heavy - After.Heavy) < 0.0001f);
		const auto NextCycle = AcPrecipitationCycle::Sample(Time + 1800.0, true);
		const auto Current = AcPrecipitationCycle::Sample(Time, true);
		TestEqual(TEXT("Active retail precipitation always selects an intensity"), Current.Light + Current.Heavy, 1.0f);
		TestEqual(TEXT("Travel/relaunch does not reroll the shared clock"), NextCycle.Light, Current.Light);
		TestEqual(TEXT("Heavy front uses the same clock"), NextCycle.Heavy, Current.Heavy);
	}
	TestEqual(TEXT("Minute-long intensification reaches half strength at midpoint"), AcPrecipitationCycle::Sample(1410, true).Heavy, 0.5f);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAmbientWeatherTest, "AcBridge.Weather.AmbientClimate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAmbientWeatherTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Desert overlook participates without a forced particle family"), AcClimateWeather::IsDesertWeatherArea(0x211E));
	TestFalse(TEXT("Outside the authored desert stays terrain-selected"), AcClimateWeather::IsDesertWeatherArea(0x231E));
	TestEqual(TEXT("Calm lifts no dust"), AcClimateWeather::DustIntensity(0.0f, false), 0.0f);
	TestEqual(TEXT("Breeze retains accepted dust intensity"), AcClimateWeather::DustIntensity(0.35f, false), 0.35f);
	TestEqual(TEXT("Strong dry wind reaches dust storm"), AcClimateWeather::DustIntensity(1.0f, false), 1.0f);
	TestEqual(TEXT("Rain suppresses even storm dust"), AcClimateWeather::DustIntensity(1.0f, true), 0.0f);
	TestEqual(TEXT("Quiet volcano retains ambient ash"), AcClimateWeather::AshIntensity(0.0f), 0.4f);
	TestEqual(TEXT("Activity reaches heavy ashfall"), AcClimateWeather::AshIntensity(1.0f), 1.0f);
	for (float Ambient : {0.35f, 0.4f})
	{
		TestEqual(TEXT("Ambient uses one layer at high quality"), AcClimateWeather::LayerBudget(Ambient, Ambient, 3), 1.0f);
		TestEqual(TEXT("Strong weather uses three layers"), AcClimateWeather::LayerBudget(1, Ambient, 3), 3.0f);
		TestEqual(TEXT("No intensity has no layers"), AcClimateWeather::LayerBudget(0, Ambient, 3), 0.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCloudWindStrengthTest, "AcBridge.Weather.CloudWindStrength",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCloudWindStrengthTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FCase
	{
		const TCHAR* Name;
		float RainIntensity;
		bool bStormCapable;
		float ExpectedCloud;
	};
	const FCase Cases[] = {
		{ TEXT("Dry"), 0.0f, false, 0.35f },
		{ TEXT("Light"), 0.72f, false, FMath::Lerp(0.35f, 0.65f, 0.72f) },
		{ TEXT("Heavy"), 1.0f, true, 1.0f },
	};
	for (const FCase& Case : Cases)
	{
		const float SnowIntensity = AcSnowIntensity(Case.RainIntensity, Case.bStormCapable);
		const float SnowCurve = AcSnowWindStrength(SnowIntensity);
		const AcWeatherMath::FWindStrengths NonSnow = AcWeatherMath::ResolveWindStrengths(
			Case.RainIntensity, Case.bStormCapable, SnowCurve, 0.0f, -1.0f, -1.0f);
		const AcWeatherMath::FWindStrengths MidSnow = AcWeatherMath::ResolveWindStrengths(
			Case.RainIntensity, Case.bStormCapable, SnowCurve, 0.5f, -1.0f, -1.0f);
		const AcWeatherMath::FWindStrengths FullSnow = AcWeatherMath::ResolveWindStrengths(
			Case.RainIntensity, Case.bStormCapable, SnowCurve, 1.0f, -1.0f, -1.0f);

		TestEqual(FString::Printf(TEXT("%s cloud strength without snow"), Case.Name),
			NonSnow.Cloud, Case.ExpectedCloud, 0.0001f);
		TestEqual(FString::Printf(TEXT("%s cloud strength is equal at snow blend 0 and 1"), Case.Name),
			FullSnow.Cloud, NonSnow.Cloud, 0.0001f);
		TestEqual(FString::Printf(TEXT("%s cloud strength stays unchanged mid-blend"), Case.Name),
			MidSnow.Cloud, NonSnow.Cloud, 0.0001f);
		TestEqual(FString::Printf(TEXT("%s ground wind matches cloud wind outside snow"), Case.Name),
			NonSnow.Weather, NonSnow.Cloud, 0.0001f);
		TestEqual(FString::Printf(TEXT("%s ground wind follows snow curve at blend 1"), Case.Name),
			FullSnow.Weather, SnowCurve, 0.0001f);
		TestEqual(FString::Printf(TEXT("%s ground wind blends halfway at blend 0.5"), Case.Name),
			MidSnow.Weather, FMath::Lerp(NonSnow.Weather, SnowCurve, 0.5f), 0.0001f);
	}

	// Climate overrides (ash/dust) and ForceWindStrength apply to both ground and cloud wind.
	const AcWeatherMath::FWindStrengths ClimateOverride = AcWeatherMath::ResolveWindStrengths(
		0.0f, false, AcSnowWindStrength(0.0f), 1.0f, 0.55f, -1.0f);
	TestEqual(TEXT("ClimateWindStrength applies to ground wind"), ClimateOverride.Weather, 0.55f, 0.0001f);
	TestEqual(TEXT("ClimateWindStrength applies to cloud wind"), ClimateOverride.Cloud, 0.55f, 0.0001f);

	const AcWeatherMath::FWindStrengths ForcedCalm = AcWeatherMath::ResolveWindStrengths(
		1.0f, true, AcSnowWindStrength(1.0f), 1.0f, 0.55f, 0.0f);
	TestEqual(TEXT("ForceWindStrength=0 stills ground wind"), ForcedCalm.Weather, 0.0f, 0.0001f);
	TestEqual(TEXT("ForceWindStrength=0 stills cloud wind"), ForcedCalm.Cloud, 0.0f, 0.0001f);

	const AcWeatherMath::FWindStrengths ForcedCustom = AcWeatherMath::ResolveWindStrengths(
		0.0f, false, AcSnowWindStrength(0.0f), 1.0f, -1.0f, 0.8f);
	TestEqual(TEXT("ForceWindStrength overrides ground wind"), ForcedCustom.Weather, 0.8f, 0.0001f);
	TestEqual(TEXT("ForceWindStrength overrides cloud wind"), ForcedCustom.Cloud, 0.8f, 0.0001f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCloudTravelSpeedTest, "AcBridge.Weather.CloudTravelSpeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCloudTravelSpeedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Past either end of the range too: the console takes any number.
	for (float Calm : {0.0f, 24.5f, 49.0f, 73.5f, 98.0f, 500.0f})
	{
		const auto Speed = [Calm](float Strength) { return Strength * AcWeatherMath::CloudTravelScale(Strength, Calm); };
		const float Expected = 100.0f * FMath::Clamp(Calm, AcWeatherMath::MinCalmCloudSpeedMPerSec,
			AcWeatherMath::MaxCalmCloudSpeedMPerSec);
		TestEqual(TEXT("No wind stops the clouds"), Speed(0.0f), 0.0f);
		TestEqual(TEXT("The dry breeze moves them at the calm speed"),
			Speed(AcWeatherMath::CalmCloudStrength), Expected, 1.0f);
		TestEqual(TEXT("A full storm keeps its speed"), Speed(1.0f), AcWeatherMath::StormCloudSpeedCmPerSec, 1.0f);
		for (int32 Step = 1; Step <= 100; ++Step)
		{
			TestTrue(TEXT("More wind never slows the clouds"), Speed(Step * 0.01f) > Speed((Step - 1) * 0.01f));
		}
	}
	return true;
}
#endif
