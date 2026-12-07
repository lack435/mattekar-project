#include "AcAnimationCursorSampler.h"

#include "Math/UnrealMathUtility.h"

void FAcAnimationCursorSampler::Reset()
{
	Head = 0;
	Count = 0;
}

const FAcAnimationCursorSampler::FEntry& FAcAnimationCursorSampler::At(int32 Index) const
{
	return Entries[(Head + Index) % Capacity];
}

bool FAcAnimationCursorSampler::Observe(const FObservation& Observation)
{
	if (!FMath::IsFinite(Observation.ObservedTime))
	{
		return false;
	}
	if (Count != 0)
	{
		const FEntry& Previous = At(Count - 1);
		if (Previous.Observation.ObjectEpoch != Observation.ObjectEpoch ||
			!(Previous.Observation.SourceEpoch == Observation.SourceEpoch))
		{
			Reset();
		}
		else if (Observation.SourceFrameIndex <= Previous.LastHeardSourceFrameIndex ||
			Observation.ObservedTime <= Previous.LastHeardTime)
		{
			return false;
		}
	}
	FEntry Entry;
	Entry.Observation = Observation;
	Entry.LastHeardSourceFrameIndex = Observation.SourceFrameIndex;
	Entry.LastHeardTime = Observation.ObservedTime;
	Entry.bValid = IsValid(Observation);
	Entry.bCanPredict = Entry.bValid;
	if (Count != 0)
	{
		FEntry Previous = At(Count - 1);
		if (Previous.bValid && Entry.bValid && Compatible(Previous.Observation, Observation))
		{
			const double SinceReport = Observation.ObservedTime - Previous.LastHeardTime;
			if (Previous.Observation.Cursor == Observation.Cursor && SinceReport <= MaxPredictionSeconds)
			{
				// Reports arrive faster than the simulation moves. Keep the earliest distinct
				// cursor knot so the next movement spans its real cadence, not the last report.
				FEntry& Held = Entries[(Head + Count - 1) % Capacity];
				Held.LastHeardSourceFrameIndex = Observation.SourceFrameIndex;
				Held.LastHeardTime = Observation.ObservedTime;
				Held.bCanPredict = false;
				return true;
			}
			const double SinceKnot = Observation.ObservedTime - Previous.Observation.ObservedTime;
			const double StepSeconds = Observation.SignedFps != 0.0
				? (Observation.Cursor - Previous.Observation.Cursor) / Observation.SignedFps : 0.0;
			if (SinceKnot > MaxPredictionSeconds && SinceReport <= MaxPredictionSeconds &&
				Previous.LastHeardTime > Previous.Observation.ObservedTime &&
				StepSeconds > 0.0 && StepSeconds <= MaxPredictionSeconds)
			{
				// A long fresh hold is not a transport gap. Add a stationary knot near the
				// resumed step, backdated by at most its signed-rate duration, so delayed
				// presentation neither creeps through the hold nor jumps a whole frame.
				FEntry Restart = Previous;
				Restart.Observation.ObservedTime = FMath::Max(Previous.Observation.ObservedTime,
					FMath::Min(Previous.LastHeardTime, Observation.ObservedTime - StepSeconds));
				Restart.Observation.SourceFrameIndex = Previous.LastHeardSourceFrameIndex;
				Restart.bCanPredict = false;
				Append(Restart);
				Previous = Restart;
			}
		}
		double Delta = 0.0;
		Entry.bCanPredict = TryDelta(Previous, Entry, Delta) && FMath::Abs(Delta) > 0.00001;
	}
	Append(Entry);
	return true;
}

void FAcAnimationCursorSampler::Append(const FEntry& Entry)
{
	if (Count == Capacity)
	{
		Head = (Head + 1) % Capacity;
		--Count;
	}
	Entries[(Head + Count) % Capacity] = Entry;
	++Count;
}

FAcAnimationCursorSampler::FSample FAcAnimationCursorSampler::Sample(double DisplayTime, double Now) const
{
	if (Count == 0 || !FMath::IsFinite(DisplayTime) || !FMath::IsFinite(Now) || DisplayTime > Now)
	{
		return {};
	}
	int32 LeftIndex = 0;
	while (LeftIndex + 1 < Count && At(LeftIndex + 1).Observation.ObservedTime <= DisplayTime)
	{
		++LeftIndex;
	}
	const FEntry& Left = At(LeftIndex);
	if (!Left.bValid || Left.Observation.ObservedTime > Now)
	{
		return {};
	}
	FSample Result;
	Result.Mode = EMode::Observed;
	Result.Node = Left.Observation;
	Result.RawCursor = Left.Observation.Cursor;
	Result.Cursor = ClampCursor(Left.Observation, Result.RawCursor);
	if (DisplayTime <= Left.Observation.ObservedTime)
	{
		return Result;
	}
	if (LeftIndex + 1 < Count)
	{
		const FEntry& Right = At(LeftIndex + 1);
		double Delta = 0.0;
		if (Right.Observation.ObservedTime <= Now && TryDelta(Left, Right, Delta))
		{
			const double Alpha = (DisplayTime - Left.Observation.ObservedTime) /
				(Right.Observation.ObservedTime - Left.Observation.ObservedTime);
			Result.RawCursor = WrapObservedCursor(Left.Observation, Left.Observation.Cursor + Delta * Alpha);
			Result.Cursor = ClampCursor(Left.Observation, Result.RawCursor);
			Result.Mode = EMode::Interpolated;
		}
		else if (Right.bValid && Compatible(Left.Observation, Right.Observation) &&
			Right.Observation.ObservedTime - Left.Observation.ObservedTime > MaxPredictionSeconds)
		{
			// Learning a late compatible endpoint must not retract a phase already displayed.
			ApplyBoundedPrediction(Left, DisplayTime, Result);
		}
		// Never predict through a known different node, invalid sample or ambiguous short seam.
		return Result;
	}
	ApplyBoundedPrediction(Left, DisplayTime, Result);
	return Result;
}

