#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimBoneCompressionCodec.h"
#include "Animation/AnimCompressionTypes.h"

#include "AcRuntimeAnimCodec.generated.h"

/**
 * Uncompressed runtime pose stream, key-major: KeyCount blocks of TrackCount FTransform3f.
 *
 * The point of owning the layout is that nothing here depends on an engine-internal codec
 * format. The producer and the decoder are both ours, so an engine upgrade cannot silently
 * invalidate archives the way matching a built-in codec's byte stream would. Whether the
 * stream should later be compressed is a separate question from whether it can be built and
 * played without the editor, which is what this exists to answer.
 */
struct FAcRuntimeCompressedAnimData : public ICompressedAnimData
{
	int32 TrackCount = 0;
	int32 KeyCount = 0;
	/** In-memory timing of these keys; the pose bytes do not serialize this metadata. */
	double DurationSeconds = 0.0;

	static int64 ExpectedByteCount(int32 InTrackCount, int32 InKeyCount)
	{
		return static_cast<int64>(InTrackCount) * InKeyCount * sizeof(FTransform3f);
	}

	virtual void Bind(const TArrayView<uint8> BulkData) override { Samples = BulkData; }
	virtual int64 GetApproxCompressedSize() const override { return Samples.Num(); }
	virtual bool IsValid() const override
	{
		return TrackCount > 0 && KeyCount > 0
			&& FMath::IsFinite(DurationSeconds) && DurationSeconds > 0.0
			&& Samples.Num() == ExpectedByteCount(TrackCount, KeyCount);
	}

	/** Reads one sample. Callers must have checked IsValid and clamped both indices. */
	FTransform3f Sample(int32 KeyIndex, int32 TrackIndex) const;

private:
	TArrayView<uint8> Samples;
};

/**
 * Bone compression codec over FAcRuntimeCompressedAnimData. UAnimBoneCompressionCodec is a
 * supported extension point (ACL ships as one), and its decode side is not editor-gated, so
 * a sequence carrying this codec evaluates in a base-only build.
 */
UCLASS(Transient)
class UAcRuntimeAnimCodec : public UAnimBoneCompressionCodec
{
	GENERATED_BODY()

public:
	/** Track and key counts for the stream this codec instance decodes. */
	UPROPERTY()
	int32 TrackCount = 0;

	UPROPERTY()
	int32 KeyCount = 0;

#if WITH_EDITORONLY_DATA
	/** Editor-side compression is not implemented: this codec's data is produced offline. */
	virtual bool Compress(
		const FCompressibleAnimData& CompressibleAnimData,
		FCompressibleAnimDataResult& OutResult) override
	{
		return false;
	}
#endif

	virtual TUniquePtr<ICompressedAnimData> AllocateAnimData() const override;
	virtual void ByteSwapIn(
		ICompressedAnimData& AnimData, TArrayView<uint8> CompressedData,
		FMemoryReader& MemoryStream) const override;
	virtual void ByteSwapOut(
		ICompressedAnimData& AnimData, TArrayView<uint8> CompressedData,
		FMemoryWriter& MemoryStream) const override;
	virtual void DecompressPose(
		FAnimSequenceDecompressionContext& DecompContext, const BoneTrackArray& RotationPairs,
		const BoneTrackArray& TranslationPairs, const BoneTrackArray& ScalePairs,
		TArrayView<FTransform>& OutAtoms) const override;
	virtual void DecompressBone(
		FAnimSequenceDecompressionContext& DecompContext, int32 TrackIndex,
		FTransform& OutAtom) const override;
};
