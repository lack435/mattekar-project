#include "AcPaperDollPortrait.h"
#include "AcCharacterTextureRemaps.h"

#include "Containers/Map.h"
#include "Misc/Crc.h"

bool AcPaperDollPortrait::CollectObjectComposition(
	const AcBridgeFrame& Frame, uint32 ObjectId, FComposition& OutComposition,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges)
{
	OutComposition = FComposition();
	const uint32 SwapCount = FMath::Min<uint32>(Frame.header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS);
	const uint32 OverrideCount = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	const uint32 PaletteCount = FMath::Min<uint32>(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	uint32 Signature = FCrc::MemCrc32(&ObjectId, sizeof(ObjectId));
	for (uint32 Index = 0; Index < SwapCount; ++Index)
	{
		const AcPartSwap& Swap = Frame.part_swaps[Index];
		if (Swap.object_id == ObjectId)
		{
			OutComposition.PartSwaps.Add(Swap);
			Signature = FCrc::MemCrc32(&Swap, sizeof(Swap), Signature);
		}
	}
	for (uint32 Index = 0; Index < OverrideCount; ++Index)
	{
		const AcTextureOverride& Override = Frame.overrides[Index];
		if (Override.object_id == ObjectId)
		{
			OutComposition.TextureOverrides.Add(Override);
			Signature = FCrc::MemCrc32(&Override, sizeof(Override), Signature);
		}
	}
	TMap<uint32, uint32> LocalPaletteByFrameIndex;
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		AcPalShift Shift = Frame.pal_shifts[Index];
		if (Shift.object_id != ObjectId)
		{
			continue;
		}
		if (Shift.palette_index >= PaletteCount)
		{
			OutComposition = FComposition();
			return false;
		}
		uint32* Local = LocalPaletteByFrameIndex.Find(Shift.palette_index);
		if (!Local)
		{
			const AcPalette& Palette = Frame.palettes[Shift.palette_index];
			const uint32 ColorCount = FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS);
			Signature = FCrc::MemCrc32(Palette.colors, ColorCount * sizeof(uint32),
				FCrc::MemCrc32(&Palette.base_did, sizeof(Palette.base_did), Signature));
			Local = &LocalPaletteByFrameIndex.Add(Shift.palette_index,
				static_cast<uint32>(OutComposition.Palettes.Add(Palette)));
		}
		Shift.palette_index = *Local;
		OutComposition.PaletteShifts.Add(Shift);
		Signature = FCrc::MemCrc32(&Shift, sizeof(Shift), Signature);
	}
	OutComposition.PartTextureChanges.Append(PartTextureChanges.GetData(), PartTextureChanges.Num());
	OutComposition.Signature = FAcCharacterTextureRemaps::PartSignature(PartTextureChanges, Signature);
	return true;
}

static void AddPartSource(const AcPartSwap& Swap, TMap<int32, int64>& OutSources)
{
	if ((Swap.source_flags & AC_PART_SOURCE_ITEM_VALID) != 0u && Swap.source_item_id != 0u)
	{
		OutSources.Add(static_cast<int32>(Swap.part_index), static_cast<int64>(Swap.source_item_id));
	}
}

TMap<int32, int64> AcPaperDollPortrait::CollectPartSources(const FComposition& Composition)
{
	TMap<int32, int64> Sources;
	for (const AcPartSwap& Swap : Composition.PartSwaps)
	{
		AddPartSource(Swap, Sources);
	}
	return Sources;
}

void AcPaperDollPortrait::CollectPartSources(const AcBridgeFrame& Frame, uint32 ObjectId,
	TMap<int32, int64>& OutSources)
{
	OutSources.Reset();
	const uint32 SwapCount = FMath::Min<uint32>(Frame.header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS);
	for (uint32 Index = 0; Index < SwapCount; ++Index)
	{
		const AcPartSwap& Swap = Frame.part_swaps[Index];
		if (Swap.object_id == ObjectId)
		{
			AddPartSource(Swap, OutSources);
		}
	}
}

uint32 AcPaperDollPortrait::RegionFromClickMapPixel(uint32 Color)
{
	// gmPaperDollUI compares normalized channels with epsilon 0.0002, less than one 8-bit step.
	switch (Color)
	{
	case 0xFF0000FFu: return HeadRegion;
	case 0xFF00FF00u: return ChestRegion;
	case 0xFFFF0000u: return AbdomenRegion;
	case 0xFF00FFFFu: return UpperArmsRegion;
	case 0xFFFF00FFu: return LowerArmsRegion;
	case 0xFF008000u: return HandsRegion;
	case 0xFFFFFF00u: return UpperLegsRegion;
	case 0xFF000080u: return LowerLegsRegion;
	case 0xFF800000u: return FeetRegion;
	default: return 0u;
	}
}

