#include "AcLandingEase.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLandingEaseTest,
	"Mattekar.Mirror.LandingEase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The landing at the 9AB2 cliff bottom (#7283), as Smooth Own Movement draws it (cm/s): the player falls at
// (1486, 0, -3800), the touchdown and bounce throw it at (4610, 661, -2141) for one 34 ms sim step, then it coasts
// at run speed.
static FVector CliffLanding(double Time)
{
	constexpr double Kick = 1.0;
	constexpr double Coast = Kick + 0.034;
	const FVector Fall(1486.0, 0.0, -3800.0);
	const FVector Bounce(4610.0, 661.0, -2141.0);
	const FVector Run(1486.0, 0.0, -16.0);
	if (Time <= Kick)
	{
		return Fall * Time;
	}
	if (Time <= Coast)
	{
		return Fall * Kick + Bounce * (Time - Kick);
	}
	return Fall * Kick + Bounce * (Coast - Kick) + Run * (Time - Coast);
}

// A fall straight down onto a slope, a 10 m/s slide down it for 0.6 s, then standing at its foot.
static FVector SlopeLanding(double Time)
{
	constexpr double Land = 1.0;
	constexpr double Stop = Land + 0.6;
	if (Time <= Land)
	{
		return FVector(0.0, 0.0, -2500.0 * Time);
	}
	const double Slide = FMath::Min(Time, Stop) - Land;
	return FVector(1000.0 * Slide, 0.0, -2500.0 * Land - 700.0 * Slide);
}

struct FEaseRun
{
	double PathPeakSpeed = 0.0;
	double DrawnPeakSpeed = 0.0;
	double PathPeakJolt = 0.0;
	double DrawnPeakJolt = 0.0;
	double WorstOffset = 0.0;
	double WorstHeightError = 0.0;
	// How far a frame's drawn speed went past the most the ease allows: the path's own speed, the floor speed, or
	// SpeedScale x the fastest it had drawn before (its recent speed never exceeds that).
	double WorstSpeedExcess = 0.0;
	FVector FinalOffset{FVector::ZeroVector};
};

// Draws Path at 70 frames a second for two seconds; speeds are horizontal, a jolt is the frame-to-frame change in
// horizontal velocity.
template <typename PathType>
static FEaseRun RunEase(const PathType& Path)
{
	constexpr double Frame = 1.0 / 70.0;
	const FAcLandingEaseTuning Tuning;
	FAcLandingEase Ease;
	FEaseRun Run;
	FVector PathLast = Path(0.0);
	FVector DrawnLast = PathLast;
	FVector2D PathVelocityLast{FVector2D::ZeroVector};
	FVector2D DrawnVelocityLast{FVector2D::ZeroVector};
	for (int32 Step = 0; Step <= 140; ++Step)
	{
		const double Time = Step * Frame;
		const FVector At = Path(Time);
		const FVector Drawn = Ease.Apply(At, Time, Tuning);
		if (Step > 0)
		{
			const FVector2D PathVelocity = FVector2D(At - PathLast) / Frame;
			const FVector2D DrawnVelocity = FVector2D(Drawn - DrawnLast) / Frame;
			const double Allowed = FMath::Max3(PathVelocity.Size(), Tuning.FloorSpeed,
				Tuning.SpeedScale * Run.DrawnPeakSpeed);
			Run.WorstSpeedExcess = FMath::Max(Run.WorstSpeedExcess, DrawnVelocity.Size() - Allowed);
			Run.PathPeakSpeed = FMath::Max(Run.PathPeakSpeed, PathVelocity.Size());
			Run.DrawnPeakSpeed = FMath::Max(Run.DrawnPeakSpeed, DrawnVelocity.Size());
			if (Step > 1)
			{
				Run.PathPeakJolt = FMath::Max(Run.PathPeakJolt, (PathVelocity - PathVelocityLast).Size());
				Run.DrawnPeakJolt = FMath::Max(Run.DrawnPeakJolt, (DrawnVelocity - DrawnVelocityLast).Size());
			}
			PathVelocityLast = PathVelocity;
			DrawnVelocityLast = DrawnVelocity;
		}
		Run.WorstOffset = FMath::Max(Run.WorstOffset, FVector::Dist2D(Drawn, At));
		Run.WorstHeightError = FMath::Max(Run.WorstHeightError, FMath::Abs(Drawn.Z - At.Z));
		PathLast = At;
		DrawnLast = Drawn;
	}
	Run.FinalOffset = Ease.GetOffset();
	return Run;
}

