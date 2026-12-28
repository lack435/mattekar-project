// Loot-material recolor for static item actors. UAcCharacterPresentationDomain is declared once in the
// public header and implemented across several translation units; this one owns only the item pass.

#include "AcCharacterPresentationDomain.h"
#include "AcCharacterTextureRemaps.h"

#include "AcBridgeLog.h"
#include "AcDomainProfile.h"
#include "AcFittedSigns.h"
#include "AcHoldPacing.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcItemReplacement.h"
#include "AcItemReplacementComponent.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrame.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "AcTeleportGate.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/ScopeExit.h"
#include "ac_bridge_protocol.h"

// Per-tick slice for rebuilding static item recolors (at least one rebuild a tick).
static constexpr double StaticItemRecolorBudgetSeconds = 0.002;

// The composed palette an item's shifts agree on, or INDEX_NONE when it has none or its parts disagree.
static int32 AcUniformItemPalette(const AcBridgeFrame& Frame, const TArray<int32>& ShiftIdx,
	const TArray<uint32>& PalHashes, uint32& OutHash)
{
	int32 Chosen = INDEX_NONE;
	OutHash = 0;
	for (const int32 Index : ShiftIdx)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		if (Shift.palette_index >= Frame.header.palette_count || Shift.palette_index >= AC_BRIDGE_MAX_PALETTES ||
			!PalHashes.IsValidIndex(static_cast<int32>(Shift.palette_index)))
		{
			continue;
		}
		const uint32 Hash = PalHashes[Shift.palette_index];
		if (Chosen == INDEX_NONE)
		{
			Chosen = static_cast<int32>(Shift.palette_index);
			OutHash = Hash;
		}
		else if (Hash != OutHash)
		{
			return INDEX_NONE;
		}
	}
	return Chosen;
}

// The recolored materials while every one is still alive; empty once any was collected.
static TArray<UMaterialInterface*> AcLiveItemMaterials(const TArray<TWeakObjectPtr<UMaterialInterface>>& Materials)
{
	TArray<UMaterialInterface*> Live;
	for (const TWeakObjectPtr<UMaterialInterface>& Material : Materials)
	{
		if (!Material.IsValid())
		{
			return {};
		}
		Live.Add(Material.Get());
	}
	return Live;
}

/** The slots of the Setup mesh an item's component draws, the pose for how it is held or the canonical one; none when it
 *  draws something else. */
static const FAcRuntimeStaticMeshCompose* FindItemCompose(UAcRuntimeContentCacheDomain& Cache, uint32 SetupId,
	uint32 Variant, const UStaticMesh* Mesh)
{
	for (const uint32 Candidate : {Variant, 0u})
	{
		if (Mesh && Cache.FindBoundStaticMesh(SetupId, Candidate) == Mesh)
		{
			return Cache.FindBoundStaticMeshCompose(SetupId, Candidate);
		}
	}
	return nullptr;
}

