#include "AcRuntimeAnimCodec.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequenceDecompressionContext.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/MemStack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRuntimeAnimCodecChannelsTest,
	"Mattekar.RuntimeContent.SkeletalAnimation.CodecChannels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRuntimeAnimCodecChannelsTest::RunTest(const FString&)
{
	FMemMark Mark(FMemStack::Get());
	constexpr int32 Tracks = 35;
	TStrongObjectPtr<UAcRuntimeAnimCodec> Codec(NewObject<UAcRuntimeAnimCodec>(GetTransientPackage()));
	Codec->TrackCount = Tracks;
	Codec->KeyCount = 2;
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(FAcRuntimeCompressedAnimData::ExpectedByteCount(Tracks, 2));
	for (int32 Key = 0; Key < 2; ++Key)
	{
		for (int32 Track = 0; Track < Tracks; ++Track)
		{
			FQuat4f Rotation(FVector3f::UpVector, float(Track + Key) * 0.1f);
			if (Key == 1 && Track % 2 == 0) { Rotation = Rotation * -1.0f; }
			const FTransform3f Sample(Rotation, FVector3f(float(Track), float(Key * 13), -2),
				FVector3f(1 + float(Key) * 0.2f, 2, 0.5f));
			FMemory::Memcpy(Bytes.GetData() + (Key * Tracks + Track) * sizeof(FTransform3f),
				&Sample, sizeof(Sample));
		}
	}
	TUniquePtr<ICompressedAnimData> Data = Codec->AllocateAnimData();
	static_cast<FAcRuntimeCompressedAnimData&>(*Data).DurationSeconds = 1.0;
	Data->Bind(Bytes);
	TArray<FTransform> RefPoses;
	RefPoses.Init(FTransform::Identity, Tracks);
	TArray<FTrackToSkeletonMap> TrackMap;
	BoneTrackArray Pairs;
	for (int32 Track = 0; Track < Tracks; ++Track)
	{
		TrackMap.Add(FTrackToSkeletonMap(Track));
		Pairs.Add(BoneTrackPair(Tracks - 1 - Track, Track));
	}
	FAnimSequenceDecompressionContext Context(FFrameRate(1, 1), 1, EAnimInterpolationType::Linear,
		TEXT("CodecChannels"), *Data, RefPoses, TrackMap, nullptr, false, EAdditiveAnimationType::AAT_None);
	TArray<FTransform> Atoms;
	Atoms.Init(FTransform::Identity, Tracks);
	TArrayView<FTransform> View(Atoms);
	for (const double Time : {0.0, 0.000001, 0.25, 0.5, 0.999999, 1.0})
	{
		Context.Seek(Time);
		Codec->DecompressPose(Context, Pairs, Pairs, Pairs, View);
		for (const BoneTrackPair& Pair : Pairs)
		{
			FTransform Expected = FTransform::Identity;
			Codec->DecompressBone(Context, Pair.TrackIndex, Expected);
			TestTrue(TEXT("complete channels match single-bone blend at keys and boundaries"),
				Atoms[Pair.AtomIndex].Equals(Expected, 0.000001));
		}
	}
	// Different channel mappings must preserve unrequested components and ignore invalid indices.
	const FTransform Sentinel(FQuat::Identity, FVector(999), FVector(7));
	Atoms.Init(Sentinel, Tracks);
	View = Atoms;
	BoneTrackArray Rotations = {BoneTrackPair(3, 7), BoneTrackPair(-1, 0)};
	BoneTrackArray Translations = {BoneTrackPair(7, 1), BoneTrackPair(0, Tracks)};
	BoneTrackArray Scales = {BoneTrackPair(2, 3), BoneTrackPair(Tracks, 0)};
	Context.Seek(0.5);
	Codec->DecompressPose(Context, Rotations, Translations, Scales, View);
	FTransform ExpectedRotation = FTransform::Identity;
	FTransform ExpectedTranslation = FTransform::Identity;
	FTransform ExpectedScale = FTransform::Identity;
	Codec->DecompressBone(Context, 7, ExpectedRotation);
	Codec->DecompressBone(Context, 1, ExpectedTranslation);
	Codec->DecompressBone(Context, 3, ExpectedScale);
	TestTrue(TEXT("rotation-only mapping"), Atoms[3].GetRotation().Equals(ExpectedRotation.GetRotation(), 0.000001));
	TestTrue(TEXT("translation-only mapping"), Atoms[7].GetTranslation().Equals(ExpectedTranslation.GetTranslation(), 0.000001));
	TestTrue(TEXT("scale-only mapping"), Atoms[2].GetScale3D().Equals(ExpectedScale.GetScale3D(), 0.000001));
	TestTrue(TEXT("rotation request leaves translation"), Atoms[3].GetTranslation() == Sentinel.GetTranslation());
	TestTrue(TEXT("translation request leaves rotation"), Atoms[7].GetRotation() == Sentinel.GetRotation());
	TestTrue(TEXT("scale request leaves translation"), Atoms[2].GetTranslation() == Sentinel.GetTranslation());
	TestTrue(TEXT("invalid track leaves atom untouched"), Atoms[0].Equals(Sentinel));
	// Empty channels and different list lengths must not turn a subset into a full pose.
	BoneTrackArray Empty;
	Atoms.Init(Sentinel, Tracks);
	Codec->DecompressPose(Context, Empty, Translations, Empty, View);
	TestTrue(TEXT("translation with empty companion channels"),
		Atoms[7].GetTranslation().Equals(ExpectedTranslation.GetTranslation(), 0.000001));
	TestTrue(TEXT("empty rotation channel preserves rotation"), Atoms[7].GetRotation() == Sentinel.GetRotation());
	TestTrue(TEXT("empty scale channel preserves scale"), Atoms[7].GetScale3D() == Sentinel.GetScale3D());
	BoneTrackArray Repeated = {BoneTrackPair(1, 0), BoneTrackPair(1, 3),
		BoneTrackPair(-1, 0), BoneTrackPair(0, Tracks)};
	Codec->DecompressPose(Context, Repeated, Repeated, Repeated, View);
	TestTrue(TEXT("matching duplicate mappings retain last valid write"), Atoms[1].Equals(ExpectedScale, 0.000001));
	TestTrue(TEXT("matching invalid mappings leave atom untouched"), Atoms[0].Equals(Sentinel));
	const double Started = FPlatformTime::Seconds();
	constexpr int32 Iterations = 10000;
	for (int32 Index = 0; Index < Iterations; ++Index)
	{
		Codec->DecompressPose(Context, Pairs, Pairs, Pairs, View);
	}
	AddInfo(FString::Printf(TEXT("codec full pose: %d tracks x %d evaluations, %.3f ms"),
		Tracks, Iterations, (FPlatformTime::Seconds() - Started) * 1000.0));
	return true;
}
#endif
