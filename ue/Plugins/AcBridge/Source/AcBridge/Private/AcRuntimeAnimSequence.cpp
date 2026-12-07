#include "AcRuntimeAnimSequence.h"

#include "AcBridgeLog.h"
#include "AcRuntimeAnimCodec.h"
#include "Animation/Skeleton.h"
#include "UObject/Package.h"

void UAcRuntimeAnimSequence::Serialize(FArchive& Ar)
{
	if (Ar.IsPersistent() && (Ar.IsSaving() || Ar.IsLoading())
		&& !HasAnyFlags(RF_ClassDefaultObject))
	{
		// DuplicateObject does not stop after a writer error. Reject its reader too,
		// so it cannot deserialize the empty stream and overread the duplicate buffer.
		UE_LOG(LogAcRuntimeContent, Warning,
			TEXT("Refusing persistent runtime animation serialization: %s (archive=%s)"),
			*GetPathName(), *Ar.GetArchiveName());
		if (Ar.IsSaving())
		{
			// SavePackage's structured-archive adapter must enter its export slot
			// before it can close it. A zero-length write opens it without any data.
			uint8 EmptyPayload = 0;
			Ar.Serialize(&EmptyPayload, 0);
		}
		bRejectedPersistentLoad |= Ar.IsLoading();
		Ar.SetError();
		return;
	}
	Super::Serialize(Ar);
}

void UAcRuntimeAnimSequence::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	// DuplicateObject continues after archive errors. No sequence state or editor
	// model was loaded, so only run the asset lifecycle on this empty shell.
	if (bRejectedPersistentLoad)
	{
		UAnimationAsset::PostDuplicate(DuplicateMode);
		return;
	}
	Super::PostDuplicate(DuplicateMode);
}

void UAcRuntimeAnimSequence::PostLoad()
{
	if (bRejectedPersistentLoad)
	{
		UAnimationAsset::PostLoad();
		return;
	}
	Super::PostLoad();
}

UAcRuntimeAnimSequence* UAcRuntimeAnimSequence::CreateRuntime()
{
	UObject* Outer = GetTransientPackage();
#if WITH_EDITOR
	// UAnimSequence deliberately ignores its cooked CompressedData member for objects in
	// uncooked packages and routes them through editor DDC instead. Runtime sequences have
	// no authoring data model to recompress, so give them a private in-memory cooked package;
	// the editor then samples the same self-owned stream as a packaged player.
	static UPackage* RuntimePackage = []
	{
		UPackage* Package = CreatePackage(TEXT("/Temp/MattekarRuntimeAnimations"));
		Package->SetPackageFlags(PKG_Cooked);
		Package->AddToRoot();
		return Package;
	}();
	Outer = RuntimePackage;
#endif
	return NewObject<UAcRuntimeAnimSequence>(Outer);
}

bool UAcRuntimeAnimSequence::BuildRuntime(
	USkeleton* InSkeleton, UAcRuntimeAnimCodec* InCodec, TArray<uint8>&& Stream,
	int32 TrackCount, int32 KeyCount, FFrameRate FrameRate, double DurationSeconds,
	FString& OutError)
{
	if (InSkeleton == nullptr || InCodec == nullptr || TrackCount <= 0 || KeyCount <= 1
		|| !FrameRate.IsValid() || !FMath::IsFinite(DurationSeconds)
		|| DurationSeconds <= 0.0 || DurationSeconds > MAX_flt)
	{
		OutError = FString::Printf(
			TEXT("invalid input skeleton=%d codec=%d tracks=%d keys=%d rate=%s"),
			InSkeleton != nullptr ? 1 : 0, InCodec != nullptr ? 1 : 0, TrackCount, KeyCount,
			*FrameRate.ToPrettyText().ToString());
		return false;
	}
	if (Stream.Num() != FAcRuntimeCompressedAnimData::ExpectedByteCount(TrackCount, KeyCount))
	{
		OutError = FString::Printf(
			TEXT("stream is %d bytes, expected %lld"), Stream.Num(),
			FAcRuntimeCompressedAnimData::ExpectedByteCount(TrackCount, KeyCount));
		return false;
	}

	SetSkeleton(InSkeleton);
	PlatformTargetFrameRate.Default = FrameRate;
#if WITH_EDITORONLY_DATA
	NumberOfSampledKeys = KeyCount;
	NumberOfSampledFrames = KeyCount - 1;
#endif

	// SequenceLength's public access is deprecated in favour of the editor-only data
	// controller, which a runtime-built sequence cannot use. The fork owns this
	// deprecation, so writing it directly is the supported route here.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// FrameRate is sampling metadata. Reconstructing duration from its rounded integer
	// rate changes the codec's time-to-key mapping, including authoritative frame poses.
	SequenceLength = static_cast<float>(DurationSeconds);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FCompressedAnimSequence& Compressed = CompressedData;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	Compressed.Reset();
	Compressed.CompressedTrackToSkeletonMapTable.Reset(TrackCount);
	for (int32 TrackIndex = 0; TrackIndex < TrackCount; ++TrackIndex)
	{
		Compressed.CompressedTrackToSkeletonMapTable.Add(FTrackToSkeletonMap(TrackIndex));
	}

	InCodec->TrackCount = TrackCount;
	InCodec->KeyCount = KeyCount;
	Compressed.BoneCompressionCodec = InCodec;
	RuntimeStream = MoveTemp(Stream);

	TUniquePtr<ICompressedAnimData> AnimData = InCodec->AllocateAnimData();
	static_cast<FAcRuntimeCompressedAnimData&>(*AnimData).DurationSeconds = DurationSeconds;
	// The engine reads the key count off the compressed data in a base-only build, so it
	// has to be set here rather than on the sequence.
	AnimData->CompressedNumberOfKeys = KeyCount;
	AnimData->Bind(RuntimeStream);
	if (!AnimData->IsValid())
	{
		OutError = TEXT("codec rejected its own bound stream");
		return false;
	}
	Compressed.CompressedDataStructure = MoveTemp(AnimData);
#if WITH_EDITOR
	// Editor-only bookkeeping: it records that compression actually ran, which for a
	// runtime-assembled sequence is true by construction.
	Compressed.bHasValidCompressedData = true;
#endif
	return true;
}
