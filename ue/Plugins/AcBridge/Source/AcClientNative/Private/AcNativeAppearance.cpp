#include "AcNativeAppearance.h"

#include "AcNativeObjectAppearance.h"
#include "AcNativePaletteStamps.h"
#include "AcCore/AcObjectPalette.h"
#include "AcCore/AcPhysicsDat.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include "ac_part_material_source.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>
#include <atomic>
#include <iterator>
#include <utility>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeAppearance, Log, All);

static TAutoConsoleVariable<int32> CVarNativeKeepLooks(
	TEXT("ac.Native.KeepLooks"), 1,
	TEXT("Keep what the native world frame reads out of an object's look until that look changes. 0 reads it every frame."),
	ECVF_Default);

static constexpr size_t MaxSetups = 512;
static constexpr size_t MaxParts = 8192;
static constexpr size_t MaxPreparedPalettes = 512;

static float PaletteDistanceSquared(const AcObject& Object, const AcObject& Player)
{
	constexpr float LandblockMeters = 192.0f;
	const int32 BlocksEast = static_cast<int32>(Object.cell_id >> 24) - static_cast<int32>(Player.cell_id >> 24);
	const int32 BlocksNorth = static_cast<int32>((Object.cell_id >> 16) & 0xFFu) -
		static_cast<int32>((Player.cell_id >> 16) & 0xFFu);
	const float DistanceSquared =
		FMath::Square(Object.origin.x - Player.origin.x + BlocksEast * LandblockMeters) +
		FMath::Square(Object.origin.y - Player.origin.y + BlocksNorth * LandblockMeters) +
		FMath::Square(Object.origin.z - Player.origin.z);
	return FMath::IsFinite(DistanceSquared) ? DistanceSquared : TNumericLimits<float>::Max();
}

static TSharedPtr<const AcCore::FDatContainer> OpenPortal(const FString& Directory)
{
	TSharedPtr<AcCore::FDatContainer> Container = MakeShared<AcCore::FDatContainer>();
	const bool bOpened = Container->Open(*FPaths::Combine(Directory, TEXT("client_portal.dat")));
	UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Appearance DAT directory=%s opened=%d"), *Directory, bOpened);
	return bOpened ? Container : TSharedPtr<AcCore::FDatContainer>();
}

static std::vector<uint32> ReadSetupParts(const AcCore::FDatContainer& Portal, uint32 Model)
{
	std::vector<uint8> Bytes;
	AcCore::FDatSetup Setup;
	return Portal.ReadBytes(Model, Bytes) && AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Setup)
		? std::move(Setup.Parts) : std::vector<uint32>();
}

static bool IsSameSubpalette(const AcCore::FSubpalette& Left, const AcCore::FSubpalette& Right)
{
	return Left.PaletteId == Right.PaletteId && Left.Offset == Right.Offset && Left.ColorCount == Right.ColorCount;
}

bool FAcNativeAppearance::EnsurePortal(const FString& Directory)
{
	if (!bTriedOpen)
	{
		bTriedOpen = true;
		Portal = OpenPortal(Directory);
	}
	return Portal.IsValid();
}

