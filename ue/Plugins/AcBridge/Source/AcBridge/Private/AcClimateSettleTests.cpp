#include "Util/AcClimateSettle.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #7158: a snow/grass boundary ran through the player's cell. Stepping across it switched a blizzard to rain in one
// frame, and walking along it flickered between the two.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcClimateSettleTest, "AcBridge.Weather.ClimateSettle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace AcClimateSettleTest
{
	enum class EClimate : uint8 { None, Snow };
	enum class EFamily : uint8 { None, Rain, Snow };

	/** The 5x5 grid of vertices 24 m apart around a player at X, with snow west of a boundary at X = 0. */
	static TArray<EClimate> SampleAround(double PlayerX)
	{
		TArray<EClimate> Samples;
		for (int32 StepX = -2; StepX <= 2; ++StepX)
		{
			// Each vertex reads the nearest grid vertex, as the terrain sample does.
			const double VertexX = FMath::RoundToDouble((PlayerX + StepX * 24.0) / 24.0) * 24.0;
			for (int32 StepY = -2; StepY <= 2; ++StepY)
			{
				Samples.Add(VertexX < 0.0 ? EClimate::Snow : EClimate::None);
			}
		}
		return Samples;
	}
}

bool FAcClimateSettleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcClimateSettleTest;
	using AcClimateSettle::Settle;

	TestTrue(TEXT("no samples, no climate"), Settle<EClimate>(EClimate::Snow, {}, EClimate::None) == EClimate::None);
	TestTrue(TEXT("a teleport into a warm area drops snow at once"),
		Settle<EClimate>(EClimate::Snow, SampleAround(500.0), EClimate::None) == EClimate::None);

	// Pacing back and forth over the boundary, a step either side (the owner's 5.5 m), never changes the climate.
	EClimate Held = Settle<EClimate>(EClimate::None, SampleAround(-200.0), EClimate::None);
	TestTrue(TEXT("deep in the snow area it snows"), Held == EClimate::Snow);
	int32 Changes = 0;
	for (int32 Pace = 0; Pace < 20; ++Pace)
	{
		for (const double X : {-3.0, 3.0})
		{
			const EClimate Next = Settle<EClimate>(Held, SampleAround(X), EClimate::None);
			Changes += Next != Held ? 1 : 0;
			Held = Next;
		}
	}
	TestEqual(TEXT("boundary jitter does not flicker the climate"), Changes, 0);

	// Walking out and back changes it once each way, well past the boundary, at different points.
	double OutAt = 0.0;
	for (double X = -3.0; X <= 120.0 && Held == EClimate::Snow; X += 1.0)
	{
		Held = Settle<EClimate>(Held, SampleAround(X), EClimate::None);
		OutAt = X;
	}
	double BackAt = 0.0;
	for (double X = 120.0; X >= -120.0 && Held == EClimate::None; X -= 1.0)
	{
		Held = Settle<EClimate>(Held, SampleAround(X), EClimate::None);
		BackAt = X;
	}
	TestTrue(TEXT("leaving the snow takes walking well past the boundary"), OutAt > 6.0 && OutAt < 120.0);
	TestTrue(TEXT("and so does coming back"), BackAt < -6.0 && BackAt > -120.0);
	TestTrue(TEXT("the two switch points are at least a cell apart"), OutAt - BackAt >= 24.0);

	// A blizzard giving way to rain fades out, then the rain fades in; no frame steps either.
	constexpr float Dt = 1.0f / 60.0f;
	constexpr float MaxStep = Dt / AcClimateSettle::FamilyFadeSeconds + 1e-5f;
	AcClimateSettle::TFamilyBlend<EFamily> Blend{EFamily::Snow, 0.4f};
	float Seconds = 0.0f;
	float SwitchedAt = -1.0f;
	float WorstStep = 0.0f;
	while (Seconds < 8.0f)
	{
		const AcClimateSettle::TFamilyBlend<EFamily> Before = Blend;
		if (AcClimateSettle::Advance(Blend, EFamily::Rain, 0.72f, Dt, EFamily::None))
		{
			SwitchedAt = Seconds;
		}
		WorstStep = FMath::Max(WorstStep, FMath::Abs(Blend.Intensity - Before.Intensity));
		Seconds += Dt;
	}
	TestTrue(TEXT("the snow fades for about a second before the rain starts"), SwitchedAt >= 1.0f && SwitchedAt < 1.5f);
	TestTrue(TEXT("no frame steps the intensity"), WorstStep <= MaxStep);
	TestTrue(TEXT("and the rain arrives"), Blend.Family == EFamily::Rain && FMath::IsNearlyEqual(Blend.Intensity, 0.72f, 0.01f));

	AcClimateSettle::TFamilyBlend<EFamily> Clear{EFamily::None, 0.0f};
	TestTrue(TEXT("from no precipitation a family starts at once"), AcClimateSettle::Advance(Clear, EFamily::Rain, 0.72f,
		Dt, EFamily::None));
	return true;
}

#endif
