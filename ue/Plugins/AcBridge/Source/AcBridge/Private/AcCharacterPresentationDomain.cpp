#include "AcCharacterPresentationDomain.h"
#include "AcRecolorMaterialCache.h"
#include "AcRestoredOutfits.h"
#include "AcCharacterPresentationParticipants.h"
#include "AcCharacterTextureRemaps.h"
#include "AcCharacterPresentationUtilities.h"
#include "ac_animation_policy.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcPreWorldDomain.h"
#include "AcBridgeLog.h"
#include "AcPartFollowerComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcTeleportGate.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "Util/AcManifest.h"
#include "Util/AcSurfaceMath.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarPlayerSettings.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Containers/Ticker.h"
#include "Misc/Crc.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "UObject/StrongObjectPtr.h"
#include "AcDomainProfile.h"

static constexpr uint64 LocalBindingSweepFrames = 32;
// Under ac.domains.Profile, an object costing more than this in one frame is logged with its steps (#9372).
static constexpr double SlowObjectMilliseconds = 4.0;

namespace
{
	// A file-local type: static cannot give a type internal linkage, so this is the
	// one thing the coding standards still allow an anonymous namespace for.
	using FAcScopedMs = AcDomainProfile::FScopedMs;
}

void UAcCharacterPresentationDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	RuntimeSkeletalCache = Owner.GetDomain<UAcRuntimeSkeletalCacheDomain>();
	// A2b-2b: the static bound-mesh cache, for resolving part-swap follower GfxObj meshes.
	RuntimeContentCache = Owner.GetDomain<UAcRuntimeContentCacheDomain>();
	// Open the skeletal archive before registering so the participant advertises the runtime
	// service capability (captured once at registration) only when the archive is ready.
	ConfigureRuntimeSkeletalArchive();
	RegisterSkeletalRenditionParticipant();
}

void UAcCharacterPresentationDomain::Deinitialize()
{
	ClearCreatureReplacements();
	UnregisterSkeletalRenditionParticipant();
	ResetRuntimeSkeletalRoutes();
	ForgetLowerBodySplits();
	RuntimeSkeletalCache = nullptr;
	RuntimeContentCache = nullptr;
	OnBridgeLost();
	RenditionSubsystem = nullptr;
	Mirror = nullptr;
	LegacyView = nullptr;
	TeleportGate = nullptr;
	Assets = nullptr;
	Subsystem = nullptr;
}