void FAcNativeAppearance::Prepare(const AcCore::FCreateObject& Object, const FString& DatDirectory, FCriticalSection& Mutex)
{
	const uint32 Model = Object.Physics.SetupId;
	const AcCore::FObjDesc& Appearance = Object.Appearance;
	bool bNeedsPortal = false;
	TSharedPtr<const AcCore::FDatContainer> Dat;
	{
		FScopeLock Lock(&Mutex);
		bNeedsPortal = !bTriedOpen;
		Dat = Portal;
	}
	if (bNeedsPortal)
	{
		Dat = OpenPortal(DatDirectory);
		FScopeLock Lock(&Mutex);
		if (!bTriedOpen)
		{
			bTriedOpen = true;
			Portal = Dat;
		}
		Dat = Portal;
	}
	if (!Dat)
	{
		return;
	}

	std::vector<uint32> Parts;
	bool bNeedsSetup = false;
	if (Model >> 24 == 1)
	{
		Parts.push_back(Model);
	}
	else if (Model >> 24 == 2)
	{
		FScopeLock Lock(&Mutex);
		const auto Found = Setups.find(Model);
		bNeedsSetup = Found == Setups.end();
		if (!bNeedsSetup)
		{
			Parts = Found->second;
		}
	}
	if (bNeedsSetup)
	{
		Parts = ReadSetupParts(*Dat, Model);
		FScopeLock Lock(&Mutex);
		if (Setups.size() >= MaxSetups)
		{
			Setups.clear();
		}
		Setups.try_emplace(Model, Parts);
	}
	for (const AcCore::FAnimationPartChange& Change : Appearance.AnimationPartChanges)
	{
		if (Change.PartIndex < Parts.size())
		{
			Parts[Change.PartIndex] = Change.PartId;
		}
	}

	const bool bHasPalette = Appearance.PaletteId && !Appearance.Subpalettes.empty();
	std::map<uint32, uint32> NewPartPalettes;
	std::map<uint32, FCachedPartTextures> NewPartTextures;
	{
		FScopeLock Lock(&Mutex);
		for (const uint32 GfxObj : Parts)
		{
			if (bHasPalette && !PartPalettes.contains(GfxObj))
			{
				NewPartPalettes.try_emplace(GfxObj);
			}
		}
		for (const AcCore::FTextureMapChange& Change : Appearance.TextureChanges)
		{
			const uint32 GfxObj = Change.PartIndex < Parts.size() ? Parts[Change.PartIndex] : 0;
			if (GfxObj && !PartTextures.contains(GfxObj))
			{
				NewPartTextures.try_emplace(GfxObj);
			}
		}
	}
	for (auto& [GfxObj, Palette] : NewPartPalettes)
	{
		Palette = AcCore::FindDatPartPalette(*Dat, GfxObj);
	}
	for (auto& [GfxObj, Entry] : NewPartTextures)
	{
		Entry.bValid = AcCore::FindDatPartTextures(*Dat, GfxObj, Entry.Textures);
	}
	FCachedPalette Composed;
	if (bHasPalette)
	{
		Composed.Base = Appearance.PaletteId;
		Composed.Ranges = Appearance.Subpalettes;
		Composed.Colors = AcCore::ComposeShownPalette(*Dat, Composed.Base, Composed.Ranges);
	}

	FScopeLock Lock(&Mutex);
	if (PartPalettes.size() + NewPartPalettes.size() > MaxParts)
	{
		PartPalettes.clear();
	}
	PartPalettes.merge(NewPartPalettes);
	if (PartTextures.size() + NewPartTextures.size() > MaxParts)
	{
		PartTextures.clear();
	}
	PartTextures.merge(NewPartTextures);
	if (bHasPalette)
	{
		// Objects no frame ever shows (another's pack items) leave theirs behind.
		if (PreparedPalettes.size() >= MaxPreparedPalettes)
		{
			PreparedPalettes.clear();
		}
		PreparedPalettes.insert_or_assign(Object.ObjectId, std::move(Composed));
	}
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
		if (Setups.size() >= MaxSetups)
		{
			Setups.clear();
		}
		const auto [Entry, bNew] = Setups.try_emplace(Model);
		if (bNew)
		{
			Entry->second = ReadSetupParts(*Portal, Model);
		}
		Parts = Entry->second;
	}
	return Parts;
}

FAcNativeAppearance::FLook& FAcNativeAppearance::FindLook(const AcCore::FShadowObject& Object, bool bHasPortal)
{
	const AcCore::FCreateObject& Description = Object.Description;
	FLook& Look = Looks[Description.ObjectId];
	if (Look.Revision && Look.Revision == Object.LookRevision && Look.bHasPortal == bHasPortal && CVarNativeKeepLooks.GetValueOnAnyThread())
	{
		return Look;
	}
	const AcCore::FObjDesc& Appearance = Description.Appearance;
	Look.Revision = Object.LookRevision;
	Look.bHasPortal = bHasPortal;
	Look.bHasTextures = false;
	Look.Swaps.clear();
	Look.PaletteParts.clear();
	Look.Parts = bHasPortal ? FindDefaultParts(Description.Physics.SetupId) : std::vector<uint32>();
	for (const AcCore::FAnimationPartChange& Change : Appearance.AnimationPartChanges)
	{
		const uint32 Part = Change.PartIndex;
		if (Part < Look.Parts.size())
		{
			if (Look.Parts[Part] && Look.Parts[Part] == Change.PartId)
			{
				continue;
			}
			Look.Parts[Part] = Change.PartId;
		}
		Look.Swaps.push_back(Change);
	}
	if (bHasPortal && Appearance.PaletteId && !Appearance.Subpalettes.empty())
	{
		for (size_t Index = 0; Index < Look.Parts.size(); ++Index)
		{
			if (FindPartPalette(Look.Parts[Index]) == Appearance.PaletteId)
			{
				Look.PaletteParts.push_back(static_cast<uint32>(Index));
			}
		}
	}
	return Look;
}

