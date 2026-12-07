#include "AcRemoteErrorSmoother.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRemoteErrorSmootherTest,
	"Mattekar.Mirror.RemoteErrorSmoother",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRemoteErrorSmootherTest::RunTest(const FString&)
{
	const FAcRemoteErrorSmootherTuning Tuning;
	constexpr double Frame = 1.0 / 60.0;


	// A drudge runs at 6 m/s, then the sticky pull lunges it 1.5 m in one 34 ms step and it stands.
	const auto Sim = [](double Time)
	{
		const double Run = FMath::Min(Time, 1.0) * 600.0;
		const double Lunge = FMath::Clamp((Time - 1.0) / 0.034, 0.0, 1.0) * 150.0;
		return FVector(Run + Lunge, 0.0, 10.0 * Time);
	};

	FAcRemoteErrorSmoother Modern;
	double FaithfulPeak = 0.0;
	double ModernPeak = 0.0;
	double WorstRunOffset = 0.0;
	FVector FaithfulLast = Sim(0.0);
	FVector ModernLast = Sim(0.0);
	for (int32 Step = 0; Step <= 120; ++Step)
	{
		const double Time = Step * Frame;
		const FVector Truth = Sim(Time);
		// Faithful draws the simulation as it is: no smoother runs.
		const FVector FaithfulDrawn = Truth;
		const FVector ModernDrawn = Modern.Apply(Truth, Time, Tuning);
		TestTrue(TEXT("Height always follows the simulation"), FMath::IsNearlyEqual(ModernDrawn.Z, Truth.Z));
		if (Step > 0)
		{
			FaithfulPeak = FMath::Max(FaithfulPeak, FVector::Dist2D(FaithfulDrawn, FaithfulLast) / Frame);
			ModernPeak = FMath::Max(ModernPeak, FVector::Dist2D(ModernDrawn, ModernLast) / Frame);
		}
		if (Time < 1.0)
		{
			WorstRunOffset = FMath::Max(WorstRunOffset, FVector::Dist2D(ModernDrawn, Truth));
		}
		FaithfulLast = FaithfulDrawn;
		ModernLast = ModernDrawn;
	}
	TestTrue(TEXT("An ordinary run is drawn where it is simulated"), WorstRunOffset < 0.01);
	TestTrue(TEXT("Faithful shows the lunge at retail's speed"), FaithfulPeak > 4000.0);
	TestTrue(TEXT("Modern draws the lunge no faster than its limit"), ModernPeak < 1500.0);
	TestTrue(TEXT("Modern has settled on the simulated pose after a second"), Modern.GetOffset().Size() < 1.0);

	FAcRemoteErrorSmoother Snap;
	Snap.Apply(FVector::ZeroVector, 0.0, Tuning);
	Snap.Apply(FVector(10.0, 0.0, 0.0), Frame, Tuning);
	TestTrue(TEXT("A gap past three metres is a cut"),
		Snap.Apply(FVector(400.0, 0.0, 0.0), 2.0 * Frame, Tuning).Equals(FVector(400.0, 0.0, 0.0)));
	TestTrue(TEXT("A pause (portal space) restarts on the simulated pose"),
		Snap.Apply(FVector(500.0, 0.0, 0.0), 1.0, Tuning).Equals(FVector(500.0, 0.0, 0.0)));
	const FVector Short = Snap.Apply(FVector(600.0, 0.0, 0.0), 1.0 + Frame, Tuning);
	TestTrue(TEXT("A one-metre correction glides"), Short.X > 500.0 && Short.X < 520.0);

	// A fast runner (12 m/s, above the floor) is held back at first but caught up while it keeps running.
	FAcRemoteErrorSmoother Runner;
	FVector Drawn = FVector::ZeroVector;
	for (int32 Step = 0; Step <= 180; ++Step)
	{
		const double Time = Step * Frame;
		Drawn = Runner.Apply(FVector(1200.0 * Time, 0.0, 0.0), Time, Tuning);
	}
	TestTrue(TEXT("A fast runner is drawn on its simulated pose after three seconds"),
		FMath::Abs(Drawn.X - 1200.0 * 180 * Frame) < 5.0);
	return true;
}
#endif
