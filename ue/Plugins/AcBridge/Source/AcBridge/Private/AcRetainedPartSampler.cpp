#include "AcRetainedPartSampler.h"

#include "Math/Quat.h"

bool FAcRetainedPartSampler::FSample::Matches(const FAcAnimationCursorSampler::FObservation& Other) const
{
	return Node.SourceEpoch == Other.SourceEpoch && Node.ObjectEpoch == Other.ObjectEpoch &&
		Node.AnimationId == Other.AnimationId && Node.Generation == Other.Generation &&
		Node.LowFrame == Other.LowFrame && Node.HighFrame == Other.HighFrame &&
		Node.SignedFps == Other.SignedFps && Node.Flags == Other.Flags;
}

static bool ValidRetainedPose(const AcAnimationPartPose& Pose)
{
	const AcQuat& Q = Pose.rotation;
	const double Norm = double(Q.w) * Q.w + double(Q.x) * Q.x + double(Q.y) * Q.y + double(Q.z) * Q.z;
	return Pose.cell_id != 0 && FMath::IsFinite(Pose.origin.x) && FMath::IsFinite(Pose.origin.y) &&
		FMath::IsFinite(Pose.origin.z) && FMath::IsFinite(Norm) && Norm >= 0.5 && Norm <= 1.5;
}

static bool SameRetainedPoses(const FAcRetainedPartSampler::FSample& A,
	const FAcRetainedPartSampler::FSample& B)
{
	if (!A.Matches(B.Node) || A.SetupId != B.SetupId || A.FirstPart != B.FirstPart ||
		A.LiveParts != B.LiveParts || A.bComplete != B.bComplete || A.bHeld != B.bHeld ||
		A.Poses.Num() != B.Poses.Num())
	{
		return false;
	}
	return A.Poses.IsEmpty() || FMemory::Memcmp(A.Poses.GetData(), B.Poses.GetData(),
		A.Poses.Num() * sizeof(AcAnimationPartPose)) == 0;
}

void FAcRetainedPartSampler::Append(FEntry&& Entry)
{
	if (Entries.Num() == 32)
	{
		Entries.RemoveAt(0, 1, EAllowShrinking::No);
	}
	Entries.Add(MoveTemp(Entry));
}

bool FAcRetainedPartSampler::Observe(const FAcAnimationCursorSampler::FObservation& Node,
	const AcObject& Object, const AcAnimationPartFrame* Frame, int32 ObjectIndex)
{
	if (!FMath::IsFinite(Node.ObservedTime)) { return false; }
	if (!Entries.IsEmpty())
	{
		const FEntry& Last = Entries.Last();
		if (!(Last.Sample.Node.SourceEpoch == Node.SourceEpoch) ||
			Last.Sample.Node.ObjectEpoch != Node.ObjectEpoch || Last.Sample.SetupId != Object.setup_id)
		{
			Reset();
		}
		else if (Node.SourceFrameIndex <= Last.LastFrame || Node.ObservedTime <= Last.LastTime)
		{
			return false;
		}
	}
	FEntry Entry;
	FSample& Sample = Entry.Sample;
	Sample.Node = Node;
	Sample.SetupId = Object.setup_id;
	Entry.LastFrame = Node.SourceFrameIndex;
	Entry.LastTime = Node.ObservedTime;
	if (Node.SourceEpoch.IsValid() && Node.ObjectEpoch != 0 && Frame &&
		Frame->frame_index == Node.SourceFrameIndex && Frame->object_count <= AC_BRIDGE_MAX_OBJECTS &&
		Frame->pose_count <= AC_ANIMATION_MAX_POSES && ObjectIndex >= 0 && uint32(ObjectIndex) < Frame->object_count)
	{
		const AcAnimationPartRange& Range = Frame->ranges[ObjectIndex];
		const uint32 Count = Range.live_parts - FMath::Min(Range.first_part, Range.live_parts);
		constexpr uint32 Known = AC_ANIMATION_PART_COMPLETE | AC_ANIMATION_PART_HELD;
		if (Range.object_id == Object.object_id && Range.setup_id == Object.setup_id &&
			Range.animation_id == Node.AnimationId && Range.playback_seq == Node.Generation &&
			(Range.flags & AC_ANIMATION_PART_COMPLETE) != 0 && (Range.flags & ~Known) == 0 &&
			Range.live_parts > 0 && Range.live_parts <= AC_ANIMATION_MAX_PARTS &&
			Range.first_part <= Range.live_parts && Range.pose_offset <= Frame->pose_count &&
			Count <= Frame->pose_count - Range.pose_offset &&
			((Range.flags & AC_ANIMATION_PART_HELD) == 0 || Range.first_part == 0))
		{
			Sample.FirstPart = Range.first_part;
			Sample.LiveParts = Range.live_parts;
			Sample.bHeld = (Range.flags & AC_ANIMATION_PART_HELD) != 0;
			Sample.bComplete = true;
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				if (!ValidRetainedPose(Frame->poses[Range.pose_offset + Index]))
				{
					Sample.bComplete = false;
					break;
				}
			}
			if (Sample.bComplete) { Sample.Poses.Append(Frame->poses + Range.pose_offset, Count); }
		}
	}
	if (!Entries.IsEmpty())
	{
		FEntry& Last = Entries.Last();
		if (SameRetainedPoses(Last.Sample, Sample) && Node.ObservedTime - Last.LastTime <= 0.1)
		{
			Last.LastFrame = Node.SourceFrameIndex;
			Last.LastTime = Node.ObservedTime;
			return true;
		}
		// A fresh stationary hold is not permission to interpolate across its entire duration.
		if (Last.Sample.Matches(Node) && Last.LastTime > Last.Sample.Node.ObservedTime &&
			Node.ObservedTime - Last.Sample.Node.ObservedTime > 0.1)
		{
			FEntry Restart = Last;
			Restart.Sample.Node.ObservedTime = Last.LastTime;
			Restart.Sample.Node.SourceFrameIndex = Last.LastFrame;
			Append(MoveTemp(Restart));
		}
	}
	Append(MoveTemp(Entry));
	return true;
}

