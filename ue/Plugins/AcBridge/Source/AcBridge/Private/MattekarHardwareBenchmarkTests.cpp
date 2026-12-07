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
		TestEqual(TEXT("slowest hardware is Low"), RecommendTier(1.0f, bVendor), 0);
		TestEqual(TEXT("fastest hardware is Epic"), RecommendTier(10000.0f, bVendor), 3);
	}
	int32 PreviousVendor = 0;
	for (float Index = 1.0f; Index <= 2000.0f; Index *= 1.1f)
	{
		const int32 Vendor = RecommendTier(Index, true);
		const int32 Tsr = RecommendTier(Index, false);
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
	// The whole rule (resolution multiplier and the committed rows) over the machines the rows
	// were fitted to (DefaultScalability.ini [Mattekar.Benchmark]). The desktops land on the
	// highest tier they held at 60 fps in the forest; the RTX 5050 Laptop at 3440x1440 is the
	// Medium target (#1678, #1834). Power state is not an input: a laptop scores like a desktop.
	struct FCalibrationCase
	{
		const TCHAR* Name = nullptr;
		float RawGpuPerfIndex = 0.0f;
		FIntPoint Output = FIntPoint::ZeroValue;
		bool bVendorUpscaler = false;
		int32 Tier = 0;
	};
	const FIntPoint Ultrawide(3440, 1440);
	const FCalibrationCase Cases[] = {
		{TEXT("RTX 4090 at 4K, DLSS: High"), 1050.0f, FIntPoint(3840, 2160), true, 2},
		{TEXT("RTX 4090 at 4K, DLSS, lowest index run: High"), 940.0f, FIntPoint(3840, 2160), true, 2},
		{TEXT("RTX 5070 Ti at 3440x1440, DLSS/FSR: High"), 726.0f, Ultrawide, true, 2},
		{TEXT("RTX 3080 Ti at 3440x1440, DLSS/FSR: High"), 650.0f, Ultrawide, true, 2},
		{TEXT("RTX 3080 Ti at 3440x1440, TSR: Medium"), 650.0f, Ultrawide, false, 1},
		// The Medium target, at the index measured in the dev build and the #1678 packaged log.
		{TEXT("RTX 5050 Laptop at 3440x1440, DLSS, dev index: Medium"), 291.1f, Ultrawide, true, 1},
		{TEXT("RTX 5050 Laptop at 3440x1440, DLSS, packaged index: Medium"), 328.3f, Ultrawide, true, 1},
		// Below 1080p the index is not boosted: High (58 fps measured), not Epic.
		{TEXT("RTX 5050 Laptop at 1440x900, DLSS: High"), 292.4f, FIntPoint(1440, 900), true, 2},
		// At 3440x1440 Medium starts at an index of ~265.2 (111 / 0.4186).
		{TEXT("GPU just under Medium at 3440x1440"), 265.0f, Ultrawide, true, 0},
		{TEXT("GPU just over Medium at 3440x1440"), 270.0f, Ultrawide, true, 1},
	};
	for (const FCalibrationCase& Case : Cases)
	{
		TestEqual(Case.Name, RecommendTier(
			ScaleGpuIndex(Case.RawGpuPerfIndex, Case.Output), Case.bVendorUpscaler), Case.Tier);
	}
	TestTrue(TEXT("the laptop's dev index scales to ~122 at 3440x1440"),
		FMath::IsNearlyEqual(ScaleGpuIndex(291.1f, Ultrawide), 121.9f, 0.1f));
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
	for (const bool bVendor : {true, false})
	{
		FString Row;
		TArray<float> Committed;
		const TCHAR* Key = bVendor ? TEXT("VendorGpuThresholds") : TEXT("TsrGpuThresholds");
		TestTrue(*FString::Printf(TEXT("%s is committed"), Key),
			GConfig->GetString(TEXT("Mattekar.Benchmark"), Key, Row, GScalabilityIni) &&
			ParseThresholds(Row, Committed));
		TestEqual(*FString::Printf(TEXT("%s matches its fallback"), Key), Committed,
			bVendor ? DefaultVendorThresholds() : DefaultTsrThresholds());
	}
	return true;
}

#endif