namespace
{
	/** A body region and the player setup's parts in it (gmPaperDollUI ApplyPartSelectionLighting's lists). */
	struct FBodyRegion
	{
		uint32 Region;
		int32 Parts[4];
		int32 PartCount;
	};
}

static const FBodyRegion GAcBodyRegions[] = {
	{AcPaperDollPortrait::HeadRegion, {16}, 1},
	{AcPaperDollPortrait::ChestRegion, {9}, 1},
	{AcPaperDollPortrait::AbdomenRegion, {0}, 1},
	{AcPaperDollPortrait::UpperArmsRegion, {10, 13}, 2},
	{AcPaperDollPortrait::LowerArmsRegion, {11, 14}, 2},
	{AcPaperDollPortrait::HandsRegion, {12, 15}, 2},
	{AcPaperDollPortrait::UpperLegsRegion, {1, 5}, 2},
	{AcPaperDollPortrait::LowerLegsRegion, {2, 6}, 2},
	{AcPaperDollPortrait::FeetRegion, {3, 7, 4, 8}, 4},
};

uint32 AcPaperDollPortrait::RegionOfPart(int32 Part)
{
	for (const FBodyRegion& Body : GAcBodyRegions)
	{
		for (int32 Index = 0; Index < Body.PartCount; ++Index)
		{
			if (Body.Parts[Index] == Part)
			{
				return Body.Region;
			}
		}
	}
	return 0u;
}

void AcPaperDollPortrait::AppendRegionParts(uint32 Regions, TArray<int32>& OutParts)
{
	for (const FBodyRegion& Body : GAcBodyRegions)
	{
		if ((Body.Region & Regions) != 0u)
		{
			for (int32 Index = 0; Index < Body.PartCount; ++Index)
			{
				OutParts.AddUnique(Body.Parts[Index]);
			}
		}
	}
}

/** The armour layer's coverage bits (chest through lower legs): retail ranks a piece there over clothing. */
static constexpr uint32 GAcArmourLayerBits = 0x00007E00u;

int64 AcPaperDollPortrait::FindUpperWornItem(
	const TArray<FAcUiInventoryItem>& Worn, uint32 Region, const TMap<int32, int64>& PartSources)
{
	TArray<int32> Parts;
	AppendRegionParts(Region, Parts);
	const FAcUiInventoryItem* Best = nullptr;
	int64 BestRank = -1;
	for (const FAcUiInventoryItem& Item : Worn)
	{
		const uint32 Covered = static_cast<uint32>(Item.CurrentWieldLocation) & Region;
		if (Item.Iid == 0 || Covered == 0u)
		{
			continue;
		}
		// What the figure shows on the region is the answer when the bridge could tell whose it is.
		for (const int32 Part : Parts)
		{
			const int64* Source = PartSources.Find(Part);
			if (Source != nullptr && *Source == Item.Iid)
			{
				return Item.Iid;
			}
		}
		// Retail's rank (InventoryPlacement::DetermineHigherPriority): the piece's coverage layers, a higher value
		// the outer piece; with none known, armour ranks 0x7F over clothing's 0. Of equals, the later one.
		const bool bLayersKnown = (Item.MetadataFlags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0 &&
			Item.ClothingPriority != 0;
		const int64 Rank = bLayersKnown ? Item.ClothingPriority : (Covered & GAcArmourLayerBits) != 0u ? 0x7F : 0;
		if (Rank >= BestRank)
		{
			Best = &Item;
			BestRank = Rank;
		}
	}
	return Best != nullptr ? Best->Iid : 0;
}

uint32 AcPaperDollPortrait::CoveredRegions(
	const TArray<FAcUiInventoryItem>& Worn, int64 Iid, const TMap<int32, int64>& PartSources)
{
	uint32 Regions = 0u;
	if (Iid == 0)
	{
		return Regions;
	}
	for (const FBodyRegion& Body : GAcBodyRegions)
	{
		if (FindUpperWornItem(Worn, Body.Region, PartSources) == Iid)
		{
			Regions |= Body.Region;
		}
	}
	return Regions;
}
