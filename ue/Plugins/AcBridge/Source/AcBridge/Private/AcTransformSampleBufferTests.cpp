#include "AcTransformSampleBuffer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTransformSampleBufferTest,
	"Mattekar.Mirror.TransformSampleBuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTransformSampleBufferTest::RunTest(const FString&)
{
	const auto AtX = [](double X)
	{
		return FTransform(FQuat::Identity, FVector(X, 0.0, 0.0));
	};

	FAcTransformSampleBufferV1 Buffer;
	Buffer.Reset(AtX(0.0), 0.0);
	Buffer.Push(AtX(100.0), 0.05);
	Buffer.Push(AtX(200.0), 0.10);
	TestTrue(TEXT("High-speed samples interpolate instead of stepping"),
		FMath::IsNearlyEqual(Buffer.Sample(0.075).GetLocation().X, 150.0, 0.001));
	TestTrue(TEXT("Sampling past the newest observation holds authority"),
		FMath::IsNearlyEqual(Buffer.Sample(0.20).GetLocation().X, 200.0, 0.001));

	Buffer.Reset(AtX(0.0), 0.0);
	Buffer.Push(AtX(0.0), 0.05);
	Buffer.Push(AtX(0.0), 0.10);
	Buffer.Push(AtX(100.0), 0.15);
	TestTrue(TEXT("A short reported stop stays stationary before the final smoothing interval"),
		FMath::IsNearlyEqual(Buffer.Sample(0.075).GetLocation().X, 0.0, 0.001));
	TestTrue(TEXT("Resumed movement still interpolates across one ordinary source interval"),
		FMath::IsNearlyEqual(Buffer.Sample(0.125).GetLocation().X, 50.0, 0.001));
	Buffer.Push(AtX(1000.0), 0.15);
	Buffer.Push(AtX(1000.0), 0.14);
	TestTrue(TEXT("Duplicate and stale observation timestamps cannot replace an accepted pose"),
		FMath::IsNearlyEqual(Buffer.Sample(0.20).GetLocation().X, 100.0, 0.001));

	Buffer.Reset(AtX(0.0), 0.0);
	for (int32 Report = 1; Report <= 10; ++Report)
	{
		const double Time = Report / 100.0;
		const double SourceStep = FMath::FloorToDouble(Time * 30.0 + 0.0000001);
		Buffer.Push(AtX(SourceStep * 100.0), Time);
	}
	TestTrue(TEXT("30 Hz motion keeps smooth distinct knots despite faster repeated source reports"),
		FMath::IsNearlyEqual(Buffer.Sample(0.055).GetLocation().X, 150.0, 0.001));

	Buffer.Reset(AtX(20.0), 0.0);
	Buffer.Push(AtX(20.0), 1.0);
	Buffer.Push(AtX(20.0), 1.04);
	Buffer.Push(AtX(120.0), 1.05);
	TestTrue(TEXT("A long fresh stationary interval is retained before resumed movement"),
		FMath::IsNearlyEqual(Buffer.Sample(0.95).GetLocation().X, 20.0, 0.001));
	TestTrue(TEXT("Fresh held reports retain the ordinary smoothing interval on resume"),
		FMath::IsNearlyEqual(Buffer.Sample(1.025).GetLocation().X, 70.0, 0.001));

	Buffer.Reset(AtX(20.0), 0.0);
	Buffer.Push(AtX(120.0), 10.0);
	TestTrue(TEXT("Idle-to-motion seeds one ordinary source interval"),
		FMath::IsNearlyEqual(Buffer.Sample(9.975).GetLocation().X, 70.0, 0.001));

	Buffer.Reset(AtX(10000.0), 10.1);
	TestTrue(TEXT("Explicit discontinuity reset is immediate"),
		FMath::IsNearlyEqual(Buffer.Sample(9.0).GetLocation().X, 10000.0, 0.001));
	Buffer.Reset(AtX(0.0), 0.0);
	Buffer.Push(AtX(100.0), 0.05);
	TestTrue(TEXT("Reset accepts an earlier clock from a new source lifetime"),
		FMath::IsNearlyEqual(Buffer.Sample(0.025).GetLocation().X, 50.0, 0.001));

	// A point placed against the newest pose (a hand, from the particle census) lands at the same place on the body
	// drawn behind it, turned with it, while the body slides and turns (#4742 windup).
	const auto Pose = [](double X, double Yaw) { return FTransform(FRotator(0.0, Yaw, 0.0), FVector(X, 40.0, 0.0)); };
	Buffer.Reset(Pose(0.0, 0.0), 0.0);
	Buffer.Push(Pose(200.0, 90.0), 0.10);
	const FTransform Drawn = Buffer.Sample(0.05);
	const FVector Hand(50.0, 20.0, 120.0);
	TestTrue(TEXT("A newest-pose point rides the drawn body"), Buffer.NewestToDrawn(Drawn)
		.TransformPosition(Pose(200.0, 90.0).TransformPosition(Hand)).Equals(Drawn.TransformPosition(Hand), 0.01));
	TestTrue(TEXT("Drawn at the newest pose, nothing moves"),
		Buffer.NewestToDrawn(Pose(200.0, 90.0)).Equals(FTransform::Identity, 0.0001));
	// A row framed by the newest pose and re-applied to the drawn body (#4999) is the same carry.
	FTransform Newest;
	TestTrue(TEXT("The newest pose is the last observation"),
		Buffer.TryGetNewest(Newest) && Newest.Equals(Pose(200.0, 90.0), 0.0001));
	const FTransform Row(FRotator(10.0, 30.0, 0.0), Pose(200.0, 90.0).TransformPosition(Hand));
	TestTrue(TEXT("A row framed by the newest pose lands as the carry puts it"),
		(Row * Newest.Inverse() * Drawn).Equals(Row * Buffer.NewestToDrawn(Drawn), 0.01));
	Buffer.Reset();
	TestFalse(TEXT("An empty buffer has no newest pose"), Buffer.TryGetNewest(Newest));
	TestTrue(TEXT("With no samples, nothing moves"), Buffer.NewestToDrawn(Drawn).Equals(FTransform::Identity, 0.0001));
	return true;
}
#endif
