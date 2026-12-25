// Restored Characters outfits (issue #2722): composing a presented outfit mesh. UAcCharacterPresentationDomain
// is declared once in the public header and implemented across several translation units; this
// one owns only the outfit's composition pass.

#include "AcCharacterPresentationDomain.h"
#include "AcCharacterTextureRemaps.h"

#include "AcBridgeLog.h"
#include "AcDomainProfile.h"
#include "AcPartFollowerComponent.h"
#include "AcItemRecolor.h"
#include "AcItemReplacement.h"
#include "AcRestoredOutfits.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Engine/Texture2D.h"
#include "ac_bridge_protocol.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"

static TAutoConsoleVariable<int32> CVarWornTintLog(TEXT("ac.WornTint.Log"), 0,
	TEXT("1 logs each tinted garment's measure (ADR 0056 palette.json): every region's live colour and tint, and the ")
	TEXT("covered retail texels per 32-index palette chunk, to find a region's ranges."));

static FString AcWornTintHex(const FLinearColor& Color)
{
	return FString::Printf(TEXT("#%s"), *Color.ToFColor(true).ToHex().Left(6));
}

static void AcLogWornTint(const FAcRestoredWornRecolor& Recolor, const FAcPaletteTexels& Texels,
	const FLinearColor (&Tints)[FAcCreaturePilotPalette::RegionCount])
{
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		const FAcCreaturePilotTintRegion& TintRegion = Recolor.Tint->Regions[Region];
		const TOptional<FLinearColor> Live = TintRegion.Ranges.IsEmpty()
			? TOptional<FLinearColor>() : AcPaletteTexelsMean(Texels, TintRegion.Ranges);
		UE_LOG(LogAcCharacter, Display, TEXT("AC_WORN_TINT %s %s reach=%.2f live=%s linear=(%.4f, %.4f, %.4f) tint=(%.3f, %.3f, %.3f)"),
			*Recolor.Directory, AcCreaturePilotTintRegionName(Region), TintRegion.Reach,
			Live.IsSet() ? *AcWornTintHex(Live.GetValue()) : TEXT("none"), Live.IsSet() ? Live->R : 0.0f,
			Live.IsSet() ? Live->G : 0.0f, Live.IsSet() ? Live->B : 0.0f, Tints[Region].R, Tints[Region].G, Tints[Region].B);
	}
	// The covered texels per chunk: the ranges a region should follow are the chunks whose colour changes between looks.
	constexpr int32 Chunk = 32;
	TMap<int32, FLinearColor> Chunks;
	float Total = 0.0f;
	for (const TPair<uint16, FLinearColor>& Entry : Texels)
	{
		Chunks.FindOrAdd(Entry.Key / Chunk, FLinearColor(0.0f, 0.0f, 0.0f, 0.0f)) += Entry.Value;
		Total += Entry.Value.A;
	}
	Chunks.KeySort(TLess<int32>());
	FString Line;
	for (const TPair<int32, FLinearColor>& Entry : Chunks)
	{
		if (Total <= 0.0f || Entry.Value.A / Total < 0.002f)
		{
			continue;
		}
		const FLinearColor Mean(Entry.Value.R / Entry.Value.A, Entry.Value.G / Entry.Value.A, Entry.Value.B / Entry.Value.A);
		Line += FString::Printf(TEXT(" %d:%.1f%%%s"), Entry.Key * Chunk, 100.0f * Entry.Value.A / Total, *AcWornTintHex(Mean));
	}
	UE_LOG(LogAcCharacter, Display, TEXT("AC_WORN_TINT %s chunks%s"), *Recolor.Directory, *Line);
}

