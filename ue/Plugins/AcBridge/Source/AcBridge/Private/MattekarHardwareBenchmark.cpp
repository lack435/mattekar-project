#include "MattekarHardwareBenchmark.h"

#include "AcBridgeLog.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Scalability.h"

static const TCHAR* const BenchmarkSection = TEXT("Mattekar.Benchmark");

float MattekarHardwareBenchmark::GpuMultiplierForResolution(FIntPoint OutputResolution)
{
	if (OutputResolution.X <= 0 || OutputResolution.Y <= 0)
	{
		return 1.0f;
	}
	const double ReferencePixels = 1920.0 * 1080.0;
	const double OutputPixels =
		static_cast<double>(OutputResolution.X) * static_cast<double>(OutputResolution.Y);
	// No bonus below 1080p (at most 1): part of each frame does not shrink with pixels. The
	// RTX 5050 Laptop's High frame was 34 ms at 3440x1440 and 17.4 ms at 1440x900, not the
	// ~9 ms that 26% of the pixels predicts. The floor keeps an 8K panel within the rows.
	return static_cast<float>(FMath::Clamp(ReferencePixels / OutputPixels, 0.25, 1.0));
}

float MattekarHardwareBenchmark::ScaleGpuIndex(float RawGpuPerfIndex, FIntPoint OutputResolution)
{
	return RawGpuPerfIndex * GpuMultiplierForResolution(OutputResolution);
}

bool MattekarHardwareBenchmark::ParseThresholds(const FString& Row, TArray<float>& OutValues)
{
	TArray<FString> Tokens;
	Row.TrimQuotes().ParseIntoArrayWS(Tokens);
	if (Tokens.Num() != 3)
	{
		return false;
	}
	TArray<float> Parsed;
	for (const FString& Token : Tokens)
	{
		if (!Token.IsNumeric())
		{
			return false;
		}
		const float Value = FCString::Atof(*Token);
		if (!FMath::IsFinite(Value) || Value <= 0.0f ||
			(!Parsed.IsEmpty() && Value <= Parsed.Last()))
		{
			return false;
		}
		Parsed.Add(Value);
	}
	OutValues = MoveTemp(Parsed);
	return true;
}

const TArray<float>& MattekarHardwareBenchmark::DefaultVendorThresholds()
{
	static const TArray<float> Values = {111.0f, 228.0f, 346.0f};
	return Values;
}

const TArray<float>& MattekarHardwareBenchmark::DefaultTsrThresholds()
{
	static const TArray<float> Values = {122.0f, 296.0f, 536.0f};
	return Values;
}

int32 MattekarHardwareBenchmark::RecommendTier(float GpuPerfIndex, bool bVendorUpscaler)
{
	TArray<float> Thresholds;
	FString Row;
	if (GConfig == nullptr ||
		!GConfig->GetString(BenchmarkSection,
			bVendorUpscaler ? TEXT("VendorGpuThresholds") : TEXT("TsrGpuThresholds"),
			Row, GScalabilityIni) ||
		!ParseThresholds(Row, Thresholds))
	{
		Thresholds = bVendorUpscaler ? DefaultVendorThresholds() : DefaultTsrThresholds();
	}
	int32 Tier = 0;
	for (const float Threshold : Thresholds)
	{
		if (GpuPerfIndex < Threshold)
		{
			break;
		}
		++Tier;
	}
	return Tier;
}

bool MattekarHardwareBenchmark::NeedsSecondSample(float RawGpuPerfIndex, FIntPoint OutputResolution, bool bVendorUpscaler)
{
	constexpr float MostLost = 1.4f;
	const float Index = ScaleGpuIndex(RawGpuPerfIndex, OutputResolution);
	return RecommendTier(Index * MostLost, bVendorUpscaler) != RecommendTier(Index, bVendorUpscaler);
}

int32 MattekarHardwareBenchmark::ChecksLeftAfter(int32 ChecksLeft, int32 Tier)
{
	return Tier == 0 ? FMath::Min(ChecksLeft, 1) : 0;
}

MattekarHardwareBenchmark::FResult MattekarHardwareBenchmark::Run(
	FIntPoint OutputResolution, bool bVendorUpscaler)
{
	if (!FApp::CanEverRender())
	{
		return Judge(-1.0f, OutputResolution, bVendorUpscaler);
	}
	const double StartSeconds = FPlatformTime::Seconds();
	// Only the raw indices are used; the engine's own per-group mapping is not Mattekar's.
	const Scalability::FQualityLevels Measured = Scalability::BenchmarkQualityLevels(10);
	UE_LOG(LogAcUi, Display, TEXT("Hardware benchmark: CPU index %.1f; %.2fs"), Measured.CPUBenchmarkResults, FPlatformTime::Seconds() - StartSeconds);
	return Judge(Measured.GPUBenchmarkResults, OutputResolution, bVendorUpscaler);
}

MattekarHardwareBenchmark::FResult MattekarHardwareBenchmark::Judge(
	float RawGpuPerfIndex, FIntPoint OutputResolution, bool bVendorUpscaler)
{
	FResult Result;
	Result.bVendorUpscaler = bVendorUpscaler;
	Result.RawGpuPerfIndex = RawGpuPerfIndex;
	// A GPU without usable timer queries reports a zero index, which would read as the
	// slowest hardware there is. Recommend nothing rather than Low.
	Result.bValid = FMath::IsFinite(Result.RawGpuPerfIndex) && Result.RawGpuPerfIndex > 0.0f;
	Result.GpuMultiplier = GpuMultiplierForResolution(OutputResolution);
	Result.GpuPerfIndex = ScaleGpuIndex(Result.RawGpuPerfIndex, OutputResolution);
	if (Result.bValid)
	{
		Result.RecommendedTier = RecommendTier(Result.GpuPerfIndex, bVendorUpscaler);
	}
	UE_LOG(LogAcUi, Display,
		TEXT("Hardware benchmark: GPU index %.1f (x%.2f for %dx%d) -> %.1f against the %s row, tier %d"),
		Result.RawGpuPerfIndex, Result.GpuMultiplier, OutputResolution.X, OutputResolution.Y,
		Result.GpuPerfIndex, bVendorUpscaler ? TEXT("DLSS/FSR") : TEXT("TSR"),
		Result.RecommendedTier);
	return Result;
}
