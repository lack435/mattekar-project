#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"

/**
 * Recommends an Overall Quality tier (0 Low .. 3 Epic) for this PC from the engine's
 * synthetic GPU benchmark. The measured GPU index is scaled to its 1920x1080 equivalent (an
 * output below 1080p is left unboosted) and compared with the threshold row for the upscaler
 * that will run: DLSS and FSR share one row, the engine's TSR (which renders the upper tiers
 * at a higher fraction) has its own. The rows live in DefaultScalability.ini
 * [Mattekar.Benchmark], with the calibration that produced them.
 */
namespace MattekarHardwareBenchmark
{
	struct FResult
	{
		/** False when the benchmark produced no measurement; nothing is recommended. */
		bool bValid = false;
		/** The GPU index as measured, before any scaling. */
		float RawGpuPerfIndex = -1.0f;
		/** The GPU index compared with the thresholds: scaled for the output resolution. */
		float GpuPerfIndex = -1.0f;
		float GpuMultiplier = 1.0f;
		bool bVendorUpscaler = false;
		int32 RecommendedTier = -1;
	};

	/**
	 * Scale that turns a GPU index into its 1920x1080 equivalent for the output resolution
	 * the player renders at: tier costs grow with output pixels (each tier's upscaler
	 * fraction is relative to the output), so 4K needs four times the GPU of 1080p. Outputs
	 * below 1080p get no bonus (at most 1): part of each frame does not shrink with pixels.
	 */
	float GpuMultiplierForResolution(FIntPoint OutputResolution);

	/**
	 * Parse a threshold row ("100 228 346"): the scaled GPU index at which Medium, High and
	 * Epic start. False (OutValues untouched) unless exactly three finite, positive,
	 * increasing values parse.
	 */
	bool ParseThresholds(const FString& Row, TArray<float>& OutValues);

	/** The fallback rows RecommendTier uses when the ini row is missing or malformed. */
	const TArray<float>& DefaultVendorThresholds();
	const TArray<float>& DefaultTsrThresholds();

	/**
	 * The GPU index RecommendTier compares: the measured index at its 1920x1080 equivalent,
	 * or the measured index itself for an output below 1080p (see GpuMultiplierForResolution).
	 */
	float ScaleGpuIndex(float RawGpuPerfIndex, FIntPoint OutputResolution);

	/** Tier for an already-scaled GPU index against the row for the upscaler that will run. */
	int32 RecommendTier(float GpuPerfIndex, bool bVendorUpscaler);

	/**
	 * A driver changes the card's speed by itself while a game starts, and first samples came out up to a quarter too low (RTX
	 * 5050 Laptop, Intel Arrow Lake graphics, RX 9070 XT): whether that much could hide a higher tier.
	 */
	bool NeedsSecondSample(float RawGpuPerfIndex, FIntPoint OutputResolution, bool bVendorUpscaler);

	/** #10112: the starts that may still check after a startup check that recommended Tier: one more look at the lowest. */
	int32 ChecksLeftAfter(int32 ChecksLeft, int32 Tier);

	/**
	 * Run the benchmark and recommend a tier. bVendorUpscaler is whether DLSS or FSR will
	 * reconstruct at the settings being recommended. Blocks the game thread for seconds.
	 */
	FResult Run(FIntPoint OutputResolution, bool bVendorUpscaler);

	/** The recommendation for a GPU index that is already measured; bValid is false for one of zero or less. */
	FResult Judge(float RawGpuPerfIndex, FIntPoint OutputResolution, bool bVendorUpscaler);
}
