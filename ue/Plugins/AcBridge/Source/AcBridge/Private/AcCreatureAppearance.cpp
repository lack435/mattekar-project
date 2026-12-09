#include "AcCreatureAppearance.h"

#include "AcNativeOriginalViewFrame.h"
#include "ac_bridge_protocol.h"

bool AcGatherCreatureAppearance(const AcBridgeFrame& Frame, uint32 ObjectId, FAcCreatureAppearanceInput& Out,
	const FAcNativeOriginalViewFrame* NativeFrame)
{
	Out = FAcCreatureAppearanceInput();
	const uint32 TruncationMask = AC_FRAME_PART_SWAPS_TRUNCATED | AC_FRAME_PALETTES_TRUNCATED |
		(NativeFrame ? 0u : AC_FRAME_OVERRIDES_TRUNCATED);
	if ((Frame.header.flags & TruncationMask) != 0)
	{
		return false;
	}
	if (NativeFrame)
	{
		// The registered digest counts each applied edit. The flat native override table
		// folds the same texture pair across parts, so read the part-scoped edits here.
		if (const FAcNativeOriginalViewAppearance* Appearance = NativeFrame->Appearance.Find(ObjectId))
		{
			for (const AcCore::FTextureMapChange& Change : Appearance->Textures)
			{
				// Match the retail bridge's surface diff and SetTextureMap capture:
				// both publish only SurfaceTexture pairs that change the texture.
				if (Change.OldTextureId != Change.NewTextureId &&
					(Change.OldTextureId >> 24) == 0x05 && (Change.NewTextureId >> 24) == 0x05)
				{
					Out.Textures.Emplace(Change.OldTextureId, Change.NewTextureId);
				}
			}
		}
	}
	else
	{
		const uint32 OverrideCount = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
		for (uint32 Index = 0; Index < OverrideCount; ++Index)
		{
			const AcTextureOverride& Override = Frame.overrides[Index];
			if (Override.object_id == ObjectId) { Out.Textures.Emplace(Override.old_tex,Override.new_tex); }
		}
	}
	const uint32 SwapCount = FMath::Min<uint32>(Frame.header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS);
	for (uint32 Index = 0; Index < SwapCount; ++Index)
	{
		const AcPartSwap& Swap = Frame.part_swaps[Index];
		if (Swap.object_id == ObjectId) { Out.PartSwaps.Emplace(Swap.part_index,Swap.gfx_did); }
	}
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	const uint32 PaletteCount = FMath::Min<uint32>(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		if (Shift.object_id != ObjectId) { continue; }
		if (Shift.palette_index >= PaletteCount) { return false; }
		const AcPalette& Palette = Frame.palettes[Shift.palette_index];
		if (Palette.num_colors == 0 || Palette.num_colors > AC_PALETTE_MAX_COLORS) { return false; }
		Out.Palettes.Add({Shift.part_index,Palette.base_did,
			TArrayView<const uint32>(Palette.colors,static_cast<int32>(Palette.num_colors)),Shift.palette_index});
	}
	return true;
}

FSHAHash AcHashCreatureAppearance(FAcCreatureAppearanceInput Input)
{
	auto PairLess = [](const TPair<uint32,uint32>& A, const TPair<uint32,uint32>& B)
	{ return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value; };
	Input.Textures.Sort(PairLess);
	Input.PartSwaps.Sort(PairLess);
	// Lexicographic like the Python mirror's tuple ordering; parts are unique in practice.
	Input.Palettes.Sort([](const FAcCreatureAppearanceInput::FPalette& A, const FAcCreatureAppearanceInput::FPalette& B)
	{
		if (A.PartIndex != B.PartIndex) { return A.PartIndex < B.PartIndex; }
		if (A.BaseDid != B.BaseDid) { return A.BaseDid < B.BaseDid; }
		const int32 Shared = FMath::Min(A.Colors.Num(),B.Colors.Num());
		for (int32 Index = 0; Index < Shared; ++Index)
		{ if (A.Colors[Index] != B.Colors[Index]) { return A.Colors[Index] < B.Colors[Index]; } }
		return A.Colors.Num() < B.Colors.Num();
	});
	FSHA1 Sha;
	auto Word = [&Sha](uint32 Value)
	{
		const uint8 Bytes[4] = {uint8(Value),uint8(Value >> 8),uint8(Value >> 16),uint8(Value >> 24)};
		Sha.Update(Bytes,sizeof(Bytes));
	};
	for (const TArray<TPair<uint32,uint32>>* Pairs : {&Input.Textures,&Input.PartSwaps})
	{
		Word(static_cast<uint32>(Pairs->Num()));
		for (const TPair<uint32,uint32>& Pair : *Pairs) { Word(Pair.Key); Word(Pair.Value); }
	}
	Word(static_cast<uint32>(Input.Palettes.Num()));
	for (const FAcCreatureAppearanceInput::FPalette& Palette : Input.Palettes)
	{
		Word(Palette.PartIndex); Word(Palette.BaseDid); Word(static_cast<uint32>(Palette.Colors.Num()));
		for (const uint32 Color : Palette.Colors) { Word(Color); }
	}
	return Sha.Finalize();
}