bool UAcCharacterPresentationDomain::ApplyRestoredOutfitComposition(USkeletalMeshComponent& Component,
	const FAcRestoredOutfitCompose& Outfit, AActor& Actor, const FAcCharacterTextureRemaps& Remaps,
	const TArray<int32>* ShiftIdx, const AcBridgeFrame& Frame, const TArray<uint32>& PalHashes)
{
	// Recompose from the outfit's baked materials each call, as the Classic rig does.
	Component.EmptyOverrideMaterials();
	// Every part is already in the outfit: a follower left from a Classic presentation would draw
	// the swapped piece twice, and a hidden bone would collapse the outfit's own piece.
	for (UActorComponent* Existing : Actor.GetComponents().Array())
	{
		if (UAcPartFollowerComponent* Follower = Cast<UAcPartFollowerComponent>(Existing))
		{
			Follower->DestroyComponent();
		}
	}
	for (int32 Bone = 1; Bone < Component.GetNumBones(); ++Bone)
	{
		Component.UnHideBoneByName(Component.GetBoneName(Bone));
	}
	AcDomainProfile::FStep Step(TEXT("outfit compose"));
	bool bComplete = true;
	{
		AcDomainProfile::FStep OverrideStep(TEXT("texture overrides"));
		bComplete = ApplyRuntimeTextureOverrides(&Component, Outfit.Slots, Remaps);
	}
	if (ShiftIdx != nullptr)
	{
		AcDomainProfile::FStep ShiftStep(TEXT("palette shifts"));
		// A shift recolors the slots its part draws with -- the same part scope the Classic rig
		// uses, over the outfit's own slots (base and swapped pieces alike).
		for (const int32 Idx : *ShiftIdx)
		{
			const AcPalShift& Shift = Frame.pal_shifts[Idx];
			if (Shift.palette_index >= Frame.header.palette_count || Shift.palette_index >= AC_BRIDGE_MAX_PALETTES)
			{
				continue;
			}
			const TArray<int32>* PartSlots = Outfit.PartToSlots.Find(static_cast<int32>(Shift.part_index));
			if (PartSlots == nullptr)
			{
				continue;
			}
			const AcPalette& Palette = Frame.palettes[Shift.palette_index];
			const uint32 PaletteHash = PalHashes.IsValidIndex(Shift.palette_index) ? PalHashes[Shift.palette_index] : 0u;
			for (const int32 SlotIndex : *PartSlots)
			{
				const FAcRuntimeSkeletalMaterialSlot& Slot = Outfit.Slots[SlotIndex];
				const uint32 Target = Remaps.FindTarget(Slot.PartIndex, Slot.Binding.TextureSourceId);
				if (UMaterialInstanceDynamic* MID = ResolveRuntimeShiftMID(
						Slot, Outfit.IndexMaps, Target, Palette, PaletteHash, Component))
				{
					Component.SetMaterial(SlotIndex, MID);
				}
			}
		}
	}
	if (ShiftIdx != nullptr && !Outfit.WornRecolors.IsEmpty())
	{
		AcDomainProfile::FStep PieceStep(TEXT("worn recolours"));
		bComplete &= ApplyWornRecolors(Component, Outfit, *ShiftIdx, Remaps, Frame, PalHashes);
	}
	return bComplete;
}

bool UAcCharacterPresentationDomain::ApplyWornRecolors(USkeletalMeshComponent& Component, const FAcRestoredOutfitCompose& Outfit,
	const TArray<int32>& ShiftIdx, const FAcCharacterTextureRemaps& Remaps, const AcBridgeFrame& Frame, const TArray<uint32>& PalHashes)
{
	if (!RuntimeContentCache)
	{
		return true;
	}
	// Remastered worn pieces and garments (ADR 0056) take their part's live palette as a tint over their authored
	// colours, as items do; without a shift on that part they keep their authored colours.
	TMap<int32, int32> PaletteByPart;
	for (const int32 Idx : ShiftIdx)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Idx];
		if (Shift.palette_index < Frame.header.palette_count && Shift.palette_index < AC_BRIDGE_MAX_PALETTES)
		{
			PaletteByPart.Add(static_cast<int32>(Shift.part_index), static_cast<int32>(Shift.palette_index));
		}
	}
	bool bComplete = true;
	for (const FAcRestoredWornRecolor& Recolor : Outfit.WornRecolors)
	{
		if (Recolor.Tint)
		{
			// Measured over every covered part, shifted or not, as a creature's variant tint is.
			if (UMaterialInstanceDynamic* Material = FindWornTintMaterial(Recolor, PaletteByPart, Frame))
			{
				Component.SetMaterial(Recolor.FirstSlot, Material);
			}
			continue;
		}
		const int32* PaletteIndex = PaletteByPart.Find(Recolor.Part);
		if (!PaletteIndex)
		{
			continue;
		}
		const AcPalette& Palette = Frame.palettes[*PaletteIndex];
		const TConstArrayView<uint32> LiveColors(Palette.colors,
			static_cast<int32>(FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS)));
		const uint32 PaletteHash = PalHashes.IsValidIndex(*PaletteIndex) ? PalHashes[*PaletteIndex] : 0u;
		if (Recolor.GfxObj != 0)
		{
			const FAcRuntimeStaticMeshCompose* PieceCompose = RuntimeContentCache->FindBoundStaticMeshCompose(Recolor.GfxObj);
			bool bPending = false;
			AcDomainProfile::FStep Step(TEXT("piece materials"));
			const TArray<UMaterialInterface*> Materials = PieceCompose ? AcItemReplacement::FindRecoloredMaterials(Component,
				Recolor.Directory, Recolor.GfxObj, *PieceCompose, Remaps.BuildPartTargets(Recolor.Part),
				LiveColors, PaletteHash, *RuntimeContentCache,
				false, &bPending)
				: TArray<UMaterialInterface*>();
			// Prepared off the game thread (#4408): the piece keeps its authored colours until then.
			if (bPending)
			{
				bComplete = false;
				if (ActiveComposeAwait)
				{
					ActiveComposeAwait->bPoll = true;
				}
			}
			for (int32 Slot = 0; Slot < Recolor.SlotCount; ++Slot)
			{
				if (Materials.IsValidIndex(Recolor.LodFirstSlot + Slot) && Materials[Recolor.LodFirstSlot + Slot])
				{
					Component.SetMaterial(Recolor.FirstSlot + Slot, Materials[Recolor.LodFirstSlot + Slot]);
				}
			}
			continue;
		}
		if (UMaterialInstanceDynamic* Material = FindWornGarmentMaterial(Recolor, LiveColors, PaletteHash))
		{
			Component.SetMaterial(Recolor.FirstSlot, Material);
		}
	}
	return bComplete;
}

