#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimSequence.h"

#include "AcRuntimeAnimSequence.generated.h"

class UAcRuntimeAnimCodec;
class USkeleton;

/**
 * A UAnimSequence assembled at runtime from a self-owned compressed stream.
 *
 * Subclassing is what makes this possible without editor data: UAnimSequence's authoring
 * side (IAnimationDataModel) is WITH_EDITORONLY_DATA, and PlatformTargetFrameRate is
 * protected, so only a derived class can populate the sequence in memory. In a base-only
 * build GetNumberOfSampledKeys() reads CompressedDataStructure->CompressedNumberOfKeys,
 * which is why the codec's data carries the key count rather than the sequence.
 */
UCLASS(Transient)
class UAcRuntimeAnimSequence : public UAnimSequence
{
	GENERATED_BODY()

public:
	/** Retail pose streams must never enter a persistent archive, including a cook. */
	void Serialize(FArchive& Ar) override;
	void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;
	void PostLoad() override;

	/** Create a sequence with the package semantics required by the active build. */
	static UAcRuntimeAnimSequence* CreateRuntime();

	/**
	 * Populate this sequence from an encoded stream. Takes ownership of Stream.
	 * Returns false and fills OutError rather than leaving a half-built sequence behind.
	 */
	bool BuildRuntime(
		USkeleton* InSkeleton, UAcRuntimeAnimCodec* InCodec, TArray<uint8>&& Stream,
		int32 TrackCount, int32 KeyCount, FFrameRate FrameRate, double DurationSeconds,
		FString& OutError);

	void SetStaticAngularVelocity(const FVector3f& InVelocity) { StaticAngularVelocity = InVelocity; }
	FVector3f GetStaticAngularVelocity() const { return StaticAngularVelocity; }
	void SetRawPartCount(int32 Count) { RawPartCount = Count; }
	int32 GetRawPartCount() const { return RawPartCount; }

private:
	bool bRejectedPersistentLoad = false;

	/**
	 * The stream lives here rather than in FCompressedAnimSequence::CompressedByteStream,
	 * which is TArray<uint8> under WITH_EDITOR and TMaybeMappedArray<uint8> otherwise.
	 * Decompression reads through the bound ICompressedAnimData, so owning the bytes keeps
	 * one code path across both build configurations.
	 */
	TArray<uint8> RuntimeStream;
	FVector3f StaticAngularVelocity = FVector3f::ZeroVector;
	int32 RawPartCount = 0;
};
