#pragma once

// The ADR 0022 Original-View performance-metrics service, extracted from
// UAcLegacyViewDomain. It owns the rolling per-quantity sample buffers, the
// frame-interval clock and stall counter, the current measured client
// resolution, and the p95 / budget / capability derivations over them.
// UAcLegacyViewDomain owns one instance (NewObject in Initialize) and its metric
// methods became thin null-safe delegators, so every external caller of the
// domain's metric API is untouched. Behavior is preserved verbatim from the
// domain's former metric path.

#include "UObject/Object.h"
#include "AcLegacyViewPerformance.generated.h"

UCLASS()
class UAcLegacyViewPerformance : public UObject
{
	GENERATED_BODY()

public:
	// One sample of each measured quantity, in milliseconds. Non-finite or
	// negative values are dropped, and each buffer keeps only the most recent
	// AC_LEGACY_PERFORMANCE_SAMPLE_CAPACITY samples (oldest evicted first).
	void RecordEntryLatency(float Ms);
	void RecordReturnLatency(float Ms);
	void RecordInputLatency(float Ms);
	void RecordFrameAge(float Ms);
	void RecordRemasteredCpu(float Ms);
	void RecordConsumerRead(float Ms);
	void RecordConsumerUpload(float Ms);
	void RecordAppFrame(float Ms);
	void RecordGameThread(float Ms);
	void RecordRenderThread(float Ms);
	void RecordGpuFrame(float Ms);
	// Fold one accepted-frame timestamp into the frame-interval distribution: the
	// interval since the previous accepted frame becomes a sample, an interval
	// over 200 ms bumps the stall counter, and the clock advances. The first frame
	// after a clock reset only seeds the clock. Owns the last-fresh-frame time.
	void RecordFrameInterval(double AcceptedSeconds);
	// Restart the interval clock without touching the buffers, so the intentional
	// Remastered gap between sessions is not scored as a capture stall on re-entry.
	void ResetFrameIntervalClock();

	float EntryLatencyP95Ms() const;
	float ReturnLatencyP95Ms() const;
	float InputLatencyP95Ms() const;
	float FrameAgeP95Ms() const;
	float RemasteredCpuP95Ms() const;
	float ConsumerReadP95Ms() const;
	float ConsumerUploadP95Ms() const;
	float AppFrameP95Ms() const;
	float GameThreadP95Ms() const;
	float RenderThreadP95Ms() const;
	float GpuFrameP95Ms() const;
	// Read every status tick, so its p95 is cached and recomputed only when a new
	// interval sample arrives.
	float FrameIntervalP95Ms() const;
	float FreshFramesPerSecond() const;

	int32 SampleCount() const;
	bool HasEnoughSamples() const;
	bool IsWithinBudget(float* OutFrameIntervalP95Ms = nullptr) const;

	uint32 GetStallCount() const { return StallCount; }
	uint32 GetWidth() const { return Width; }
	uint32 GetHeight() const { return Height; }

	FString CapabilitySummary() const;
	FText PlayerCapabilitySummary() const;
	bool HasSettledPlayerCapability() const;

	// Adopt a client resolution: clear every buffer, the stall counter, the p95
	// cache and the interval clock, and record the new dimensions.
	void ResetResolution(uint32 InWidth, uint32 InHeight);
	// Drop all per-session metric state (Deinitialize).
	void Reset() { ResetResolution(0u, 0u); }

private:
	// A rolling fixed-capacity sample buffer: newest-wins eviction and the ADR
	// 0022 p95. One per measured quantity.
	struct FSampleBuffer
	{
		TArray<float> Samples;
		void Add(float Value);
		float P95() const;
		int32 Num() const { return Samples.Num(); }
		void Reset() { Samples.Reset(); }
	};

	FSampleBuffer EntryLatency;
	FSampleBuffer ReturnLatency;
	FSampleBuffer InputLatency;
	FSampleBuffer FrameAge;
	FSampleBuffer RemasteredCpu;
	FSampleBuffer ConsumerRead;
	FSampleBuffer ConsumerUpload;
	FSampleBuffer AppFrame;
	FSampleBuffer GameThread;
	FSampleBuffer RenderThread;
	FSampleBuffer GpuFrame;
	FSampleBuffer FrameInterval;

	double LastFreshFrameSeconds = 0.0;
	mutable float CachedFrameIntervalP95Ms = 0.0f;
	mutable bool bFrameIntervalP95Dirty = true;
	uint32 StallCount = 0u;
	uint32 Width = 0u;
	uint32 Height = 0u;
};