UMaterialInstanceDynamic* UAcCharacterPresentationDomain::FindWornGarmentMaterial(const FAcRestoredWornRecolor& Recolor,
	TConstArrayView<uint32> LiveColors, uint32 PaletteHash)
{
	const AcItemRecolor::FRegions* Regions = Recolor.Regions.Get();
	const TPair<const void*, uint32> Key(Regions, PaletteHash);
	if (const FWornGarmentMaterial* Cached = WornGarmentMaterials.Find(Key))
	{
		UMaterialInstanceDynamic* Material = Cached->Material.Get();
		if (Material && Cached->Region.Pin().Get() == Regions)
		{
			return Material;
		}
	}
	const FAcRuntimeDefaultPalette* Default = Regions && RuntimeContentCache
		? RuntimeContentCache->FindRuntimeDefaultPalette(Regions->BasePaletteId) : nullptr;
	if (!Default || Default->Colors.IsEmpty() || !Recolor.Material)
	{
		return nullptr;
	}
	for (auto It = WornGarmentMaterials.CreateIterator(); It; ++It)
	{
		if (!It->Value.Region.IsValid() || !It->Value.Material.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	// The palette tint draws on the GPU over the garment's own base colour (#4408): the regions' texture is shared by
	// every palette's material, and a palette adds only its entries.
	UTexture2D* RegionsTexture = nullptr;
	float IndexScale = 255.0f;
	for (const TPair<TPair<const void*, uint32>, FWornGarmentMaterial>& Entry : WornGarmentMaterials)
	{
		if (Entry.Key.Key == Regions && Entry.Value.RegionsTexture.IsValid())
		{
			RegionsTexture = Entry.Value.RegionsTexture.Get();
			IndexScale = Entry.Value.IndexScale;
			break;
		}
	}
	if (!RegionsTexture)
	{
		AcDomainProfile::FStep Step(TEXT("regions texture"));
		RegionsTexture = AcItemRecolor::CreateRegionsTexture(*Regions, IndexScale);
	}
	UTexture2D* Palette = AcItemRecolor::CreatePaletteTexture(
		AcItemRecolor::BuildPaletteTransforms(*Regions, LiveColors, Default->Colors));
	// A dynamic instance parented to another does not keep that one's texture overrides: build it on the authored
	// material's own parent with the authored overrides copied, then turn the recolour on.
	UMaterialInstanceDynamic* AuthoredMaterial = Cast<UMaterialInstanceDynamic>(Recolor.Material);
	UMaterialInterface* Parent = AuthoredMaterial && AuthoredMaterial->Parent ? AuthoredMaterial->Parent.Get() : Recolor.Material;
	if (!RegionsTexture || !Palette || !AcItemRecolor::DrawsRecolor(*Parent))
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Parent, this);
	if (AuthoredMaterial)
	{
		Material->CopyParameterOverrides(AuthoredMaterial);
	}
	AcItemRecolor::SetPalette(*Material, RegionsTexture, IndexScale, Palette);
	WornGarmentMaterials.Add(Key, {TWeakPtr<const void>(Recolor.Regions), Material, RegionsTexture, IndexScale});
	return Material;
}

UMaterialInstanceDynamic* UAcCharacterPresentationDomain::FindWornTintMaterial(const FAcRestoredWornRecolor& Recolor,
	const TMap<int32, int32>& PaletteByPart, const AcBridgeFrame& Frame)
{
	if (!Recolor.Tint || !Recolor.Material || !RuntimeContentCache)
	{
		return nullptr;
	}
	FLinearColor Tints[FAcCreaturePilotPalette::RegionCount];
	FAcPaletteTexels Texels;
	AcWornGarments::MeasureTints(*Recolor.Tint, Recolor.TintSurfaces,
		[this, &PaletteByPart, &Frame](const FAcWornTintSurface& Surface) -> TConstArrayView<uint32>
		{
			if (const int32* PaletteIndex = PaletteByPart.Find(Surface.Part))
			{
				const AcPalette& Palette = Frame.palettes[*PaletteIndex];
				return TConstArrayView<uint32>(Palette.colors,
					static_cast<int32>(FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS)));
			}
			const FAcRuntimeDefaultPalette* Default = RuntimeContentCache->FindRuntimeDefaultPalette(Surface.BasePaletteId);
			return Default ? TConstArrayView<uint32>(Default->Colors) : TConstArrayView<uint32>();
		}, Tints, &Texels);
	if (CVarWornTintLog.GetValueOnGameThread() != 0)
	{
		AcLogWornTint(Recolor, Texels, Tints);
	}
	// The material's values: each region's reach and tint. Tints reach past 1 (up to 4): quantise each channel finely
	// rather than clamp it to a byte.
	uint32 TintHash = 0;
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		const FLinearColor& Tint = Tints[Region];
		for (const float Channel : {Recolor.Tint->Regions[Region].Reach, Tint.R, Tint.G, Tint.B})
		{
			TintHash = HashCombine(TintHash, GetTypeHash(FMath::RoundToInt32(Channel * 1024.0f)));
		}
	}
	// The entry keeps its authored material weakly: an address reused after a reload never finds another's material.
	const TPair<const void*, uint32> Key(Recolor.Material, TintHash);
	if (const FWornTintMaterial* Cached = WornTintMaterials.Find(Key))
	{
		UMaterialInstanceDynamic* Material = Cached->Material.Get();
		if (Material && Cached->Source.Get() == Recolor.Material)
		{
			return Material;
		}
	}
	for (auto It = WornTintMaterials.CreateIterator(); It; ++It)
	{
		if (!It->Value.Material.IsValid() || !It->Value.Source.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	// As the creature tint: a fresh instance of the authored material's master, its overrides copied, the tint on.
	UMaterialInstanceDynamic* AuthoredMaterial = Cast<UMaterialInstanceDynamic>(Recolor.Material);
	UMaterialInterface* Parent = AuthoredMaterial && AuthoredMaterial->Parent ? AuthoredMaterial->Parent.Get() : Recolor.Material;
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Parent, this);
	if (AuthoredMaterial)
	{
		Material->CopyParameterOverrides(AuthoredMaterial);
	}
	const FAcCreaturePilotTintRegion* Regions = Recolor.Tint->Regions;
	Material->SetVectorParameterValue(TEXT("TintRegions"),
		FLinearColor(Regions[0].Reach, Regions[1].Reach, Regions[2].Reach, Regions[3].Reach));
	static const FName TintParameters[FAcCreaturePilotPalette::RegionCount] =
		{TEXT("TintSkin"), TEXT("TintCloth"), TEXT("TintMetal"), TEXT("TintLeather")};
	for (int32 Region = 0; Region < FAcCreaturePilotPalette::RegionCount; ++Region)
	{
		Material->SetVectorParameterValue(TintParameters[Region], Tints[Region]);
	}
	WornTintMaterials.Add(Key, {Recolor.Material, Material});
	return Material;
}
