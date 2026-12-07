#include "AcNativeAppearance.h"

#include "AcCore/AcObjectPalette.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcCore/AcShadowState.h"
#include "HAL/UnrealMemory.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"

THIRD_PARTY_INCLUDES_START
#include "ac_part_material_source.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>
#include <iterator>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeAppearance, Log, All);

bool FAcNativeAppearance::EnsurePortal(const FString& Directory)
{
	if (!bTriedOpen)
	{
		bTriedOpen = true;
		bOpened = Portal.Open(*FPaths::Combine(Directory, TEXT("client_portal.dat")));
		UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Appearance DAT directory=%s opened=%d"), *Directory, bOpened);
	}
	return bOpened;
}

std::vector<uint32> FAcNativeAppearance::FindDefaultParts(uint32 Model)
{
	std::vector<uint32> Parts;
	if (Model >> 24 == 1)
	{
		Parts.push_back(Model);
	}
	else if (Model >> 24 == 2)
	{
		if (Setups.size() >= 512)
		{
			Setups.clear();
		}
		const auto [Entry, bNew] = Setups.try_emplace(Model);
		if (bNew)
		{
			std::vector<uint8> Bytes;
			AcCore::FDatSetup Setup;
			if (Portal.ReadBytes(Model, Bytes) && AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup))
			{
				Entry->second = std::move(Setup.Parts);
			}
		}
		Parts = Entry->second;
	}
	return Parts;
}

static void AppendPartSwaps(const AcCore::FCreateObject& Object, std::vector<uint32>& Parts, AcBridgeFrame& Frame)
{
	for (const AcCore::FAnimationPartChange& Change : Object.Appearance.AnimationPartChanges)
	{
		const uint32 Part = Change.PartIndex;
		const uint32 Gfx = Change.PartId;
		if (Part < Parts.size())
		{
			if (Parts[Part] && Parts[Part] == Gfx)
			{
				continue;
			}
			Parts[Part] = Gfx;
		}
		if (Frame.header.part_swap_count < AC_BRIDGE_MAX_PART_SWAPS)
		{
			Frame.part_swaps[Frame.header.part_swap_count++] = {Object.ObjectId, Part, Gfx, 0, 0, 0};
		}
		else
		{
			Frame.header.flags |= AC_FRAME_PART_SWAPS_TRUNCATED;
		}
	}
}

uint32 FAcNativeAppearance::FindPartPalette(uint32 GfxObj)
{
	if (PartPalettes.size() >= 8192)
	{
		PartPalettes.clear();
	}
	const auto [Entry, bNew] = PartPalettes.try_emplace(GfxObj);
	if (bNew)
	{
		Entry->second = AcCore::FindDatPartPalette(Portal, GfxObj);
	}
	return Entry->second;
}

void FAcNativeAppearance::AppendPalette(const AcCore::FCreateObject& Object, const std::vector<uint32>& Parts,
	AcBridgeFrame& Frame)
{
	const AcCore::FObjDesc& Appearance = Object.Appearance;
	if (!Appearance.PaletteId || Appearance.Subpalettes.empty())
	{
		return;
	}
	FCachedPalette& Cached = Palettes[Object.ObjectId];
	Cached.Seen = Generation;
	const auto SameRange = [](const AcCore::FSubpalette& Left, const AcCore::FSubpalette& Right)
	{
		return Left.PaletteId == Right.PaletteId && Left.Offset == Right.Offset && Left.ColorCount == Right.ColorCount;
	};
	const bool bChanged = Cached.Base != Appearance.PaletteId || !std::equal(Cached.Ranges.begin(), Cached.Ranges.end(),
		Appearance.Subpalettes.begin(), Appearance.Subpalettes.end(), SameRange);
	if (bChanged)
	{
		Cached.Base = Appearance.PaletteId;
		Cached.Ranges = Appearance.Subpalettes;
		Cached.Colors = AcCore::ComposeObjectPalette(Portal, Cached.Base, Cached.Ranges);
		UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Palette input object=0x%08X base=0x%08X ranges=%u colors=%u parts=%u"),
			Object.ObjectId, Cached.Base, static_cast<uint32>(Cached.Ranges.size()), static_cast<uint32>(Cached.Colors.size()),
			static_cast<uint32>(Parts.size()));
	}
	if (Cached.Colors.empty() || Cached.Colors.size() > AC_PALETTE_MAX_COLORS)
	{
		return;
	}
	const uint32 FirstShift = Frame.header.pal_shift_count;
	for (size_t Index = 0; Index < Parts.size(); ++Index)
	{
		if (FindPartPalette(Parts[Index]) != Cached.Base)
		{
			continue;
		}
		if (Frame.header.pal_shift_count == AC_BRIDGE_MAX_PAL_SHIFTS || Frame.header.palette_count == AC_BRIDGE_MAX_PALETTES)
		{
			Frame.header.flags |= AC_FRAME_PALETTES_TRUNCATED;
			break;
		}
		Frame.pal_shifts[Frame.header.pal_shift_count++] =
			{Object.ObjectId, static_cast<uint32>(Index), Frame.header.palette_count};
	}
	if (Frame.header.pal_shift_count == FirstShift)
	{
		return;
	}
	AcPalette& Palette = Frame.palettes[Frame.header.palette_count++];
	const bool bFullReplacement = Cached.Ranges.size() == 1 && !Cached.Ranges[0].Offset &&
		Cached.Ranges[0].ColorCount == AC_PALETTE_MAX_COLORS;
	Palette.base_did = bFullReplacement ? Cached.Ranges[0].PaletteId : Cached.Base;
	Palette.num_colors = static_cast<uint32>(Cached.Colors.size());
	FMemory::Memcpy(Palette.colors, Cached.Colors.data(), Cached.Colors.size() * sizeof(uint32));
	if (bChanged)
	{
		UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Composed object=0x%08X base=0x%08X colors=%u crc=0x%08X parts=%u"),
			Object.ObjectId, Palette.base_did, Palette.num_colors,
			FCrc::MemCrc32(Palette.colors, Palette.num_colors * sizeof(uint32)), Frame.header.pal_shift_count - FirstShift);
	}
}