void UAcCharacterPresentationDomain::RefreshFrameCustomizationIndex(
	const AcBridgeFrame& Frame, uint32 BridgeEpoch, const FAcNativePaletteStamps* Stamps)
{
	// The index is a pure function of the frame, so a UE tick that re-sees the frame the previous
	// tick indexed (the client publishes at ~68 Hz against a ~100 Hz tick) keeps it. A bridge epoch
	// change or a frame index that did not advance past the indexed one rebuilds.
	if (bCustomizationIndexValid && BridgeEpoch != 0u && CustomizationIndexBridgeEpoch == BridgeEpoch &&
		CustomizationIndexFrameIndex == Frame.header.frame_index)
	{
		return;
	}
	FFrameCustomizationIndexV1& Out = CustomizationIndex;
	// Retained retargets survive a truncated frame, but never a bridge epoch: another client's objects.
	const bool bNewEpoch = CustomizationIndexBridgeEpoch != BridgeEpoch;
	if (bNewEpoch)
	{
		Out.RetargetByObject.Reset();
		Out.bRetargetKnown = false;
	}
	const bool bRowsChanged = TakeCustomizationRows(Frame);
	const bool bRebuild = bRowsChanged || bNewEpoch || !bCustomizationIndexValid;
	bCustomizationIndexValid = true;
	CustomizationIndexBridgeEpoch = BridgeEpoch;
	CustomizationIndexFrameIndex = Frame.header.frame_index;
	RefreshPaletteHashes(Frame, Stamps);
	if (!bRebuild)
	{
		return;
	}
	++CustomizationRows.Revision;
	Out.OverridesByObject.Reset();
	Out.PartSwapsByObject.Reset();
	Out.PalShiftsByObject.Reset();
	if ((Frame.header.flags & AC_FRAME_OVERRIDES_TRUNCATED) == 0)
	{
		const uint32 Count = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
		Out.RetargetByObject.Reset();
		Out.bRetargetKnown = true;
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcTextureOverride& Override = Frame.overrides[Index];
			Out.OverridesByObject.FindOrAdd(Override.object_id).Add(Index);
			if (Override.old_tex != 0 && Override.new_tex != 0)
			{
				Out.RetargetByObject.FindOrAdd(Override.object_id).Add(Override.old_tex, Override.new_tex);
			}
		}
	}
	if ((Frame.header.flags & AC_FRAME_PART_SWAPS_TRUNCATED) == 0)
	{
		const uint32 Count = FMath::Min<uint32>(Frame.header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			Out.PartSwapsByObject.FindOrAdd(Frame.part_swaps[Index].object_id).Add(Index);
		}
		Out.PartGfxByObject.Reset();
		TMap<uint32, uint32> SetupByObject;
		const uint32 ObjectCount = FMath::Min<uint32>(Frame.header.object_count, AC_BRIDGE_MAX_OBJECTS);
		for (uint32 Index = 0; Index < ObjectCount; ++Index)
		{
			if (Out.PartSwapsByObject.Contains(Frame.objects[Index].object_id))
			{
				SetupByObject.Add(Frame.objects[Index].object_id, Frame.objects[Index].setup_id);
			}
		}
		for (const TPair<uint32, TArray<int32>>& Swaps : Out.PartSwapsByObject)
		{
			FFrameCustomizationIndexV1::FPartGfxV1& Entry = Out.PartGfxByObject.Add(Swaps.Key);
			Entry.SetupId = SetupByObject.FindRef(Swaps.Key);
			TArray<uint32>& PartGfx = Entry.Parts;
			for (const int32 Index : Swaps.Value)
			{
				const AcPartSwap& Swap = Frame.part_swaps[Index];
				if (Swap.part_index < 256)
				{
					if (PartGfx.Num() <= static_cast<int32>(Swap.part_index))
					{
						PartGfx.SetNumZeroed(Swap.part_index + 1);
					}
					PartGfx[Swap.part_index] = Swap.gfx_did;
				}
			}
		}
	}
	// Build the palette hashes (above) + per-object shift index UNCONDITIONALLY -- even on a palettes-truncated
	// frame. The cooked composition path still waits for a complete frame, but the runtime rig (A2b-2b)
	// applies whatever palettes DID fit in the 64-entry channel: a crowded town overflows the channel
	// every frame, and gating recolor on a complete frame would leave every character wearing its
	// default (untinted) palette. Shifts pointing at an overflowed palette carry an index >=
	// palette_count and are skipped by the bounds check in the recolor apply.
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		Out.PalShiftsByObject.FindOrAdd(Frame.pal_shifts[Index].object_id).Add(Index);
	}
}

/** True when Held now differs from Count rows at Rows, which it then takes. */
template<typename RowType>
static bool AcTakeRows(TArray<RowType>& Held, const RowType* Rows, uint32 Count)
{
	if (Held.Num() == static_cast<int32>(Count) && FMemory::Memcmp(Held.GetData(), Rows, Count * sizeof(RowType)) == 0)
	{
		return false;
	}
	Held = TArray<RowType>(Rows, Count);
	return true;
}

bool UAcCharacterPresentationDomain::TakeCustomizationRows(const AcBridgeFrame& Frame)
{
	FCustomizationRowsV1& Held = CustomizationRows;
	const uint32 Truncated = Frame.header.flags & (AC_FRAME_OVERRIDES_TRUNCATED | AC_FRAME_PART_SWAPS_TRUNCATED);
	uint32 SetupHash = 0;
	const uint32 ObjectCount = FMath::Min<uint32>(Frame.header.object_count, AC_BRIDGE_MAX_OBJECTS);
	for (uint32 Index = 0; Index < ObjectCount; ++Index)
	{
		SetupHash = HashCombineFast(SetupHash, HashCombineFast(Frame.objects[Index].object_id, Frame.objects[Index].setup_id));
	}
	bool bChanged = Held.Truncated != Truncated || Held.SetupHash != SetupHash;
	Held.Truncated = Truncated;
	Held.SetupHash = SetupHash;
	bChanged |= AcTakeRows(Held.Overrides, Frame.overrides, FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES));
	bChanged |= AcTakeRows(Held.PartSwaps, Frame.part_swaps, FMath::Min<uint32>(Frame.header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS));
	bChanged |= AcTakeRows(Held.PalShifts, Frame.pal_shifts, FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS));
	return bChanged;
}