FAcRetainedPartSampler::FSample FAcRetainedPartSampler::Sample(double DisplayTime, double Now) const
{
	if (Entries.IsEmpty() || !FMath::IsFinite(DisplayTime) || !FMath::IsFinite(Now) || DisplayTime > Now)
	{
		return {};
	}
	int32 Left = 0;
	while (Left + 1 < Entries.Num() && Entries[Left + 1].Sample.Node.ObservedTime <= DisplayTime) { ++Left; }
	FSample Result = Entries[Left].Sample;
	if (Result.Node.ObservedTime > Now) { return {}; }
	if (!Result.bComplete || DisplayTime <= Result.Node.ObservedTime || Left + 1 == Entries.Num()) { return Result; }
	const FSample& Right = Entries[Left + 1].Sample;
	const double Span = Right.Node.ObservedTime - Result.Node.ObservedTime;
	if (!Right.bComplete || !Result.Matches(Right.Node) || Result.FirstPart != Right.FirstPart ||
		Result.LiveParts != Right.LiveParts || Result.bHeld != Right.bHeld || Span > 0.1 ||
		Right.Node.ObservedTime > Now) { return Result; }
	for (int32 Index = 0; Index < Result.Poses.Num(); ++Index)
	{
		if (Result.Poses[Index].cell_id != Right.Poses[Index].cell_id) { return Result; }
	}
	const double Alpha = (DisplayTime - Result.Node.ObservedTime) / Span;
	for (int32 Index = 0; Index < Result.Poses.Num(); ++Index)
	{
		AcAnimationPartPose& A = Result.Poses[Index];
		const AcAnimationPartPose& B = Right.Poses[Index];
		A.origin.x = FMath::Lerp(A.origin.x, B.origin.x, Alpha);
		A.origin.y = FMath::Lerp(A.origin.y, B.origin.y, Alpha);
		A.origin.z = FMath::Lerp(A.origin.z, B.origin.z, Alpha);
		const FQuat QA(A.rotation.x, A.rotation.y, A.rotation.z, A.rotation.w);
		const FQuat QB(B.rotation.x, B.rotation.y, B.rotation.z, B.rotation.w);
		const FQuat Q = FQuat::Slerp(QA.GetNormalized(), QB.GetNormalized(), Alpha).GetNormalized();
		A.rotation = {float(Q.W), float(Q.X), float(Q.Y), float(Q.Z)};
	}
	return Result;
}
