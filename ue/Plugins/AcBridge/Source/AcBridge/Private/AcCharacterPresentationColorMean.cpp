#include "AcCharacterPresentationDomain.h"
#include "AcCharacterTextureRemaps.h"
#include "AcCreatureVariantTint.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "ac_bridge_protocol.h"
#include "Misc/Crc.h"

TOptional<FLinearColor> UAcCharacterPresentationDomain::FindRuntimeColorMean(uint32 ObjectId,
	TConstArrayView<TRange<int32>> Ranges, TConstArrayView<int32> OwnedParts) const
{
	const FAcActorMirrorState* State = PresentationStates.Find(ObjectId);
	if (!State || !State->RuntimePaletteTexels.IsSet()) { return {}; }
	const TOptional<FLinearColor> Painted = AcPaletteTexelsMean(State->RuntimePaletteTexels.GetValue(),Ranges);
	if (Painted.IsSet() || OwnedParts.IsEmpty() || !State->RuntimeSlotPalettes.IsValid()) { return Painted; }
	// No base texel paints these ranges: a part the replacement owns does (the helm head swapped in on part 14).
	// It is drawn in the live palette its part is shifted to; an unshifted part has none and measures nothing.
	const FAcRuntimeSlotPalettes& Paint = *State->RuntimeSlotPalettes;
	const FAcRuntimeSkeletalCompose* Compose = RuntimeSkeletalCache ? RuntimeSkeletalCache->FindCompose(Paint.SetupId,Paint.MotionKey) : nullptr;
	if (!Compose) { return {}; }
	TArray<int32> Counted;
	FAcPaletteTexels Entries;
	for (const int32 Part : OwnedParts)
	{
		const TArray<int32>* Slots = Compose->PartToSlots.Find(Part);
		if (!Slots) { continue; }
		for (const int32 SlotIndex : *Slots)
		{
			const int32 Palette = Paint.SlotPalettes.IsValidIndex(SlotIndex) ? Paint.SlotPalettes[SlotIndex] : INDEX_NONE;
			if (Paint.Palettes.IsValidIndex(Palette) && !Counted.Contains(Palette))
			{
				Counted.Add(Palette);
				AcAccumulatePaletteEntries(Paint.Palettes[Palette],Entries);
			}
		}
	}
	return AcPaletteTexelsMean(Entries,Ranges);
}

uint32 UAcCharacterPresentationDomain::GetRuntimeColorRevision(uint32 ObjectId) const
{
	const FAcActorMirrorState* State = PresentationStates.Find(ObjectId);
	return State ? State->RuntimeColorRevision : 0;
}

bool UAcCharacterPresentationDomain::ForEachRuntimePaintedSlot(uint32 ObjectId, FPaintedSlotVisitor Visitor,
	uint32& OutSignature)
{
	const FAcActorMirrorState* State = PresentationStates.Find(ObjectId);
	if (!State || !State->RuntimeSlotPalettes.IsValid()) { return false; }
	// Hold the capture: a visitor may not reach back into the domain, but the state map may move.
	const TSharedPtr<const FAcRuntimeSlotPalettes> Paint = State->RuntimeSlotPalettes;
	OutSignature = Paint->Signature;
	ForEachPaintedSlot(*Paint,Visitor);
	return true;
}

