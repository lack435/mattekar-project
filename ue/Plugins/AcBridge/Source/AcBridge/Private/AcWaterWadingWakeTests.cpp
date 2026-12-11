#include "AcWaterWadingWake.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	// A body with its feet DepthCm under a waterline at Z 1000, at X along the +X axis. The wake
	// derives its speed from how X moves between samples.
	FAcWaterWadingSampleV1 Wade(double Clock, float DepthCm, double X)
	{
		FAcWaterWadingSampleV1 Sample;
		Sample.bBodyValid = true;
		Sample.BodyAbsoluteCm = FVector(X, 0.0, 1000.0 - DepthCm);
		Sample.RadiusCm = 35.0f;
		Sample.bWaterlineValid = true;
		Sample.WaterlineAbsoluteCm = 1000.0f;
		Sample.ClockSeconds = Clock;
		Sample.Dt = 1.0f / 60.0f;
		return Sample;
	}

	int32 LiveCrumbs(const FAcWaterWadingWakeV1& Wake, double Clock)
	{
		int32 Count = 0;
		for (const FAcWaterWakeCrumbV1& Crumb : Wake.GetCrumbs())
		{
			Count += (Crumb.Strength > 0.0f &&
				Clock - Crumb.BirthClockSeconds < FAcWaterWadingWakeV1::CrumbLifeSeconds) ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWaterWadingWakeTest,
	"Mattekar.Water.WadingWake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWaterWadingWakeTest::RunTest(const FString&)
{
	using FWake = FAcWaterWadingWakeV1;
	TestEqual(TEXT("dry-edge water below threshold stays off"), FWake::ResolveDepth01(2.0f), 0.0f);
	const float Ankle = FWake::ResolveDepth01(10.0f);
	TestEqual(TEXT("waist-deep saturates"), FWake::ResolveDepth01(85.0f), 1.0f);
	const float Knee = FWake::ResolveDepth01(45.0f);
	TestTrue(TEXT("ankle-deep gently enters the shallow wake ramp"), Ankle > 0.0f && Ankle < Knee);
	TestTrue(TEXT("knee-deep ramps between ankle and waist"), Knee > Ankle && Knee < 1.0f);
	TestEqual(TEXT("standing still churns nothing"), FWake::ResolveTargetIntensity(1.0f, 0.0f), 0.0f);
	TestEqual(TEXT("a dry body churns nothing"), FWake::ResolveTargetIntensity(0.0f, 330.0f), 0.0f);
	const float Run = FWake::ResolveTargetIntensity(1.0f, 330.0f);
	const float Walk = FWake::ResolveTargetIntensity(1.0f, 110.0f);
	TestEqual(TEXT("a waist-deep run is the full churn"), Run, 1.0f);
	TestTrue(TEXT("a walk churns less than a run"), Walk > 0.0f && Walk < Run);

	// A waist-deep run for one second: the churn builds, the heading follows travel, and the
	// path fills with crumbs at the moving cadence, each where the body was.
	FWake Wake;
	double Clock = 100.0;
	for (int32 Frame = 0; Frame <= 60; ++Frame, Clock += 1.0 / 60.0)
	{
		Wake.Update(Wade(Clock, 90.0f, 330.0 * (Clock - 100.0)));
	}
	TestTrue(TEXT("a waist-deep run is wading"), Wake.IsWading());
	TestEqual(TEXT("the depth is the waterline above the feet"), Wake.GetDepthCm(), 90.0f);
	TestTrue(TEXT("the churn has built up"), Wake.GetIntensity() > 0.9f);
	TestTrue(TEXT("the heading follows travel"), Wake.GetHeading().Equals(FVector2D(1.0, 0.0), 1e-4));
	TestEqual(TEXT("the wake sits on the waterline"), Wake.GetSurfaceAbsoluteCm().Z, 1000.0);
	const int32 Moving = LiveCrumbs(Wake, Clock);
	// One at the start, then one per interval (frame-quantised, so allow one either way).
	const int32 Expected = 1 + FMath::RoundToInt32(1.0 / (FWake::CrumbLifeSeconds / FWake::CrumbCount));
	TestTrue(TEXT("a crumb every CrumbLife/CrumbCount seconds"), FMath::Abs(Moving - Expected) <= 1);
	double LastX = -1.0;
	bool bAlongPath = true;
	for (const FAcWaterWakeCrumbV1& Crumb : Wake.GetCrumbs())
	{
		if (Crumb.Strength <= 0.0f) { continue; }
		const double ExpectedX = 330.0 * (Crumb.BirthClockSeconds - 100.0);
		bAlongPath &= FMath::IsNearlyEqual(Crumb.AbsoluteXY.X, ExpectedX, 1.0) && Crumb.AbsoluteXY.X > LastX;
		LastX = Crumb.AbsoluteXY.X;
	}
	TestTrue(TEXT("crumbs lie along the path in order"), bAlongPath);
	float NewestSpeed = 0.0f;
	double NewestBirth = -1.0;
	for (const FAcWaterWakeCrumbV1& Crumb : Wake.GetCrumbs())
	{
		if (Crumb.Strength > 0.0f && Crumb.BirthClockSeconds > NewestBirth)
		{
			NewestBirth = Crumb.BirthClockSeconds;
			NewestSpeed = Crumb.SpeedCmPerSecond;
		}
	}
	TestTrue(TEXT("a crumb remembers how fast the body was going (it sizes the wake)"),
		FMath::IsNearlyEqual(NewestSpeed, 330.0f, 20.0f));

	// Running on for longer than a crumb lives: the ring buffer never holds a live crumb past
	// its life, so a recycled slot has always finished drawing.
	for (int32 Frame = 0; Frame < 300; ++Frame, Clock += 1.0 / 60.0)
	{
		Wake.Update(Wade(Clock, 90.0f, 330.0 * (Clock - 100.0)));
	}
	const double StopX = 330.0 * (Clock - 100.0);
	TestTrue(TEXT("every slot is in use while running"), LiveCrumbs(Wake, Clock) >= FWake::CrumbCount - 1);

	// Standing still in the water: the churn dies away and a gentle ring comes now and then.
	float ReachSpeedAfterStop = 0.0f;
	for (int32 Frame = 0; Frame < 600; ++Frame, Clock += 1.0 / 60.0)
	{
		Wake.Update(Wade(Clock, 90.0f, StopX));
		if (Frame == 60)
		{
			ReachSpeedAfterStop = Wake.GetMaxLiveSpeedCmPerSecond(Clock);
		}
	}
	// The run's crumbs are still alive a second after stopping: the wake must still reach as
	// far as a run's rings and trail spread, or the shader clips them before they fade.
	TestTrue(TEXT("a stop keeps the run's reach while its crumbs live"),
		ReachSpeedAfterStop > 300.0f);
	TestTrue(TEXT("the reach relaxes once the run's crumbs are gone"),
		Wake.GetMaxLiveSpeedCmPerSecond(Clock) < 50.0f);
	TestEqual(TEXT("standing churns nothing"), Wake.GetIntensity(), 0.0f);
	TestTrue(TEXT("standing leaves a gentle ring"), LiveCrumbs(Wake, Clock) == 1 ||
		LiveCrumbs(Wake, Clock) == 2);
	TestTrue(TEXT("the wake is still drawn while a ring lives"), Wake.IsActive(Clock) ==
		(LiveCrumbs(Wake, Clock) > 0));

	// Out onto dry ground: no new crumbs, and once the last ring is done nothing is drawn.
	FAcWaterWadingSampleV1 Dry = Wade(Clock, 0.0f, StopX);
	Dry.bWaterlineValid = false;
	for (int32 Frame = 0; Frame < 180; ++Frame, Clock += 1.0 / 60.0)
	{
		Dry.ClockSeconds = Clock;
		Wake.Update(Dry);
	}
	TestFalse(TEXT("dry ground is not wading"), Wake.IsWading());
	TestEqual(TEXT("dry ground drops no crumbs"), LiveCrumbs(Wake, Clock), 0);
	TestFalse(TEXT("nothing is drawn once the churn and rings are done"), Wake.IsActive(Clock));

	// The water clock restarts with the weather: old crumbs must not linger as unborn.
	Wake.Update(Wade(Clock, 90.0f, StopX));
	TestTrue(TEXT("wading again drops a crumb"), LiveCrumbs(Wake, Clock) == 1);
	Wake.Update(Wade(1.0, 90.0f, StopX));
	int32 Unborn = 0;
	for (const FAcWaterWakeCrumbV1& Crumb : Wake.GetCrumbs())
	{
		Unborn += (Crumb.Strength > 0.0f && Crumb.BirthClockSeconds > 1.0) ? 1 : 0;
	}
	TestEqual(TEXT("a clock restart clears the old crumbs"), Unborn, 0);

	// A brief dropout of the body holds the depth; a longer one lets it go.
	Wake.Reset();
	Clock = 50.0;
	Wake.Update(Wade(Clock, 60.0f, 0.0));
	FAcWaterWadingSampleV1 Gone;
	Gone.ClockSeconds = Clock + 0.1;
	Gone.Dt = 0.1f;
	Wake.Update(Gone);
	TestTrue(TEXT("a one-frame dropout keeps wading"), Wake.IsWading());
	Gone.ClockSeconds = Clock + 1.0;
	Wake.Update(Gone);
	TestFalse(TEXT("a long absence is the player gone"), Wake.IsWading());

	// The mirrored position steps at the client's rate, not every rendered frame: a run that
	// only moves every third frame must still read as a steady run, not stutter to a stop.
	Wake.Reset();
	Clock = 200.0;
	double SteppedX = 0.0;
	float MinSpeed = TNumericLimits<float>::Max();
	const int32 SteppedFrames = FMath::CeilToInt32(FWake::CrumbLifeSeconds * 90.0f);
	for (int32 Frame = 0; Frame < SteppedFrames; ++Frame, Clock += 1.0 / 90.0)
	{
		if (Frame % 3 == 0)
		{
			SteppedX = 330.0 * (Clock - 200.0);
		}
		FAcWaterWadingSampleV1 Stepped = Wade(Clock, 90.0f, SteppedX);
		Stepped.Dt = 1.0f / 90.0f;
		Wake.Update(Stepped);
		if (Frame > 60)
		{
			MinSpeed = FMath::Min(MinSpeed, Wake.GetSpeedCmPerSecond());
		}
	}
	TestTrue(TEXT("a stepped run reads as a steady run"), MinSpeed > 200.0f);
	TestTrue(TEXT("a stepped run keeps dropping crumbs"),
		LiveCrumbs(Wake, Clock) >= FWake::CrumbCount - 1);
	return true;
}

#endif
