#include "AcRuntimeRigidAnimation.h"

namespace
{
	constexpr uint32 AcrgHeaderBytes = 64;
	constexpr uint32 AcrgPartBytes = 64;
	constexpr uint32 AcanHeaderBytes = 64;
	constexpr uint32 AcanTransformBytes = 28;
	constexpr uint32 AcanClipRole = 1;
	constexpr uint32 AcanCycleRole = 2;
	constexpr uint32 AcanSegmentBytes = 32;
	constexpr uint32 MaxRigidParts = 1024;
	constexpr uint32 MaxRigidSamples = 1000000;
	constexpr uint32 MaxRigidSegments = 4096;
	constexpr uint32 RuntimeDefaultAnimationKey = 0xFFFF0004u;
	constexpr float MinimumScaleMagnitude = 1.0e-8f;

	uint16 AcrLittle16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) | (static_cast<uint16>(Data[1]) << 8);
	}

	uint32 AcrLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}

	float AcrLittleFloat(const uint8* Data)
	{
		const uint32 Bits = AcrLittle32(Data);
		float Value = 0.0f;
		FMemory::Memcpy(&Value, &Bits, sizeof(Value));
		return Value;
	}

	bool AcrIsZero(const uint8* Data, uint32 Bytes)
	{
		for (uint32 Index = 0; Index < Bytes; ++Index)
		{
			if (Data[Index] != 0) return false;
		}
		return true;
	}

	bool AcrFail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}

	bool AcrReadTransform(const uint8* Source, FTransform3f& Out, FString& OutError)
	{
		const FVector3f Translation(
			AcrLittleFloat(Source), AcrLittleFloat(Source + 4), AcrLittleFloat(Source + 8));
		FQuat4f Rotation(
			AcrLittleFloat(Source + 12), AcrLittleFloat(Source + 16),
			AcrLittleFloat(Source + 20), AcrLittleFloat(Source + 24));
		if (Translation.ContainsNaN() || Rotation.ContainsNaN() ||
			!FMath::IsNearlyEqual(Rotation.SizeSquared(), 1.0f, 0.001f))
		{
			return AcrFail(OutError, TEXT("runtime rigid transform is invalid"));
		}
		Rotation.Normalize();
		Out = FTransform3f(Rotation, Translation);
		return true;
	}
}