void FAcNativeAppearance::AppendPlayerSources(const AcCore::FShadowState& World, const std::vector<uint32>& Parts,
	AcBridgeFrame& Frame) const
{
	std::vector<AcEquippedMaterialSource> Sources;
	for (const auto& [Id, Item] : World.GetItems())
	{
		const auto Object = World.GetObjects().find(Id);
		if (Item.bWielded && Item.ParentId == World.GetPlayerId() && Object != World.GetObjects().end())
		{
			const AcCore::FPublicWeenieDesc& Weenie = Object->second.Description.Weenie;
			Sources.push_back({Id, Weenie.Priority, Weenie.MaterialType});
		}
	}
	for (size_t Part = 0; Part < Parts.size(); ++Part)
	{
		uint32 Item = 0;
		uint32 Material = 0;
		uint32 Flags = 0;
		if (!AcResolvePartMaterialSource(Sources.data(), static_cast<uint32>(Sources.size()), static_cast<uint32>(Part),
			&Item, &Material, &Flags))
		{
			continue;
		}
		AcPartSwap* Swap = nullptr;
		for (uint32 Index = 0; Index < Frame.header.part_swap_count; ++Index)
		{
			AcPartSwap& Candidate = Frame.part_swaps[Index];
			if (Candidate.object_id == World.GetPlayerId() && Candidate.part_index == Part)
			{
				Swap = &Candidate;
				break;
			}
		}
		if (!Swap)
		{
			if (Frame.header.part_swap_count == AC_BRIDGE_MAX_PART_SWAPS)
			{
				Frame.header.flags |= AC_FRAME_PART_SWAPS_TRUNCATED;
				break;
			}
			Swap = &Frame.part_swaps[Frame.header.part_swap_count++];
			*Swap = {World.GetPlayerId(), static_cast<uint32>(Part), Parts[Part], 0, 0, 0};
		}
		Swap->source_item_id = Item;
		Swap->source_material_type = Material;
		Swap->source_flags = Flags;
	}
}

void FAcNativeAppearance::Apply(const AcCore::FShadowState& World, const FString& DatDirectory, AcBridgeFrame& Frame)
{
	Frame.header.palette_count = 0;
	Frame.header.pal_shift_count = 0;
	Frame.header.part_swap_count = 0;
	Frame.header.flags &= ~AC_FRAME_PART_SWAPS_TRUNCATED;
	const bool bHasPortal = EnsurePortal(DatDirectory);
	++Generation;
	for (uint32 Index = 0; Index < Frame.header.object_count; ++Index)
	{
		const AcObject& Row = Frame.objects[Index];
		const auto Object = World.GetObjects().find(Row.object_id);
		if (Object == World.GetObjects().end())
		{
			continue;
		}
		const AcCore::FCreateObject& Description = Object->second.Description;
		std::vector<uint32> Parts = bHasPortal ? FindDefaultParts(Description.Physics.SetupId) : std::vector<uint32>();
		AppendPartSwaps(Description, Parts, Frame);
		if (!bHasPortal)
		{
			continue;
		}
		if (Generation == 1)
		{
			UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Appearance input object=0x%08X base=0x%08X ranges=%u parts=%u"),
				Row.object_id, Object->second.Description.Appearance.PaletteId,
				static_cast<uint32>(Object->second.Description.Appearance.Subpalettes.size()), static_cast<uint32>(Parts.size()));
		}
		AppendPalette(Object->second.Description, Parts, Frame);
		if (Row.object_id == World.GetPlayerId())
		{
			AppendPlayerSources(World, Parts, Frame);
		}
	}
	for (auto Entry = Palettes.begin(); Entry != Palettes.end();)
	{
		Entry = Entry->second.Seen == Generation ? std::next(Entry) : Palettes.erase(Entry);
	}
}
