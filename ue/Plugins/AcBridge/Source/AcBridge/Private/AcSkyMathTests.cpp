// The Remastered sky's shooting stars (issue #1832): every generated path stays in the visible sky
// and within its authored length, fireballs arrive at their configured rate, and the Poisson wait
// stays inside its clamps -- so the sky is never busy and never silent for a whole night.

#include "Util/AcSkyMath.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSkyMeteorPathTest, "AcBridge.Sky.MeteorPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSkyMeteorPathTest::RunTest(const FString&)
{
	FRandomStream Random(1832);
	const float MinEndSine = FMath::Sin(FMath::DegreesToRadians(4.0f)) - 1e-3f;
	int32 Fireballs = 0;
	bool bAllInSky = true;
	bool bAllLengthsBounded = true;
	constexpr int32 Samples = 4000;
	for (int32 Index = 0; Index < Samples; ++Index)
	{
		const AcSkyMath::FAcMeteorPath Path = AcSkyMath::MakeMeteorPath(Random, 0.07f);
		Fireballs += Path.bFireball ? 1 : 0;
		const float StartElevation = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Path.Start.Z, -1.0, 1.0)));
		bAllInSky &= StartElevation >= 24.9f && StartElevation <= 70.1f && Path.End.Z >= MinEndSine;
		const float Length = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Path.Start | Path.End, -1.0, 1.0)));
		bAllLengthsBounded &= Length > 0.0f && Length <= (Path.bFireball ? 40.1f : 18.1f);
		bAllLengthsBounded &= Path.bFireball ? Path.TrainSeconds > 0.0f : Path.TrainSeconds == 0.0f;
	}
	TestTrue(TEXT("every shooting star starts 25..70 deg up and ends above 4 deg"), bAllInSky);
	TestTrue(TEXT("paths stay within their authored lengths; only fireballs leave a train"), bAllLengthsBounded);
	const float FireballRate = static_cast<float>(Fireballs) / Samples;
	TestTrue(FString::Printf(TEXT("fireballs arrive near their 7%% chance (got %.3f)"), FireballRate),
		FireballRate > 0.05f && FireballRate < 0.09f);

	bool bDelaysClamped = true;
	double Total = 0.0;
	for (int32 Index = 0; Index < Samples; ++Index)
	{
		const float Delay = AcSkyMath::NextMeteorDelaySeconds(Random, 90.0f);
		bDelaysClamped &= Delay >= 90.0f * 0.15f - 1e-3f && Delay <= 90.0f * 4.0f + 1e-3f;
		Total += Delay;
	}
	TestTrue(TEXT("waits stay inside their clamps"), bDelaysClamped);
	const double Mean = Total / Samples;
	TestTrue(FString::Printf(TEXT("the mean wait stays near the configured 90 s (got %.1f)"), Mean),
		Mean > 75.0 && Mean < 105.0);
	return true;
}

#endif
