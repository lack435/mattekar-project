#include "AcRuntimeSkeletalAssembly.h"

#include "AcRuntimeAnimCodec.h"

EAcSkeletalAssembleResult AcRuntimeSkeletalAssembly::BuildPoseStream(
	const FAcRuntimeRigidAnimationData& SourceAnimation, FAcRuntimeSkeletalAssembly& Out,
	FString& OutError, const FAcSkeletalAssembleControl& Control)
{
	// A loop that restarts after a partial turn bakes as the closed cycle of its repeats, so it keeps
	// turning instead of popping back (raw clips are authoritative cursors and never unroll).
	FAcRuntimeRigidAnimationData Unrolled;
	const FAcRuntimeRigidAnimationData& Animation = (SourceAnimation.MotionKey >> 24) != 0x03 &&
		FAcRuntimeRigidAnimation::UnrollTurningLoop(SourceAnimation, Unrolled) ? Unrolled : SourceAnimation;
	auto ClearStream = [&Out]()
	{
		Out.PoseStream.Empty();
		Out.TrackCount = 0;
		Out.RawPartCount = 0;
		Out.KeyCount = 0;
		Out.Duration = 0.0f;
		Out.StaticAngularVelocity = FVector3f::ZeroVector;
	};
	ClearStream();
	auto Fail = [&ClearStream](EAcSkeletalAssembleResult Result)
	{
		ClearStream();
		return Result;
	};
	if (!FMath::IsFinite(Animation.DurationSeconds) || Animation.DurationSeconds <= 0.0f
		|| Animation.DurationSeconds > 600.0f || Animation.PartCount <= 0
		|| Animation.PartCount >= 256 || Animation.BindPose.Num() != Animation.PartCount)
	{
		OutError = TEXT("animation duration or part count exceeds pose stream bounds");
		return Fail(EAcSkeletalAssembleResult::Error);
	}

	const FAcRuntimeRigidAnimationData::FClip* RawClip = nullptr;
	if ((Animation.MotionKey >> 24) == 0x03)
	{
		RawClip = Animation.Clips.Find(Animation.MotionKey);
		// Raw variants are full authored clips. Validate that contract before using direct
		// frame indexing; a sliced/reversed descriptor must not silently acquire raw timing.
		if (!RawClip || RawClip->FrameCount <= 0 || RawClip->FrameCount > 18000
			|| RawClip->PartCount <= 0
			|| RawClip->Samples.Num() != static_cast<int64>(RawClip->FrameCount) * RawClip->PartCount
			|| Animation.Segments.Num() != 1 || Animation.bLooping)
		{
			OutError = TEXT("raw animation does not describe a complete authored clip");
			return Fail(EAcSkeletalAssembleResult::Error);
		}
		const FAcRuntimeRigidAnimationData::FSegment& Segment = Animation.Segments[0];
		if (Segment.AnimationId != Animation.MotionKey || Segment.LowFrame != 0
			|| Segment.HighFrame != RawClip->FrameCount - 1
			|| Segment.SampleCount != RawClip->FrameCount || Segment.FramesPerSecond != 30.0f
			|| Segment.StartSeconds != 0.0f || Segment.bReverse || Segment.bHold)
		{
			OutError = TEXT("raw animation has sliced or retimed segment metadata");
			return Fail(EAcSkeletalAssembleResult::Error);
		}
	}

	Out.TrackCount = Animation.PartCount + 1;
	Out.RawPartCount = RawClip ? RawClip->PartCount : 0;
	// The extra raw key holds the last pose through its complete frame interval. No raw
	// frame is interpolated/resampled during assembly, including one-frame static clips.
	Out.KeyCount = RawClip ? RawClip->FrameCount + 1
		: FMath::Max(2, FMath::RoundToInt(Animation.DurationSeconds * 60.0f) + 1);
	Out.Duration = RawClip ? static_cast<float>(RawClip->FrameCount) / 30.0f
		: Animation.DurationSeconds;
	Out.StaticAngularVelocity = Animation.StaticAngularVelocity;
	const int64 StreamBytes =
		FAcRuntimeCompressedAnimData::ExpectedByteCount(Out.TrackCount, Out.KeyCount);
	constexpr int64 MaxPoseStreamBytes = 512 * 1024 * 1024;
	if (Out.KeyCount > 200000 || StreamBytes <= 0 || StreamBytes > MaxPoseStreamBytes)
	{
		OutError = TEXT("animation pose stream exceeds allocation bounds");
		return Fail(EAcSkeletalAssembleResult::Error);
	}
	if (StreamBytes > Control.MaxBytes)
	{
		OutError = TEXT("prepared runtime skeletal animation exceeds the cache budget");
		return Fail(EAcSkeletalAssembleResult::BudgetRejected);
	}
	if (Control.Cancellation && Control.Cancellation->Load())
	{
		return Fail(EAcSkeletalAssembleResult::Cancelled);
	}
	Out.PoseStream.SetNumUninitialized(static_cast<int32>(StreamBytes));
	const bool bLoopSeamContinuous = RawClip || FAcRuntimeRigidAnimation::IsLoopSeamContinuous(Animation);
	TArray<FTransform3f> Pose;
	for (int32 KeyIndex = 0; KeyIndex < Out.KeyCount; ++KeyIndex)
	{
		if (Control.Cancellation && Control.Cancellation->Load())
		{
			return Fail(EAcSkeletalAssembleResult::Cancelled);
		}
		if (RawClip)
		{
			Pose = Animation.BindPose;
			const int32 FrameIndex = FMath::Min(KeyIndex, RawClip->FrameCount - 1);
			for (int32 PartIndex = 0; PartIndex < FMath::Min(Animation.PartCount, RawClip->PartCount);
				++PartIndex)
			{
				Pose[PartIndex] = RawClip->Samples[FrameIndex * RawClip->PartCount + PartIndex];
			}
		}
		else
		{
			const float Time = Animation.DurationSeconds
				* (static_cast<float>(KeyIndex) / static_cast<float>(Out.KeyCount - 1));
			if (!FAcRuntimeRigidAnimation::Evaluate(Animation, Time, bLoopSeamContinuous, Pose, OutError))
			{
				return Fail(EAcSkeletalAssembleResult::Error);
			}
		}
		if (Pose.Num() != Animation.PartCount)
		{
			OutError = TEXT("animation evaluator returned an inconsistent part count");
			return Fail(EAcSkeletalAssembleResult::Error);
		}
		const int64 Offset = static_cast<int64>(KeyIndex) * Out.TrackCount * sizeof(FTransform3f);
		const FTransform3f Root = FTransform3f::Identity;
		FMemory::Memcpy(Out.PoseStream.GetData() + Offset, &Root, sizeof(Root));
		FMemory::Memcpy(Out.PoseStream.GetData() + Offset + sizeof(Root), Pose.GetData(),
			static_cast<int64>(Pose.Num()) * sizeof(FTransform3f));
	}
	return EAcSkeletalAssembleResult::Success;
}
