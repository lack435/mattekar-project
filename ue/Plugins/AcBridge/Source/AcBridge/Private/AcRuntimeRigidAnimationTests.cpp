#include "AcRuntimeRigidAnimation.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
	void WriteLittle32(TArray<uint8>& Bytes, int32 Offset, uint32 Value)
	{
		Bytes[Offset] = static_cast<uint8>(Value);
		Bytes[Offset + 1] = static_cast<uint8>(Value >> 8);
		Bytes[Offset + 2] = static_cast<uint8>(Value >> 16);
		Bytes[Offset + 3] = static_cast<uint8>(Value >> 24);
	}

	void WriteLittleFloat(TArray<uint8>& Bytes, int32 Offset, float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		WriteLittle32(Bytes, Offset, Bits);
	}

	TArray<uint8> MakeStaticOmegaCycle()
	{
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(96);
		FMemory::Memcpy(Bytes.GetData(), "ACAN", 4);
		Bytes[4] = 3;
		WriteLittle32(Bytes, 8, 64);
		WriteLittle32(Bytes, 12, 2);
		WriteLittle32(Bytes, 16, 32);
		WriteLittle32(Bytes, 20, 0x02000494u);
		WriteLittle32(Bytes, 24, 0);
		WriteLittle32(Bytes, 28, 0xFFFF0004u);
		WriteLittle32(Bytes, 32, 1);
		WriteLittle32(Bytes, 36, 64);
		WriteLittleFloat(Bytes, 40, 1.0f / 30.0f);
		WriteLittle32(Bytes, 44, 1);
		WriteLittleFloat(Bytes, 56, 0.81f);
		WriteLittle32(Bytes, 60, 1);

		WriteLittle32(Bytes, 64, 0x030006CAu);
		WriteLittle32(Bytes, 68, 0);
		WriteLittle32(Bytes, 72, 0);
		WriteLittle32(Bytes, 76, 1);
		WriteLittleFloat(Bytes, 80, 30.0f);
		WriteLittleFloat(Bytes, 84, 0.0f);
		WriteLittleFloat(Bytes, 88, 1.0f / 30.0f);
		WriteLittle32(Bytes, 92, 0);
		return Bytes;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidStaticOmegaTest,
	"Mattekar.RuntimeContent.RigidAnimation.StaticOmega",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigidStaticOmegaTest::RunTest(const FString&)
{
	TArray<uint8> Payload = MakeStaticOmegaCycle();
	FAcRuntimeRigidAnimationData Animation;
	FString Error;
	TestTrue(TEXT("ACAN v3 static omega descriptor decodes"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Payload, Animation, Error));
	TestTrue(TEXT("SetOmega is retained as radians/sec"),
		FMath::IsNearlyEqual(Animation.StaticAngularVelocity.Z, 0.81f));

	WriteLittle32(Payload, 60, 0);
	FAcRuntimeRigidAnimationData Rejected;
	TestFalse(TEXT("ACAN v3 rejects control data without its flag"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Payload, Rejected, Error));

	Payload = MakeStaticOmegaCycle();
	Payload[4] = 2;
	FMemory::Memzero(Payload.GetData() + 48, 16);
	TestTrue(TEXT("ACAN v2 cycle descriptors remain compatible"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Payload, Animation, Error));

	// Issue #3380: a Setup with no motion table also bakes its DefaultAnimation as a raw authoritative
	// descriptor with table 0. A semantic motion key still needs its 0x09 table.
	WriteLittle32(Payload, 28, 0x030008D0u);
	TestTrue(TEXT("A raw default-animation descriptor decodes without a table"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Payload, Animation, Error));
	WriteLittle32(Payload, 28, 0x003D0003u);
	FAcRuntimeRigidAnimationData Semantic;
	TestFalse(TEXT("A semantic motion without a table is rejected"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Payload, Semantic, Error));
	return true;
}

static TArray<uint8> MakeEndpointDescriptor(bool bLooping, bool bReverse, bool bHold = false)
{
	TArray<uint8> Bytes = MakeStaticOmegaCycle();
	Bytes[4] = 2;
	FMemory::Memzero(Bytes.GetData() + 48, 16);
	const int32 SampleCount = bHold ? 1 : 3;
	WriteLittleFloat(Bytes, 40, SampleCount / 2.0f);
	WriteLittle32(Bytes, 44, bLooping ? 1 : 0);
	WriteLittle32(Bytes, 68, 1);
	WriteLittle32(Bytes, 72, 3);
	WriteLittle32(Bytes, 76, SampleCount);
	WriteLittleFloat(Bytes, 80, 2.0f);
	WriteLittleFloat(Bytes, 88, SampleCount / 2.0f);
	WriteLittle32(Bytes, 92, bHold ? 2 : bReverse ? 1 : 0);
	return Bytes;
}

static bool DecodeEndpointAnimation(
	const TArray<uint8>& Descriptor, FAcRuntimeRigidAnimationData& OutAnimation, FString& OutError)
{
	if (!FAcRuntimeRigidAnimation::DecodeAnimation(Descriptor, OutAnimation, OutError))
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(64 + 5 * 28);
	FMemory::Memcpy(Bytes.GetData(), "ACAN", 4);
	Bytes[4] = 2;
	WriteLittle32(Bytes, 8, 64);
	WriteLittle32(Bytes, 12, 1);
	WriteLittle32(Bytes, 16, 28);
	WriteLittle32(Bytes, 20, 0x030006CAu);
	WriteLittle32(Bytes, 24, 1);
	WriteLittle32(Bytes, 28, 5);
	WriteLittle32(Bytes, 32, 64);
	for (int32 Frame = 0; Frame < 5; ++Frame)
	{
		WriteLittleFloat(Bytes, 64 + Frame * 28, Frame * 10.0f);
		WriteLittleFloat(Bytes, 64 + Frame * 28 + 24, 1.0f);
	}
	FAcRuntimeRigidAnimationData::FClip Clip;
	if (!FAcRuntimeRigidAnimation::DecodeClip(Bytes, Clip, OutError))
	{
		return false;
	}
	OutAnimation.Clips.Add(Clip.AnimationId, MoveTemp(Clip));
	OutAnimation.PartCount = 1;
	OutAnimation.BindPose.Add(FTransform3f::Identity);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidOneShotEndpointTest,
	"Mattekar.RuntimeContent.RigidAnimation.OneShotEndpoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigidOneShotEndpointTest::RunTest(const FString&)
{
	for (bool bReverse : {false, true})
	{
		FAcRuntimeRigidAnimationData Animation;
		FString Error;
		if (!TestTrue(TEXT("One-shot descriptor and clip decode"), DecodeEndpointAnimation(
			MakeEndpointDescriptor(false, bReverse), Animation, Error)))
		{
			return false;
		}
		TestFalse(TEXT("Serialized one-shot intent is retained"), Animation.bLooping);
		const float FirstPosition = bReverse ? 30.0f : 10.0f;
		const float LastPosition = bReverse ? 10.0f : 30.0f;
		TArray<FTransform3f> Pose;
		for (float Time : {-1.0f, 0.0f, 0.25f, 1.0f, 1.25f, 1.5f, 3.0f})
		{
			if (!TestTrue(TEXT("One-shot pose evaluates"),
				FAcRuntimeRigidAnimation::Evaluate(Animation, Time, Pose, Error)))
			{
				return false;
			}
			const float Expected = Time <= 0.0f ? FirstPosition : Time == 0.25f
				? (bReverse ? 25.0f : 15.0f) : LastPosition;
			TestTrue(*FString::Printf(TEXT("%s one-shot at %.2f holds the authored endpoint"),
				bReverse ? TEXT("Reverse") : TEXT("Forward"), Time),
				FMath::IsNearlyEqual(Pose[0].GetTranslation().X, Expected));
		}
	}
	TArray<uint8> Malformed = MakeEndpointDescriptor(false, false);
	WriteLittle32(Malformed, 44, 2);
	FAcRuntimeRigidAnimationData Rejected;
	FString Error;
	TestFalse(TEXT("Unknown loop flag remains invalid"),
		FAcRuntimeRigidAnimation::DecodeAnimation(Malformed, Rejected, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidLoopSeamTest,
	"Mattekar.RuntimeContent.RigidAnimation.LoopSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigidLoopSeamTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation;
	FString Error;
	if (!TestTrue(TEXT("Loop descriptor and clip decode"), DecodeEndpointAnimation(
		MakeEndpointDescriptor(true, false), Animation, Error)))
	{
		return false;
	}
	TestTrue(TEXT("Serialized loop intent is retained"), Animation.bLooping);
	TArray<FTransform3f> Pose;
	for (float Time : {1.25f, 1.5f, 3.0f, -0.25f})
	{
		if (!TestTrue(TEXT("Loop seam pose evaluates"),
			FAcRuntimeRigidAnimation::Evaluate(Animation, Time, Pose, Error)))
		{
			return false;
		}
		const float Expected = Time == 1.25f || Time < 0.0f ? 20.0f : 10.0f;
		TestTrue(TEXT("Loop interpolates last to first and wraps at duration"),
			FMath::IsNearlyEqual(Pose[0].GetTranslation().X, Expected));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidSymmetricLoopSeamTest,
	"Mattekar.RuntimeContent.RigidAnimation.SymmetricLoopSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Issue #2750: the windmill rotor turns a quarter per loop and restarts on the next blade. Its seam
// must step like retail, not blend back through the turn; a closed cycle's seam still blends.
bool FAcRuntimeRigidSymmetricLoopSeamTest::RunTest(const FString&)
{
	auto MakeLoop = [](const TArray<float>& Degrees)
	{
		FAcRuntimeRigidAnimationData Animation;
		Animation.PartCount = 1;
		Animation.BindPose.Add(FTransform3f::Identity);
		Animation.bLooping = true;
		Animation.DurationSeconds = Degrees.Num() / 30.0f;
		FAcRuntimeRigidAnimationData::FSegment& Segment = Animation.Segments.AddDefaulted_GetRef();
		Segment.AnimationId = 0x0300061Bu;
		Segment.HighFrame = Degrees.Num() - 1;
		Segment.SampleCount = Degrees.Num();
		Segment.FramesPerSecond = 30.0f;
		Segment.DurationSeconds = Animation.DurationSeconds;
		FAcRuntimeRigidAnimationData::FClip Clip;
		Clip.AnimationId = Segment.AnimationId;
		Clip.PartCount = 1;
		Clip.FrameCount = Degrees.Num();
		for (const float Angle : Degrees)
		{
			Clip.Samples.Emplace(FQuat4f(FVector3f::UpVector, FMath::DegreesToRadians(Angle)));
		}
		Animation.Clips.Add(Clip.AnimationId, MoveTemp(Clip));
		return Animation;
	};
	auto Yaw = [this](const FAcRuntimeRigidAnimationData& Animation, float Time)
	{
		TArray<FTransform3f> Pose;
		FString Error;
		TestTrue(TEXT("Loop pose evaluates"), FAcRuntimeRigidAnimation::Evaluate(Animation, Time, Pose, Error));
		return Pose.IsEmpty() ? 0.0f : FMath::RadiansToDegrees(Pose[0].GetRotation().GetTwistAngle(FVector3f::UpVector));
	};

	const FAcRuntimeRigidAnimationData Turning = MakeLoop({0.0f, 15.0f, 30.0f, 45.0f, 60.0f, 75.0f});
	TestEqual(TEXT("A turning loop holds its last frame through its interval"), Yaw(Turning, 5.7f / 30.0f), 75.0f, 0.01f);
	TestEqual(TEXT("A turning loop ends on its last frame"), Yaw(Turning, Turning.DurationSeconds), 75.0f, 0.01f);
	TestEqual(TEXT("The next turning loop starts from its first frame"),
		Yaw(Turning, Turning.DurationSeconds + 0.1f / 30.0f), 1.5f, 0.01f);
	TestEqual(TEXT("Frames inside the loop still blend"), Yaw(Turning, 2.5f / 30.0f), 37.5f, 0.01f);

	const FAcRuntimeRigidAnimationData Closed = MakeLoop({0.0f, 15.0f, 30.0f, 45.0f, 30.0f, 15.0f});
	TestEqual(TEXT("A closed cycle blends across its seam"), Yaw(Closed, 5.5f / 30.0f), 7.5f, 0.01f);
	TestTrue(TEXT("A closed cycle classifies as continuous"), FAcRuntimeRigidAnimation::IsLoopSeamContinuous(Closed));

	// Part 1 turns in the first segment's clip and is carried through a second clip that only
	// animates part 0: its effective end pose, not the last clip's samples, decides the seam.
	FAcRuntimeRigidAnimationData Carried = MakeLoop({0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
	Carried.PartCount = 2;
	Carried.BindPose.Add(FTransform3f::Identity);
	FAcRuntimeRigidAnimationData::FClip& TwoPart = Carried.Clips.FindChecked(0x0300061Bu);
	TwoPart.PartCount = 2;
	TwoPart.Samples.Reset();
	for (int32 Frame = 0; Frame < TwoPart.FrameCount; ++Frame)
	{
		TwoPart.Samples.Add(FTransform3f::Identity);
		TwoPart.Samples.Emplace(FQuat4f(FVector3f::UpVector, FMath::DegreesToRadians(15.0f * Frame)));
	}
	FAcRuntimeRigidAnimationData::FClip OnePart;
	OnePart.AnimationId = 0x0300061Cu;
	OnePart.PartCount = 1;
	OnePart.FrameCount = 2;
	OnePart.Samples = {FTransform3f::Identity, FTransform3f::Identity};
	Carried.Clips.Add(OnePart.AnimationId, MoveTemp(OnePart));
	FAcRuntimeRigidAnimationData::FSegment Tail = Carried.Segments[0];
	Tail.AnimationId = 0x0300061Cu;
	Tail.HighFrame = 1;
	Tail.SampleCount = 2;
	Tail.StartSeconds = Carried.DurationSeconds;
	Tail.DurationSeconds = 2.0f / 30.0f;
	Carried.Segments.Add(Tail);
	Carried.DurationSeconds += Tail.DurationSeconds;
	TestFalse(TEXT("A carried part's turn makes the seam stepped"), FAcRuntimeRigidAnimation::IsLoopSeamContinuous(Carried));

	// The quarter-turn loop unrolls into four repeats that keep turning and close on themselves.
	FAcRuntimeRigidAnimationData Unrolled;
	if (TestTrue(TEXT("A quarter-turn loop unrolls"), FAcRuntimeRigidAnimation::UnrollTurningLoop(Turning, Unrolled)))
	{
		TestEqual(TEXT("Four repeats close a quarter turn"), Unrolled.DurationSeconds, Turning.DurationSeconds * 4.0f, 0.0001f);
		TestTrue(TEXT("The unrolled cycle is continuous"), FAcRuntimeRigidAnimation::IsLoopSeamContinuous(Unrolled));
		TestEqual(TEXT("The second repeat continues the turn"), Yaw(Unrolled, 7.0f / 30.0f), 105.0f, 0.01f);
		TestEqual(TEXT("The last repeat blends back into the start"),
			FMath::UnwindDegrees(Yaw(Unrolled, 23.5f / 30.0f)), -7.5f, 0.01f);
	}
	// Issue #3396: the floating flame pillar (0x030008E7) turns -1.5 to -88.5 degrees and omits the
	// frame at -90, its start turned, so its seam spans two steps. It still unrolls into a full turn.
	TArray<float> PillarDegrees;
	for (int32 Frame = 0; Frame < 59; ++Frame)
	{
		PillarDegrees.Add(-1.5f * (Frame + 1));
	}
	const FAcRuntimeRigidAnimationData Pillar = MakeLoop(PillarDegrees);
	FAcRuntimeRigidAnimationData PillarUnrolled;
	if (TestTrue(TEXT("A loop that omits its turned start unrolls"),
		FAcRuntimeRigidAnimation::UnrollTurningLoop(Pillar, PillarUnrolled)))
	{
		TestEqual(TEXT("Four repeats close the pillar's quarter turn"),
			PillarUnrolled.DurationSeconds, Pillar.DurationSeconds * 4.0f, 0.0001f);
		TestTrue(TEXT("The unrolled pillar is continuous"),
			FAcRuntimeRigidAnimation::IsLoopSeamContinuous(PillarUnrolled));
		TestEqual(TEXT("The pillar turns on across its first seam"),
			Yaw(PillarUnrolled, 58.5f / 30.0f), -90.0f, 0.01f);
		TestEqual(TEXT("The second repeat starts a quarter turn on"),
			Yaw(PillarUnrolled, 59.0f / 30.0f), -91.5f, 0.01f);
		TestEqual(TEXT("The pillar's last repeat blends back into the start"),
			FMath::UnwindDegrees(Yaw(PillarUnrolled, 235.5f / 30.0f)), 0.0f, 0.01f);
	}
	// A turn that never comes back to the start within the repeat bound stays stepped.
	FAcRuntimeRigidAnimationData Unclosed;
	TestFalse(TEXT("A non-closing turn does not unroll"), FAcRuntimeRigidAnimation::UnrollTurningLoop(
		MakeLoop({0.0f, 14.0f, 28.0f, 42.0f, 56.0f, 70.0f}), Unclosed));
	TestFalse(TEXT("A closed cycle does not unroll"), FAcRuntimeRigidAnimation::UnrollTurningLoop(Closed, Unclosed));
	// A long loop keeps its stepped seam instead of growing past the pose-stream bounds.
	FAcRuntimeRigidAnimationData Long = Turning;
	Long.DurationSeconds = 50.1f;
	Long.Segments[0].DurationSeconds = 50.1f;
	TestFalse(TEXT("A long turning loop does not unroll"), FAcRuntimeRigidAnimation::UnrollTurningLoop(Long, Unclosed));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidHoldEndpointTest,
	"Mattekar.RuntimeContent.RigidAnimation.HoldEndpoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigidHoldEndpointTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation;
	FString Error;
	// A zero-rate retail segment is serialized as one held sample with positive timing.
	if (!TestTrue(TEXT("Hold descriptor and clip decode"), DecodeEndpointAnimation(
		MakeEndpointDescriptor(false, false, true), Animation, Error)))
	{
		return false;
	}
	TArray<FTransform3f> Pose;
	for (float Time : {0.0f, 0.25f, 0.5f, 2.0f})
	{
		if (!TestTrue(TEXT("Hold pose evaluates"),
			FAcRuntimeRigidAnimation::Evaluate(Animation, Time, Pose, Error)))
		{
			return false;
		}
		TestTrue(TEXT("Hold retains the low frame through and beyond its endpoint"),
			FMath::IsNearlyEqual(Pose[0].GetTranslation().X, 10.0f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeRigidSegmentPrefixTest,
	"Mattekar.RuntimeContent.RigidAnimation.SegmentPrefix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeRigidSegmentPrefixTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation;
	FString Error;
	if (!TestTrue(TEXT("Partial-part descriptor and clip decode"), DecodeEndpointAnimation(
		MakeEndpointDescriptor(false, false), Animation, Error)))
	{
		return false;
	}
	// The first segment writes two parts; the second writes only the leading part.
	FAcRuntimeRigidAnimationData::FClip PrefixClip;
	PrefixClip.AnimationId = 0x030006CBu;
	PrefixClip.PartCount = 2;
	PrefixClip.FrameCount = 5;
	for (int32 Frame = 0; Frame < PrefixClip.FrameCount; ++Frame)
	{
		PrefixClip.Samples.Emplace(FQuat4f::Identity, FVector3f(Frame * 10.0f, 0.0f, 0.0f));
		PrefixClip.Samples.Emplace(FQuat4f::Identity, FVector3f(100.0f + Frame * 10.0f, 0.0f, 0.0f));
	}
	FAcRuntimeRigidAnimationData::FSegment Prefix = Animation.Segments[0];
	Prefix.AnimationId = PrefixClip.AnimationId;
	Animation.Clips.Add(PrefixClip.AnimationId, MoveTemp(PrefixClip));
	Animation.Segments[0].StartSeconds = Prefix.DurationSeconds;
	Animation.Segments.Insert(Prefix, 0);
	Animation.DurationSeconds *= 2.0f;
	Animation.PartCount = 2;
	Animation.BindPose.Add(FTransform3f::Identity);
	TArray<FTransform3f> Pose;
	for (float Time : {1.25f, 1.5f, 2.75f, 3.0f, 4.0f})
	{
		if (!TestTrue(TEXT("Segment prefix pose evaluates"),
			FAcRuntimeRigidAnimation::Evaluate(Animation, Time, Pose, Error)))
		{
			return false;
		}
		const float ExpectedLeading = Time == 1.25f ? 20.0f : Time == 1.5f ? 10.0f : 30.0f;
		TestTrue(TEXT("Internal segment seam still interpolates into the next segment"),
			FMath::IsNearlyEqual(Pose[0].GetTranslation().X, ExpectedLeading));
		TestTrue(TEXT("Unwritten part retains its previous segment endpoint"),
			FMath::IsNearlyEqual(Pose[1].GetTranslation().X, 130.0f));
	}
	return true;
}
#endif
