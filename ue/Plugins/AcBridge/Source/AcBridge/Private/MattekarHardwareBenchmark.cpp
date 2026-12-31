#include "MattekarHardwareBenchmark.h"

#include "AcBridgeLog.h"
#include "MattekarQuietGpuCheck.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "RHIDefinitions.h"
#include "RHIGlobals.h"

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
	static const TArray<float> Values = {135.0f, 300.0f, 400.0f};
	return Values;
}

const TArray<float>& MattekarHardwareBenchmark::DefaultTsrThresholds()
{
	static const TArray<float> Values = {149.0f, 398.0f, 614.0f};
	return Values;
}

const TArray<float>& MattekarHardwareBenchmark::DefaultAmdThresholds()
{
	static const TArray<float> Values = {135.0f, 300.0f, 540.0f};
	return Values;
}

int32 MattekarHardwareBenchmark::RecommendTier(float GpuPerfIndex, bool bVendorUpscaler, bool bAmd)
{
	TArray<float> Thresholds;
	FString Row;
	if (GConfig == nullptr ||
		!GConfig->GetString(BenchmarkSection,
			!bVendorUpscaler ? TEXT("TsrGpuThresholds") : bAmd ? TEXT("AmdGpuThresholds") : TEXT("VendorGpuThresholds"),
			Row, GScalabilityIni) ||
		!ParseThresholds(Row, Thresholds))
	{
		Thresholds = !bVendorUpscaler ? DefaultTsrThresholds() : bAmd ? DefaultAmdThresholds() : DefaultVendorThresholds();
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

/** The median is over at least this long and this many rounds. An RX 9070 XT of 1120 reads 1260 for a tenth of a second now and then. */
static constexpr double MedianSeconds = 0.3;
static constexpr int32 MedianRounds = 5;
/** Longer than any step of a card's clock on its way up, and what counts as one. The RX 9070 XT waits half a second at half speed. */
static constexpr double HoldSeconds = 1.0;
static constexpr float LeastRise = 1.05f;
/** A card that never settles, or is too slow to tell, is judged by its best after this long. */
static constexpr double MostSeconds = 3.0;

void MattekarHardwareBenchmark::FSteadyIndex::Add(double Seconds, float Index)
{
	Window.Add({Seconds, Index});
	WindowSeconds += Seconds;
	BusySeconds += Seconds;
	while (Window.Num() > MedianRounds && WindowSeconds - Window[0].Seconds >= MedianSeconds)
	{
		WindowSeconds -= Window[0].Seconds;
		Window.RemoveAt(0);
	}
	if (Window.Num() < MedianRounds || WindowSeconds < MedianSeconds)
	{
		return;
	}
	Best = FMath::Max(Best, WindowMedian());
	if (Best > RoseTo * LeastRise)
	{
		RoseTo = Best;
		RoseSeconds = BusySeconds;
		Climb += FString::Printf(TEXT("%s%.0f at %.2fs"), Climb.IsEmpty() ? TEXT("") : TEXT(", "), Best, BusySeconds);
	}
}

bool MattekarHardwareBenchmark::FSteadyIndex::IsSettled() const
{
	return BusySeconds >= MostSeconds || (Best > 0.0f && BusySeconds - RoseSeconds >= HoldSeconds);
}

float MattekarHardwareBenchmark::FSteadyIndex::GetIndex() const
{
	return Best > 0.0f || Window.IsEmpty() ? Best : WindowMedian();
}

float MattekarHardwareBenchmark::FSteadyIndex::WindowMedian() const
{
	TArray<float> Indices;
	for (const FRound& Round : Window)
	{
		Indices.Add(Round.Index);
	}
	Indices.Sort();
	return Indices[Indices.Num() / 2];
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
	// The check of the first start, not the engine's own: that one reads a card's speed before it is up, on another scale (#10513).
	return Judge(FMattekarQuietGpuCheck::MeasureNow(), OutputResolution, bVendorUpscaler);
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
	const bool bAmd = GRHIVendorId == static_cast<uint32>(EGpuVendorId::Amd);
	if (Result.bValid)
	{
		Result.RecommendedTier = RecommendTier(Result.GpuPerfIndex, bVendorUpscaler, bAmd);
	}
	UE_LOG(LogAcUi, Display,
		TEXT("Hardware benchmark: GPU index %.1f (x%.2f for %dx%d) -> %.1f against the %s row, tier %d"),
		Result.RawGpuPerfIndex, Result.GpuMultiplier, OutputResolution.X, OutputResolution.Y,
		Result.GpuPerfIndex, !bVendorUpscaler ? TEXT("TSR") : bAmd ? TEXT("AMD") : TEXT("DLSS/FSR"),
		Result.RecommendedTier);
	return Result;
}