const std::vector<AcCore::FTextureMapChange>& FAcNativeAppearance::AppliedTextureChanges(
	const AcCore::FShadowObject& Object, const FString& DatDirectory)
{
	FLook& Look = FindLook(Object, EnsurePortal(DatDirectory));
	if (!Look.bHasTextures || !CVarNativeKeepLooks.GetValueOnAnyThread())
	{
		Look.Textures = AppliedTextureChanges(Object.Description, DatDirectory);
		Look.bHasTextures = true;
	}
	return Look.Textures;
}

uint32 FAcNativeAppearance::FindPartPalette(uint32 GfxObj)
{
	if (PartPalettes.size() >= MaxParts)
	{
		PartPalettes.clear();
	}
	const auto [Entry, bNew] = PartPalettes.try_emplace(GfxObj);
	if (bNew)
	{
		Entry->second = AcCore::FindDatPartPalette(*Portal, GfxObj);
	}
	return Entry->second;
}

const FAcNativeAppearance::FCachedPartTextures& FAcNativeAppearance::FindPartTextures(uint32 GfxObj)
{
	if (PartTextures.size() >= MaxParts)
	{
		PartTextures.clear();
	}
	const auto [Entry, bNew] = PartTextures.try_emplace(GfxObj);
	if (bNew)
	{
		Entry->second.bValid = AcCore::FindDatPartTextures(*Portal, GfxObj, Entry->second.Textures);
	}
	return Entry->second;
}

std::vector<AcCore::FTextureMapChange> FAcNativeAppearance::AppliedTextureChanges(
	const AcCore::FCreateObject& Object, const FString& DatDirectory)
{
	const std::vector<AcCore::FTextureMapChange>& Changes = Object.Appearance.TextureChanges;
	if (Changes.empty() || !EnsurePortal(DatDirectory))
	{
		return Changes;
	}
	std::vector<uint32> Parts = FindDefaultParts(Object.Physics.SetupId);
	if (Parts.empty())
	{
		return Changes;
	}
	for (const AcCore::FAnimationPartChange& Swap : Object.Appearance.AnimationPartChanges)
	{
		if (Swap.PartIndex < Parts.size())
		{
			Parts[Swap.PartIndex] = Swap.PartId;
		}
	}
	std::vector<AcCore::FTextureMapChange> Applied;
	Applied.reserve(Changes.size());
	for (const AcCore::FTextureMapChange& Change : Changes)
	{
		if (Change.PartIndex >= Parts.size())
		{
			continue;
		}
		const uint32 GfxObj = Parts[Change.PartIndex];
		if (!GfxObj)
		{
			continue;
		}
		const FCachedPartTextures& SurfaceTextures = FindPartTextures(GfxObj);
		if (!SurfaceTextures.bValid)
		{
			Applied.push_back(Change);
			continue;
		}
		for (const uint32 OrigTexture : SurfaceTextures.Textures)
		{
			if (OrigTexture == Change.OldTextureId)
			{
				Applied.push_back(Change);
			}
		}
	}
	return Applied;
}