void UAcCharacterPresentationDomain::RefreshPaletteHashes(const AcBridgeFrame& Frame,
	const FAcNativePaletteStamps* Stamps)
{
	FFrameCustomizationIndexV1& Out = CustomizationIndex;
	// A palette slot whose bytes repeat between frames keeps its hash: the client republishes the
	// same palettes every frame, so the 8 KB-per-slot CRC only runs when a slot's content moves.
	const uint32 PaletteCount = FMath::Min<uint32>(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	Out.PalHashes.SetNum(PaletteCount, EAllowShrinking::No);
	if (RetainedPalettes.Num() < static_cast<int32>(PaletteCount))
	{
		RetainedPalettes.SetNum(PaletteCount);
	}
	for (uint32 Index = 0; Index < PaletteCount; ++Index)
	{
		const AcPalette& Palette = Frame.palettes[Index];
		const uint32 ColorCount = FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS);
		const SIZE_T ColorBytes = ColorCount * sizeof(uint32);
		FRetainedPaletteV1& Retained = RetainedPalettes[Index];
		const uint64 Stamp = Stamps ? Stamps->Slots[Index] : 0;
		if (Stamp && Retained.Stamp == Stamp)
		{
			Out.PalHashes[Index] = Retained.Hash;
			continue;
		}
		Retained.Stamp = Stamp;
		if (Retained.BaseDid != Palette.base_did || Retained.ColorCount != ColorCount ||
			!Retained.Colors || FMemory::Memcmp(Retained.Colors->GetData(), Palette.colors, ColorBytes) != 0)
		{
			Retained.BaseDid = Palette.base_did;
			Retained.ColorCount = ColorCount;
			Retained.Colors = MakeShared<const TArray<uint32>>(Palette.colors, static_cast<int32>(ColorCount));
			Retained.Hash = FCrc::MemCrc32(Palette.colors, ColorBytes, Palette.base_did);
		}
		Out.PalHashes[Index] = Retained.Hash;
	}
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	Out.ShiftPalettes.Reset(ShiftCount);
	Out.bPalettesTruncated = (Frame.header.flags & AC_FRAME_PALETTES_TRUNCATED) != 0;
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		Out.ShiftPalettes.Emplace(static_cast<int32>(Shift.part_index), Shift.palette_index < PaletteCount
			? static_cast<int32>(Shift.palette_index) : INDEX_NONE);
	}
}

void UAcCharacterPresentationDomain::RefreshRuntimePlanEpoch()
{
	if (RenditionSubsystem == nullptr)
	{
		return;
	}
	const FMattekarRenditionStatusSnapshot& Status = RenditionSubsystem->GetStatusSnapshotRef();
	FRuntimePlanInputsV1 Now;
	Now.CatalogEpoch = Status.CatalogEpoch;
	Now.CommittedGeneration = Status.CommittedGeneration;
	Now.RendererRequiredCapabilityMask = Status.RendererRequiredCapabilityMask;
	Now.RendererFeatureLevel = Status.RendererFeatureLevel;
	Now.RuntimeContentCacheParticipantCount = Status.RuntimeContentCacheParticipantCount;
	Now.RepresentationPolicyScopeCount = Status.RepresentationPolicyScopeCount;
	Now.RepresentationPolicyExactCount = Status.RepresentationPolicyExactCount;
	Now.bRendererCapabilityPublished = Status.bRendererCapabilityPublished;
	Now.bRepresentationPolicyLoaded = Status.bRepresentationPolicyLoaded;
	if (!(Now == LastRuntimePlanInputs))
	{
		LastRuntimePlanInputs = Now;
		++RuntimePlanEpoch;
	}
}

bool UAcCharacterPresentationDomain::GetAuthorizedScriptEffectMeshPath(
	uint32 GfxId, FString& OutPath) const
{
	OutPath.Reset();
	if (RenditionSubsystem == nullptr) { return false; }
	if (Assets != nullptr)
	{
		Assets->EnsureParticleManifestsLoaded();
	}
	FMattekarRenditionRequestVector Effective =
		FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic);
	for (const FMattekarRenditionFamilyStatus& Family :
		RenditionSubsystem->GetStatusSnapshotRef().Families)
	{
		Effective.Set(Family.Family, Family.Effective);
	}
	return RenditionSubsystem->ResolveEffectMesh(GfxId, Effective, OutPath);
}

