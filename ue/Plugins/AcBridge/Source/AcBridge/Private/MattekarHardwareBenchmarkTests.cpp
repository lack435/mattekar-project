#include "MattekarHardwareBenchmark.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarHardwareBenchmarkTierTest,
	"Mattekar.Settings.HardwareBenchmark.Tier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarHardwareBenchmarkTierTest::RunTest(const FString&)
{
	using namespace MattekarHardwareBenchmark;
	// Output pixels relative to 1080p, with no bonus below 1080p and a floor at 8K.
	TestEqual(TEXT("1080p is the reference"),
		GpuMultiplierForResolution(FIntPoint(1920, 1080)), 1.0f);
	TestEqual(TEXT("4K needs four times the GPU"),
		GpuMultiplierForResolution(FIntPoint(3840, 2160)), 0.25f);
	TestTrue(TEXT("ultrawide 1440p sits between"), FMath::IsNearlyEqual(
		GpuMultiplierForResolution(FIntPoint(3440, 1440)), 0.4186f, 0.001f));
	TestEqual(TEXT("no bonus below 1080p (1440x900)"),
		GpuMultiplierForResolution(FIntPoint(1440, 900)), 1.0f);
	TestEqual(TEXT("no bonus below 1080p (1280x720)"),
		GpuMultiplierForResolution(FIntPoint(1280, 720)), 1.0f);
	TestEqual(TEXT("8K clamps at 0.25x"),
		GpuMultiplierForResolution(FIntPoint(7680, 4320)), 0.25f);
	TestEqual(TEXT("no resolution leaves the index alone"),
		GpuMultiplierForResolution(FIntPoint(0, 0)), 1.0f);

	// Each row reads the committed [Mattekar.Benchmark] ini: the ends are Low and Epic, a
	// faster machine is never recommended a lower tier, and TSR -- which renders the upper
	// tiers at a higher fraction -- never recommends more than DLSS/FSR for the same GPU.
	for (const bool bVendor : {true, false})
	{
		for (const bool bAmd : {true, false})
		{
			TestEqual(TEXT("slowest hardware is Low"), RecommendTier(1.0f, bVendor, bAmd), 0);
			TestEqual(TEXT("fastest hardware is Epic"), RecommendTier(10000.0f, bVendor, bAmd), 3);
		}
	}
	int32 PreviousVendor = 0;
	for (float Index = 1.0f; Index <= 2000.0f; Index *= 1.1f)
	{
		const int32 Vendor = RecommendTier(Index, true, false);
		const int32 Tsr = RecommendTier(Index, false, false);
		TestTrue(*FString::Printf(TEXT("tier never drops (index %.1f)"), Index), Vendor >= PreviousVendor);
		TestTrue(*FString::Printf(TEXT("TSR never above DLSS/FSR (index %.1f)"), Index), Tsr <= Vendor);
		PreviousVendor = Vendor;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarHardwareBenchmarkCalibrationTest,
	"Mattekar.Settings.HardwareBenchmark.Calibration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarHardwareBenchmarkCalibrationTest::RunTest(const FString&)
{
	using namespace MattekarHardwareBenchmark;
	// The whole rule (resolution multiplier and the committed rows) at the steady indices of the machines
	// the rows were fitted to (DefaultScalability.ini [Mattekar.Benchmark], #10513). Power state is not an
	// input: a laptop scores like a desktop (#1678).
	struct FCalibrationCase
	{
		const TCHAR* Name = nullptr;
		float RawGpuPerfIndex = 0.0f;
		FIntPoint Output = FIntPoint::ZeroValue;
		bool bVendorUpscaler = false;
		int32 Tier = 0;
		bool bAmd = false;
	};
	const FIntPoint Ultrawide(3440, 1440);
	const FCalibrationCase Cases[] = {
		{TEXT("RTX 4090 at 4K, DLSS: Ultra"), 1828.8f, FIntPoint(3840, 2160), true, 3},
		{TEXT("RTX 5070 Ti at 3440x1440, DLSS/FSR: Ultra"), 984.4f, Ultrawide, true, 3},
		{TEXT("RTX 5070 Ti at 4K, DLSS/FSR: Medium"), 990.0f, FIntPoint(3840, 2160), true, 1},
		{TEXT("RTX 3080 Ti at 3440x1440, DLSS/FSR: High"), 864.0f, Ultrawide, true, 2},
		{TEXT("RTX 3080 Ti at 3440x1440, TSR: Medium"), 864.0f, Ultrawide, false, 1},
		// An AMD card has its own Ultra line; without it this one would be offered Ultra at 52 fps.
		{TEXT("RX 9070 XT at 3440x1440, FSR: High"), 1120.0f, Ultrawide, true, 2, true},
		{TEXT("RX 9070 XT at 4K, FSR: Medium"), 1120.0f, FIntPoint(3840, 2160), true, 1, true},
		{TEXT("RX 9070 XT at 2560x1440, FSR: Ultra"), 1120.0f, FIntPoint(2560, 1440), true, 3, true},
		// The Medium target (#1678, #1834).
		{TEXT("RTX 5050 Laptop at 3440x1440, DLSS: Medium"), 335.3f, Ultrawide, true, 1},
		// Below 1080p the index is not boosted: High, not Ultra.
		{TEXT("RTX 5050 Laptop at 1440x900, DLSS: High"), 335.3f, FIntPoint(1440, 900), true, 2},
		{TEXT("GPU well under Medium at 3440x1440"), 250.0f, Ultrawide, true, 0},
	};
	for (const FCalibrationCase& Case : Cases)
	{
		TestEqual(Case.Name, RecommendTier(
			ScaleGpuIndex(Case.RawGpuPerfIndex, Case.Output), Case.bVendorUpscaler, Case.bAmd), Case.Tier);
	}
	return true;
}

// #10513: rounds as an RTX 3080 Ti gave them, from idle: each step of its clock looks steady.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarHardwareBenchmarkSteadyIndexTest,
	"Mattekar.Settings.HardwareBenchmark.SteadyIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarHardwareBenchmarkSteadyIndexTest::RunTest(const FString&)
{
	struct FStep
	{
		double Seconds = 0.0;
		float Index = 0.0f;
	};
	// Each step in 10 ms rounds, the last until the check settles; Odd replaces every OddEvery-th round.
	const auto Measure = [](const TArray<FStep>& Steps, int32 OddEvery = 0, float Odd = 0.0f, double RoundSeconds = 0.01)
	{
		MattekarHardwareBenchmark::FSteadyIndex Steady;
		double StepEnd = 0.0;
		int32 Round = 0;
		for (int32 Step = 0; Step < Steps.Num(); ++Step)
		{
			StepEnd += Steps[Step].Seconds;
			while (!Steady.IsSettled() && (Step == Steps.Num() - 1 || Steady.GetBusySeconds() < StepEnd))
			{
				++Round;
				Steady.Add(RoundSeconds, OddEvery > 0 && Round % OddEvery == 0 ? Odd : Steps[Step].Index);
			}
		}
		return Steady;
	};
	const MattekarHardwareBenchmark::FSteadyIndex Warm = Measure({{0.0, 845.0f}});
	TestEqual(TEXT("a steady card"), Warm.GetIndex(), 845.0f);
	TestTrue(TEXT("is done after little more than the hold"), Warm.GetBusySeconds() < 1.4);
	const MattekarHardwareBenchmark::FSteadyIndex Cold = Measure({{0.14, 126.0f}, {0.19, 200.0f}, {0.22, 712.0f}, {0.0, 845.0f}});
	TestEqual(TEXT("a card that speeds up in steps is read at its last"), Cold.GetIndex(), 845.0f);
	TestTrue(TEXT("soon after it"), Cold.GetBusySeconds() < 1.9);
	TestEqual(TEXT("one slow round in ten changes nothing"), Measure({{0.0, 845.0f}}, 10, 90.0f).GetIndex(), 845.0f);
	TestEqual(TEXT("nor does one that reads far too fast"), Measure({{0.0, 845.0f}}, 10, 9000.0f).GetIndex(), 845.0f);
	TestEqual(TEXT("a card another program slows for a while"), Measure({{0.4, 845.0f}, {0.0, 400.0f}}).GetIndex(), 845.0f);
	TestEqual(TEXT("or at first"), Measure({{0.4, 400.0f}, {0.0, 845.0f}}).GetIndex(), 845.0f);
	TestEqual(TEXT("a burst, as an RX 9070 XT has them, is not its speed"),
		Measure({{0.6, 1120.0f}, {0.12, 1264.0f}, {0.0, 1120.0f}}).GetIndex(), 1120.0f);
	TestEqual(TEXT("nor is the half speed it waits at before it climbs"),
		Measure({{0.77, 625.0f}, {0.1, 700.0f}, {0.1, 850.0f}, {0.1, 1000.0f}, {0.0, 1120.0f}}).GetIndex(), 1120.0f);
	const MattekarHardwareBenchmark::FSteadyIndex Slow = Measure({{0.0, 12.0f}}, 0, 0.0f, 0.2);
	TestEqual(TEXT("a very slow card is read as well"), Slow.GetIndex(), 12.0f);
	TestTrue(TEXT("in a few long rounds"), Slow.GetBusySeconds() < 2.3);

	MattekarHardwareBenchmark::FSteadyIndex Climbing;
	float Index = 100.0f;
	while (!Climbing.IsSettled())
	{
		Climbing.Add(0.01, Index *= 1.01f);
	}
	TestTrue(TEXT("a card that never settles is given up after three seconds"), Climbing.GetBusySeconds() < 3.02);
	TestTrue(TEXT("with its best, which trails so steep a climb by half the median's time"), Climbing.GetIndex() > Index * 0.85f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarHardwareBenchmarkThresholdRowTest,
	"Mattekar.Settings.HardwareBenchmark.ThresholdRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarHardwareBenchmarkThresholdRowTest::RunTest(const FString&)
{
	using namespace MattekarHardwareBenchmark;
	TArray<float> Values;
	TestTrue(TEXT("quoted row parses"), ParseThresholds(TEXT("\"161 228 346\""), Values));
	TestEqual(TEXT("three values"), Values, TArray<float>({161.0f, 228.0f, 346.0f}));
	TArray<float> Untouched = {1.0f};
	TestFalse(TEXT("two values rejected"), ParseThresholds(TEXT("161 228"), Untouched));
	TestFalse(TEXT("four values rejected"), ParseThresholds(TEXT("1 2 3 4"), Untouched));
	TestFalse(TEXT("non-increasing rejected"), ParseThresholds(TEXT("161 161 346"), Untouched));
	TestFalse(TEXT("non-numeric rejected"), ParseThresholds(TEXT("161 x 346"), Untouched));
	TestFalse(TEXT("zero rejected"), ParseThresholds(TEXT("0 228 346"), Untouched));
	TestEqual(TEXT("rejection leaves the output alone"), Untouched.Num(), 1);

	// Mirror check: the fallback rows must match the committed ini, so a missing row is not
	// a behaviour change.
	struct FFallbackRow
	{
		const TCHAR* Key = nullptr;
		TArray<float> Values;
	};
	const FFallbackRow Rows[] = {
		{TEXT("VendorGpuThresholds"), DefaultVendorThresholds()},
		{TEXT("AmdGpuThresholds"), DefaultAmdThresholds()},
		{TEXT("TsrGpuThresholds"), DefaultTsrThresholds()}};
	for (const FFallbackRow& Fallback : Rows)
	{
		FString Row;
		TArray<float> Committed;
		const TCHAR* Key = Fallback.Key;
		TestTrue(*FString::Printf(TEXT("%s is committed"), Key),
			GConfig->GetString(TEXT("Mattekar.Benchmark"), Key, Row, GScalabilityIni) &&
			ParseThresholds(Row, Committed));
		TestEqual(*FString::Printf(TEXT("%s matches its fallback"), Key), Committed, Fallback.Values);
	}
	return true;
}

#endif
