#include "AcRuntimeSkeletalAssembly.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "Animation/Skeleton.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

static constexpr uint32 TestClipId = 0x03000001u;

static FTransform3f AuthoredFrame(int32 Frame)
{
	return FTransform3f(
		FQuat4f(FVector3f(0.0f, 0.0f, 1.0f),
			FMath::DegreesToRadians(10.0f + static_cast<float>(Frame))),
		FVector3f(static_cast<float>(Frame), 7.0f, -3.0f));
}

static FAcRuntimeRigidAnimationData MakeAnimation(int32 FrameCount, bool bAuthoritative)
{
	FAcRuntimeRigidAnimationData Animation;
	Animation.SetupId = 0x02000001u;
	Animation.MotionTableId = 0x09000001u;
	Animation.MotionKey = bAuthoritative ? TestClipId : 0x003D0003u;
	Animation.bLooping = !bAuthoritative;
	Animation.PartCount = 1;
	Animation.BindPose.Add(FTransform3f::Identity);
	Animation.DurationSeconds = static_cast<float>(FrameCount) / 30.0f;
	FAcRuntimeRigidAnimationData::FSegment Segment;
	Segment.AnimationId = TestClipId;
	Segment.LowFrame = 0;
	Segment.HighFrame = FrameCount - 1;
	Segment.SampleCount = FrameCount;
	Segment.FramesPerSecond = 30.0f;
	Segment.DurationSeconds = Animation.DurationSeconds;
	Animation.Segments.Add(Segment);
	FAcRuntimeRigidAnimationData::FClip Clip;
	Clip.AnimationId = TestClipId;
	Clip.PartCount = 1;
	Clip.FrameCount = FrameCount;
	for (int32 Frame = 0; Frame < FrameCount; ++Frame)
	{
		Clip.Samples.Add(AuthoredFrame(Frame));
	}
	Animation.Clips.Add(TestClipId, MoveTemp(Clip));
	return Animation;
}

static UAcRuntimeAnimSequence* BuildSequence(
	FAcRuntimeSkeletalAssembly& Assembly, FAutomationTestBase& Test)
{
	USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage());
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE),
			FTransform::Identity);
		for (int32 Bone = 1; Bone < Assembly.TrackCount; ++Bone)
		{
			const FString Name = FString::Printf(TEXT("Part%02d"), Bone - 1);
			Modifier.Add(FMeshBoneInfo(FName(*Name), Name, 0), FTransform::Identity);
		}
	}
	UAcRuntimeAnimCodec* Codec = NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
	UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
	FString Error;
	const FFrameRate FrameRate(FMath::Max(1, FMath::RoundToInt(
		(Assembly.KeyCount - 1) / Assembly.Duration)), 1);
	const bool bBuilt = Sequence->BuildRuntime(Skeleton, Codec, MoveTemp(Assembly.PoseStream),
		Assembly.TrackCount, Assembly.KeyCount, FrameRate, Assembly.Duration, Error);
	if (!Test.TestTrue(FString::Printf(TEXT("runtime sequence builds: %s"), *Error), bBuilt))
	{
		return nullptr;
	}
	return Sequence;
}