void UAcCharacterPresentationDomain::OnBridgeLost()
{
	CorpseAppearances.Reset();
	// Out-of-world cleanup also runs at character creation. Its connected preview
	// belongs to the pre-world domain and keeps its runtime mesh/cache pin until teardown.
	const UAcPreWorldDomain* PreWorld = Subsystem && Subsystem->GetReader() &&
		Subsystem->GetReader()->IsConnected() ? Subsystem->GetPreWorldDomain() : nullptr;
	DetachAllRuntimeSkeletalBindings(PreWorld ? PreWorld->GetPreviewActor() : nullptr);
	if (Mirror != nullptr)
	{
		Mirror->AcknowledgeAllActorRetires(
			EAcActorRetireOwnerV1::CharacterPresentation);
		for (const uint32 ObjectId : HiddenForOutfit)
		{
			Mirror->ShowMirroredActor(ObjectId);
		}
	}
	HiddenForOutfit.Reset();
	PresentationStates.Reset();
	StaticSurfaceWeatherStates.Reset();
	ActiveObjects.Reset();
	EffectBindings.Reset();
	EffectBindingSourceEpoch = {};
	LegacySnowBoneContactFrame = {};
	SelectedObjectId = 0;
	SelectionLastSeq = 0;   // re-read the player's target from the fresh section
	PosePlayerGuid = 0;
	bPoseViewValid = false;
	++PresentationGeneration;
	if (PresentationGeneration == 0)
	{
		UE_LOG(LogAcCharacter, Fatal, TEXT("character presentation generation exhausted"));
	}
}

void UAcCharacterPresentationDomain::OnWorldPresentationHibernated()
{
	OnBridgeLost();
	ClearCreatureReplacements();
	ResetRestoredCharacters();
	if (RecolorMaterials)
	{
		RecolorMaterials->Reset();
	}
	WornGarmentMaterials.Reset();
	StaticItemRecolors.Reset();
}

void UAcCharacterPresentationDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	check(IsInGameThread());
	const bool bProfile = AcDomainProfile::IsEnabled();
	double MsBindings = 0.0;
	AcDomainProfile::Steps().Reset();
	{
		FAcScopedMs Scope(bProfile, MsBindings);
		if (RecolorMaterials)
		{
			AcDomainProfile::FStep Step(TEXT("recolor sweep"));
			RecolorMaterials->Tick(FPlatformTime::Seconds());
		}
		AcPollRestoredCharactersHotkey(GetWorld());
		if (RestoredOutfits)
		{
			RestoredOutfits->SetHoldBuildPacing(TeleportGate && TeleportGate->IsHolding(),
				TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
		}
		if (!bCreatureReplacementsLoaded)
		{
			AcDomainProfile::FStep Step(TEXT("load registrations"));
			LoadCreatureReplacements();
		}
		{
			AcDomainProfile::FStep Step(TEXT("creature payloads"));
			UpdateCreaturePayloads();
		}
		{
			AcDomainProfile::FStep Step(TEXT("registration ticks"));
			UpdateCreatureReplacementTicks(Ctx.PresentationFrame());
		}
		// Mirrored actors every frame; the thousands of scenery bindings, live and destroyed, every 32nd (#3816). A
		// full cache makes its own pass before it gives up on a rig (ResolveRuntimeSkeletalMesh).
		{
			AcDomainProfile::FStep Step(TEXT("reconcile"));
			if ((GFrameCounter % LocalBindingSweepFrames) == 0) { ReconcileRuntimeSkeletalBindings(); }
			else { ReconcileMirroredSkeletalBindings(); }
		}
		RefreshRuntimePlanEpoch();
	}
	if (MsBindings > SlowObjectMilliseconds)
	{
		UE_LOG(LogAcCharacter, Log, TEXT("[char-prof] slow bindings %.2fms%s"), MsBindings, *AcDomainProfile::TakeSteps());
	}

	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	EffectBindingSourceEpoch = Presentation.SourceEpoch;
	if (!Ctx.bInWorld || !Presentation.bCoherent || !Presentation.bObjectTableComplete ||
		Mirror == nullptr || Assets == nullptr)
	{
		if (!Ctx.bInWorld)
		{
			CorpseAppearances.Reset();
			PrewarmWornGarments();
		}
		// Publish invalid/discontinuity ticks so downstream consumers never retain the last
		// in-world source-pose sample merely because presentation returned early.
		PublishLegacySnowBoneContactFrame(Ctx, Presentation);
		return;
	}
	// Re-evaluated only on a complete frame: an incomplete one keeps the last answer, so portal
	// space never reads an unevaluated (empty) set as every outfit ready.
	PendingRestoredLandblocks.Reset();
	HoldComposeSpentSeconds = 0.0;

	const AcBridgeFrame* Frame = Ctx.Frame;
	RefreshPoseView(Ctx);
	Mirror->BeginCharacterPresentationReadinessFrame();
	double MsIndex = 0.0;
	double MsCompose = 0.0;
	{
		FAcScopedMs Scope(bProfile, MsIndex);
		const FAcNativeOriginalViewFrame* Native = Ctx.Reader ? Ctx.Reader->ReadNativePresentation(Frame->header.frame_index) : nullptr;
		RefreshFrameCustomizationIndex(*Frame, Ctx.BridgeEpoch, Native ? &Native->Palettes : nullptr);
		RefreshCorpseAppearances(*Frame, Presentation);
	}
	const TMap<uint32, TArray<int32>>& OverridesByObject = CustomizationIndex.OverridesByObject;
	const TMap<uint32, TArray<int32>>& PartSwapsByObject = CustomizationIndex.PartSwapsByObject;
	const TMap<uint32, TArray<int32>>& PalShiftsByObject = CustomizationIndex.PalShiftsByObject;
	const TArray<uint32>& PalHashes = CustomizationIndex.PalHashes;
	const bool bNativeSource = Ctx.Reader && Ctx.Reader->IsNative();
	const bool bCustomizationChannelsComplete =
		(Frame->header.flags & (AC_FRAME_OVERRIDES_TRUNCATED |
			AC_FRAME_PART_SWAPS_TRUNCATED | AC_FRAME_PALETTES_TRUNCATED)) == 0;

	double MsRig = 0.0;
	double MsEffects = 0.0;
	int32 ProfiledObjects = 0;
	ProfileAuthoritativeHeld = 0;
	ProfileAuthoritativePositioned = 0;
	ProfileAuthoritativeDeferred = 0;
	ProfileComposeApplies = 0;
	ProfileComposeIncomplete = 0;
	ProfileRecolorBuilds = 0;
	ProfileRecolorDeferred = 0;

	TMap<uint32, FActiveObjectV1> NextActiveObjects;
	NextActiveObjects.Reserve(ActiveObjects.Num());
	const double LoopStartSeconds = bProfile ? FPlatformTime::Seconds() : 0.0;
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
	{
		const AcObject& Object = Published.Object;
		AActor* Actor = Mirror->FindMirroredActor(Object.object_id);
		ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor);
		if (SkeletalActor == nullptr || Object.cell_id == 0)
		{
			continue;
		}
		const uint64 HostGeneration = Mirror->GetActorHostGeneration(Object.object_id);
		if (HostGeneration == 0)
		{
			continue;
		}
		NextActiveObjects.Add(Object.object_id, {Published.ObjectEpoch, HostGeneration});
		FAcActorMirrorState* ExistingState = PresentationStates.Find(Object.object_id);
		const FActiveObjectV1* Previous = ActiveObjects.Find(Object.object_id);
		const bool bIdentityChanged = Previous == nullptr ||
			Previous->ObjectEpoch != Published.ObjectEpoch || Previous->HostGeneration != HostGeneration;
		if (Previous == nullptr || Previous->ObjectEpoch != Published.ObjectEpoch)
		{
			// A review clip belongs to the creature it was forced on, not to a reused id; a
			// host-only respawn keeps it.
			ReviewClips.Remove(Object.object_id);
			ReleasedReviewClips.Remove(Object.object_id);
		}
		if (bIdentityChanged && ExistingState != nullptr)
		{
			DetachRuntimeSkeletalBinding(*SkeletalActor);
			Mirror->AcknowledgeActorRetire(
				Object.object_id, EAcActorRetireOwnerV1::CharacterPresentation);
			PresentationStates.Remove(Object.object_id);
			EffectBindings.Remove(Object.object_id);
			ExistingState = nullptr;
		}
		FAcActorMirrorState& State = UpdateRuntimeAnimationCursor(Ctx, Published);
		if (State.ItemMaterialType != Object.item_material_type ||
			State.ItemMaterialFlags != Object.material_flags)
		{
			State.ItemMaterialType = Object.item_material_type;
			State.ItemMaterialFlags = Object.material_flags;
			State.AppliedSurfaceWeatherBlock.Reset();
		}
		const bool bInteriorCell = AcSurfaceMath::IsInteriorEnvCell(Object.cell_id);
		if (State.bInInteriorCell != bInteriorCell)
		{
			State.bInInteriorCell = bInteriorCell;
			if (!State.bHasSurfaceSnowHistory)
			{
				State.AppliedSurfaceWeatherBlock.Reset();
			}
			else if (bInteriorCell && !State.bSurfaceSnowSheltered)
			{
				// Stepping into an interior EnvCell from outdoors: apply shelter on this exact
				// frame so carried snow starts fading indoors without a doorway flicker (#8432).
				State.bSurfaceSnowSheltered = true;
				if (ApplyDynamicSurfaceWeatherState(*Actor, State.SurfaceSnowHistoryMode, true,
					State.SurfaceSnowHistory, State.bSurfaceSnowUseCoverageHeight))
				{
					State.AppliedSurfaceWeatherBlock.Reset();
				}
			}
		}
		const bool bNoDraw = (Object.flags & AC_OBJ_NODRAW) != 0;
		const TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = Ctx.Reader
			? Ctx.Reader->ReadNativePartTextureChanges(Frame->header.frame_index, Object.object_id)
			: TConstArrayView<AcCore::FTextureMapChange>();
		if (!bCustomizationChannelsComplete)
		{
			// Animation can advance independently of incomplete customization channels.
			ApplyCommittedCharacterRigSteady(Object, *SkeletalActor, State, PartTextureChanges);
			if (State.bRuntimeSkeletalRig)
			{
				if (!MaintainRuntimeRigComposition(State, Actor, Object.setup_id,
					PartSwapsByObject.Find(Object.object_id),
					OverridesByObject.Find(Object.object_id),
					PalShiftsByObject.Find(Object.object_id), Frame, PalHashes, bNoDraw, PartTextureChanges, bNativeSource))
				{
					PendingRestoredLandblocks.Add(static_cast<uint16>(Object.cell_id >> 16));
				}
				ApplyNoDrawVisibility(
					Actor, SkeletalActor->GetSkeletalMeshComponent(), bNoDraw, State);
				RebuildEffectBinding(Published, HostGeneration, *Actor);
				continue;
			}
			ApplyNoDrawVisibility(Actor, SkeletalActor->GetSkeletalMeshComponent(), bNoDraw, State);
			RebuildEffectBinding(Published, HostGeneration, *Actor);
			continue;
		}
		// Apply the resident rig before rebuilding its per-instance composition.
		++ProfiledObjects;
		const double ObjectStartSeconds = bProfile ? FPlatformTime::Seconds() : 0.0;
		if (bProfile)
		{
			AcDomainProfile::Steps().Reset();
		}
		ON_SCOPE_EXIT
		{
			if (bProfile)
			{
				const double ObjectMs = (FPlatformTime::Seconds() - ObjectStartSeconds) * 1000.0;
				if (ObjectMs > SlowObjectMilliseconds)
				{
					UE_LOG(LogAcCharacter, Log, TEXT("[char-prof] slow object 0x%08X setup 0x%08X %.2fms%s"),
						Object.object_id, Object.setup_id, ObjectMs, *AcDomainProfile::TakeSteps());
				}
			}
		};
		{
			FAcScopedMs Scope(bProfile, MsRig);
			AcDomainProfile::FStep Step(TEXT("rig"));
			ApplyCommittedCharacterRigSteady(Object, *SkeletalActor, State, PartTextureChanges);
		}
		const TArray<int32>* SwapIndices = PartSwapsByObject.Find(Object.object_id);
		const TArray<int32>* OverrideIndices = OverridesByObject.Find(Object.object_id);
		const TArray<int32>* ShiftIndices = PalShiftsByObject.Find(Object.object_id);

		if (State.bRuntimeSkeletalRig)
		{
			// Composition uses the same complete-channel rules as the truncated-frame path.
			{
				FAcScopedMs Scope(bProfile, MsCompose);
				AcDomainProfile::FStep Step(TEXT("compose"));
				if (!MaintainRuntimeRigComposition(State, Actor, Object.setup_id,
					SwapIndices, OverrideIndices, ShiftIndices, Frame, PalHashes, bNoDraw, PartTextureChanges, bNativeSource))
				{
					PendingRestoredLandblocks.Add(static_cast<uint16>(Object.cell_id >> 16));
				}
			}
			ApplyNoDrawVisibility(Actor, SkeletalActor->GetSkeletalMeshComponent(), bNoDraw, State);
			{
				FAcScopedMs Scope(bProfile, MsEffects);
				RebuildEffectBinding(Published, HostGeneration, *Actor);
			}
			continue;
		}

		ApplyNoDrawVisibility(Actor, SkeletalActor->GetSkeletalMeshComponent(), bNoDraw, State);
		RebuildEffectBinding(Published, HostGeneration, *Actor);
	}
	const double MsLoop = bProfile ? (FPlatformTime::Seconds() - LoopStartSeconds) * 1000.0 : 0.0;

	for (const TPair<uint32, FAcAnimatedObjectPresentationFrameV1>& Body : Presentation.DyingCreatures)
	{
		if (ASkeletalMeshActor* Actor = Cast<ASkeletalMeshActor>(Mirror->FindDyingCreatureActor(Body.Key)))
		{
			PoseDyingCreature(Ctx, Body.Value, *Actor);
			EffectBindings.Remove(Body.Key);
		}
	}
	for (auto Iterator = PresentationStates.CreateIterator(); Iterator; ++Iterator)
	{
		if (!NextActiveObjects.Contains(Iterator.Key()) && !Mirror->FindDyingCreatureActor(Iterator.Key()))
		{
			if (ASkeletalMeshActor* Actor = Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(Iterator.Key())))
			{
				DetachRuntimeSkeletalBinding(*Actor);
				if (USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent())
				{
					Component->bNoSkeletonUpdate = false;  // no longer posed by this domain
				}
			}
			Mirror->AcknowledgeActorRetire(
				Iterator.Key(), EAcActorRetireOwnerV1::CharacterPresentation);
			EffectBindings.Remove(Iterator.Key());
			Iterator.RemoveCurrent();
		}
	}
	HideCharactersAwaitingOutfits(Presentation);
	ActiveObjects = MoveTemp(NextActiveObjects);
	double MsWeather = 0.0;
	double MsRecolor = 0.0;
	double MsSeat = 0.0;
	double MsSnow = 0.0;
	{
		FAcScopedMs Scope(bProfile, MsWeather);
		TrackStaticSurfaceWeather(Presentation);
	}
	{
		FAcScopedMs Scope(bProfile, MsRecolor);
		ApplyStaticItemRecolors(*Frame, Presentation, bCustomizationChannelsComplete);
	}
	{
		FAcScopedMs Scope(bProfile, MsSeat);
		SeatAttachments(Presentation);
	}
	Mirror->AcknowledgeAllActorRetires(
		EAcActorRetireOwnerV1::CharacterPresentation);
	// Publish after this frame's source animation/composition evaluation. No later rendition,
	// retarget, IK, cloth, or secondary-motion result participates in this v1 parity seam.
	{
		FAcScopedMs Scope(bProfile, MsSnow);
		PublishLegacySnowBoneContactFrame(Ctx, Presentation);
	}
	if (bProfile)
	{
		UE_LOG(LogAcCharacter, Log,
			TEXT("[char-prof] objects %d | bindings %.3fms | index %.3fms | loop %.3fms: rig %.3fms (auth held %d / posed %d / deferred %d), compose %.3fms (applies %d / incomplete %d), effects %.3fms | weather %.3fms | recolor %.3fms (builds %d / deferred %d) | seat %.3fms | snow %.3fms"),
			ProfiledObjects, MsBindings, MsIndex, MsLoop, MsRig, ProfileAuthoritativeHeld,
			ProfileAuthoritativePositioned, ProfileAuthoritativeDeferred,
			MsCompose, ProfileComposeApplies, ProfileComposeIncomplete,
			MsEffects, MsWeather, MsRecolor, ProfileRecolorBuilds, ProfileRecolorDeferred, MsSeat, MsSnow);
	}
}