TSharedPtr<const FAcRuntimeSlotPalettes> UAcCharacterPresentationDomain::CaptureRuntimeSlotPalettes(uint32 SetupId,
	uint32 MotionKey, const FAcCharacterTextureRemaps& Remaps, const TArray<int32>* ShiftIdx, const AcBridgeFrame& Frame) const
{
	const FAcRuntimeSkeletalCompose* Compose = RuntimeSkeletalCache ? RuntimeSkeletalCache->FindCompose(SetupId,MotionKey) : nullptr;
	if (!Compose) { return nullptr; }
	TArray<TPair<int32,int32>> Shifts;
	if (ShiftIdx)
	{
		for (const int32 Index : *ShiftIdx)
		{
			const AcPalShift& Shift = Frame.pal_shifts[Index];
			if (Shift.palette_index >= Frame.header.palette_count || Shift.palette_index >= AC_BRIDGE_MAX_PALETTES) { continue; }
			Shifts.Emplace(static_cast<int32>(Shift.part_index),static_cast<int32>(Shift.palette_index));
		}
	}
	const TSharedRef<FAcRuntimeSlotPalettes> Paint = MakeShared<FAcRuntimeSlotPalettes>();
	Paint->SetupId = SetupId;
	Paint->MotionKey = MotionKey;
	const TArray<int32> FramePalettes =
		AcShiftedSlotPalettes(Compose->Slots.Num(), Compose->SlotsForPalettes(Remaps.HasPartChanges()), Shifts);
	// Each composed palette once, in the order the slots first draw it.
	TMap<int32,int32> Copied;
	uint32 Signature = GetTypeHash(SetupId);
	for (int32 SlotIndex = 0; SlotIndex < Compose->Slots.Num(); ++SlotIndex)
	{
		const FAcRuntimeSkeletalMaterialSlot& Slot = Compose->Slots[SlotIndex];
		Paint->OverrideTextures.Add(Remaps.FindTarget(Slot.PartIndex, Slot.Binding.TextureSourceId));
		int32 Palette = INDEX_NONE;
		if (FramePalettes[SlotIndex] != INDEX_NONE)
		{
			if (const int32* Existing = Copied.Find(FramePalettes[SlotIndex]))
			{
				Palette = *Existing;
			}
			else
			{
				const AcPalette& Source = Frame.palettes[FramePalettes[SlotIndex]];
				Palette = Paint->Palettes.Emplace(Source.colors,static_cast<int32>(FMath::Min<uint32>(Source.num_colors,AC_PALETTE_MAX_COLORS)));
				Copied.Add(FramePalettes[SlotIndex],Palette);
				Signature = HashCombine(Signature,FCrc::MemCrc32(Paint->Palettes[Palette].GetData(),
					Paint->Palettes[Palette].Num() * sizeof(uint32)));
			}
		}
		Paint->SlotPalettes.Add(Palette);
		Signature = HashCombine(Signature,HashCombine(GetTypeHash(Paint->OverrideTextures.Last()),GetTypeHash(Palette)));
	}
	Paint->Signature = Signature;
	return Paint;
}

void UAcCharacterPresentationDomain::ForEachPaintedSlot(const FAcRuntimeSlotPalettes& Paint, FPaintedSlotVisitor Visitor)
{
	const FAcRuntimeSkeletalCompose* Compose = RuntimeSkeletalCache ? RuntimeSkeletalCache->FindCompose(Paint.SetupId,Paint.MotionKey) : nullptr;
	if (!Compose || !RuntimeContentCache || Compose->Slots.Num() != Paint.SlotPalettes.Num()) { return; }
	for (int32 SlotIndex = 0; SlotIndex < Compose->Slots.Num(); ++SlotIndex)
	{
		const FAcRuntimeSkeletalMaterialSlot& Slot = Compose->Slots[SlotIndex];
		const FAcRuntimePaletteIndexMap* Map = nullptr;
		if (Paint.OverrideTextures[SlotIndex] != 0)
		{
			Map = RuntimeContentCache->FindRuntimePaletteIndexMap(Paint.OverrideTextures[SlotIndex]);
		}
		else if (Compose->IndexMaps.IsValidIndex(Slot.PaletteIndexMap))
		{
			Map = &Compose->IndexMaps[Slot.PaletteIndexMap];
		}
		if (!Map) { continue; }
		TConstArrayView<uint32> Colors;
		if (Paint.Palettes.IsValidIndex(Paint.SlotPalettes[SlotIndex]))
		{
			Colors = Paint.Palettes[Paint.SlotPalettes[SlotIndex]];
		}
		else if (const FAcRuntimeDefaultPalette* Default = RuntimeContentCache->FindRuntimeDefaultPalette(Map->BasePaletteId))
		{
			Colors = Default->Colors;
		}
		Visitor(SlotIndex,*Map,Colors,(Slot.Binding.TextureVariant & (1u << 30)) != 0);
	}
}

TOptional<TMap<uint16,FLinearColor>> UAcCharacterPresentationDomain::ComputeRuntimePaletteTexels(const FAcRuntimeSlotPalettes& Paint)
{
	// A split slot with the same paint still contributes its shared surface only once.
	const FAcRuntimeSkeletalCompose* Compose = RuntimeSkeletalCache
		? RuntimeSkeletalCache->FindCompose(Paint.SetupId, Paint.MotionKey) : nullptr;
	if (!Compose)
	{
		return {};
	}
	FAcPaletteTexels Texels;
	ForEachPaintedSlot(Paint, [&Texels, &Paint, Compose](int32 Slot, const FAcRuntimePaletteIndexMap& Map,
		TConstArrayView<uint32> Colors, bool bClipmap)
		{
			const int32 DefaultSlot = Compose->Slots[Slot].SharedDefaultSlot;
			if (DefaultSlot == INDEX_NONE || Paint.OverrideTextures[DefaultSlot] != Paint.OverrideTextures[Slot] ||
				Paint.SlotPalettes[DefaultSlot] != Paint.SlotPalettes[Slot])
			{
				AcAccumulatePaletteTexels(Map, Colors, bClipmap, Texels);
			}
		});
	if (Texels.IsEmpty()) { return {}; }
	return Texels;
}