static void CheckPose(FAutomationTestBase& Test, UAcRuntimeAnimSequence& Sequence,
	double Time, const FTransform3f& Expected, const FString& Label, int32 BoneIndex = 1)
{
	FTransform Actual = FTransform::Identity;
	Sequence.GetBoneTransform(Actual, FSkeletonPoseBoneIndex(BoneIndex),
		FAnimExtractContext(Time), /*bUseRawData=*/false);
	Test.TestTrue(Label + TEXT(" translation"),
		Actual.GetTranslation().Equals(FVector(Expected.GetTranslation()), 0.0001));
	// Float-authored quaternions acquire a small length error when converted to
	// double. AngularDistance assumes unit inputs; measure orientation using
	// normalized copies and check the decoded quaternion's length separately.
	FQuat ActualRotation = Actual.GetRotation();
	FQuat ExpectedRotation(Expected.GetRotation());
	const double ActualLengthSquared = ActualRotation.SizeSquared();
	Test.TestTrue(Label + TEXT(" rotation remains unit length"),
		FMath::Abs(ActualLengthSquared - 1.0) < 0.00001);
	ActualRotation.Normalize();
	ExpectedRotation.Normalize();
	const double RotationError = ActualRotation.AngularDistance(ExpectedRotation);
	if (!Test.TestTrue(Label + TEXT(" rotation"), RotationError < 0.0001))
	{
		Test.AddError(FString::Printf(
			TEXT("%s: angular error %.12f rad, decoded length squared %.12f, ")
			TEXT("actual quaternion (%.12f, %.12f, %.12f, %.12f), ")
			TEXT("expected quaternion (%.12f, %.12f, %.12f, %.12f)"),
			*Label, RotationError, ActualLengthSquared,
			ActualRotation.X, ActualRotation.Y, ActualRotation.Z, ActualRotation.W,
			ExpectedRotation.X, ExpectedRotation.Y, ExpectedRotation.Z, ExpectedRotation.W));
	}
	Test.TestTrue(Label + TEXT(" scale"), Actual.GetScale3D().Equals(FVector::OneVector));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeAuthoritativeFrameTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.AuthoritativeFrames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeAuthoritativeFrameTest::RunTest(const FString&)
{
	// 63 / 30 rounds down in float32. The former Duration * 60 truncation lost one
	// interval and moved frame 62 halfway back toward the clip's first pose.
	const FAcRuntimeRigidAnimationData Animation = MakeAnimation(63, true);
	FAcRuntimeSkeletalAssembly Assembly;
	FString Error;
	if (!TestTrue(TEXT("raw clip pose stream builds"),
		AcRuntimeSkeletalAssembly::BuildPoseStream(Animation, Assembly, Error) ==
			EAcSkeletalAssembleResult::Success))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("raw keys plus terminal hold"), Assembly.KeyCount, 64);
	TestEqual(TEXT("synthetic root plus part"), Assembly.TrackCount, 2);
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(BuildSequence(Assembly, *this));
	if (!Sequence.IsValid())
	{
		return false;
	}
	TestTrue(TEXT("original raw duration survives sequence construction"),
		FMath::IsNearlyEqual(Sequence->GetPlayLength(), 63.0 / 30.0, 0.000001));
	for (const int32 Frame : {0, 31, 61, 62})
	{
		CheckPose(*this, *Sequence.Get(), static_cast<double>(Frame) / 30.0,
			AuthoredFrame(Frame), FString::Printf(TEXT("authored frame %d"), Frame));
	}
	CheckPose(*this, *Sequence.Get(), Sequence->GetPlayLength(), AuthoredFrame(62),
		TEXT("terminal raw frame holds"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimePartialClipTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.PartialClipPrefix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimePartialClipTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation = MakeAnimation(3, true);
	Animation.PartCount = 2;
	const FTransform3f Unauthored(FQuat4f::Identity, FVector3f(99, 88, 77));
	Animation.BindPose.Add(Unauthored);
	FAcRuntimeSkeletalAssembly Assembly;
	FString Error;
	if (!TestTrue(TEXT("partial raw stream builds"), AcRuntimeSkeletalAssembly::BuildPoseStream(
		Animation, Assembly, Error) == EAcSkeletalAssembleResult::Success)) { return false; }
	TestEqual(TEXT("source count retained for binding guard"), Assembly.RawPartCount, 1);
	TestEqual(TEXT("rig track count is independent of source stride"), Assembly.TrackCount, 3);
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(BuildSequence(Assembly, *this));
	if (!Sequence.IsValid()) { return false; }
	CheckPose(*this, *Sequence.Get(), 2.0 / 30.0, AuthoredFrame(2), TEXT("partial authored prefix"));
	CheckPose(*this, *Sequence.Get(), 2.0 / 30.0, Unauthored,
		TEXT("suffix placeholder requires per-instance retail overlay"), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeOversizedClipTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.OversizedClipPrefix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeOversizedClipTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation = MakeAnimation(3, true);
	Animation.PartCount = 2;
	Animation.BindPose.Add(FTransform3f::Identity);
	FAcRuntimeRigidAnimationData::FClip& Clip = Animation.Clips.FindChecked(TestClipId);
	Clip.PartCount = 3;
	Clip.Samples.Reset();
	for (int32 Frame = 0; Frame < Clip.FrameCount; ++Frame)
	{
		for (int32 Part = 0; Part < Clip.PartCount; ++Part)
		{
			Clip.Samples.Add(AuthoredFrame(Frame * 10 + Part * 50));
		}
	}
	FAcRuntimeSkeletalAssembly Assembly;
	FString Error;
	if (!TestTrue(TEXT("oversized raw clip builds for a smaller setup"),
		AcRuntimeSkeletalAssembly::BuildPoseStream(Animation, Assembly, Error) ==
			EAcSkeletalAssembleResult::Success))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("only setup parts become tracks plus the synthetic root"), Assembly.TrackCount, 3);
	TestEqual(TEXT("original frame count and terminal hold remain intact"), Assembly.KeyCount, 4);
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(BuildSequence(Assembly, *this));
	if (!Sequence.IsValid())
	{
		return false;
	}
	// Each source frame has three parts. Dropping the last part must not change the next frame's
	// source stride, and the synthetic root must not inherit a discarded part's transform.
	for (const int32 Frame : {0, 1, 2, 3})
	{
		const double Time = Frame == 3 ? Sequence->GetPlayLength() : Frame / 30.0;
		CheckPose(*this, *Sequence.Get(), Time, FTransform3f::Identity, TEXT("synthetic root"), 0);
		for (int32 Part = 0; Part < Animation.PartCount; ++Part)
		{
			CheckPose(*this, *Sequence.Get(), Time, AuthoredFrame(FMath::Min(Frame, 2) * 10 + Part * 50),
				FString::Printf(TEXT("prefix part %d frame %d"), Part, Frame), Part + 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSingleFrameTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.SingleFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSingleFrameTest::RunTest(const FString&)
{
	const FAcRuntimeRigidAnimationData Animation = MakeAnimation(1, true);
	FAcRuntimeSkeletalAssembly Assembly;
	FString Error;
	if (!TestTrue(TEXT("single raw frame pose stream builds"),
		AcRuntimeSkeletalAssembly::BuildPoseStream(Animation, Assembly, Error) ==
			EAcSkeletalAssembleResult::Success))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("one authored key plus terminal hold"), Assembly.KeyCount, 2);
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(BuildSequence(Assembly, *this));
	if (!Sequence.IsValid())
	{
		return false;
	}
	TestTrue(TEXT("single raw frame retains its duration"),
		FMath::IsNearlyEqual(Sequence->GetPlayLength(), 1.0 / 30.0, 0.000001));
	CheckPose(*this, *Sequence.Get(), 0.0, AuthoredFrame(0), TEXT("single frame start"));
	CheckPose(*this, *Sequence.Get(), Sequence->GetPlayLength(), AuthoredFrame(0),
		TEXT("single frame end"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeSemanticDurationTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.SemanticDuration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeSemanticDurationTest::RunTest(const FString&)
{
	FAcRuntimeRigidAnimationData Animation = MakeAnimation(3, false);
	Animation.DurationSeconds = 0.137f;
	Animation.Segments[0].DurationSeconds = Animation.DurationSeconds;
	Animation.Segments[0].FramesPerSecond = 3.0f / Animation.DurationSeconds;
	FAcRuntimeSkeletalAssembly Assembly;
	FString Error;
	if (!TestTrue(TEXT("fractional semantic cycle pose stream builds"),
		AcRuntimeSkeletalAssembly::BuildPoseStream(Animation, Assembly, Error) ==
			EAcSkeletalAssembleResult::Success))
	{
		AddError(Error);
		return false;
	}
	TStrongObjectPtr<UAcRuntimeAnimSequence> Sequence(BuildSequence(Assembly, *this));
	if (!Sequence.IsValid())
	{
		return false;
	}
	TestTrue(TEXT("semantic duration is not rounded through an integer frame rate"),
		FMath::IsNearlyEqual(Sequence->GetPlayLength(),
			static_cast<double>(Animation.DurationSeconds), 0.000001));
	TArray<FTransform3f> Expected;
	const float InteriorTime = Animation.DurationSeconds * 0.25f;
	if (!TestTrue(TEXT("semantic interior evaluates"),
		FAcRuntimeRigidAnimation::Evaluate(Animation, InteriorTime, Expected, Error)))
	{
		return false;
	}
	CheckPose(*this, *Sequence.Get(), InteriorTime, Expected[0],
		TEXT("semantic interior retains authored timing"));
	if (!TestTrue(TEXT("semantic endpoint evaluates"),
		FAcRuntimeRigidAnimation::Evaluate(Animation, Animation.DurationSeconds, Expected, Error)))
	{
		return false;
	}
	CheckPose(*this, *Sequence.Get(), Sequence->GetPlayLength(), Expected[0],
		TEXT("semantic endpoint matches evaluator"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimePoseStreamBudgetTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.PoseStreamBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimePoseStreamBudgetTest::RunTest(const FString&)
{
	FAcRuntimeSkeletalAssembly Assembly;
	FAcSkeletalAssembleControl Control;
	Control.MaxBytes = 1;
	FString Error;
	TestTrue(TEXT("insufficient pose stream budget is rejected"),
		AcRuntimeSkeletalAssembly::BuildPoseStream(MakeAnimation(63, true), Assembly, Error, Control) ==
			EAcSkeletalAssembleResult::BudgetRejected);
	TestTrue(TEXT("budget rejection explains the failure"), !Error.IsEmpty());
	TestTrue(TEXT("budget rejection leaves no pose allocation"), Assembly.PoseStream.IsEmpty());
	return true;
}
#endif
