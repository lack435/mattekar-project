#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"

/**
 * Recommends an Overall Quality tier (0 Low .. 3 Epic) for this PC from the GPU index
 * FMattekarQuietGpuCheck measures with the engine benchmark's shaders. The index is scaled to its
 * 1920x1080 equivalent (an output below 1080p is left unboosted) and compared with the threshold
 * row for the upscaler that will run: DLSS and FSR share one row, the engine's TSR (which renders
 * the upper tiers at a higher fraction) has its own, and so has an AMD card. The rows live in DefaultScalability.ini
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
	const TArray<float>& DefaultAmdThresholds();

	/**
	 * The GPU index RecommendTier compares: the measured index at its 1920x1080 equivalent,
	 * or the measured index itself for an output below 1080p (see GpuMultiplierForResolution).
	 */
	float ScaleGpuIndex(float RawGpuPerfIndex, FIntPoint OutputResolution);

	/** Tier for an already-scaled GPU index against the row for the upscaler that will run. */
	int32 RecommendTier(float GpuPerfIndex, bool bVendorUpscaler, bool bAmd);

	/**
	 * #10513: the GPU index once the card runs at its full speed. A driver raises an idle card's clock in steps, and each looks
	 * steady: an RTX 3080 Ti read 130, 200 and 710 for up to 0.22 s each before its 845, an RX 9070 XT 430 to 1140 by luck. So
	 * the best counts once it has held for longer than a step. It is a median, so an odd round changes nothing.
	 */
	class FSteadyIndex final
	{
	public:
		/** A round that kept the card busy for Seconds and read Index. */
		void Add(double Seconds, float Index);
		/** The best has held, or the card has been given as long as it gets. */
		bool IsSettled() const;
		/** The best so far, -1 before the first round. */
		float GetIndex() const;
		double GetBusySeconds() const { return BusySeconds; }
		/** Its way up, for the log: "130 at 0.10s, 710 at 0.43s". */
		const FString& GetClimb() const { return Climb; }

	private:
		struct FRound
		{
			double Seconds = 0.0;
			float Index = 0.0f;
		};
		float WindowMedian() const;

		/** The latest rounds: the median is over these. */
		TArray<FRound> Window;
		double WindowSeconds = 0.0;
		double BusySeconds = 0.0;
		double RoseSeconds = 0.0;
		float Best = -1.0f;
		/** Best when it last counted as a rise, so a slow climb counts too. */
		float RoseTo = -1.0f;
		FString Climb;
	};

	/** #10112: the starts that may still check after a startup check that recommended Tier: one more look at the lowest. */
	int32 ChecksLeftAfter(int32 ChecksLeft, int32 Tier);

	/**
	 * Run the benchmark and recommend a tier. bVendorUpscaler is whether DLSS or FSR will
	 * reconstruct at the settings being recommended. Blocks the game thread for a second or two.
	 */
	FResult Run(FIntPoint OutputResolution, bool bVendorUpscaler);

	/** The recommendation for a GPU index that is already measured; bValid is false for one of zero or less. */
	FResult Judge(float RawGpuPerfIndex, FIntPoint OutputResolution, bool bVendorUpscaler);
}
