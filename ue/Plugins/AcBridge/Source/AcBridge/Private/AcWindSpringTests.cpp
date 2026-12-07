#include "Math/UnrealMathUtility.h"
#include <cmath>
#include "AcWindField.ush"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWindSpringTest, "AcBridge.Weather.WindSpring",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The plants the shader drives: fine grass, herbs, ferns (by archetype) and a tree's boughs.
static constexpr float WindSpringTestHz[] = {1.55f, 1.2f, 0.8f, 0.45f, 0.6f, 0.65f};

bool FAcWindSpringTest::RunTest(const FString& Parameters)
{
	for (const float Hz : WindSpringTestHz)
	{
		const float Zeta = AcWindSpringDamping(Hz);
		// The closed form is the damped spring's exact response: integrate the same equation.
		const double W = 2.0 * PI * Hz;
		double Lean = 0.0;
		double Velocity = 0.0;
		double WorstError = 0.0;
		constexpr double Step = 0.0001;
		for (int32 Index = 1; Index <= 60000; ++Index)
		{
			const double Time = Index * Step;
			const double Accel = W * W * (AcWindGustPulse(static_cast<float>(Time)) - Lean) - 2.0 * Zeta * W * Velocity;
			Velocity += Accel * Step;
			Lean += Velocity * Step;
			if (Index % 500 == 0)
			{
				WorstError = FMath::Max(WorstError,
					FMath::Abs(Lean - AcWindSpringPulse(static_cast<float>(Time), Hz, Zeta)));
			}
		}
		TestTrue(FString::Printf(TEXT("%.2f Hz spring matches its equation (worst %.4f)"), Hz, WorstError),
			WorstError < 0.005);

		// A brush is an initial velocity on that same spring, with no forced held pose.
		Lean = 0.0;
		Velocity = W;
		WorstError = 0.0;
		for (int32 Index = 1; Index <= 60000; ++Index)
		{
			const double Time = Index * Step;
			Velocity += (-W * W * Lean - 2.0 * Zeta * W * Velocity) * Step;
			Lean += Velocity * Step;
			if (Index % 500 == 0)
			{
				WorstError = FMath::Max(WorstError,
					FMath::Abs(Lean - AcWindSpringImpulse(static_cast<float>(Time), Hz, Zeta)));
			}
		}
		TestTrue(TEXT("Contact impulse follows the wind spring's equation"), WorstError < 0.005);
		TestEqual(TEXT("Contact starts without a displacement jump"), AcWindSpringImpulse(0.0f, Hz, Zeta), 0.0f);
		TestTrue(TEXT("A contact spring settles after the body leaves"),
			FMath::Abs(AcWindSpringImpulse(20.0f, Hz, Zeta)) < 0.001f);

		// Over many fronts, calm and storm: the rebound stays well inside the steady lean (the shader's
		// gust gain is under twice its steady lean), and dropping the oldest front never pops.
		for (const float StrongFronts : {0.0f, 1.0f})
		{
			float Lowest = 1.0f;
			float WorstJump = 0.0f;
			float Previous = AcWindSpringGust(0.0f, Hz, Zeta, 0.0f, StrongFronts);
			for (int32 Index = 1; Index <= 300000; ++Index)
			{
				const float Time = Index * 0.001f;
				const float Current = AcWindSpringGust(AcWindPhase(0.0f, Time), Hz, Zeta, 0.0f, StrongFronts);
				Lowest = FMath::Min(Lowest, Current);
				WorstJump = FMath::Max(WorstJump, FMath::Abs(Current - Previous));
				Previous = Current;
			}
			TestTrue(FString::Printf(TEXT("%.2f Hz never springs past half its lean (lowest %.3f, storm %.0f)"),
				Hz, Lowest, StrongFronts), Lowest > -0.5f);
			TestTrue(FString::Printf(TEXT("%.2f Hz moves continuously (worst ms step %.4f, storm %.0f)"),
				Hz, WorstJump, StrongFronts), WorstJump < 0.02f);
		}
	}

	float Weakest = 1.0f;
	float Strongest = 0.0f;
	for (int32 Front = -2000; Front <= 2000; ++Front)
	{
		const float Strength = AcWindFrontStrength(static_cast<float>(Front));
		Weakest = FMath::Min(Weakest, Strength);
		Strongest = FMath::Max(Strongest, Strength);
	}
	TestTrue(TEXT("front strengths stay within 0.15..1"), Weakest >= 0.15f && Strongest <= 1.0f);
	TestTrue(TEXT("fronts range from modest to strong"), Weakest < 0.2f && Strongest > 0.9f);
	TestEqual(TEXT("a front keeps its strength"), AcWindFrontStrength(17.0f), AcWindFrontStrength(17.0f));
	return true;
}

#endif
