#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

/**
 * #10102: the startup hardware check without its wait. It draws the engine benchmark's five weighted passes with the engine's
 * own shaders and the same work per pass, but only as often as a steady reading needs, and nothing waits for them: Sample
 * hands them to the graphics card while the game still loads, and Poll reads the times once they are there.
 */
class FMattekarQuietGpuCheck final
{
public:
	enum class EState : uint8
	{
		Idle,
		Running,
		Done,
		/** This renderer cannot take the passes, or has no usable timer queries. */
		Unavailable
	};

	~FMattekarQuietGpuCheck();

	/** Takes a sample, a longer one on a card known to be fast. The best counts: see MattekarHardwareBenchmark::NeedsSecondSample. */
	void Sample();
	/** Asks after the samples: Running until each has reported, then Done if any could measure. Never blocks. */
	EState Poll();
	/** The GPU index as Scalability::BenchmarkQualityLevels(10) reports it. Valid once Done. */
	float GetGpuPerfIndex() const;

	struct FShared;

private:
	TArray<TSharedPtr<FShared, ESPMode::ThreadSafe>> Samples;
};