bool FAcLandingEaseTest::RunTest(const FString&)
{
	const FAcLandingEaseTuning Tuning;

	// The cliff: the one-step throw is drawn as a short glide.
	const FEaseRun Cliff = RunEase(CliffLanding);
	TestTrue(TEXT("Faithful shows the throw at three times running speed"), Cliff.PathPeakSpeed > 4500.0);
	TestTrue(TEXT("Modern draws it at under twice running speed"), Cliff.DrawnPeakSpeed < 2800.0);
	TestTrue(TEXT("Modern's sharpest jolt is a quarter of the path's"), Cliff.DrawnPeakJolt < 0.3 * Cliff.PathPeakJolt);
	TestTrue(TEXT("Modern never trails past its limit"), Cliff.WorstOffset <= Tuning.MaxOffset + 0.01);
	TestTrue(TEXT("Height always follows the path"), Cliff.WorstHeightError < 0.01);
	TestTrue(TEXT("Modern is back on the path a second after the landing"), Cliff.FinalOffset.IsZero());
	TestTrue(TEXT("Modern never moves faster than the ease allows"), Cliff.WorstSpeedExcess < 0.01);

	// A throw that turns a right angle at 40 m/s from a dead stop, so the gap limit and the speed limit disagree: the
	// speed limit wins, so the body never lurches faster than the path itself.
	const FEaseRun Turn = RunEase([](double Time)
	{
		constexpr double Land = 1.0;
		if (Time <= Land)
		{
			return FVector(0.0, 0.0, -3000.0 * Time);
		}
		const double East = FMath::Min(Time - Land, 0.1);
		const double North = FMath::Clamp(Time - Land - 0.1, 0.0, 0.1);
		const double Run = FMath::Max(Time - Land - 0.2, 0.0);
		return FVector(4000.0 * East, 4000.0 * North + 400.0 * Run, -3000.0 * Land);
	});
	TestTrue(TEXT("A turning throw never moves faster than the ease allows"), Turn.WorstSpeedExcess < 0.01);
	TestTrue(TEXT("A turning throw ends on the path"), Turn.FinalOffset.IsZero());

	// A slope landing slower than the floor speed is drawn as it is.
	const FEaseRun Slope = RunEase(SlopeLanding);
	TestTrue(TEXT("A 10 m/s slope slide is drawn on the path"), Slope.WorstOffset < 0.01);

	// A running jump's takeoff, its flight and an ordinary run are not impacts.
	const FEaseRun Takeoff = RunEase([](double Time)
	{
		const double Rise = FMath::Max(Time - 0.5, 0.0);
		return FVector(1486.0 * Time, 0.0, 1250.0 * Rise - 490.0 * Rise * Rise);
	});
	TestTrue(TEXT("A takeoff and flight are drawn on the path"), Takeoff.WorstOffset < 0.01);

	// Mid-ease, a teleport is a cut and a pause restarts on the path.
	constexpr double Frame = 1.0 / 70.0;
	FAcLandingEase Cut;
	for (int32 Index = 0; Index <= 72; ++Index)
	{
		Cut.Apply(CliffLanding(Index * Frame), Index * Frame, Tuning);
	}
	TestFalse(TEXT("The ease is running after the throw"), Cut.GetOffset().IsZero());
	const FVector Away(100000.0, 0.0, 0.0);
	TestTrue(TEXT("A teleport is a cut"), Cut.Apply(Away, 73 * Frame, Tuning).Equals(Away));
	const FVector Next(100010.0, 0.0, 0.0);
	TestTrue(TEXT("Nothing carries out of the cut"), Cut.Apply(Next, 74 * Frame, Tuning).Equals(Next));
	FAcLandingEase Pause;
	for (int32 Index = 0; Index <= 72; ++Index)
	{
		Pause.Apply(CliffLanding(Index * Frame), Index * Frame, Tuning);
	}
	// A stalled sim freezes the display clock: the path and the gap hold still, with no snap mid-stall.
	const FVector Held = CliffLanding(72 * Frame);
	const FVector HeldDrawn = Pause.Apply(Held, 72 * Frame, Tuning);
	TestFalse(TEXT("The ease is running when the sim stalls"), Pause.GetOffset().IsZero());
	for (int32 Repeat = 0; Repeat < 100; ++Repeat)
	{
		Pause.Apply(Held, 72 * Frame, Tuning);
	}
	TestTrue(TEXT("A stalled sim holds the drawn position"), Pause.Apply(Held, 72 * Frame, Tuning).Equals(HeldDrawn));
	const FVector Later = CliffLanding(2.0);
	TestTrue(TEXT("A jump in the clock restarts on the path"), Pause.Apply(Later, 2.0, Tuning).Equals(Later));
	return true;
}
#endif