void FAcNativeAppearance::AppendPalette(const AcCore::FCreateObject& Object, const FLook& Look,
	AcBridgeFrame& Frame, FAcNativePaletteStamps* Stamps)
{
	// Shared by every session: one buffer and its stamps outlive a session.
	static std::atomic<uint64> LastStamp{0};
	const AcCore::FObjDesc& Appearance = Object.Appearance;
	FCachedPalette& Cached = Palettes[Object.ObjectId];
	Cached.Seen = Generation;
	const auto IsComposedAs = [&Appearance](const FCachedPalette& Palette)
	{
		return Palette.Base == Appearance.PaletteId && std::equal(Palette.Ranges.begin(), Palette.Ranges.end(),
			Appearance.Subpalettes.begin(), Appearance.Subpalettes.end(), IsSameSubpalette);
	};
	const bool bChanged = !IsComposedAs(Cached);
	if (bChanged)
	{
		Cached.Stamp = ++LastStamp;
		Cached.Base = Appearance.PaletteId;
		Cached.Ranges = Appearance.Subpalettes;
		const auto Prepared = PreparedPalettes.find(Object.ObjectId);
		if (Prepared != PreparedPalettes.end() && IsComposedAs(Prepared->second))
		{
			Cached.Colors = std::move(Prepared->second.Colors);
			PreparedPalettes.erase(Prepared);
		}
		else
		{
			Cached.Colors = AcCore::ComposeShownPalette(*Portal, Cached.Base, Cached.Ranges);
		}
		UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Palette input object=0x%08X base=0x%08X ranges=%u colors=%u parts=%u"),
			Object.ObjectId, Cached.Base, static_cast<uint32>(Cached.Ranges.size()), static_cast<uint32>(Cached.Colors.size()),
			static_cast<uint32>(Look.Parts.size()));
	}
	if (Cached.Colors.empty() || Cached.Colors.size() > AC_PALETTE_MAX_COLORS)
	{
		return;
	}
	const uint32 AvailableShifts = Frame.header.palette_count < AC_BRIDGE_MAX_PALETTES
		? AC_BRIDGE_MAX_PAL_SHIFTS - Frame.header.pal_shift_count : 0;
	// A published native palette describes the whole object, even if another one did not fit.
	if (Look.PaletteParts.size() > AvailableShifts)
	{
		Frame.header.flags |= AC_FRAME_PALETTES_TRUNCATED;
		return;
	}
	if (Look.PaletteParts.empty())
	{
		return;
	}
	for (const uint32 Part : Look.PaletteParts)
	{
		Frame.pal_shifts[Frame.header.pal_shift_count++] = {Object.ObjectId, Part, Frame.header.palette_count};
	}
	const uint32 Slot = Frame.header.palette_count++;
	if (Stamps && Stamps->TakeSlot(Slot, Cached.Stamp))
	{
		return;
	}
	AcPalette& Palette = Frame.palettes[Slot];
	const bool bFullReplacement = Cached.Ranges.size() == 1 && !Cached.Ranges[0].Offset &&
		Cached.Ranges[0].ColorCount == AC_PALETTE_MAX_COLORS;
	Palette.base_did = bFullReplacement ? Cached.Ranges[0].PaletteId : Cached.Base;
	Palette.num_colors = static_cast<uint32>(Cached.Colors.size());
	FMemory::Memcpy(Palette.colors, Cached.Colors.data(), Cached.Colors.size() * sizeof(uint32));
	if (bChanged)
	{
		UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Composed object=0x%08X base=0x%08X colors=%u crc=0x%08X parts=%u"),
			Object.ObjectId, Palette.base_did, Palette.num_colors,
			FCrc::MemCrc32(Palette.colors, Palette.num_colors * sizeof(uint32)), static_cast<uint32>(Look.PaletteParts.size()));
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