bool FAcRuntimeRigidAnimation::DecodeRig(
	const TArray<uint8>& Payload, FAcRuntimeRigidRigData& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < static_cast<int32>(AcrgHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACRG", 4) != 0)
	{
		return AcrFail(OutError, TEXT("runtime rigid rig header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 PartCount = AcrLittle32(Header + 16);
	const uint32 PartOffset = AcrLittle32(Header + 20);
	const uint32 SetupId = AcrLittle32(Header + 24);
	if (AcrLittle16(Header + 4) != 1 || AcrLittle16(Header + 6) != 0 ||
		AcrLittle32(Header + 8) != AcrgHeaderBytes ||
		AcrLittle32(Header + 12) != AcrgPartBytes || AcrLittle32(Header + 28) != 0 ||
		!AcrIsZero(Header + 32, 32))
	{
		return AcrFail(OutError, TEXT("runtime rigid rig structure is unsupported"));
	}
	const uint64 ExpectedBytes = AcrgHeaderBytes +
		static_cast<uint64>(PartCount) * AcrgPartBytes;
	if (PartCount == 0 || PartCount > MaxRigidParts || PartOffset != AcrgHeaderBytes ||
		(SetupId >> 24) != 0x02 || ExpectedBytes != static_cast<uint64>(Payload.Num()))
	{
		return AcrFail(OutError, TEXT("runtime rigid rig extent or identity is invalid"));
	}
	Out.SetupId = SetupId;
	Out.Parts.Reserve(static_cast<int32>(PartCount));
	for (uint32 PartIndex = 0; PartIndex < PartCount; ++PartIndex)
	{
		const uint8* Source = Header + PartOffset + PartIndex * AcrgPartBytes;
		FAcRuntimeRigidPart& Part = Out.Parts.AddDefaulted_GetRef();
		Part.GfxId = AcrLittle32(Source);
		Part.Scale = FVector3f(
			AcrLittleFloat(Source + 8), AcrLittleFloat(Source + 12), AcrLittleFloat(Source + 16));
		if (AcrLittle32(Source + 4) != PartIndex ||
			(Part.GfxId != 0 && (Part.GfxId >> 24) != 0x01) ||
			Part.Scale.ContainsNaN() || FMath::Abs(Part.Scale.X) <= MinimumScaleMagnitude ||
			FMath::Abs(Part.Scale.Y) <= MinimumScaleMagnitude ||
			FMath::Abs(Part.Scale.Z) <= MinimumScaleMagnitude ||
			!AcrIsZero(Source + 48, 16) ||
			!AcrReadTransform(Source + 20, Part.BindTransform, OutError))
		{
			if (OutError.IsEmpty()) OutError = TEXT("runtime rigid rig part table is invalid");
			return false;
		}
	}
	return true;
}

bool FAcRuntimeRigidAnimation::DecodeAnimation(
	const TArray<uint8>& Payload, FAcRuntimeRigidAnimationData& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < static_cast<int32>(AcanHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACAN", 4) != 0)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 SegmentBytes = AcrLittle32(Header + 16);
	const uint32 SetupId = AcrLittle32(Header + 20);
	const uint32 MotionTableId = AcrLittle32(Header + 24);
	const uint32 MotionKey = AcrLittle32(Header + 28);
	const uint32 SegmentCount = AcrLittle32(Header + 32);
	const uint32 SegmentOffset = AcrLittle32(Header + 36);
	const float Duration = AcrLittleFloat(Header + 40);
	const uint16 Version = AcrLittle16(Header + 4);
	const uint32 ControlFlags = AcrLittle32(Header + 60);
	// Offset 44 distinguishes a looping seam from a one-shot's held terminal pose.
	const uint32 LoopFlag = AcrLittle32(Header + 44);
	const bool bLegacyControls = Version == 2 && AcrIsZero(Header + 48, 16);
	const bool bStaticOmegaControls = Version == 3 && ControlFlags <= 1 &&
		((ControlFlags & 1) != 0 || AcrIsZero(Header + 48, 12));
	if ((!bLegacyControls && !bStaticOmegaControls) || AcrLittle16(Header + 6) != 0 ||
		AcrLittle32(Header + 8) != AcanHeaderBytes ||
		AcrLittle32(Header + 12) != AcanCycleRole || SegmentBytes != AcanSegmentBytes ||
		LoopFlag > 1)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation structure is unsupported"));
	}
	const uint64 ExpectedBytes = AcanHeaderBytes +
		static_cast<uint64>(SegmentCount) * AcanSegmentBytes;
	// Setup.DefaultAnimation has no motion table in retail. The corpus writes table 0 for its loop under
	// a reserved synthetic key and for its raw (0x03) authoritative descriptor, which a live mirrored
	// fixture follows at retail's cursor (#3380); every semantic motion still requires a 0x09 DID.
	const bool bValidMotionSource = (MotionTableId >> 24) == 0x09 ||
		(MotionTableId == 0 && (MotionKey == RuntimeDefaultAnimationKey || (MotionKey >> 24) == 0x03));
	if ((SetupId >> 24) != 0x02 || !bValidMotionSource || MotionKey == 0 ||
		SegmentCount == 0 || SegmentCount > MaxRigidSegments ||
		SegmentOffset != AcanHeaderBytes || ExpectedBytes != static_cast<uint64>(Payload.Num()) ||
		!FMath::IsFinite(Duration) || Duration <= 0.0f)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation extent is invalid"));
	}
	Out.SetupId = SetupId;
	Out.MotionTableId = MotionTableId;
	Out.MotionKey = MotionKey;
	Out.DurationSeconds = Duration;
	Out.bLooping = LoopFlag != 0;
	if ((ControlFlags & 1) != 0)
	{
		Out.StaticAngularVelocity = FVector3f(
			AcrLittleFloat(Header + 48), AcrLittleFloat(Header + 52), AcrLittleFloat(Header + 56));
		if (Out.StaticAngularVelocity.ContainsNaN() || Out.StaticAngularVelocity.IsNearlyZero())
		{
			return AcrFail(OutError, TEXT("runtime rigid animation angular velocity is invalid"));
		}
	}
	Out.Segments.Reserve(static_cast<int32>(SegmentCount));
	float ExpectedStart = 0.0f;
	for (uint32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const uint8* Source = Header + SegmentOffset + SegmentIndex * AcanSegmentBytes;
		FAcRuntimeRigidAnimationData::FSegment& Segment = Out.Segments.AddDefaulted_GetRef();
		Segment.AnimationId = AcrLittle32(Source);
		const uint32 LowFrame = AcrLittle32(Source + 4);
		const uint32 HighFrame = AcrLittle32(Source + 8);
		const uint32 SampleCount = AcrLittle32(Source + 12);
		Segment.FramesPerSecond = AcrLittleFloat(Source + 16);
		Segment.StartSeconds = AcrLittleFloat(Source + 20);
		Segment.DurationSeconds = AcrLittleFloat(Source + 24);
		const uint32 Flags = AcrLittle32(Source + 28);
		Segment.bReverse = (Flags & 1) != 0;
		Segment.bHold = (Flags & 2) != 0;
		if ((Segment.AnimationId >> 24) != 0x03 || LowFrame > static_cast<uint32>(MAX_int32) ||
			HighFrame > static_cast<uint32>(MAX_int32) || HighFrame < LowFrame ||
			SampleCount == 0 || SampleCount > static_cast<uint32>(MAX_int32) || Flags > 3 ||
			(Segment.bHold && Segment.bReverse) ||
			!FMath::IsFinite(Segment.FramesPerSecond) || Segment.FramesPerSecond <= 0.0f ||
			!FMath::IsFinite(Segment.StartSeconds) || Segment.StartSeconds < 0.0f ||
			!FMath::IsFinite(Segment.DurationSeconds) || Segment.DurationSeconds <= 0.0f)
		{
			return AcrFail(OutError, TEXT("runtime rigid animation segment is invalid"));
		}
		Segment.LowFrame = static_cast<int32>(LowFrame);
		Segment.HighFrame = static_cast<int32>(HighFrame);
		Segment.SampleCount = static_cast<int32>(SampleCount);
		const uint64 ExpectedSamples = Segment.bHold
			? 1 : static_cast<uint64>(HighFrame) - LowFrame + 1;
		const float ExpectedDuration = Segment.SampleCount / Segment.FramesPerSecond;
		if (SampleCount != ExpectedSamples || !FMath::IsFinite(ExpectedDuration) ||
			!FMath::IsNearlyEqual(Segment.StartSeconds, ExpectedStart, 1.0e-5f) ||
			!FMath::IsNearlyEqual(Segment.DurationSeconds, ExpectedDuration, 1.0e-5f))
		{
			return AcrFail(OutError, TEXT("runtime rigid animation segment is invalid"));
		}
		const float NextStart = ExpectedStart + Segment.DurationSeconds;
		if (!FMath::IsFinite(NextStart) || NextStart <= ExpectedStart)
		{
			return AcrFail(OutError,
				TEXT("runtime rigid animation segment does not advance float32 time"));
		}
		ExpectedStart = NextStart;
	}
	if (!FMath::IsNearlyEqual(ExpectedStart, Duration, 1.0e-5f))
	{
		return AcrFail(OutError, TEXT("runtime rigid animation duration is inconsistent"));
	}
	return true;
}

bool FAcRuntimeRigidAnimation::DecodeClip(
	const TArray<uint8>& Payload, FAcRuntimeRigidAnimationData::FClip& Out, FString& OutError)
{
	Out = {};
	OutError.Reset();
	if (Payload.Num() < static_cast<int32>(AcanHeaderBytes) ||
		FMemory::Memcmp(Payload.GetData(), "ACAN", 4) != 0)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation clip header is invalid"));
	}
	const uint8* Header = Payload.GetData();
	const uint32 TransformBytes = AcrLittle32(Header + 16);
	const uint32 AnimationId = AcrLittle32(Header + 20);
	const uint32 PartCount = AcrLittle32(Header + 24);
	const uint32 FrameCount = AcrLittle32(Header + 28);
	const uint32 TransformsOffset = AcrLittle32(Header + 32);
	const uint64 ExpectedBytes = AcanHeaderBytes +
		static_cast<uint64>(FrameCount) * PartCount * AcanTransformBytes;
	if (AcrLittle16(Header + 4) != 2 || AcrLittle16(Header + 6) != 0 ||
		AcrLittle32(Header + 8) != AcanHeaderBytes ||
		AcrLittle32(Header + 12) != AcanClipRole || TransformBytes != AcanTransformBytes ||
		(AnimationId >> 24) != 0x03 || PartCount == 0 || PartCount > MaxRigidParts ||
		FrameCount == 0 || FrameCount > MaxRigidSamples ||
		TransformsOffset != AcanHeaderBytes || ExpectedBytes != static_cast<uint64>(Payload.Num()) ||
		!AcrIsZero(Header + 36, 28))
	{
		return AcrFail(OutError, TEXT("runtime rigid animation clip structure is unsupported"));
	}
	Out.AnimationId = AnimationId;
	Out.PartCount = static_cast<int32>(PartCount);
	Out.FrameCount = static_cast<int32>(FrameCount);
	Out.Samples.Reserve(static_cast<int32>(FrameCount * PartCount));
	for (uint32 Frame = 0; Frame < FrameCount; ++Frame)
	{
		for (uint32 Part = 0; Part < PartCount; ++Part)
		{
			FTransform3f& Transform = Out.Samples.AddDefaulted_GetRef();
			const uint64 ByteOffset = TransformsOffset +
				(static_cast<uint64>(Frame) * PartCount + Part) * AcanTransformBytes;
			if (!AcrReadTransform(Header + ByteOffset, Transform, OutError)) return false;
		}
	}
	return true;
}

// Copies one authored frame onto Pose. Parts the clip does not animate keep their prior pose.
static bool ApplyClipFrame(const FAcRuntimeRigidAnimationData& Data,
	const FAcRuntimeRigidAnimationData::FSegment& Segment, int32 Frame,
	TArray<FTransform3f>& Pose, FString& OutError)
{
	const FAcRuntimeRigidAnimationData::FClip* Clip = Data.Clips.Find(Segment.AnimationId);
	// int64 product: DecodeClip bounds PartCount/FrameCount so archive clips never overflow, but this
	// invariant must hold for any FClip (incl. directly-constructed test clips) now that the clamp
	// below no longer rejects Clip->PartCount > Data.PartCount.
	if (Clip == nullptr || Clip->PartCount <= 0 ||
		Clip->FrameCount <= Segment.HighFrame || Frame < 0 || Frame >= Clip->FrameCount ||
		static_cast<int64>(Clip->Samples.Num()) !=
			static_cast<int64>(Clip->PartCount) * Clip->FrameCount)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation clip dependency is invalid"));
	}
	// Zero-cook world-art: a source idle clip may animate MORE parts than this Setup's rig has
	// (an AC motion table shared by a slightly larger setup -- e.g. a 22-part Lugian idle on a
	// 21-part Lugian NPC, or a multi-part creature idle harvested onto a 1-part prop). The clip's
	// leading parts index the same rig slots (AC appends parts), so copy the overlap and leave any
	// remaining rig parts at their prior (bind) pose. Pose is sized Data.PartCount, so clamping the
	// copy count is what keeps the write in bounds -- previously the whole rig was rejected here and
	// the object fell back to a (nonexistent, zero-cook) cooked asset and rendered as a cube.
	const int32 CopyParts = FMath::Min(Clip->PartCount, Data.PartCount);
	for (int32 Part = 0; Part < CopyParts; ++Part)
	{
		Pose[Part] = Clip->Samples[Frame * Clip->PartCount + Part];
	}
	return true;
}

static int32 SegmentSourceFrame(const FAcRuntimeRigidAnimationData::FSegment& Segment, int32 SampleIndex)
{
	return Segment.bHold ? Segment.LowFrame : Segment.bReverse
		? Segment.HighFrame - SampleIndex : Segment.LowFrame + SampleIndex;
}

// Retail steps frames (CSequence_get_curr_animframe floors the cursor), so an ambient loop may rely
// on symmetry: the windmill rotor (0x0300061B) turns one quarter and restarts with the next blade in
// place. Blending that seam would swing every blade back through the turn.
bool FAcRuntimeRigidAnimation::IsLoopSeamContinuous(const FAcRuntimeRigidAnimationData& Data)
{
	constexpr float DistanceTolerance = 0.01f;
	constexpr float AngleTolerance = 0.001f;
	if (!Data.bLooping || Data.Segments.IsEmpty() || Data.PartCount <= 0 ||
		Data.BindPose.Num() != Data.PartCount)
	{
		return true;
	}
	// Walk the effective poses exactly as Evaluate builds them (bind pose first, parts a clip does
	// not animate carried from the previous frame), measuring each part's largest step.
	TArray<float> MaxStepDistance;
	TArray<float> MaxStepAngle;
	MaxStepDistance.SetNumZeroed(Data.PartCount);
	MaxStepAngle.SetNumZeroed(Data.PartCount);
	TArray<FTransform3f> Pose = Data.BindPose;
	TArray<FTransform3f> Previous;
	TArray<FTransform3f> FirstPose;
	FString Ignored;
	for (const FAcRuntimeRigidAnimationData::FSegment& Segment : Data.Segments)
	{
		for (int32 SampleIndex = 0; SampleIndex < Segment.SampleCount; ++SampleIndex)
		{
			if (!ApplyClipFrame(Data, Segment, SegmentSourceFrame(Segment, SampleIndex), Pose, Ignored))
			{
				return true; // Evaluate reports the invalid clip itself.
			}
			if (FirstPose.IsEmpty())
			{
				FirstPose = Pose;
			}
			else
			{
				for (int32 Part = 0; Part < Data.PartCount; ++Part)
				{
					MaxStepDistance[Part] = FMath::Max(MaxStepDistance[Part],
						FVector3f::Dist(Previous[Part].GetTranslation(), Pose[Part].GetTranslation()));
					MaxStepAngle[Part] = FMath::Max(MaxStepAngle[Part],
						Previous[Part].GetRotation().AngularDistance(Pose[Part].GetRotation()));
				}
			}
			Previous = Pose;
		}
	}
	for (int32 Part = 0; Part < Data.PartCount && !FirstPose.IsEmpty(); ++Part)
	{
		if (FVector3f::Dist(Previous[Part].GetTranslation(), FirstPose[Part].GetTranslation()) >
				2.0f * MaxStepDistance[Part] + DistanceTolerance ||
			Previous[Part].GetRotation().AngularDistance(FirstPose[Part].GetRotation()) >
				2.0f * MaxStepAngle[Part] + AngleTolerance)
		{
			return false;
		}
	}
	return true;
}

bool FAcRuntimeRigidAnimation::UnrollTurningLoop(
	const FAcRuntimeRigidAnimationData& Data, FAcRuntimeRigidAnimationData& Out)
{
	constexpr int32 MaxRepeats = 12;
	// Ambient loops are seconds long; an unrolled cycle stays well inside the pose-stream bounds, and
	// a longer loop keeps its stepped seam rather than risking a rejected bake.
	constexpr float MaxUnrolledSeconds = 60.0f;
	constexpr int64 MaxUnrolledSamples = int64{1} << 18; // part transforms; the windmill needs ~1.2k
	constexpr float ClosureDistance = 1.0f; // centimetres
	constexpr float ClosureAngle = 0.02f;
	if (!Data.bLooping || Data.Segments.Num() != 1 || Data.Segments[0].bHold ||
		Data.Segments[0].SampleCount < 2 || Data.DurationSeconds * 2.0f > MaxUnrolledSeconds ||
		static_cast<int64>(Data.Segments[0].SampleCount) * Data.PartCount * 2 > MaxUnrolledSamples ||
		IsLoopSeamContinuous(Data))
	{
		return false;
	}
	const FAcRuntimeRigidAnimationData::FSegment& Segment = Data.Segments[0];
	const int32 FrameCount = Segment.SampleCount;
	TArray<FTransform3f> Samples;
	Samples.Reserve(FrameCount * Data.PartCount);
	TArray<FTransform3f> Pose = Data.BindPose;
	FString Ignored;
	for (int32 SampleIndex = 0; SampleIndex < FrameCount; ++SampleIndex)
	{
		if (!ApplyClipFrame(Data, Segment, SegmentSourceFrame(Segment, SampleIndex), Pose, Ignored))
		{
			return false;
		}
		Samples.Append(Pose);
	}
	// Each part's turn per loop: its last frame advanced by SeamSteps more of its own steps, relative
	// to its first frame. Pose * LoopTurn^k is that part in the k-th repeat. The seam is one step
	// (the windmill rotor) or two when the clip omits the frame that is its start turned (the
	// floating flame pillar 0x030008E7, -1.5 to -88.5 degrees: issue #3396). Two steps is the
	// largest seam IsLoopSeamContinuous accepts, so the unrolled cycle can still blend it.
	auto At = [&Samples, &Data](int32 Frame, int32 Part) -> const FTransform3f&
	{
		return Samples[Frame * Data.PartCount + Part];
	};
	TArray<FTransform3f> LoopTurn;
	TArray<FTransform3f> Turned;
	int32 Repeats = 0;
	for (int32 SeamSteps = 1; SeamSteps <= 2 && Repeats == 0; ++SeamSteps)
	{
		LoopTurn.Reset();
		for (int32 Part = 0; Part < Data.PartCount; ++Part)
		{
			const FTransform3f Step = At(FrameCount - 2, Part).Inverse() * At(FrameCount - 1, Part);
			FTransform3f Next = At(FrameCount - 1, Part);
			for (int32 Extra = 0; Extra < SeamSteps; ++Extra)
			{
				Next = Next * Step;
			}
			LoopTurn.Add(At(0, Part).Inverse() * Next);
		}
		// The smallest repeat count after which every part is back where it started.
		Turned.Init(FTransform3f::Identity, Data.PartCount);
		for (int32 Candidate = 1; Candidate <= MaxRepeats && Repeats == 0; ++Candidate)
		{
			bool bClosed = Candidate > 1;
			for (int32 Part = 0; Part < Data.PartCount; ++Part)
			{
				Turned[Part] = Turned[Part] * LoopTurn[Part];
				bClosed &= Turned[Part].GetTranslation().Size() <= ClosureDistance &&
					Turned[Part].GetRotation().AngularDistance(FQuat4f::Identity) <= ClosureAngle;
			}
			Repeats = bClosed ? Candidate : 0;
		}
	}
	if (Repeats == 0 || Data.DurationSeconds * Repeats > MaxUnrolledSeconds ||
		static_cast<int64>(FrameCount) * Data.PartCount * Repeats > MaxUnrolledSamples)
	{
		return false;
	}
	FAcRuntimeRigidAnimationData::FClip Clip;
	Clip.AnimationId = Segment.AnimationId;
	Clip.PartCount = Data.PartCount;
	Clip.FrameCount = FrameCount * Repeats;
	Clip.Samples.Reserve(Clip.FrameCount * Data.PartCount);
	Turned.Init(FTransform3f::Identity, Data.PartCount);
	for (int32 Repeat = 0; Repeat < Repeats; ++Repeat)
	{
		for (int32 Frame = 0; Frame < FrameCount; ++Frame)
		{
			for (int32 Part = 0; Part < Data.PartCount; ++Part)
			{
				FTransform3f Sample = At(Frame, Part) * Turned[Part];
				Sample.NormalizeRotation();
				Clip.Samples.Add(Sample);
			}
		}
		for (int32 Part = 0; Part < Data.PartCount; ++Part)
		{
			Turned[Part] = Turned[Part] * LoopTurn[Part];
		}
	}
	Out = Data;
	Out.Clips.Reset();
	Out.Clips.Add(Clip.AnimationId, MoveTemp(Clip));
	FAcRuntimeRigidAnimationData::FSegment& Unrolled = Out.Segments[0];
	Unrolled.LowFrame = 0;
	Unrolled.HighFrame = FrameCount * Repeats - 1;
	Unrolled.SampleCount = FrameCount * Repeats;
	Unrolled.bReverse = false;
	Unrolled.DurationSeconds = Segment.DurationSeconds * Repeats;
	Out.DurationSeconds = Data.DurationSeconds * Repeats;
	return IsLoopSeamContinuous(Out);
}

bool FAcRuntimeRigidAnimation::Evaluate(
	const FAcRuntimeRigidAnimationData& Data, float TimeSeconds,
	TArray<FTransform3f>& OutPose, FString& OutError)
{
	return Evaluate(Data, TimeSeconds, IsLoopSeamContinuous(Data), OutPose, OutError);
}

bool FAcRuntimeRigidAnimation::Evaluate(
	const FAcRuntimeRigidAnimationData& Data, float TimeSeconds, bool bLoopSeamContinuous,
	TArray<FTransform3f>& OutPose, FString& OutError)
{
	OutPose.Reset();
	OutError.Reset();
	if (Data.PartCount <= 0 || Data.BindPose.Num() != Data.PartCount || Data.Segments.IsEmpty() ||
		!FMath::IsFinite(TimeSeconds) || Data.DurationSeconds <= 0.0f)
	{
		return AcrFail(OutError, TEXT("runtime rigid animation data is not evaluable"));
	}
	float SampleTime = FMath::Clamp(TimeSeconds, 0.0f, Data.DurationSeconds);
	const bool bSteppedSeam = Data.bLooping && !bLoopSeamContinuous;
	if (Data.bLooping)
	{
		SampleTime = FMath::Fmod(TimeSeconds, Data.DurationSeconds);
		if (SampleTime < 0.0f)
		{
			SampleTime += Data.DurationSeconds;
		}
		// A stepped loop's end is still its last frame; the next loop starts at its first.
		if (bSteppedSeam && SampleTime == 0.0f && TimeSeconds > 0.0f)
		{
			SampleTime = Data.DurationSeconds;
		}
	}
	int32 SegmentIndex = Data.Segments.Num() - 1;
	for (int32 Index = 0; Index < Data.Segments.Num(); ++Index)
	{
		if (SampleTime < Data.Segments[Index].StartSeconds + Data.Segments[Index].DurationSeconds)
		{
			SegmentIndex = Index;
			break;
		}
	}
	auto ApplyFrame = [&Data, &OutError](
		const FAcRuntimeRigidAnimationData::FSegment& Segment, int32 Frame,
		TArray<FTransform3f>& Pose) -> bool
	{
		return ApplyClipFrame(Data, Segment, Frame, Pose, OutError);
	};
	auto FirstFrame = [](const FAcRuntimeRigidAnimationData::FSegment& Segment)
	{
		return Segment.bReverse ? Segment.HighFrame : Segment.LowFrame;
	};
	auto LastFrame = [](const FAcRuntimeRigidAnimationData::FSegment& Segment)
	{
		return Segment.bReverse ? Segment.LowFrame : Segment.HighFrame;
	};
	TArray<FTransform3f> SegmentStart = Data.BindPose;
	for (int32 Index = 0; Index < SegmentIndex; ++Index)
	{
		if (!ApplyFrame(Data.Segments[Index], LastFrame(Data.Segments[Index]), SegmentStart))
			return false;
	}
	const FAcRuntimeRigidAnimationData::FSegment& Segment = Data.Segments[SegmentIndex];
	const float Progress = FMath::Clamp(
		(SampleTime - Segment.StartSeconds) * Segment.FramesPerSecond,
		0.0f, static_cast<float>(Segment.SampleCount));
	const int32 SampleIndex = FMath::Min(FMath::FloorToInt(Progress), Segment.SampleCount - 1);
	const int32 SourceFrame = SegmentSourceFrame(Segment, SampleIndex);
	TArray<FTransform3f> LeftPose = SegmentStart;
	if (!ApplyFrame(Segment, SourceFrame, LeftPose)) return false;
	TArray<FTransform3f> RightPose = LeftPose;
	if (SampleIndex + 1 < Segment.SampleCount)
	{
		const int32 RightFrame = Segment.bReverse ? SourceFrame - 1 : SourceFrame + 1;
		if (!ApplyFrame(Segment, RightFrame, RightPose)) return false;
	}
	else if (SegmentIndex + 1 < Data.Segments.Num() || (Data.bLooping && !bSteppedSeam))
	{
		const int32 NextIndex = (SegmentIndex + 1) % Data.Segments.Num();
		RightPose = NextIndex == 0 ? Data.BindPose : LeftPose;
		if (!ApplyFrame(Data.Segments[NextIndex], FirstFrame(Data.Segments[NextIndex]), RightPose))
			return false;
	}
	const float Alpha = FMath::Clamp(Progress - SampleIndex, 0.0f, 1.0f);
	OutPose.Reserve(Data.PartCount);
	for (int32 Part = 0; Part < Data.PartCount; ++Part)
	{
		const FTransform3f& Left = LeftPose[Part];
		const FTransform3f& Right = RightPose[Part];
		const FVector3f Translation = FMath::Lerp(
			Left.GetTranslation(), Right.GetTranslation(), Alpha);
		FQuat4f Rotation = FQuat4f::Slerp(
			Left.GetRotation(), Right.GetRotation(), Alpha);
		Rotation.Normalize();
		OutPose.Emplace(Rotation, Translation);
	}
	return true;
}
