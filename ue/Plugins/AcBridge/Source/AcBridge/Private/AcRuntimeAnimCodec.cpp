#include "AcRuntimeAnimCodec.h"

#include "Animation/AnimSequenceDecompressionContext.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	/** Resolves a relative position to the bracketing keys and the blend between them. */
	void ResolveKeys(
		const FAnimSequenceDecompressionContext& DecompContext,
		const FAcRuntimeCompressedAnimData& AnimData,
		int32& OutKeyA, int32& OutKeyB, float& OutAlpha)
	{
		const int32 KeyCount = AnimData.KeyCount;
		if (KeyCount <= 1)
		{
			OutKeyA = 0;
			OutKeyB = 0;
			OutAlpha = 0.0f;
			return;
		}

		// UE computes relative position using the integer frame-rate metadata, not the
		// sequence's explicit play length. Recover evaluation seconds and map them using
		// the same duration the assembler used, including fractional semantic cycles.
		const double Position = FMath::Clamp(
			DecompContext.GetEvaluationTime() / AnimData.DurationSeconds, 0.0, 1.0);
		const double KeyPosition = Position * static_cast<double>(KeyCount - 1);
		OutKeyA = FMath::Clamp(FMath::FloorToInt32(KeyPosition), 0, KeyCount - 1);
		OutKeyB = FMath::Min(OutKeyA + 1, KeyCount - 1);
		OutAlpha = static_cast<float>(KeyPosition - static_cast<double>(OutKeyA));
	}

	FTransform BlendSamples(
		const FAcRuntimeCompressedAnimData& AnimData, int32 KeyA, int32 KeyB, float Alpha,
		int32 TrackIndex)
	{
		const FTransform3f SampleA = AnimData.Sample(KeyA, TrackIndex);
		if (KeyA == KeyB || Alpha <= 0.0f)
		{
			return FTransform(SampleA);
		}

		const FTransform3f SampleB = AnimData.Sample(KeyB, TrackIndex);
		FTransform3f Blended;
		Blended.Blend(SampleA, SampleB, Alpha);
		return FTransform(Blended);
	}

	/** Returns the codec's bound data, or null when the sequence is not carrying ours. */
	const FAcRuntimeCompressedAnimData* GetAnimData(
		const FAnimSequenceDecompressionContext& DecompContext)
	{
		const FAcRuntimeCompressedAnimData& AnimData =
			static_cast<const FAcRuntimeCompressedAnimData&>(DecompContext.CompressedAnimData);
		return AnimData.IsValid() ? &AnimData : nullptr;
	}
}

FTransform3f FAcRuntimeCompressedAnimData::Sample(int32 KeyIndex, int32 TrackIndex) const
{
	const int64 Offset =
		(static_cast<int64>(KeyIndex) * TrackCount + TrackIndex) * sizeof(FTransform3f);
	FTransform3f Result;
	FMemory::Memcpy(&Result, Samples.GetData() + Offset, sizeof(FTransform3f));
	return Result;
}

TUniquePtr<ICompressedAnimData> UAcRuntimeAnimCodec::AllocateAnimData() const
{
	TUniquePtr<FAcRuntimeCompressedAnimData> AnimData =
		MakeUnique<FAcRuntimeCompressedAnimData>();
	AnimData->TrackCount = TrackCount;
	AnimData->KeyCount = KeyCount;
	return AnimData;
}

void UAcRuntimeAnimCodec::ByteSwapIn(
	ICompressedAnimData& AnimData, TArrayView<uint8> CompressedData,
	FMemoryReader& MemoryStream) const
{
	// The stream is plain little-endian FTransform3f and every supported target is
	// little-endian, so binding the view is the whole operation.
	AnimData.Bind(CompressedData);
}

void UAcRuntimeAnimCodec::ByteSwapOut(
	ICompressedAnimData& AnimData, TArrayView<uint8> CompressedData,
	FMemoryWriter& MemoryStream) const
{
	// Unreal also uses this codec operation for memory accounting and transactions.
	// Persistent serialization is rejected by UAcRuntimeAnimSequence, not here.
	MemoryStream.Serialize(CompressedData.GetData(), CompressedData.Num());
}

