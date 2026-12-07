#pragma once

#include "AcPresentationFrame.h"

/** Source-node cursor history sampled on the object's delayed presentation clock. */
class ACBRIDGE_API FAcAnimationCursorSampler final
{
public:
	struct FObservation
	{
		uint64 SourceFrameIndex = 0;
		double ObservedTime = 0.0;
		uint64 ObjectEpoch = 0;
		FPresentationSourceEpochV1 SourceEpoch;
		uint32 AnimationId = 0;
		uint32 Generation = 0;
		int32 LowFrame = 0;
		int32 HighFrame = 0;
		double SignedFps = 0.0;
		uint32 Flags = 0;
		double Cursor = 0.0;
	};

	enum class EMode : uint8
	{
		Invalid,
		Observed,
		Interpolated,
		Predicted
	};

	struct FSample
	{
		EMode Mode = EMode::Invalid;
		/** Historical node owning the sample; its Cursor is the original observation. */
		FObservation Node;
		/** Fractional source cursor, retaining the observed final-frame interval. */
		double RawCursor = 0.0;
		/** Pose cursor clamped to authored keys; this does not synthesize a loop-seam pose. */
		double Cursor = 0.0;
		bool IsValid() const { return Mode != EMode::Invalid; }
	};

	/** False for duplicate/out-of-order source frames or timestamps; they never refresh age. */
	bool Observe(const FObservation& Observation);
	FSample Sample(double DisplayTime, double Now) const;
	void Reset();

private:
	struct FEntry
	{
		FObservation Observation;
		uint64 LastHeardSourceFrameIndex = 0;
		double LastHeardTime = 0.0;
		bool bValid = false;
		bool bCanPredict = false;
	};

	static constexpr int32 Capacity = 32;
	static constexpr double MaxPredictionSeconds = 0.100;
	FEntry Entries[Capacity]{};
	int32 Head = 0;
	int32 Count = 0;

	const FEntry& At(int32 Index) const;
	void Append(const FEntry& Entry);
	static bool IsValid(const FObservation& Observation);
	static bool Compatible(const FObservation& Left, const FObservation& Right);
	static bool TryDelta(const FEntry& Left, const FEntry& Right, double& OutDelta);
	static double ClampCursor(const FObservation& Node, double Cursor);
	static double WrapObservedCursor(const FObservation& Node, double Cursor);
	static void ApplyBoundedPrediction(const FEntry& Entry, double DisplayTime, FSample& OutSample);
};