bool FAcNativeAppearance::ComposeObject(const AcCore::FCreateObject& Object, const FString& DatDirectory,
	FAcNativeObjectAppearance& Out)
{
	Out = FAcNativeObjectAppearance();
	const uint32 SetupId = Object.Physics.SetupId;
	if (!SetupId)
	{
		return false;
	}
	Out.SetupId = SetupId;
	Out.WeenieClassId = Object.Weenie.WeenieClassId;
	const AcCore::FObjDesc& Appearance = Object.Appearance;
	const bool bHasPortal = EnsurePortal(DatDirectory);
	std::vector<uint32> Parts = bHasPortal ? FindDefaultParts(SetupId) : std::vector<uint32>();
	// The part swaps as Apply publishes them: a change to the part the setup already draws there is none.
	for (const AcCore::FAnimationPartChange& Change : Appearance.AnimationPartChanges)
	{
		const uint32 Part = Change.PartIndex;
		if (Part < Parts.size())
		{
			if (Parts[Part] && Parts[Part] == Change.PartId)
			{
				continue;
			}
			Parts[Part] = Change.PartId;
		}
		Out.PartSwaps.Add({Object.ObjectId, Part, Change.PartId, 0, 0, 0});
	}
	// The texture overrides as the world frame publishes them: one replacement per old texture, none where they disagree.
	TMap<uint32, uint32, TInlineSetAllocator<8>> Textures;
	for (const AcCore::FTextureMapChange& Change : Appearance.TextureChanges)
	{
		uint32& Replacement = Textures.FindOrAdd(Change.OldTextureId, Change.NewTextureId);
		if (Replacement != Change.NewTextureId)
		{
			Replacement = 0;
		}
	}
	for (const TPair<uint32, uint32>& Texture : Textures)
	{
		if (Texture.Value)
		{
			Out.TextureOverrides.Add({Object.ObjectId, Texture.Key, Texture.Value});
		}
	}
	Out.PartTextureChanges.Append(Appearance.TextureChanges.data(), static_cast<int32>(Appearance.TextureChanges.size()));
	// The composed palette on every part whose own palette is the object's base, as AppendPalette shifts them.
	if (bHasPortal && Appearance.PaletteId && !Appearance.Subpalettes.empty())
	{
		FCachedPalette& Cached = ComposedPalette;
		if (Cached.Base != Appearance.PaletteId || !std::equal(Cached.Ranges.begin(), Cached.Ranges.end(),
			Appearance.Subpalettes.begin(), Appearance.Subpalettes.end(), IsSameSubpalette))
		{
			Cached.Base = Appearance.PaletteId;
			Cached.Ranges = Appearance.Subpalettes;
			Cached.Colors = AcCore::ComposeShownPalette(*Portal, Cached.Base, Cached.Ranges);
		}
		if (!Cached.Colors.empty() && Cached.Colors.size() <= AC_PALETTE_MAX_COLORS)
		{
			for (size_t Index = 0; Index < Parts.size(); ++Index)
			{
				if (FindPartPalette(Parts[Index]) == Cached.Base)
				{
					Out.PaletteShifts.Add({Object.ObjectId, static_cast<uint32>(Index), 0u});
				}
			}
			if (!Out.PaletteShifts.IsEmpty())
			{
				AcPalette& Palette = Out.Palettes.AddZeroed_GetRef();
				const bool bFullReplacement = Cached.Ranges.size() == 1 && !Cached.Ranges[0].Offset &&
					Cached.Ranges[0].ColorCount == AC_PALETTE_MAX_COLORS;
				Palette.base_did = bFullReplacement ? Cached.Ranges[0].PaletteId : Cached.Base;
				Palette.num_colors = static_cast<uint32>(Cached.Colors.size());
				FMemory::Memcpy(Palette.colors, Cached.Colors.data(), Cached.Colors.size() * sizeof(uint32));
			}
		}
	}
	uint32 Signature = FCrc::MemCrc32(&SetupId, sizeof(SetupId));
	// The weenie class picks a Remastered item's payload: two items on one model and dress still draw differently.
	Signature = FCrc::MemCrc32(&Out.WeenieClassId, sizeof(Out.WeenieClassId), Signature);
	Signature = FCrc::MemCrc32(Out.PartSwaps.GetData(), Out.PartSwaps.Num() * sizeof(AcPartSwap), Signature);
	Signature = FCrc::MemCrc32(Out.TextureOverrides.GetData(), Out.TextureOverrides.Num() * sizeof(AcTextureOverride), Signature);
	// A skeletal stand-in remaps each part by its own changes, which the aggregate overrides above can hide (field by
	// field: the struct has padding).
	for (const AcCore::FTextureMapChange& Change : Out.PartTextureChanges)
	{
		Signature = FCrc::MemCrc32(&Change.PartIndex, sizeof(Change.PartIndex), Signature);
		Signature = FCrc::MemCrc32(&Change.OldTextureId, sizeof(Change.OldTextureId), Signature);
		Signature = FCrc::MemCrc32(&Change.NewTextureId, sizeof(Change.NewTextureId), Signature);
	}
	Signature = FCrc::MemCrc32(Out.PaletteShifts.GetData(), Out.PaletteShifts.Num() * sizeof(AcPalShift), Signature);
	Signature = FCrc::MemCrc32(Out.Palettes.GetData(), Out.Palettes.Num() * sizeof(AcPalette), Signature);
	Out.Signature = Signature ? Signature : 1u;
	return true;
}

