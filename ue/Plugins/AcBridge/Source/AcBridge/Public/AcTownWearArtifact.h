#pragma once

#include "AcBiomeDressingArtifact.h"

/** ACBW v2 (ADR 0030 section 15): every town's wear, shipped in the world set.
 * It is decoded once by WorldStreamer before either consumer sees a block. */
class FAcTownWearArtifact
{
public:
	struct FBlock
	{
		uint8 Status = 0;
		TArray<uint8> Pixels; // Empty is a deliberately uniform-zero block.
	};
	static TSharedPtr<const FAcTownWearArtifact> Parse(TConstArrayView<uint8> Bytes, FString& Error);
	/** The tier's one whole-world chunk under a content root. */
	static FString TierFile(const FString& ContentRoot);
	/** Null with an empty error when no tier is installed; null with an error when it is broken. */
	static TSharedPtr<const FAcTownWearArtifact> OpenTier(const FString& ContentRoot, FString& OutError);
	static TSharedPtr<const FAcTownWearArtifact> OpenFile(const FString& Path, FString& OutError);
	float Sample(uint32 Word, double Xcm, double Ycm) const;
	const FBlock* Find(uint32 Word) const { return Blocks.Find(Word); }
	const FAcBiomeDigest& GetIdentity() const { return Identity; }
	int32 Num() const { return Blocks.Num(); }
	int32 NumFailed() const;
	static constexpr int32 Side = 256;
	static constexpr int32 TexelCm = 75;
	static constexpr int32 MaxBytes = 128 * 1024 * 1024;
	static constexpr int32 MaxBlocks = 255 * 255;
private:
	TMap<uint32, FBlock> Blocks;
	FAcBiomeDigest Identity;
};
