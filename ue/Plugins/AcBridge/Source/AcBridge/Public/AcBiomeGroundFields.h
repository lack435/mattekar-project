#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

/**
 * ACBG v1 ground-cover field rasters (ADR 0049), written by
 * tools/biome/ground_cover_fields_v1.py from the reviewed region files. Per landblock, a
 * vertex-centred 65x65 grid per channel at 300 cm; a block's east column equals its east
 * neighbour's west column, so bilinear samples are continuous across landblock edges. A
 * channel or block the artifact does not store is neutral, and a neutral value decodes
 * exactly, so ground no region touches keeps the world recipe unchanged.
 *
 * The runtime only samples: Python is the one evaluator of shapes, feathers and composition.
 * Parse() validates everything the Python reader does (layout, sorted channel table, exact
 * neutrals, block and payload digests, no stored all-neutral channel).
 */
class ACBRIDGE_API FAcBiomeGroundFields final
{
public:
	static constexpr int32 GridSide = 65;
	static constexpr int32 SpacingCm = 300;
	static constexpr int32 BlockCm = 19200;
	static constexpr int32 HeaderBytes = 84;
	static constexpr int32 EntryBytes = 56;
	static constexpr int32 MaximumChannels = 64;

	static TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);
	/** The shipped tier's one chunk (`acbg_0000_255.acbg`) under a content root. */
	static FString TierFile(const FString& ContentRoot);
	/**
	 * The shipped fields, or null: with an empty OutError when the tier is absent (every
	 * channel neutral), with the reason when it is present but unreadable or invalid.
	 */
	static TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> OpenTier(
		const FString& ContentRoot, FString& OutError);
	static TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> OpenFile(
		const FString& Path, FString& OutError);

	/** The channel's index, or INDEX_NONE when this artifact does not declare it. */
	int32 FindChannel(const FString& Name) const;
	/** Whether the landblock stores any channel (elsewhere every channel is neutral). */
	bool StoresAny(uint32 Landblock) const;
	/** The channel's value at an AC-absolute position; its neutral where nothing is stored. */
	double Sample(int32 Channel, double XCm, double YCm) const;
	int32 GetChannelCount() const { return Channels.Num(); }
	int32 GetBlockCount() const { return Blocks.Num(); }

private:
	struct FChannel
	{
		FString Name;
		double Minimum = 0.0;
		double Maximum = 0.0;
		double Neutral = 0.0;

		double Decode(uint16 Code) const;
		int64 EncodeNeutral() const;
	};

	TArray<FChannel> Channels;
	/** Per landblock word, per stored channel index, GridSide * GridSide codes. */
	TMap<uint32, TMap<int32, TArray<uint16>>> Blocks;
};