void FAcNativeAppearance::Apply(const AcCore::FShadowState& World, const FString& DatDirectory, AcBridgeFrame& Frame,
	FAcNativePaletteStamps* Stamps)
{
	struct FPaletteCandidate
	{
		const AcObject* Row = nullptr;
		const AcCore::FCreateObject* Description = nullptr;
		const FLook* Look = nullptr;
		float DistanceSquared = 0.0f;
	};
	std::vector<FPaletteCandidate> PaletteCandidates;
	size_t PotentialShiftCount = 0;
	Frame.header.palette_count = 0;
	Frame.header.pal_shift_count = 0;
	Frame.header.part_swap_count = 0;
	Frame.header.flags &= ~(AC_FRAME_PART_SWAPS_TRUNCATED | AC_FRAME_PALETTES_TRUNCATED);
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
		FLook& Look = FindLook(Object->second, bHasPortal);
		Look.Seen = Generation;
		for (const AcCore::FAnimationPartChange& Swap : Look.Swaps)
		{
			if (Frame.header.part_swap_count == AC_BRIDGE_MAX_PART_SWAPS)
			{
				Frame.header.flags |= AC_FRAME_PART_SWAPS_TRUNCATED;
				break;
			}
			Frame.part_swaps[Frame.header.part_swap_count++] = {Row.object_id, Swap.PartIndex, Swap.PartId, 0, 0, 0};
		}
		if (!bHasPortal)
		{
			continue;
		}
		if (Generation == 1)
		{
			UE_LOG(LogAcNativeAppearance, Verbose, TEXT("Appearance input object=0x%08X base=0x%08X ranges=%u parts=%u"),
				Row.object_id, Object->second.Description.Appearance.PaletteId,
				static_cast<uint32>(Object->second.Description.Appearance.Subpalettes.size()), static_cast<uint32>(Look.Parts.size()));
		}
		if (Row.object_id == World.GetPlayerId())
		{
			AppendPlayerSources(World, Look.Parts, Frame);
		}
		if (Description.Appearance.PaletteId && !Description.Appearance.Subpalettes.empty())
		{
			PotentialShiftCount += Look.Parts.size();
			PaletteCandidates.push_back({&Row, &Description, &Look});
		}
	}
	// In crowds, distant objects with lower IDs could exhaust the channel before a nearby creature.
	if (PotentialShiftCount > AC_BRIDGE_MAX_PAL_SHIFTS || PaletteCandidates.size() > AC_BRIDGE_MAX_PALETTES)
	{
		const AcObject& Player = Frame.objects[0];
		for (FPaletteCandidate& Candidate : PaletteCandidates)
		{
			Candidate.DistanceSquared = Candidate.Row == &Player ? -1.0f :
				PaletteDistanceSquared(*Candidate.Row, Player);
		}
		std::stable_sort(PaletteCandidates.begin(), PaletteCandidates.end(),
			[](const FPaletteCandidate& Left, const FPaletteCandidate& Right)
			{
				return Left.DistanceSquared < Right.DistanceSquared;
			});
	}
	for (const FPaletteCandidate& Candidate : PaletteCandidates)
	{
		AppendPalette(*Candidate.Description, *Candidate.Look, Frame, Stamps);
	}
	for (auto Entry = Palettes.begin(); Entry != Palettes.end();)
	{
		Entry = Entry->second.Seen == Generation ? std::next(Entry) : Palettes.erase(Entry);
	}
	for (auto Entry = Looks.begin(); Entry != Looks.end();)
	{
		Entry = Entry->second.Seen == Generation ? std::next(Entry) : Looks.erase(Entry);
	}
}