static bool HaveMatchingChannelPairs(const BoneTrackArray& Rotations,
	const BoneTrackArray& Translations, const BoneTrackArray& Scales)
{
	if (Rotations.Num() != Translations.Num() || Rotations.Num() != Scales.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Rotations.Num(); ++Index)
	{
		const BoneTrackPair& Pair = Rotations[Index];
		if (Pair.AtomIndex != Translations[Index].AtomIndex
			|| Pair.TrackIndex != Translations[Index].TrackIndex
			|| Pair.AtomIndex != Scales[Index].AtomIndex
			|| Pair.TrackIndex != Scales[Index].TrackIndex)
		{
			return false;
		}
	}
	return true;
}

void UAcRuntimeAnimCodec::DecompressPose(
	FAnimSequenceDecompressionContext& DecompContext, const BoneTrackArray& RotationPairs,
	const BoneTrackArray& TranslationPairs, const BoneTrackArray& ScalePairs,
	TArrayView<FTransform>& OutAtoms) const
{
	const FAcRuntimeCompressedAnimData* AnimData = GetAnimData(DecompContext);
	if (AnimData == nullptr)
	{
		return;
	}

	int32 KeyA = 0;
	int32 KeyB = 0;
	float Alpha = 0.0f;
	ResolveKeys(DecompContext, *AnimData, KeyA, KeyB, Alpha);

	// Whole-pose requests share the mapping and need only one sample pair and blend.
	if (HaveMatchingChannelPairs(RotationPairs, TranslationPairs, ScalePairs))
	{
		for (const BoneTrackPair& Pair : RotationPairs)
		{
			if (OutAtoms.IsValidIndex(Pair.AtomIndex) && Pair.TrackIndex >= 0
				&& Pair.TrackIndex < AnimData->TrackCount)
			{
				OutAtoms[Pair.AtomIndex] = BlendSamples(*AnimData, KeyA, KeyB, Alpha, Pair.TrackIndex);
			}
		}
		return;
	}

	// Subsets and different mappings update only the requested components.
	for (const BoneTrackPair& Pair : RotationPairs)
	{
		if (OutAtoms.IsValidIndex(Pair.AtomIndex) && Pair.TrackIndex >= 0
			&& Pair.TrackIndex < AnimData->TrackCount)
		{
			OutAtoms[Pair.AtomIndex].SetRotation(
				BlendSamples(*AnimData, KeyA, KeyB, Alpha, Pair.TrackIndex).GetRotation());
		}
	}
	for (const BoneTrackPair& Pair : TranslationPairs)
	{
		if (OutAtoms.IsValidIndex(Pair.AtomIndex) && Pair.TrackIndex >= 0
			&& Pair.TrackIndex < AnimData->TrackCount)
		{
			OutAtoms[Pair.AtomIndex].SetTranslation(
				BlendSamples(*AnimData, KeyA, KeyB, Alpha, Pair.TrackIndex).GetTranslation());
		}
	}
	for (const BoneTrackPair& Pair : ScalePairs)
	{
		if (OutAtoms.IsValidIndex(Pair.AtomIndex) && Pair.TrackIndex >= 0
			&& Pair.TrackIndex < AnimData->TrackCount)
		{
			OutAtoms[Pair.AtomIndex].SetScale3D(
				BlendSamples(*AnimData, KeyA, KeyB, Alpha, Pair.TrackIndex).GetScale3D());
		}
	}
}

void UAcRuntimeAnimCodec::DecompressBone(
	FAnimSequenceDecompressionContext& DecompContext, int32 TrackIndex,
	FTransform& OutAtom) const
{
	const FAcRuntimeCompressedAnimData* AnimData = GetAnimData(DecompContext);
	if (AnimData == nullptr || TrackIndex < 0 || TrackIndex >= AnimData->TrackCount)
	{
		OutAtom = FTransform::Identity;
		return;
	}

	int32 KeyA = 0;
	int32 KeyB = 0;
	float Alpha = 0.0f;
	ResolveKeys(DecompContext, *AnimData, KeyA, KeyB, Alpha);
	OutAtom = BlendSamples(*AnimData, KeyA, KeyB, Alpha, TrackIndex);
}
