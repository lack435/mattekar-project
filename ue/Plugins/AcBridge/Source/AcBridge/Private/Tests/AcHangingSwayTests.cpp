#if WITH_DEV_AUTOMATION_TESTS
#include "AcChandelierChain.h"
#include "Misc/AutomationTest.h"
#include "Util/AcHangingSway.h"

// What one hanging fixture's along-wind swing did over a run.
struct FAcSwayRun
{
	TArray<float> Along;
	float Largest = 0.0f;
	float Mean = 0.0f;

	/** How often the swing passes back through its mean: twice per swing. */
	int32 Crossings() const
	{
		int32 Count = 0;
		for (int32 Index = 1; Index < Along.Num(); ++Index)
		{
			Count += (Along[Index - 1] - Mean) * (Along[Index] - Mean) < 0.0f ? 1 : 0;
		}
		return Count;
	}
};

static FAcSwayRun RunAcSway(float Strength, float Reduced, const FVector2D& Pivot, float LengthCm, float Seconds = 300.0f)
{
	AcHangingSway::FWind Wind;
	Wind.Wind = FVector2D(Strength, 0.0);
	Wind.Reduced = Reduced;
	FAcSwayRun Run;
	for (float Time = 1000.0f; Time < 1000.0f + Seconds; Time += 1.0f / 30.0f)
	{
		const float Along = AcHangingSway::Swing(Wind, Pivot, LengthCm, Time).Along;
		Run.Along.Add(Along);
		Run.Largest = FMath::Max(Run.Largest, FMath::Abs(Along));
		Run.Mean += Along;
	}
	Run.Mean /= FMath::Max(Run.Along.Num(), 1);
	return Run;
}

static float AcSwayCorrelation(const FAcSwayRun& A, const FAcSwayRun& B)
{
	double Shared = 0.0, OnlyA = 0.0, OnlyB = 0.0;
	for (int32 Index = 0; Index < FMath::Min(A.Along.Num(), B.Along.Num()); ++Index)
	{
		const double X = A.Along[Index] - A.Mean;
		const double Y = B.Along[Index] - B.Mean;
		Shared += X * Y;
		OnlyA += X * X;
		OnlyB += Y * Y;
	}
	return OnlyA > 0.0 && OnlyB > 0.0 ? static_cast<float>(Shared / FMath::Sqrt(OnlyA * OnlyB)) : 1.0f;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHangingSwayTest,
	"Mattekar.Rendering.AuthoredProps.ChandelierSway",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHangingSwayTest::RunTest(const FString&)
{
	const float Short = static_cast<float>(AcChandelierChain::PivotZCm - AcChandelierChain::RingZCm);
	const float Long = Short + static_cast<float>(AcChandelierChain::Sections(EAcChandelierChain::Long) * AcChandelierChain::SectionCm);
	const FVector2D Here(123400.0, -56700.0);

	TestEqual(TEXT("still air hangs still"), RunAcSway(0.0f, 0.0f, Here, Long).Largest, 0.0f);
	TestEqual(TEXT("reduced motion stills it"), RunAcSway(0.3f, 1.0f, Here, Long).Largest, 0.0f);

	// The dungeon breeze: a slow, small swing, never a still prop.
	const FAcSwayRun Breeze = RunAcSway(0.3f, 0.0f, Here, Long);
	TestTrue(FString::Printf(TEXT("a breeze moves it (%.4f rad)"), Breeze.Largest), Breeze.Largest > 0.003f);
	TestTrue(FString::Printf(TEXT("a little (%.4f rad)"), Breeze.Largest), Breeze.Largest < 0.025f);

	// A forced storm is still the breeze's top.
	TestEqual(TEXT("a forced storm swings it as the strongest breeze does"),
		RunAcSway(1.0f, 0.0f, Here, Long).Largest, RunAcSway(AcHangingSway::BreezeStrength, 0.0f, Here, Long).Largest, 1.0e-6f);

	// A longer chain is a slower pendulum.
	const int32 LongCrossings = Breeze.Crossings();
	const int32 ShortCrossings = RunAcSway(0.3f, 0.0f, Here, Short).Crossings();
	TestTrue(FString::Printf(TEXT("the long chain swings slower (%d against %d crossings)"), LongCrossings, ShortCrossings),
		LongCrossings < ShortCrossings);

	// Two of one length side by side across the wind meet the same fronts; their own rates and phases keep them
	// apart.
	const FAcSwayRun Beside = RunAcSway(0.3f, 0.0f, Here + FVector2D(0.0, 600.0), Long);
	const float Together = AcSwayCorrelation(Breeze, Beside);
	TestTrue(FString::Printf(TEXT("two in one room swing out of step (correlation %.2f)"), Together), Together < 0.5f);
	return true;
}
#endif
