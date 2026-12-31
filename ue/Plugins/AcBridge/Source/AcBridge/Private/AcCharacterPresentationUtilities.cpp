#include "AcCharacterPresentationUtilities.h"

#include "AcBridgeSubsystem.h"
#include "AcObjectMirror.h"


namespace AcCharacterPresentationPrivate
{

	uint32 ItemRecolorSignature(const UStaticMesh* Mesh, uint32 WeenieClassId, bool bHasPalette, uint32 PaletteHash,
		const TArray<int32>* OverrideIndices, const AcBridgeFrame& Frame)
	{
		uint32 Signature = HashCombine(GetTypeHash(Mesh), HashCombine(PaletteHash, bHasPalette ? 1u : 0u));
		Signature = HashCombine(Signature, WeenieClassId);
		if (OverrideIndices)
		{
			for (const int32 Index : *OverrideIndices)
			{
				const AcTextureOverride& Override = Frame.overrides[Index];
				Signature = HashCombine(Signature, HashCombine(Override.old_tex, Override.new_tex));
			}
		}
		return Signature;
	}

	uint32 OverrideSetSignature(uint32 SetupId, const TArray<int32>& OverrideIndices,
		const AcBridgeFrame* Frame)
	{
		uint32 Signature = GetTypeHash(SetupId);
		for (const int32 Index : OverrideIndices)
		{
			const AcTextureOverride& Override = Frame->overrides[Index];
			Signature ^= HashCombine(GetTypeHash(Override.old_tex), GetTypeHash(Override.new_tex));
		}
		return Signature;
	}

	uint32 PartSwapSetSignature(uint32 SetupId, const TArray<int32>& SwapIndices,
		const AcBridgeFrame* Frame)
	{
		uint32 Signature = GetTypeHash(SetupId);
		for (const int32 Index : SwapIndices)
		{
			const AcPartSwap& Swap = Frame->part_swaps[Index];
			uint32 Entry = HashCombine(GetTypeHash(Swap.part_index), GetTypeHash(Swap.gfx_did));
			Entry = HashCombine(Entry, GetTypeHash(Swap.source_item_id));
			Entry = HashCombine(Entry, GetTypeHash(Swap.source_material_type));
			Entry = HashCombine(Entry, GetTypeHash(Swap.source_flags));
			Signature ^= Entry;
		}
		return Signature;
	}

	// Decode a 64-char lowercase-or-upper hex digest to 32 bytes; empty on any malformed input.
	bool DecodeSkeletalHexDigest(const FString& Text, TArray<uint8>& Out)
	{
		Out.Reset();
		if (Text.Len() != 64)
		{
			return false;
		}
		Out.Reserve(32);
		auto Nibble = [](TCHAR Character) -> int32
		{
			if (Character >= '0' && Character <= '9') { return Character - '0'; }
			if (Character >= 'a' && Character <= 'f') { return Character - 'a' + 10; }
			if (Character >= 'A' && Character <= 'F') { return Character - 'A' + 10; }
			return -1;
		};
		for (int32 Index = 0; Index < 64; Index += 2)
		{
			const int32 High = Nibble(Text[Index]);
			const int32 Low = Nibble(Text[Index + 1]);
			if (High < 0 || Low < 0)
			{
				Out.Reset();
				return false;
			}
			Out.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}

	bool ShouldRetryIncompleteComposition(const FAcActorMirrorState& State, uint64 ContentRevision,
		uint64 SkeletalRevision, TFunctionRef<bool(uint64 Key)> IsKeyPending)
	{
		if (!State.bRuntimeComposeIncomplete)
		{
			return false;
		}
		if (State.bRuntimeComposePolls)
		{
			return true;
		}
		if (State.bRuntimeComposeAwaitsRevision &&
			(State.RuntimeComposeContentRevision != ContentRevision ||
				State.RuntimeComposeSkeletalRevision != SkeletalRevision))
		{
			return true;
		}
		for (const uint64 Key : State.RuntimeComposeAwaitedContent)
		{
			if (!IsKeyPending(Key))
			{
				return true;
			}
		}
		return false;
	}
}