bool FAcAnimationCursorSampler::IsValid(const FObservation& Observation)
{
	constexpr uint32 KnownFlags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
	return Observation.SourceEpoch.IsValid() && Observation.ObjectEpoch != 0 &&
		(Observation.Flags & AC_PLAYBACK_VALID) != 0 && (Observation.Flags & ~KnownFlags) == 0 &&
		(Observation.AnimationId >> 24) == 3 && Observation.LowFrame >= 0 &&
		Observation.HighFrame >= Observation.LowFrame &&
		FMath::IsFinite(Observation.SignedFps) && FMath::IsFinite(Observation.Cursor) &&
		Observation.Cursor >= Observation.LowFrame &&
		Observation.Cursor < static_cast<double>(Observation.HighFrame) + 1.0;
}

bool FAcAnimationCursorSampler::Compatible(const FObservation& Left, const FObservation& Right)
{
	return Left.ObjectEpoch == Right.ObjectEpoch && Left.SourceEpoch == Right.SourceEpoch &&
		Left.AnimationId == Right.AnimationId && Left.Generation == Right.Generation &&
		Left.LowFrame == Right.LowFrame && Left.HighFrame == Right.HighFrame &&
		Left.SignedFps == Right.SignedFps && Left.Flags == Right.Flags;
}

bool FAcAnimationCursorSampler::TryDelta(const FEntry& Left, const FEntry& Right, double& OutDelta)
{
	const FObservation& A = Left.Observation;
	const FObservation& B = Right.Observation;
	const double Seconds = B.ObservedTime - A.ObservedTime;
	if (!Left.bValid || !Right.bValid || !Compatible(A, B) ||
		Seconds <= 0.0 || Seconds > MaxPredictionSeconds)
	{
		return false;
	}
	OutDelta = B.Cursor - A.Cursor;
	if (A.SignedFps == 0.0)
	{
		return OutDelta == 0.0;
	}
	const double Expected = A.SignedFps * Seconds;
	const double Span = static_cast<double>(A.HighFrame) - A.LowFrame + 1.0;
	if (OutDelta * A.SignedFps < 0.0)
	{
		if ((A.Flags & AC_PLAYBACK_CYCLIC) == 0 || FMath::Abs(Expected) >= Span * 0.5)
		{
			return false;
		}
		OutDelta += A.SignedFps > 0.0 ? Span : -Span;
	}
	// Repeated fresh values are held, never repeatedly restarted prediction anchors.
	if (OutDelta == 0.0)
	{
		return true;
	}
	// Bound observed correction to half a frame or half the expected signed progress.
	return OutDelta * A.SignedFps > 0.0 &&
		FMath::Abs(OutDelta - Expected) <= FMath::Max(0.5, FMath::Abs(Expected) * 0.5);
}

double FAcAnimationCursorSampler::ClampCursor(const FObservation& Node, double Cursor)
{
	return FMath::Clamp(Cursor, static_cast<double>(Node.LowFrame), static_cast<double>(Node.HighFrame));
}

void FAcAnimationCursorSampler::ApplyBoundedPrediction(
	const FEntry& Entry, double DisplayTime, FSample& OutSample)
{
	if (Entry.bCanPredict && Entry.Observation.SignedFps != 0.0)
	{
		// Advance on display time once, then hold that endpoint. Stale wall-clock age cannot
		// retract it; a real source correction still wins at that observation's timestamp.
		const double Advance = FMath::Clamp(DisplayTime - Entry.Observation.ObservedTime,
			0.0, MaxPredictionSeconds);
		const double Predicted = Entry.Observation.Cursor + Entry.Observation.SignedFps * Advance;
		// First-cyclic does not prove the next node's DID/range, so prediction never wraps.
		// Preserve an observed fractional final interval without moving it backward to HighFrame.
		OutSample.RawCursor = Entry.Observation.SignedFps > 0.0
			? FMath::Min(Predicted, FMath::Max(Entry.Observation.Cursor,
				static_cast<double>(Entry.Observation.HighFrame)))
			: FMath::Max(Predicted, static_cast<double>(Entry.Observation.LowFrame));
		OutSample.Cursor = ClampCursor(Entry.Observation, OutSample.RawCursor);
		OutSample.Mode = EMode::Predicted;
	}
}

double FAcAnimationCursorSampler::WrapObservedCursor(const FObservation& Node, double Cursor)
{
	if ((Node.Flags & AC_PLAYBACK_CYCLIC) == 0)
	{
		return Cursor;
	}
	const double Span = static_cast<double>(Node.HighFrame) - Node.LowFrame + 1.0;
	double Offset = FMath::Fmod(Cursor - Node.LowFrame, Span);
	if (Offset < 0.0)
	{
		Offset += Span;
	}
	return Node.LowFrame + Offset;
}