void UAcCharacterPresentationDomain::ApplyStaticItemRecolors(const AcBridgeFrame& Frame,
	const FAcCoherentPresentationFrameV1& Presentation, bool bCustomizationChannelsComplete)
{
	if (Mirror == nullptr || RuntimeContentCache == nullptr)
	{
		return;
	}
	const TMap<uint32, TArray<int32>>& OverridesByObject = CustomizationIndex.OverridesByObject;
	const TMap<uint32, TArray<int32>>& PalShiftsByObject = CustomizationIndex.PalShiftsByObject;
	const uint64 ResidentRevision = RuntimeContentCache->GetResidentRevision();
	// An arrival brings every recolored item at once: one tick spent 1.1 s on them while a rebuild still
	// recolored textures on the CPU (#4502, #4408). The Remastered recolour now prepares off the game
	// thread and draws on the GPU, but a rebuild still composes the Classic slots and can switch the
	// overlay's payload, so rebuild within a per-tick slice (at least one), scaled like the other per-frame
	// budgets while a loading hold covers the world; the rest keep what they show and rebuild later.
	const double RecolorDeadline = FPlatformTime::Seconds() + AcHoldPacing::ScaleSeconds(
		StaticItemRecolorBudgetSeconds, TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	int32 RecolorBuilds = 0;
	int32 FirstDeferredIndex = INDEX_NONE;
	// Whether a costly step (a compose recolor, or a payload switch, which rebuilds the Remastered
	// presentation) waits for a later tick; one that goes ahead is counted against the slice.
	const auto DeferCostly = [&RecolorBuilds, &FirstDeferredIndex, RecolorDeadline, this](int32 ObjectIndex)
	{
		if (RecolorBuilds > 0 && FPlatformTime::Seconds() >= RecolorDeadline)
		{
			++ProfileRecolorDeferred;
			if (FirstDeferredIndex == INDEX_NONE)
			{
				FirstDeferredIndex = ObjectIndex;
			}
			return true;
		}
		++RecolorBuilds;
		++ProfileRecolorBuilds;
		return false;
	};
	TSet<uint32> Seen;
	const int32 ObjectCount = Presentation.Objects.Num();
	const int32 ScanStart = ObjectCount > 0 ? StaticItemRecolorScanStart % ObjectCount : 0;
	for (int32 Step = 0; Step < ObjectCount; ++Step)
	{
		const int32 ObjectIndex = (ScanStart + Step) % ObjectCount;
		const AcObject& Object = Presentation.Objects[ObjectIndex].Object;
		const TArray<int32>* OverrideIdx = OverridesByObject.Find(Object.object_id);
		const TArray<int32>* ShiftIdx = PalShiftsByObject.Find(Object.object_id);
		FStaticItemRecolorState* Existing = StaticItemRecolors.Find(Object.object_id);
		// A Setup with materials needs its texture set even when it has no overrides: a truncated channel may have
		// dropped them (#4293).
		// A weenie variant draws whatever texture set the object wears, so it never waits for one.
		const bool bMaterialsUnknown = !bCustomizationChannelsComplete && AcItemReplacement::HasMaterials(Object.setup_id) &&
			!AcItemReplacement::FindWeeniePayload(Object.setup_id, Object.weenie_class_id).IsSet();
		const uint32 DefaultFace = AcFittedSigns::DefaultFace(Object.setup_id);
		const bool bStaticSign = DefaultFace != 0;
		if (bStaticSign && !bCustomizationChannelsComplete)
		{
			continue;
		}
		if (OverrideIdx == nullptr && ShiftIdx == nullptr && Existing == nullptr && !bMaterialsUnknown && !bStaticSign)
		{
			continue;
		}
		if (Mirror->HasSwappedStaticMesh(Object.object_id))
		{
			// The DAT-built mesh owns its materials. The baked Setup's material slots describe different parts.
			StaticItemRecolors.Remove(Object.object_id);
			continue;
		}
		const AStaticMeshActor* Actor = Cast<AStaticMeshActor>(Mirror->FindMirroredActor(Object.object_id));
		UStaticMeshComponent* Component = Actor ? Actor->GetStaticMeshComponent() : nullptr;
		if (Component == nullptr)
		{
			continue;
		}
		Seen.Add(Object.object_id);
		// A reused object id is a different item: its predecessor's recolor does not carry over.
		if (Existing != nullptr && (Existing->Component.Get() != Component || Existing->SetupId != Object.setup_id))
		{
			StaticItemRecolors.Remove(Object.object_id);
			Existing = nullptr;
		}
		// A truncated customization channel drops entries, not intent: keep the last recolor rather than
		// rebuild from a partial set (a missing channel would otherwise wipe what it applied).
		if (!bCustomizationChannelsComplete && Existing != nullptr)
		{
			UAcItemReplacementComponent::SetRecolor(*Component, Existing->Payload,
				AcLiveItemMaterials(Existing->ItemMaterials));
			continue;
		}
		if (bMaterialsUnknown)
		{
			// No complete texture set seen yet: draw Classic rather than guess a material, and keep a placeholder so
			// the first complete frame recomputes it (its signature never matches 0). Leaving a Remastered
			// payload for Classic is a switch, and waits for the slice like the others.
			if (UAcItemReplacementComponent::WouldSwitchPayload(*Component, FString()) && DeferCostly(ObjectIndex))
			{
				continue;
			}
			UAcItemReplacementComponent::SetRecolor(*Component, FString(), {});
			StaticItemRecolors.Add(Object.object_id, {Component, {}, FString(), Object.setup_id, 0u, ResidentRevision, true,
				false});
			continue;
		}
		if (OverrideIdx == nullptr && ShiftIdx == nullptr && !bCustomizationChannelsComplete)
		{
			continue;
		}
		TMap<uint32, uint32> Retarget;
		if (OverrideIdx != nullptr)
		{
			for (const int32 Index : *OverrideIdx)
			{
				const AcTextureOverride& Override = Frame.overrides[Index];
				if (Override.old_tex != 0 && Override.new_tex != 0)
				{
					Retarget.Add(Override.old_tex, Override.new_tex);
				}
			}
		}
		// The payload these overrides draw: the object's weenie variant, else a Setup with materials has one per
		// texture set, or none (#4293).
		const FString Payload = AcItemReplacement::FindObjectPayload(Object.setup_id, Object.weenie_class_id, Retarget);
		// Recolor only the Setup mesh the mirror actually bound (the wield-pose variant or the canonical
		// fallback); its compose slots are parallel to that mesh's material slots.
		const UStaticMesh* Mesh = Component->GetStaticMesh();
		const uint32 Variant =
			UAcObjectMirror::WieldPlacementVariant(Object.placement_id, Mirror->IsHeld(Object.object_id)).Get(0);
		const FAcRuntimeStaticMeshCompose* Compose = FindItemCompose(*RuntimeContentCache, Object.setup_id, Variant, Mesh);
		uint32 PalHash = 0;
		const int32 PaletteIndex = ShiftIdx
			? AcUniformItemPalette(Frame, *ShiftIdx, CustomizationIndex.PalHashes, PalHash) : INDEX_NONE;
		uint32 Signature = HashCombine(GetTypeHash(Mesh), HashCombine(PalHash, static_cast<uint32>(PaletteIndex)));
		Signature = HashCombine(Signature, Object.weenie_class_id);
		if (OverrideIdx != nullptr)
		{
			for (const int32 Index : *OverrideIdx)
			{
				const AcTextureOverride& Override = Frame.overrides[Index];
				Signature = HashCombine(Signature, HashCombine(Override.old_tex, Override.new_tex));
			}
		}
		if (Existing != nullptr && Existing->Component.Get() == Component && Existing->Signature == Signature &&
			(!Existing->bIncomplete || Existing->ResidentRevision == ResidentRevision) && !Existing->bRecolorPending &&
			(Existing->bItemMaterial == !AcLiveItemMaterials(Existing->ItemMaterials).IsEmpty()))
		{
			// Pushed every frame so a Remastered overlay made after the recolor still picks it up.
			UAcItemReplacementComponent::SetRecolor(*Component, Existing->Payload,
				AcLiveItemMaterials(Existing->ItemMaterials));
			continue;
		}
		// What spends the slice: recoloring a compose (the Classic slots' materials, and the Remastered recolour's
		// materials once prepared) and switching the overlay to another payload (it rebuilds the Remastered
		// presentation). Dropping to an unchanged payload is cheap.
		const bool bSwitch = UAcItemReplacementComponent::WouldSwitchPayload(*Component, Payload);
		const bool bRebuild = (Compose != nullptr && (OverrideIdx != nullptr || PaletteIndex != INDEX_NONE)) || bSwitch;
		if (bRebuild && DeferCostly(ObjectIndex))
		{
			if (Existing != nullptr)
			{
				UAcItemReplacementComponent::SetRecolor(*Component, Existing->Payload,
					AcLiveItemMaterials(Existing->ItemMaterials));
			}
			continue;
		}
		// ac.domains.Profile names any single item that takes long, so a hitch can be traced to its payload.
		const double ItemStartSeconds = FPlatformTime::Seconds();
		ON_SCOPE_EXIT
		{
			const double ItemMs = (FPlatformTime::Seconds() - ItemStartSeconds) * 1000.0;
			if (ItemMs >= 20.0 && AcDomainProfile::IsEnabled())
			{
				UE_LOG(LogAcCharacter, Log, TEXT("[recolor-slow] object 0x%08X setup 0x%08X %.1fms (payload switch %d, '%s')"),
					Object.object_id, Object.setup_id, ItemMs, bSwitch, *Payload);
			}
		};
		// This shop sign arrives as one static Setup. Release its mask before rebuilding the
		// native slots so a later Classic switch restores the new face, even after a retry.
		if (bStaticSign)
		{
			UAcHoltburgPresentationComponent::AttachShopSign(*Component, Object.setup_id, 0);
		}
		Component->EmptyOverrideMaterials();
		// The recompose drops the weather wrappers; wrap the new finishes this frame (#2785).
		if (FStaticSurfaceWeatherState* Weather = StaticSurfaceWeatherStates.Find(Object.object_id))
		{
			Weather->AppliedBlock.Reset();
		}
		if (Compose == nullptr || (!bStaticSign && OverrideIdx == nullptr && PaletteIndex == INDEX_NONE))
		{
			UAcItemReplacementComponent::SetRecolor(*Component, Payload, {});
			StaticItemRecolors.Remove(Object.object_id);
			continue;
		}
		TArray<UMaterialInterface*> ItemMaterials;
		bool bComplete = true;
		bool bRecolorPending = false;
		if (OverrideIdx != nullptr)
		{
			const FAcCharacterTextureRemaps Remaps(Frame, OverrideIdx, {});
			bComplete &= ApplyRuntimeTextureOverrides(Component, Compose->Slots, Remaps);
		}
		const AcPalette* Palette = PaletteIndex != INDEX_NONE ? &Frame.palettes[PaletteIndex] : nullptr;
		// A Remastered replacement takes the same palette as a tint over its authored base colour, and draws the
		// surfaces the overrides move between its own textures (#3254), with or without a palette.
		if (!Payload.IsEmpty())
		{
			const int32 ColorCount =
				Palette ? static_cast<int32>(FMath::Min<uint32>(Palette->num_colors, AC_PALETTE_MAX_COLORS)) : 0;
			// Until its preparation lands (off the game thread), the item shows its authored colours and is
			// rebuilt each tick.
			ItemMaterials = AcItemReplacement::FindRecoloredMaterials(*Component, Payload, Object.setup_id, *Compose,
				Retarget, TConstArrayView<uint32>(Palette ? Palette->colors : nullptr, ColorCount), Palette ? PalHash : 0,
				*RuntimeContentCache, true, &bRecolorPending);
		}
		if (Palette)
		{
			for (int32 Slot = 0; Slot < Compose->Slots.Num(); ++Slot)
			{
				const FAcRuntimeSkeletalMaterialSlot& Binding = Compose->Slots[Slot];
				if (UMaterialInstanceDynamic* Material = ResolveRuntimeShiftMID(
						Binding, Compose->IndexMaps, Retarget.FindRef(Binding.Binding.TextureSourceId), *Palette, PalHash,
						*Component))
				{
					Component->SetMaterial(Slot, Material);
				}
			}
		}
		if (bStaticSign && bComplete)
		{
			const uint32* Face = Retarget.Find(DefaultFace);
			UAcHoltburgPresentationComponent::AttachShopSign(*Component, Object.setup_id,
				Face ? *Face : DefaultFace);
		}
		UAcItemReplacementComponent::SetRecolor(*Component, Payload, ItemMaterials);
		StaticItemRecolors.Add(Object.object_id, {Component, TArray<TWeakObjectPtr<UMaterialInterface>>(ItemMaterials),
			Payload, Object.setup_id, Signature, ResidentRevision, !bComplete, !ItemMaterials.IsEmpty(), bRecolorPending});
	}
	StaticItemRecolorScanStart = FirstDeferredIndex != INDEX_NONE ? FirstDeferredIndex : 0;
	for (auto It = StaticItemRecolors.CreateIterator(); It; ++It)
	{
		if (!Seen.Contains(It.Key()) || !It.Value().Component.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

bool UAcCharacterPresentationDomain::ApplyStaticPreviewRecolor(UStaticMeshComponent& Component, uint32 SetupId,
	const AcBridgeFrame& Frame, const TArray<int32>& OverrideIdx, const TArray<int32>& ShiftIdx,
	const TArray<uint32>& PalHashes, uint32 WeenieClassId, TOptional<uint32> HeldPlacementId)
{
	if (RuntimeContentCache == nullptr)
	{
		return true;
	}
	// The overlay first: a recolor sent to a component with none yet is dropped.
	const uint32 Variant =
		HeldPlacementId.IsSet() ? UAcObjectMirror::WieldPlacementVariant(*HeldPlacementId, true).Get(0) : 0u;
	UAcItemReplacementComponent::Attach(Component, SetupId, Variant, false, false, true, WeenieClassId);
	TMap<uint32, uint32> Retarget;
	for (const int32 Index : OverrideIdx)
	{
		const AcTextureOverride& Override = Frame.overrides[Index];
		if (Override.old_tex != 0 && Override.new_tex != 0)
		{
			Retarget.Add(Override.old_tex, Override.new_tex);
		}
	}
	const FString Payload = AcItemReplacement::FindObjectPayload(SetupId, WeenieClassId, Retarget);
	const FAcRuntimeStaticMeshCompose* Compose =
		FindItemCompose(*RuntimeContentCache, SetupId, Variant, Component.GetStaticMesh());
	uint32 PalHash = 0;
	const int32 PaletteIndex = ShiftIdx.IsEmpty() ? INDEX_NONE : AcUniformItemPalette(Frame, ShiftIdx, PalHashes, PalHash);
	Component.EmptyOverrideMaterials();
	if (Compose == nullptr || (OverrideIdx.IsEmpty() && PaletteIndex == INDEX_NONE))
	{
		UAcItemReplacementComponent::SetRecolor(Component, Payload, {});
		return true;
	}
	bool bComplete = true;
	bool bRecolorPending = false;
	if (!OverrideIdx.IsEmpty())
	{
		const FAcCharacterTextureRemaps Remaps(Frame, &OverrideIdx, {});
		bComplete &= ApplyRuntimeTextureOverrides(&Component, Compose->Slots, Remaps);
	}
	const AcPalette* Palette = PaletteIndex != INDEX_NONE ? &Frame.palettes[PaletteIndex] : nullptr;
	TArray<UMaterialInterface*> ItemMaterials;
	if (!Payload.IsEmpty())
	{
		const int32 ColorCount =
			Palette ? static_cast<int32>(FMath::Min<uint32>(Palette->num_colors, AC_PALETTE_MAX_COLORS)) : 0;
		ItemMaterials = AcItemReplacement::FindRecoloredMaterials(Component, Payload, SetupId, *Compose, Retarget,
			TConstArrayView<uint32>(Palette ? Palette->colors : nullptr, ColorCount), Palette ? PalHash : 0,
			*RuntimeContentCache, true, &bRecolorPending);
	}
	if (Palette)
	{
		for (int32 Slot = 0; Slot < Compose->Slots.Num(); ++Slot)
		{
			const FAcRuntimeSkeletalMaterialSlot& Binding = Compose->Slots[Slot];
			if (UMaterialInstanceDynamic* Material = ResolveRuntimeShiftMID(
					Binding, Compose->IndexMaps, Retarget.FindRef(Binding.Binding.TextureSourceId), *Palette, PalHash,
					Component))
			{
				Component.SetMaterial(Slot, Material);
			}
		}
	}
	UAcItemReplacementComponent::SetRecolor(Component, Payload, ItemMaterials);
	return bComplete && !bRecolorPending;
}
