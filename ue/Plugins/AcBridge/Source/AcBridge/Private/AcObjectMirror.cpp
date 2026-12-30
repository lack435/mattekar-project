// ============================================================================
// AcObjectMirror lifecycle and frame coordination (issue #524 responsibility split)
// ============================================================================

#include "AcObjectMirror.h"
#include "AcObjectMirrorInternal.h"
#include "AcCrowdTuning.h"
#include "AcMotionCapture.h"
#include "AcNativeServerPath.h"
#include "MattekarModernBehaviours.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcBridgeReader.h"
#include "AcCharacterPresentationDomain.h"       // HasRuntimeRig -> zero-cook runtime skeletal dispatch
#include "AcCore/AcDatOverlay.h"
#include "AcDatMesh.h"
#include "AcDatRoomSurface.h"
#include "AcDatStaticModel.h"
#include "AcHoltburgCommonPropComponent.h"       // AttachIfSupported when an anchor's mesh resolves late
#include "AcNativeDatDirectory.h"
#include "AcRuntimeStaticMesh.h"
#include "AcTownNetworkScrolls.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"               // StreamProfileEnabled / StreamBudgetMs (ac.stream.*)
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcHoldPacing.h"
#include "AcTeleportGate.h"
#include "AcDomainProfile.h"
#include "Util/AcFrameMath.h"
#include "MattekarModernBehaviours.h"
#include "HAL/IConsoleManager.h"                // ac.mirror.* interpolation CVars (below)
#include "HAL/PlatformTime.h"                   // FPlatformTime::Seconds -- cold-stream profiler (ac.stream.Profile)

#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Misc/App.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

#include "AcBridgeLog.h"

// The client re-poses a setup's parts by the placement frame its object's CURRENT placement_id names
// (CPartArray::SetPlacementFrame). An object assigns itself one of the self-placements below -- the
// wield/hold/worn/flight placements (1-8, 52), plus Default (0), which a held item (e.g. a buckler)
// frequently reports and whose pose differs from the Resting-preferring canonical (issue #1515) -- or,
// on a house hook, its hook placement (IsHookPlacement, #3969). Each selects a baked mesh variant at
// placement_id + 1 (variant 0 stays the canonical mesh, so Default gets a non-zero slot); Resting
// (101) renders from the canonical mesh, so it returns unset. Default is the
// one ambiguous id: world scenery and static decor also read 0 when the server never sent a placement
// (e.g. a static-placement tavern sign), so it selects its variant only for a held object (bHeld: an
// attachment child this frame); an unheld Default object stays canonical.
// The datpipe corpus bakes this same set + offset (RuntimeContentArchive WieldPlacementKeys); a drift
// is non-breaking (an absent variant is normalized back to canonical in ResolveMirroredMesh -- e.g. a
// non-wieldable setup carries no Default variant), so no lock-step test.
TOptional<uint32> UAcObjectMirror::WieldPlacementVariant(uint32 PlacementId, bool bHeld)
{
	switch (PlacementId)
	{
	case 0:
		return bHeld ? TOptional<uint32>(1u) : TOptional<uint32>();
	case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 52:
		return PlacementId + 1;
	default:
		return IsHookPlacement(PlacementId) ? TOptional<uint32>(PlacementId + 1) : TOptional<uint32>();
	}
}

void UAcObjectMirror::GetHeldObjects(uint32 HolderId, TArray<uint32>& OutObjectIds) const
{
	OutObjectIds.Reset();
	for (const TPair<uint32, uint32>& Held : HeldObjectParents)
	{
		if (Held.Value == HolderId)
		{
			OutObjectIds.Add(Held.Key);
		}
	}
}

void UAcObjectMirror::RebuildHeldObjects(const FAcFrameContextV2& Ctx)
{
	const bool bPaired = Ctx.Attachments && Ctx.Frame &&
		Ctx.Attachments->frame_index == Ctx.Frame->header.frame_index;
	// A truncated record set drops holders, not intent: keep last tick's held ids so an item past the
	// cap does not flip to its canonical pose and back. A complete set replaces them.
	if (!bPaired || (Ctx.Attachments->flags & AC_ATTACHMENT_TRUNCATED) == 0)
	{
		HeldObjectParents.Reset();
	}
	if (!bPaired)
	{
		return;
	}
	const uint32 Count = FMath::Min<uint32>(Ctx.Attachments->count, AC_ATTACHMENT_MAX_RECORDS);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		HeldObjectParents.Add(Ctx.Attachments->records[Index].object_id, Ctx.Attachments->records[Index].parent_id);
	}
}

// A resident static actor re-resolves its Setup mesh when the shared Setup-cache generation moves (a
// rendition commit or a replaced cache entry) OR when the object's wield placement variant changes
// (equip/drop/pickup re-poses the item, issue #1515), which selects a different baked mesh.
static bool ShouldResolveStaticMesh(
	uint64 AppliedGeneration,
	uint64 CurrentGeneration,
	uint32 AppliedPlacementVariant,
	uint32 CurrentPlacementVariant)
{
	return AppliedGeneration != CurrentGeneration ||
		AppliedPlacementVariant != CurrentPlacementVariant;
}

static bool ShouldApplyResolvedStaticMesh(
	const UStaticMesh* CurrentMesh,
	const UStaticMesh* ResolvedMesh,
	const UStaticMesh* PlaceholderMesh,
	const FString& AppliedCandidateIdentity,
	const FString& ResolvedCandidateIdentity)
{
	const UStaticMesh* TargetMesh = ResolvedMesh ? ResolvedMesh : PlaceholderMesh;
	return CurrentMesh != TargetMesh || AppliedCandidateIdentity != ResolvedCandidateIdentity;
}

static bool ShouldFinalizeActorRetire(
	uint8 RequiredMask, uint8 AcknowledgementMask,
	uint64 RetireFrame, uint64 CurrentFrame, bool bForce)
{
	return bForce || (AcknowledgementMask & RequiredMask) == RequiredMask ||
		(CurrentFrame >= RetireFrame && CurrentFrame - RetireFrame > 4);
}

void UAcObjectMirror::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registration order guarantees the asset library exists (it registers first; ADR 0010).
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	// Registered after the mirror; only read for its hold, a frame late (ADR 0010 backward read).
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	StaticPlacementTransformCorrections = 0;
	// Placeholder mesh (engine cube), kept referenced so it isn't GC'd (pre-extraction the
	// subsystem's Initialize loaded it).
	CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
}

void UAcObjectMirror::Deinitialize()
{
	DeferredDespawnObjectIds.Reset();
	FinalizeActorRetires(0, true);
	TeleportGate = nullptr;
	Assets = nullptr;
	Subsystem = nullptr;
}

void UAcObjectMirror::BeginActorRetire(uint32 ObjectId, uint64 SourceFrameIndex)
{
	TWeakObjectPtr<AActor> Actor;
	if (!Actors.RemoveAndCopyValue(ObjectId, Actor) && !DyingCreatureActors.RemoveAndCopyValue(ObjectId, Actor))
	{
		return;
	}
	FRetiringActorV1 Retiring;
	Retiring.ObjectId = ObjectId;
	Retiring.HostGeneration = ActorHostGenerations.FindRef(ObjectId);
	Retiring.RetireSourceFrameIndex = SourceFrameIndex;
	Retiring.Actor = Actor;
	ActorsHiddenInUnseenRooms.Remove(Actor);
	if (AActor* RetiringActor = Actor.Get())
	{
		if (RetiringActor->IsA<ASkeletalMeshActor>())
		{
			Retiring.RequiredAcknowledgementMask =
				static_cast<uint8>(EAcActorRetireOwnerV1::CharacterPresentation) |
				static_cast<uint8>(EAcActorRetireOwnerV1::Effects);
		}
		if (!AcWorldTeardown::IsWorldTearingDown(RetiringActor->GetWorld()))
		{
			RetiringActor->SetActorHiddenInGame(true);
			RetiringActor->SetActorEnableCollision(false);
			RetiringActor->SetActorTickEnabled(false);
		}
	}
	if (Retiring.RequiredAcknowledgementMask == 0)
	{
		if (AActor* RetiringActor = Actor.Get())
		{
			AcWorldTeardown::DestroyActorUnlessTearingDown(RetiringActor);
		}
	}
	else if (Retiring.HostGeneration != 0)
	{
		RetiringActors.Add(Retiring.HostGeneration, MoveTemp(Retiring));
	}
	else if (AActor* RetiringActor = Actor.Get())
	{
		AcWorldTeardown::DestroyActorUnlessTearingDown(RetiringActor);
	}
	ActorHostGenerations.Remove(ObjectId);
	ActorObjectEpochs.Remove(ObjectId);
	MirrorState.Remove(ObjectId);
	PresentationTransformOverrides.Remove(ObjectId);
}

void UAcObjectMirror::AcknowledgeActorRetire(
	uint32 ObjectId, EAcActorRetireOwnerV1 Owner)
{
	for (TPair<uint64, FRetiringActorV1>& Pair : RetiringActors)
	{
		if (Pair.Value.ObjectId == ObjectId)
		{
			Pair.Value.AcknowledgementMask |= static_cast<uint8>(Owner);
		}
	}
}

void UAcObjectMirror::AcknowledgeAllActorRetires(EAcActorRetireOwnerV1 Owner)
{
	for (TPair<uint64, FRetiringActorV1>& Pair : RetiringActors)
	{
		Pair.Value.AcknowledgementMask |= static_cast<uint8>(Owner);
	}
}

void UAcObjectMirror::BeginCharacterPresentationReadinessFrame()
{
	LandblocksWithPendingCharacterPresentation.Reset();
}

void UAcObjectMirror::MarkCharacterPresentationPending(uint32 LandblockWord)
{
	LandblocksWithPendingCharacterPresentation.Add(LandblockWord);
}

void UAcObjectMirror::FinalizeActorRetires(uint64 SourceFrameIndex, bool bForce)
{
	for (auto Iterator = RetiringActors.CreateIterator(); Iterator; ++Iterator)
	{
		const FRetiringActorV1& Retiring = Iterator.Value();
		const bool bTimedOut = SourceFrameIndex >= Retiring.RetireSourceFrameIndex &&
			SourceFrameIndex - Retiring.RetireSourceFrameIndex > 4;
		if (!ShouldFinalizeActorRetire(
			Retiring.RequiredAcknowledgementMask, Retiring.AcknowledgementMask,
			Retiring.RetireSourceFrameIndex,
			SourceFrameIndex, bForce))
		{
			continue;
		}
		if (bTimedOut &&
			(Retiring.AcknowledgementMask & Retiring.RequiredAcknowledgementMask) !=
				Retiring.RequiredAcknowledgementMask)
		{
			UE_LOG(LogAcObjectMirror, Error,
				TEXT("actor retire fence timed out for 0x%08X host %llu (acks=0x%02X)"),
				Retiring.ObjectId, Retiring.HostGeneration,
				Retiring.AcknowledgementMask);
		}
		if (AActor* Actor = Retiring.Actor.Get())
		{
			AcWorldTeardown::DestroyActorUnlessTearingDown(Actor);
		}
		Iterator.RemoveCurrent();
	}
}

// Writer lost / out-of-world / Deinitialize teardown: reap every mirrored actor and all the
// per-object state keyed on them, in the same internal order the monolithic subsystem's
// DestroyAllMirrored used (its mirror part; the subsystem's shrunken DestroyAllMirrored now
// only runs the domain OnBridgeLost loop + the follow-camera teardown).
void UAcObjectMirror::OnBridgeLost()
{
	if (Assets)
	{
		Assets->ClearMirroredSetupMeshResidency();
	}
	TArray<uint32> ObjectIds;
	Actors.GetKeys(ObjectIds);
	TArray<uint32> DyingIds;
	DyingCreatureActors.GetKeys(DyingIds);
	ObjectIds.Append(DyingIds);
	for (const uint32 ObjectId : ObjectIds)
	{
		BeginActorRetire(ObjectId, 0);
	}
	LandblocksWithPendingObjects.Reset(); // no objects mirrored -> nothing pending (portal readiness, P2c)
	LandblocksWithPendingCharacterPresentation.Reset();
	DeferredDespawnObjectIds.Reset();
	InventoryGiveTargets.Reset();
	LooseWorldObjects.Reset();
	PresentationTransformOverrides.Reset();
	RestingFootprints.Reset();
	CorpseFootprintHolds.Reset();
	HeldObjectParents.Reset();
	CorpsesHiddenForDeath.Reset();
	ActorsHiddenInUnseenRooms.Reset();
	ObjectsInUnseenRooms.Reset();
	RemoteSmoothers.Reset();
	ServerPathFollowers.Reset();
	ServerPathOffsets.Reset();
	RemoteRunningJumps.Reset();
	LocalPlayerLandingEase.Reset();
	LocalPlayerStickyEase.Reset();
}

// Character motion uses timestamped snapshot interpolation below because AC advances object
// transforms at only ~20-30 Hz. The older target chaser remains for projectiles and other
// non-character movers where a presentation delay is undesirable. All tuning stays live through
// ac.mirror.* CVars mirrored in Project Settings > Plugins > AC Bridge > Mirror.
static TAutoConsoleVariable<float> CVarMirrorLocInterpSpeed(
	TEXT("ac.mirror.LocInterpSpeed"), 12.0f,
	TEXT("Object-mirror location interp speed (FMath::VInterpTo rate; higher = snappier/less latency, 0 = snap)."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarMirrorRotInterpSpeed(
	TEXT("ac.mirror.RotInterpSpeed"), 16.0f,
	TEXT("Object-mirror rotation interp speed (FMath::QInterpTo rate; higher = snappier/less latency, 0 = snap)."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarMirrorSnapStepCm(
	TEXT("ac.mirror.SnapStepCm"), 25.0f,
	TEXT("Non-character target jump (UE cm) above which the mirror SNAPS instead of interpolating (teleport / fast projectile)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarMirrorCharacterInterpDelayMs(
	TEXT("ac.mirror.CharacterInterpDelayMs"), 60.0f,
	TEXT("Character snapshot interpolation delay in milliseconds, capped at 16.7 for the native local player (0 = newest sample)."),
	ECVF_Default);

double UAcObjectMirror::GetCharacterInterpolationDelaySeconds()
{
	return FMath::Clamp(CVarMirrorCharacterInterpDelayMs.GetValueOnGameThread(), 0.0f, 250.0f) / 1000.0;
}

double UAcObjectMirror::GetLocalPlayerSmoothingDelaySeconds(const UWorld* World)
{
	// ADR 0060 (#7283). One ~34 ms sim step plus the time UE takes to see it: measured at most 44 ms at 20-70 fps,
	// so a frame always has two steps to interpolate between.
	constexpr double SmoothingDelaySeconds = 0.045;
	static const FName Behaviour(TEXT("gameplay.modern.local_player_smoothing"));
	return MattekarModernBehaviours::IsModern(Behaviour, World) ? SmoothingDelaySeconds : 0.0;
}

FTransform UAcObjectMirror::GetNewestToDrawn(uint32 ObjectId) const
{
	const FAcActorMirrorState* State = MirrorState.Find(ObjectId);
	const AActor* Actor = FindMirroredActor(ObjectId);
	return State && Actor ? State->CharacterMotion.NewestToDrawn(Actor->GetActorTransform()) : FTransform::Identity;
}

bool UAcObjectMirror::TryGetNewestCharacterPose(uint32 ObjectId, FTransform& OutNewest) const
{
	const FAcActorMirrorState* State = MirrorState.Find(ObjectId);
	return State && FindMirroredActor(ObjectId) && State->CharacterMotion.TryGetNewest(OutNewest);
}

UStaticMesh* UAcObjectMirror::UnresolvedStaticMesh(
	uint32 SetupId, TOptional<uint32> PlacementVariant) const
{
	return Assets && Assets->IsSetupMeshEmptyByDesign(SetupId, PlacementVariant)
		? nullptr : CubeMesh.Get();
}

bool UAcObjectMirror::HasSwappedStaticMesh(uint32 ObjectId) const
{
	const FAcActorMirrorState* State = MirrorState.Find(ObjectId);
	return State && State->SwappedStaticMesh.IsValid();
}

void AcCollectSwappedItemLooks(const AcBridgeFrame& Frame, const TMap<uint32, TArray<uint32>>& PartSwaps,
	TMap<uint32, FAcSwappedItemLook>& OutLooks, bool& bOutTextureRemapsComplete, bool& bOutPalettesComplete)
{
	OutLooks.Reset();
	bOutTextureRemapsComplete = (Frame.header.flags & AC_FRAME_OVERRIDES_TRUNCATED) == 0;
	bOutPalettesComplete = (Frame.header.flags & AC_FRAME_PALETTES_TRUNCATED) == 0;
	if (bOutTextureRemapsComplete)
	{
		const uint32 Count = FMath::Min<uint32>(Frame.header.override_count, AC_BRIDGE_MAX_OVERRIDES);
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			const AcTextureOverride& Override = Frame.overrides[Index];
			if (Override.old_tex != 0 && Override.new_tex != 0 && PartSwaps.Contains(Override.object_id))
			{
				OutLooks.FindOrAdd(Override.object_id).TextureRemap.Add(Override.old_tex, Override.new_tex);
			}
		}
	}
	if (!bOutPalettesComplete)
	{
		return;
	}
	// One palette for the whole mesh: the swapped geometry merges its parts, so parts that disagree keep their own.
	const uint32 PaletteCount = FMath::Min<uint32>(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	const uint32 ShiftCount = FMath::Min<uint32>(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	TMap<uint32, uint32> PaletteByObject;
	TSet<uint32> Disagreeing;
	for (uint32 Index = 0; Index < ShiftCount; ++Index)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		if (Shift.palette_index >= PaletteCount || !PartSwaps.Contains(Shift.object_id) ||
			Disagreeing.Contains(Shift.object_id))
		{
			continue;
		}
		const uint32* Chosen = PaletteByObject.Find(Shift.object_id);
		if (!Chosen)
		{
			PaletteByObject.Add(Shift.object_id, Shift.palette_index);
			continue;
		}
		const AcPalette& Left = Frame.palettes[*Chosen];
		const AcPalette& Right = Frame.palettes[Shift.palette_index];
		if (*Chosen != Shift.palette_index && (Left.num_colors != Right.num_colors ||
			FMemory::Memcmp(Left.colors, Right.colors,
				FMath::Min<uint32>(Left.num_colors, AC_PALETTE_MAX_COLORS) * sizeof(uint32)) != 0))
		{
			Disagreeing.Add(Shift.object_id);
		}
	}
	for (const TPair<uint32, uint32>& Entry : PaletteByObject)
	{
		const AcPalette& Palette = Frame.palettes[Entry.Value];
		const uint32 ColorCount = FMath::Min<uint32>(Palette.num_colors, AC_PALETTE_MAX_COLORS);
		if (!Disagreeing.Contains(Entry.Key) && ColorCount > 0)
		{
			OutLooks.FindOrAdd(Entry.Key).Palette = MakeArrayView(Palette.colors, static_cast<int32>(ColorCount));
		}
	}
}

bool UAcObjectMirror::ApplySwappedStaticMesh(AActor& Actor, const AcObject& Obj, FAcActorMirrorState& State,
	const FObjectTickPass& Pass, bool bStaticPlacement)
{
	const TArray<uint32>* PartSwaps = (Obj.flags & AC_OBJ_IS_ITEM) ? Pass.PartSwaps.Find(Obj.object_id) : nullptr;
	if (!PartSwaps && State.StaticPartSwaps.IsEmpty())
	{
		return false;
	}
	const AStaticMeshActor* StaticActor = Cast<AStaticMeshActor>(&Actor);
	if (!StaticActor || !FApp::CanEverRender())
	{
		return false;
	}

	const bool bRetainSwaps = !Pass.bPartSwapsComplete && State.StaticPartSwapSetupId == Obj.setup_id &&
		(Obj.flags & AC_OBJ_IS_ITEM);
	const bool bSwapsChanged = PartSwaps ? *PartSwaps != State.StaticPartSwaps : !bRetainSwaps;
	// The look follows the swaps' channel rules: a truncated override or palette channel keeps the last one.
	const FAcSwappedItemLook* Look = PartSwaps ? Pass.SwappedLooks.Find(Obj.object_id) : nullptr;
	const TMap<uint32, uint32> NoRemap;
	const TMap<uint32, uint32>& FrameRemap = Look ? Look->TextureRemap : NoRemap;
	const TConstArrayView<uint32> FramePalette = Look ? Look->Palette : TConstArrayView<uint32>();
	const bool bRemapKnown = PartSwaps && Pass.bTextureRemapsComplete;
	const bool bPaletteKnown = PartSwaps && Pass.bPalettesComplete;
	const bool bLookChanged =
		(bRemapKnown && !FrameRemap.OrderIndependentCompareEqual(State.StaticPartSwapTextureRemap)) ||
		(bPaletteKnown && (FramePalette.Num() != State.StaticPartSwapPalette.Num() ||
			FMemory::Memcmp(FramePalette.GetData(), State.StaticPartSwapPalette.GetData(),
				FramePalette.Num() * sizeof(uint32)) != 0));
	if (!bSwapsChanged && !bLookChanged && State.StaticPartSwapSetupId == Obj.setup_id &&
		State.StaticPartSwapPlacementId == Obj.placement_id &&
		State.StaticPartSwapDatGeneration == Pass.PortalDatGeneration)
	{
		return State.SwappedStaticMesh.IsValid();
	}

	if (State.SwappedStaticMesh.IsValid())
	{
		// If the custom geometry clears or becomes unavailable, rebind the normal rendition.
		State.bStaticMeshPending = true;
		State.SwappedStaticMesh.Reset();
	}
	State.StaticPartSwapSetupId = Obj.setup_id;
	State.StaticPartSwapPlacementId = Obj.placement_id;
	State.StaticPartSwapDatGeneration = Pass.PortalDatGeneration;
	if (PartSwaps)
	{
		State.StaticPartSwaps = *PartSwaps;
	}
	else if (!bRetainSwaps)
	{
		State.StaticPartSwaps.Reset();
		State.StaticPartSwapTextureRemap.Reset();
		State.StaticPartSwapPalette.Reset();
	}
	if (bRemapKnown)
	{
		State.StaticPartSwapTextureRemap = FrameRemap;
	}
	if (bPaletteKnown)
	{
		State.StaticPartSwapPalette = FramePalette;
	}
	// Native publishes effective swaps. Keep Setup art off until its geometry can be verified.
	State.bHasSwappedStaticGeometry = !State.StaticPartSwaps.IsEmpty();
	if (!State.bHasSwappedStaticGeometry)
	{
		return false;
	}
	const FString Directory = AcResolveSessionDatDirectory(Subsystem);
	if (Directory.IsEmpty())
	{
		return false;
	}
	const std::filesystem::path Portal(*(Directory / TEXT("client_portal.dat")));
	FAcRuntimeStaticMeshData Geometry;
	if (!AcDatStaticModel::ReadSwappedGeometry(Portal, Obj.setup_id, Obj.placement_id,
		State.StaticPartSwaps, State.bHasSwappedStaticGeometry, Geometry))
	{
		return false;
	}
	FAcDatMesh Mesh;
	const FAcDatSurfaceLook SurfaceLook{&State.StaticPartSwapTextureRemap, State.StaticPartSwapPalette};
	Mesh.Build(*this, Portal, Geometry, Obj.setup_id, &SurfaceLook);
	UStaticMeshComponent* Component = StaticActor->GetStaticMeshComponent();
	if (!Mesh.GetMesh() || !Component)
	{
		return false;
	}
	if (bStaticPlacement)
	{
		Component->SetMobility(EComponentMobility::Movable);
	}
	Component->SetStaticMesh(Mesh.GetMesh());
	Component->EmptyOverrideMaterials();
	State.AppliedSurfaceWeatherBlock.Reset();
	State.SwappedStaticMesh = Mesh.GetMesh();
	State.bStaticMeshPending = false;
	return true;
}

bool UAcObjectMirror::ReconcileMirroredStaticMesh(AActor* Actor, uint32 SetupId, uint32 PlacementId, bool bHeld,
	FAcActorMirrorState& State, bool bJustSpawned, bool bStaticPlacement)
{
	const AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Actor);
	if (SMA == nullptr)
	{
		return false; // not a static-mesh actor (skeletal path owns its own mesh)
	}
	const uint64 MeshGeneration = Assets->GetSetupMeshGeneration();
	// The object's live placement_id selects a wield-posed mesh variant (issue #1515); the effective
	// variant (0 = canonical) also drives the re-resolve trigger so equip/drop re-poses the mesh.
	const TOptional<uint32> PlacementVariant = WieldPlacementVariant(PlacementId, bHeld);
	const uint32 CurrentPlacementVariant = PlacementVariant.Get(0);
	if (State.bStaticMeshPending)
	{
		// Anchor-first (ADR 0014 P2b amendment): this actor was spawned as an anchor before its static
		// mesh was resident (empty/invisible), so audio/particles/decals can attach from the object's
		// first frame. Keep resolving until the async load lands; hold the object out of visual
		// realization meanwhile (return true), then assign the real mesh and clear the flag. A genuinely
		// ABSENT mesh resolves to the cube (or stays empty when the Setup is empty by design) and also
		// clears the hold.
		bool bMeshPending = false;
		FString ResolvedCandidateIdentity;
		UStaticMesh* ResolvedMesh = Assets->ResolveMirroredMesh(
			SetupId, PlacementVariant, &bMeshPending, &ResolvedCandidateIdentity);
		if (bMeshPending)
		{
			return true; // still loading -> caller holds the portal
		}
		if (UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent())
		{
			// SetStaticMesh is rejected on a Static component after BeginPlay; assign while Movable and
			// let the static-placement transform step restore the authoritative mobility this tick.
			if (bStaticPlacement)
			{
				SMC->SetMobility(EComponentMobility::Movable);
			}
			SMC->SetStaticMesh(ResolvedMesh
				? ResolvedMesh : UnresolvedStaticMesh(SetupId, PlacementVariant));
			SMC->EmptyOverrideMaterials();
			State.AppliedSurfaceWeatherBlock.Reset();
		}
		if (ResolvedMesh) { UAcHoltburgCommonPropComponent::AttachIfSupported(*Actor, SetupId); AcTownSigns::Attach(*SMA->GetStaticMeshComponent(), SetupId); }
		State.AppliedStaticMeshCandidateIdentity = ResolvedCandidateIdentity;
		State.AppliedStaticMeshGeneration = MeshGeneration;
		State.AppliedStaticMeshPlacementVariant = CurrentPlacementVariant;
		State.bStaticMeshPending = false;
		return false;
	}
	if (bJustSpawned)
	{
		bool bMeshPending = false;
		FString ResolvedCandidateIdentity;
		Assets->ResolveMirroredMesh(SetupId, PlacementVariant, &bMeshPending, &ResolvedCandidateIdentity);
		State.AppliedStaticMeshCandidateIdentity = ResolvedCandidateIdentity;
		State.AppliedStaticMeshGeneration = Assets->GetSetupMeshGeneration();
		State.AppliedStaticMeshPlacementVariant = CurrentPlacementVariant;
		return false;
	}
	if (ShouldResolveStaticMesh(State.AppliedStaticMeshGeneration, MeshGeneration,
			State.AppliedStaticMeshPlacementVariant, CurrentPlacementVariant))
	{
		bool bMeshPending = false;
		FString ResolvedCandidateIdentity;
		UStaticMesh* ResolvedMesh = Assets->ResolveMirroredMesh(
			SetupId, PlacementVariant, &bMeshPending, &ResolvedCandidateIdentity);
		if (!bMeshPending)
		{
			if (UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent())
			{
				UStaticMesh* const FallbackMesh =
					ResolvedMesh ? nullptr : UnresolvedStaticMesh(SetupId, PlacementVariant);
				if (ShouldApplyResolvedStaticMesh(
						SMC->GetStaticMesh(), ResolvedMesh, FallbackMesh,
						State.AppliedStaticMeshCandidateIdentity, ResolvedCandidateIdentity))
				{
					if (bStaticPlacement)
					{
						SMC->SetMobility(EComponentMobility::Movable);
					}
					SMC->SetStaticMesh(ResolvedMesh ? ResolvedMesh : FallbackMesh);
					// The old mesh's override slots (weather wrappers of its finishes) would sit on the new
					// mesh; drop them so the weather pass wraps the new finishes (#2785).
					SMC->EmptyOverrideMaterials();
				}
			}
			State.AppliedStaticMeshCandidateIdentity = ResolvedCandidateIdentity;
			State.AppliedStaticMeshGeneration = Assets->GetSetupMeshGeneration();
			State.AppliedStaticMeshPlacementVariant = CurrentPlacementVariant;
		}
	}
	return false;
}

bool UAcObjectMirror::ReconcileMirroredSkeletalMesh(AActor* Actor, uint32 SetupId, uint32 ObjectId,
	FAcActorMirrorState& State, bool* bOutStranded)
{
	if (bOutStranded) { *bOutStranded = false; }
	if (!State.bSkeletalMeshPending)
	{
		return false; // not a pending anchor (already bound, or a non-skeletal / gate-on-resident actor)
	}
	ASkeletalMeshActor* SMA = Cast<ASkeletalMeshActor>(Actor);
	UAcCharacterPresentationDomain* CharacterPresentation =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	if (SMA == nullptr || CharacterPresentation == nullptr)
	{
		// The anchor is gone or the presentation domain is unavailable; stop holding the portal on it.
		State.bSkeletalMeshPending = false;
		return false;
	}
	// Anchor-first (ADR 0014 P2a amendment): this actor was spawned as a HIDDEN skeletal anchor before
	// its runtime rig/idle mesh was resident, so audio/particles/decals sourced from the creature can
	// attach from its first frame. Keep resolving until the async rig build lands; hold the object out of
	// visual realization meanwhile (return true), then bind the idle mesh, reveal the actor, and clear
	// the hold.
	bool bMeshPending = false;
	USkeletalMesh* Mesh = CharacterPresentation->ResolveRuntimeSkeletalIdleMesh(SetupId, &bMeshPending);
	if (Mesh == nullptr)
	{
		if (bMeshPending)
		{
			return true; // rig still loading/building -> caller holds the portal
		}
		// The rig that was pending has now resolved to a genuine ABSENCE (a permanent build failure, or a
		// policy/capability change that latched this Setup to the cooked route). A skeletal anchor has no
		// mesh to reveal, so revealing it here would strand an invisible actor. Instead ask the caller to
		// RETIRE it -- the object stays published, so the next tick's spawn path rebuilds it, and because
		// the route is now genuinely absent that rebuild takes the visible static SpawnPlaceholder fallback
		// (exactly what the pre-amendment gate produced for an absent skeletal asset). We cannot retire in
		// place: BeginActorRetire removes the MirrorState entry the caller still holds by reference. Keep
		// the flag set and the portal held until the replacement spawns.
		if (bOutStranded) { *bOutStranded = true; }
		return true;
	}
	if (USkeletalMeshComponent* SMC = SMA->GetSkeletalMeshComponent())
	{
		if (!CharacterPresentation->BindRuntimeSkeletalIdleMesh(*SMC, SetupId, ObjectId))
		{
			return true; // bind failed this tick (transient) -> stay hidden, retry, keep the portal held
		}
		// Bind -> InitAnim -> reveal in this same tick (before the frame renders), mirroring SpawnSkeletal's
		// order so the mesh appears already posed with no ref/T-pose flash.
		SMC->InitAnim(/*bForceReinit=*/true);
	}
	AttachSkeletalPresentation(*SMA, SetupId);
	SMA->SetActorHiddenInGame(false);
	State.bSkeletalMeshPending = false;
	UE_LOG(LogAcObjectMirror, Verbose,
		TEXT("skeletal anchor 0x%08X setup 0x%08X rig resident -> bound + revealed"), ObjectId, SetupId);
	return false;
}

void UAcObjectMirror::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// World-mirroring domain: pre-extraction the object loop sat after the out-of-world gate in
	// Tick, so it never ran on the stall / char-select ticks (those paths tear the mirror down
	// through OnBridgeLost instead).
	if (!Ctx.bInWorld)
	{
		RestingFootprints.Reset();
		CorpseFootprintHolds.Reset();
		HeldObjectParents.Reset();
		return;
	}
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	RestoreCorpseVisibility();
	if (!Presentation.bCoherent || !Presentation.bObjectTableComplete)
	{
		UpdateDyingCreatureActors(Presentation, nullptr);
		return;
	}
	RestingFootprints.Reset();
	CorpseFootprintHolds.BeginFrame();
	// Before the per-object pass: every mesh-variant decision below reads IsHeld.
	RebuildHeldObjects(Ctx);
	const bool bMotionSourceChanged = !(MotionSourceEpoch == Presentation.SourceEpoch);
	if (bMotionSourceChanged)
	{
		for (TPair<uint32, FAcActorMirrorState>& Pair : MirrorState)
		{
			Pair.Value.CharacterMotion.Reset();
		}
		RemoteSmoothers.Reset();
		ServerPathFollowers.Reset();
		ServerPathOffsets.Reset();
		RemoteRunningJumps.Reset();
		LocalPlayerLandingEase.Reset();
	LocalPlayerStickyEase.Reset();
		MotionSourceEpoch = Presentation.SourceEpoch;
	}
	const bool bDomainProfile = AcDomainProfile::IsEnabled();
	double MsRetire = 0.0, MsLoop = 0.0, MsTouch = 0.0, MsMesh = 0.0, MsMove = 0.0,
		MsCollision = 0.0, MsEndFrame = 0.0, MsDespawn = 0.0;
	{
		AcDomainProfile::FScopedMs Scope(bDomainProfile, MsRetire);
		FinalizeActorRetires(Presentation.SourceFrameIndex, false);
	}
	Assets->BeginMirroredSetupMeshResidencyFrame();
	UAcWorldStreamer* WeatherStreamer = Subsystem
		? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	UpdateDyingCreatureActors(Presentation, WeatherStreamer);

	const uint32 Count = static_cast<uint32>(Presentation.Objects.Num());
	TSet<uint32> Seen;
	Seen.Reserve(Count);
	TSet<uint32> GiveTargets;
	GiveTargets.Reserve(Count);
	TSet<uint32> LooseObjects;
	LooseObjects.Reserve(Count);
	// Recoloured objects keep no placed prop (#4292; CanPresentAuthoredFixture).
	TSet<uint32> RecoloredObjects;
	if (Ctx.Frame)
	{
		CollectRecoloredObjects(*Ctx.Frame, RecoloredObjects);
	}

	// A truncated part channel does not clear or partially replace an item's known geometry.
	TMap<uint32, TArray<uint32>> PartSwaps;
	const bool bPartSwapsComplete = !Presentation.bNativeSource ||
		(Ctx.Frame && !(Ctx.Frame->header.flags & AC_FRAME_PART_SWAPS_TRUNCATED));
	if (Presentation.bNativeSource && Ctx.Frame && bPartSwapsComplete)
	{
		const uint32 SwapCount = FMath::Min<uint32>(Ctx.Frame->header.part_swap_count, AC_BRIDGE_MAX_PART_SWAPS);
		for (uint32 Index = 0; Index < SwapCount; ++Index)
		{
			const AcPartSwap& Swap = Ctx.Frame->part_swaps[Index];
			if (Swap.part_index < 256 && (Swap.gfx_did >> 24) == 1)
			{
				TArray<uint32>& Parts = PartSwaps.FindOrAdd(Swap.object_id);
				if (Parts.Num() <= static_cast<int32>(Swap.part_index))
				{
					Parts.SetNumZeroed(Swap.part_index + 1);
				}
				Parts[Swap.part_index] = Swap.gfx_did;
			}
		}
	}
	// A swapped item's mesh is built from the DATs, so it carries the item's texture changes and palette (#8396).
	TMap<uint32, FAcSwappedItemLook> SwappedLooks;
	bool bTextureRemapsComplete = true;
	bool bPalettesComplete = true;
	if (Ctx.Frame && !PartSwaps.IsEmpty())
	{
		AcCollectSwappedItemLooks(*Ctx.Frame, PartSwaps, SwappedLooks, bTextureRemapsComplete, bPalettesComplete);
	}

	// Interpolation tuning read once per tick (not per object). See the CVar declarations above.
	const float MirrorLocInterpSpeed = CVarMirrorLocInterpSpeed.GetValueOnGameThread();
	const float MirrorRotInterpSpeed = CVarMirrorRotInterpSpeed.GetValueOnGameThread();
	const float MirrorSnapStepSq     = FMath::Square(CVarMirrorSnapStepCm.GetValueOnGameThread());
	// ADR 0060 (Original View always Faithful); the retail backend draws its own client's positions.
	const bool bModernRemoteSmoothing = Presentation.bNativeSource &&
		MattekarModernBehaviours::IsModern(FAcRemoteErrorSmoother::BehaviourId, Ctx.World);
	const bool bModernServerPath = Presentation.bNativeSource &&
		MattekarModernBehaviours::IsModern(FAcServerPathFollower::BehaviourId, Ctx.World);
	// #7283: the live crowd tuning (ac.Crowd.*, ac.CrowdMenu).
	const FAcServerPathTuning ServerPathTuning = AcCrowdTuning::GetServerPath();
	AcCrowdTuning::PushToNativeWorker();
	UpdateServerPathFollowers(Ctx.World, bModernServerPath, ServerPathTuning);
	const FAcNativeOriginalViewFrame* LandingInputs = Presentation.bNativeSource && Ctx.Reader &&
		MattekarModernBehaviours::IsModern(FAcRemoteRunningJump::BehaviourId, Ctx.World)
		? Ctx.Reader->ReadNativePresentation(Presentation.SourceFrameIndex) : nullptr;
	if (!LandingInputs)
	{
		RemoteRunningJumps.Reset();
	}
	const bool bModernLandingEase = Presentation.bNativeSource &&
		MattekarModernBehaviours::IsModern(FAcLandingEase::BehaviourId, Ctx.World);
	const bool bModernStickyEase = Presentation.bNativeSource &&
		MattekarModernBehaviours::IsModern(FAcStickyEase::BehaviourId, Ctx.World);

	// Cold-stream profiler (shares the streamer's ac.stream.Profile CVar through its accessor). The
	// whole object loop is timed with its LoadObject delta: on a cold-entry tick nearly every object is
	// just-spawned, so the loop cost is essentially the spawn cost -- and it is logged as a
	// "[stream-prof] mirror" line alongside the streamer's per-system line.
	const bool bProfile = AcWorldStreamerPrivate::StreamProfileEnabled();
	const double ProfT0 = bProfile ? FPlatformTime::Seconds() : 0.0;
	const double ProfL0 = bProfile ? Assets->ProfLoadSeconds : 0.0;
	const int32  ProfC0 = bProfile ? Assets->ProfLoadCount : 0;
	int32 MirrorSpawns = 0;

	// Frame budget (ADR 0014 P1): defer spawning NEW mirror actors once this tick's budget is spent, so
	// a dense scene (or the burst of objects a teleport/boundary-cross brings into view) streams in over
	// frames instead of one hitch. Shares the streamer's ac.stream.BudgetMs through its accessor. The player
	// object is exempt (it gates the portal-space release); the floor (>=1 spawn/tick) guarantees fill
	// progresses. A deferred object stays in Seen (added below) so it is NOT despawned, and retries next
	// tick. 0 = unbounded (pre-P1 behavior). Existing objects still update every tick regardless.
	// NOTE (deliberate): the clock starts at the loop top, so it INCLUDES this tick's existing-object
	// update work -- unlike the streamer's per-loop clocks that time only spawns. That is intended: the
	// mirror interleaves spawn and update in one loop, so the budget caps total per-tick mirror cost
	// (update + spawn) rather than spawn alone. The floor still guarantees >=1 new spawn/tick, so a
	// dense steady-state scene whose updates alone exceed the budget still converges (bounded objects).
	// While a loading hold covers the world the budget follows the Frame Rate Limit (#4480).
	const double MirrorBudgetSec = AcHoldPacing::ScaleSeconds(
		FMath::Max(0.0f, AcWorldStreamerPrivate::StreamBudgetMs()) / 1000.0,
		TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	const double MirrorBudgetStart = FPlatformTime::Seconds();

	// Portal-space readiness (ADR 0014 P2c): collect the landblocks that still have an unspawned
	// published object this tick (mesh/anims loading, or budget-deferred), swapped into
	// LandblocksWithPendingObjects at the end so the teleport gate can hold portal-space until the
	// destination's objects are all on screen (see AreObjectsInLandblockRealized).
	TSet<uint32> PendingLandblocks;

	const bool bStartingCoveringHold = TeleportGate && TeleportGate->WillBeginCoveringHoldThisTick(Ctx);
	const double LoopStart = bDomainProfile ? FPlatformTime::Seconds() : 0.0;
	FObjectTickPass Pass{
		.Ctx = Ctx,
		.Presentation = Presentation,
		.WeatherStreamer = WeatherStreamer,
		.Dt = Dt,
		.bDomainProfile = bDomainProfile,
		.MirrorLocInterpSpeed = MirrorLocInterpSpeed,
		.MirrorRotInterpSpeed = MirrorRotInterpSpeed,
		.MirrorSnapStepSq = MirrorSnapStepSq,
		.bModernRemoteSmoothing = bModernRemoteSmoothing,
		.bModernServerPath = bModernServerPath,
		.ServerPathTuning = ServerPathTuning,
		.ServerPathNowSeconds = FPlatformTime::Seconds(),
		.LandingInputs = LandingInputs,
		.bModernLandingEase = bModernLandingEase,
		.bModernStickyEase = bModernStickyEase,
		.MirrorBudgetSec = MirrorBudgetSec,
		.MirrorBudgetStart = MirrorBudgetStart,
		.bDeferNewSpawns = bStartingCoveringHold,
		.Seen = Seen,
		.GiveTargets = GiveTargets,
		.LooseObjects = LooseObjects,
		.PendingLandblocks = PendingLandblocks,
		.RecoloredObjects = RecoloredObjects,
		.PartSwaps = PartSwaps,
		.bPartSwapsComplete = bPartSwapsComplete,
		.SwappedLooks = SwappedLooks,
		.bTextureRemapsComplete = bTextureRemapsComplete,
		.bPalettesComplete = bPalettesComplete,
		.PortalDatGeneration = Presentation.bNativeSource ?
			AcCore::GetDatOverlayGeneration(AcCore::EDatOverlayFile::Portal) : 0,
		.MirrorSpawns = MirrorSpawns,
		.MsTouch = MsTouch,
		.MsMesh = MsMesh,
		.MsMove = MsMove,
		.MsCollision = MsCollision,
	};
	for (uint32 i = 0; i < Count; ++i)
	{
		TickMirroredObject(Presentation.Objects[i], Pass);
	}
	// Before the corpse handoff, so what this releases the handoff can still hide.
	HideObjectsInUnseenRooms(Presentation, WeatherStreamer);
	for (const TPair<uint32, uint32>& Handoff : Presentation.HiddenCorpses)
	{
		if (AActor* Actor = FindMirroredActor(Handoff.Key);
			Actor && !Actor->IsHidden() && IsCorpseHeldForDeath(Presentation, Handoff.Key))
		{
			Actor->SetActorHiddenInGame(true);
			CorpsesHiddenForDeath.Add(Actor);
		}
	}

	// Publish this tick's unspawned-object landblocks for the teleport gate (ADR 0014 P2c): a landblock
	// drops out of the set the tick all its objects are realized, so AreObjectsInLandblockRealized turns
	// true and the portal can release once terrain/scenery AND objects are ready. Only recomputed on
	// in-world ticks (the !bInWorld early return above skips it), so it freezes at its last value out of
	// world -- benign: OnBridgeLost clears it on teardown/char-select, and portal-space transitions are
	// in-world (both this domain and the teleport gate tick then), so the gate never reads a stale set.
	if (bDomainProfile) { MsLoop = (FPlatformTime::Seconds() - LoopStart) * 1000.0; }
	{
		AcDomainProfile::FScopedMs Scope(bDomainProfile, MsEndFrame);
		Assets->EndMirroredSetupMeshResidencyFrame();
	}
	LandblocksWithPendingObjects = MoveTemp(PendingLandblocks);
	InventoryGiveTargets = MoveTemp(GiveTargets);
	LooseWorldObjects = MoveTemp(LooseObjects);

	// Cold-stream profiler: log the object-mirror's spawn cost for this tick (load vs total). Only when
	// something spawned, so it lines up with the streamer's per-system line during the cold-entry burst.
	if (bProfile && MirrorSpawns > 0)
	{
		const double SpawnMs = (FPlatformTime::Seconds() - ProfT0) * 1000.0;
		const double LoadMs = (Assets->ProfLoadSeconds - ProfL0) * 1000.0;
		UE_LOG(LogAcObjectMirror, Log,
			TEXT("[stream-prof] mirror %d spawned of %u objects in %.1fms (load %.1fms/%d)"),
			MirrorSpawns, Count, SpawnMs, LoadMs, Assets->ProfLoadCount - ProfC0);
	}

	// Despawn mirrored actors whose objects are no longer present.
	{
		AcDomainProfile::FScopedMs Scope(bDomainProfile, MsDespawn);
		const bool bCovered = bStartingCoveringHold || (TeleportGate && TeleportGate->HidesWorld());
		DespawnUnseenMirroredActors(Seen, WeatherStreamer, Presentation.SourceFrameIndex, bCovered,
			bStartingCoveringHold, TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0);
	}
	if (AcMotionCapture::IsDebugDrawing() && Ctx.World)
	{
		AcMotionCapture::DrawMotionDebug(*Ctx.World, *this);
	}
	if (bDomainProfile)
	{
		UE_LOG(LogAcObjectMirror, Log,
			TEXT("[mirror-prof] objects %u actors %d | retire %.3f | loop %.3f (touch %.3f mesh %.3f move %.3f collision %.3f) | endframe %.3f | despawn %.3f"),
			Count, Actors.Num(), MsRetire, MsLoop, MsTouch, MsMesh, MsMove, MsCollision,
			MsEndFrame, MsDespawn);
	}
}

void UAcObjectMirror::RestoreCorpseVisibility()
{
	for (const TWeakObjectPtr<AActor>& Corpse : CorpsesHiddenForDeath)
	{
		if (AActor* Actor = Corpse.Get())
		{
			Actor->SetActorHiddenInGame(false);
		}
	}
	CorpsesHiddenForDeath.Reset();
}

void UAcObjectMirror::UpdateDyingCreatureActors(const FAcCoherentPresentationFrameV1& Presentation,
	UAcWorldStreamer* WeatherStreamer)
{
	TArray<uint32> Ended;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Body : DyingCreatureActors)
	{
		if (!Presentation.DyingCreatures.Contains(Body.Key))
		{
			Ended.Add(Body.Key);
		}
	}
	for (uint32 Id : Ended)
	{
		BeginActorRetire(Id, Presentation.SourceFrameIndex);
	}
	for (const TPair<uint32, FAcAnimatedObjectPresentationFrameV1>& Body : Presentation.DyingCreatures)
	{
		// Transfer a realized visual out of the live actor index. The death pose keeps its existing
		// meshes and animation binding, with no mirror physics, picking or attachment updates.
		if (AActor* Actor = FindMirroredActor(Body.Key); Actor && Actor->IsA<ASkeletalMeshActor>())
		{
			DyingCreatureActors.Add(Body.Key, Actor);
			Actors.Remove(Body.Key);
			ForgetRemoteDrawing(Body.Key);
			RemoteSmoothers.Remove(Body.Key);
			RemoteRunningJumps.Remove(Body.Key);
			Actor->SetActorEnableCollision(false);
			if (WeatherStreamer)
			{
				WeatherStreamer->ReleaseSurfaceWeatherInstance(Body.Key);
			}
		}
		if (AActor* Actor = FindDyingCreatureActor(Body.Key))
		{
			const AcObject& Object = Body.Value.Object;
			Actor->SetActorTransform(AcUtil::PlacementWorldTransform(Object.cell_id >> 16, {0, 0,
				FVector(Object.origin.x, Object.origin.y, Object.origin.z),
				FQuat(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w).GetNormalized(), Object.scale},
				GetWorld()->OriginLocation), false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
}

void UAcObjectMirror::DespawnUnseenMirroredActors(const TSet<uint32>& Seen, UAcWorldStreamer* WeatherStreamer,
	uint64 SourceFrameIndex, bool bCovered, bool bStartingCoveringHold, double HoldBudgetScale)
{
	TArray<uint32> DespawnObjectIds;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Actors)
	{
		if (!Seen.Contains(Pair.Key))
		{
			DespawnObjectIds.Add(Pair.Key);
		}
	}
	DeferredDespawnObjectIds.Reset();
	DeferredDespawnSourceFrameIndex = SourceFrameIndex;
	if (DespawnObjectIds.IsEmpty())
	{
		return;
	}
	// On Tick 0 of a covering teleport hold, defer unseen actor despawns until the portal tunnel covers the view (#9947).
	// If cover does not engage, TeleportGate::ClearDeparturesOnceVisible flushes DeferredDespawnObjectIds before rendering.
	if (bStartingCoveringHold)
	{
		DeferredDespawnObjectIds = MoveTemp(DespawnObjectIds);
		return;
	}
	const double Deadline = bCovered
		? FPlatformTime::Seconds() + AcHoldPacing::ScaleSeconds(0.004, HoldBudgetScale)
		: 0.0;
	int32 Retired = 0;
	for (int32 Index = 0; Index < DespawnObjectIds.Num(); ++Index)
	{
		if (bCovered && AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			Deadline, FPlatformTime::Seconds(), Retired))
		{
			DeferredDespawnObjectIds.Reserve(DespawnObjectIds.Num() - Index);
			for (int32 Rest = Index; Rest < DespawnObjectIds.Num(); ++Rest)
			{
				DeferredDespawnObjectIds.Add(DespawnObjectIds[Rest]);
			}
			break;
		}
		const uint32 ObjectId = DespawnObjectIds[Index];
		ForgetRemoteDrawing(ObjectId);
		if (WeatherStreamer) { WeatherStreamer->ReleaseSurfaceWeatherInstance(ObjectId); }
		BeginActorRetire(ObjectId, SourceFrameIndex);
		++Retired;
	}
}

void UAcObjectMirror::FlushDeferredDespawns()
{
	if (DeferredDespawnObjectIds.IsEmpty())
	{
		return;
	}
	UAcWorldStreamer* WeatherStreamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	TArray<uint32> Pending = MoveTemp(DeferredDespawnObjectIds);
	DeferredDespawnObjectIds.Reset();
	for (const uint32 ObjectId : Pending)
	{
		ForgetRemoteDrawing(ObjectId);
		if (WeatherStreamer) { WeatherStreamer->ReleaseSurfaceWeatherInstance(ObjectId); }
		BeginActorRetire(ObjectId, DeferredDespawnSourceFrameIndex);
	}
}

void UAcObjectMirror::CountMirroredActorKinds(
	int32& OutRealMeshes, int32& OutSkeletalActors, int32& OutPlaceholderCubes) const
{
	OutRealMeshes = 0;
	OutSkeletalActors = 0;
	OutPlaceholderCubes = 0;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& P : Actors)
	{
		AActor* Actor = P.Value.Get();
		if (Cast<ASkeletalMeshActor>(Actor))
		{
			// Animated setups mirror as skeletal-mesh actors -- count them apart from static
			// "real meshes" so they aren't misreported as placeholder cubes (they have no
			// StaticMeshComponent, so the static check below would otherwise bucket them as cubes).
			++OutSkeletalActors;
		}
		else if (const AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Actor))
		{
			const UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent();
			const UStaticMesh* AppliedMesh = SMC ? SMC->GetStaticMesh() : nullptr;
			// A pending anchor (anchor-first, ADR 0014 P2b amendment) has a NULL mesh until its async
			// load lands, and a Setup that is empty by design (issue #1532) keeps one -- neither is a
			// real mesh nor a placeholder cube, so count only the cube itself as a placeholder.
			if (AppliedMesh == CubeMesh)
			{
				++OutPlaceholderCubes;
			}
			else if (AppliedMesh != nullptr)
			{
				++OutRealMeshes;
			}
		}
	}
}

void UAcObjectMirror::CountMirroredActorMobility(int32& OutStaticActors, int32& OutMovableActors) const
{
	OutStaticActors = 0;
	OutMovableActors = 0;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Actors)
	{
		const AActor* Actor = Pair.Value.Get();
		const USceneComponent* Root = Actor ? Actor->GetRootComponent() : nullptr;
		if (Root == nullptr)
		{
			continue;
		}
		if (Root->Mobility == EComponentMobility::Static)
		{
			++OutStaticActors;
		}
		else if (Root->Mobility == EComponentMobility::Movable)
		{
			++OutMovableActors;
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorStaticMeshRefreshPolicyTest,
	"Mattekar.Rendition.P2.ObjectMirrorStaticMeshRefreshPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorStaticMeshRefreshPolicyTest::RunTest(const FString&)
{
	TestFalse(TEXT("unchanged generation and placement avoids a hot-loop resolve"),
		ShouldResolveStaticMesh(7, 7, 0, 0));
	TestTrue(TEXT("committed generation change resolves the resident mesh"),
		ShouldResolveStaticMesh(7, 8, 0, 0));
	// Issue #1515: an equip/drop changes the wield placement variant and must re-resolve the mesh even
	// when the shared cache generation is unchanged; a stable placement must not.
	TestTrue(TEXT("wield placement change re-resolves at a stable generation"),
		ShouldResolveStaticMesh(7, 7, 0, 3));
	TestFalse(TEXT("stable placement at a stable generation avoids a re-resolve"),
		ShouldResolveStaticMesh(7, 7, 3, 3));

	// The wield-variant mapping (issue #1515): an object's self-placements (wield/hold 1-8, 52) each
	// select a baked mesh variant at placement_id + 1 whether or not it is held (variant 0 stays the
	// canonical mesh); Resting (101) renders from the canonical mesh.
	TestFalse(TEXT("Resting placement is canonical"),
		UAcObjectMirror::WieldPlacementVariant(101, true).IsSet());
	for (uint32 Placement : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 52u})
	{
		for (const bool bHeld : {false, true})
		{
			const TOptional<uint32> Variant = UAcObjectMirror::WieldPlacementVariant(Placement, bHeld);
			TestTrue(FString::Printf(TEXT("placement %u selects a variant"), Placement), Variant.IsSet());
			TestEqual(TEXT("the variant is placement_id + 1"), Variant.Get(0), Placement + 1);
		}
	}
	// Default (0) is also what unheld world scenery reads, so only a held object takes its variant.
	TestEqual(TEXT("held Default selects variant 1"),
		UAcObjectMirror::WieldPlacementVariant(0, true).Get(0), 1u);
	TestFalse(TEXT("unheld Default stays canonical"),
		UAcObjectMirror::WieldPlacementVariant(0, false).IsSet());
	TestTrue(TEXT("picking up a Default item re-resolves its mesh"),
		ShouldResolveStaticMesh(7, 7, UAcObjectMirror::WieldPlacementVariant(0, false).Get(0),
			UAcObjectMirror::WieldPlacementVariant(0, true).Get(0)));
	UStaticMesh* Current = NewObject<UStaticMesh>();
	UStaticMesh* Replacement = NewObject<UStaticMesh>();
	TestFalse(TEXT("matching mesh and identity avoid a redundant presentation apply"),
		ShouldApplyResolvedStaticMesh(Current, Current, nullptr, TEXT("candidate-a"), TEXT("candidate-a")));
	TestTrue(TEXT("candidate identity change reapplies even when the object pointer is stable"),
		ShouldApplyResolvedStaticMesh(Current, Current, nullptr, TEXT("candidate-a"), TEXT("candidate-b")));
	TestTrue(TEXT("mesh pointer change reapplies even when the candidate identity is stable"),
		ShouldApplyResolvedStaticMesh(Current, Replacement, nullptr, TEXT("candidate-a"), TEXT("candidate-a")));
	AcObject Sign{};
	Sign.setup_id = 0x02000B8E;
	Sign.flags = AC_OBJ_STATIC_PLACEMENT;
	TestTrue(TEXT("stationary estate sign at native Default placement admits its visual"),
		CanPresentAuthoredFixture(Sign, false, false, false));
	TestFalse(TEXT("pending sign mesh retains the async admission guard"),
		CanPresentAuthoredFixture(Sign, false, true, false));
	TestFalse(TEXT("a held Default sign is posed, so it remains guarded"),
		CanPresentAuthoredFixture(Sign, true, false, false));
	Sign.placement_id = 1;
	TestFalse(TEXT("held sign pose remains guarded"), CanPresentAuthoredFixture(Sign, false, false, false));
	Sign.setup_id = 0x020001D4;
	Sign.placement_id = 0;
	TestFalse(TEXT("a held Default item remains guarded"), CanPresentAuthoredFixture(Sign, true, false, false));
	TestTrue(TEXT("an unheld Default item shows its canonical mesh, so it is admitted"),
		CanPresentAuthoredFixture(Sign, false, false, false));
	Sign.placement_id = 101;
	TestTrue(TEXT("ordinary resting props remain admitted"), CanPresentAuthoredFixture(Sign, false, false, false));

	// #4292: a recoloured object (a potion, a gromnie eye) keeps no placed prop, which would paint it one colour,
	// unless its role explicitly admits its uniform server remap (e.g. Chorizite Pillar's single green crystal texture).
	TestFalse(TEXT("a recoloured resting item is not admitted"), CanPresentAuthoredFixture(Sign, false, false, true));
	AcObject Pillar{};
	Pillar.setup_id = 0x02000B83;
	TestTrue(TEXT("a role admitting its uniform server remap presents when recoloured"),
		CanPresentAuthoredFixture(Pillar, false, false, true));
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(Frame.Get(), sizeof(AcBridgeFrame));
	Frame->header.override_count = 1;
	Frame->overrides[0].object_id = 0x80000001; // a texture change
	Frame->header.pal_shift_count = 2;
	Frame->pal_shifts[0].object_id = 0x80000002; // a palette shift, on two parts
	Frame->pal_shifts[1].object_id = 0x80000002;
	TSet<uint32> Recolored;
	CollectRecoloredObjects(*Frame, Recolored);
	TestTrue(TEXT("a texture change recolours its object"), Recolored.Contains(0x80000001));
	TestTrue(TEXT("a palette shift recolours its object"), Recolored.Contains(0x80000002));
	TestFalse(TEXT("an object with neither keeps its colours"), Recolored.Contains(0x80000003));
	uint32 RecoloredSetupId = 0;
	AcObject Potion{};
	Potion.setup_id = 0x020000AB;
	TestFalse(TEXT("an object never seen recoloured is not"), LatchRecolor(RecoloredSetupId, Potion, false));
	TestTrue(TEXT("a recoloured object is"), LatchRecolor(RecoloredSetupId, Potion, true));
	TestTrue(TEXT("a crowded frame that drops its entries keeps the recolour"),
		LatchRecolor(RecoloredSetupId, Potion, false));
	Potion.setup_id = 0x020000AA;
	TestFalse(TEXT("a new Setup starts unrecoloured"), LatchRecolor(RecoloredSetupId, Potion, false));

	// Live palette hue shift for recoloured baked props (e.g. Virindi caches, chunk 7 [1792..2048)).
	Frame->header.palette_count = 2;
	Frame->palettes[0].num_colors = 2048;
	Frame->palettes[1].num_colors = 2048;
	for (uint32 ColorIndex = 1792; ColorIndex < 2048; ++ColorIndex)
	{
		Frame->palettes[0].colors[ColorIndex] = 0xFF385A38u; // forest green (~120 deg)
		Frame->palettes[1].colors[ColorIndex] = 0xFF5A3431u; // crimson (~4 deg)
	}
	Frame->pal_shifts[0].palette_index = 0;
	Frame->pal_shifts[1].object_id = 0x80000004;
	Frame->pal_shifts[1].palette_index = 1;
	float CosA = 0.0f, SinA = 0.0f, CosB = 0.0f, SinB = 0.0f;
	TestFalse(TEXT("unshifted object reports no palette hue shift"),
		ResolvePaletteHueShift(*Frame, 0x80000003, 265.2f, 0.41f, 1792u, CosA, SinA));
	TestTrue(TEXT("green palette shift resolves"),
		ResolvePaletteHueShift(*Frame, 0x80000002, 265.2f, 0.41f, 1792u, CosA, SinA));
	TestTrue(TEXT("crimson palette shift resolves"),
		ResolvePaletteHueShift(*Frame, 0x80000004, 265.2f, 0.41f, 1792u, CosB, SinB));
	TestTrue(TEXT("distinct palettes produce distinct hue rotations"),
		FMath::Abs(CosA - CosB) > 0.5f || FMath::Abs(SinA - SinB) > 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorHeldObjectsTest,
	"Mattekar.Rendition.P2.ObjectMirrorHeldObjects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorHeldObjectsTest::RunTest(const FString&)
{
	UAcObjectMirror* Mirror = NewObject<UAcObjectMirror>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(Frame.Get(), sizeof(AcBridgeFrame));
	Frame->header.frame_index = 50;
	TUniquePtr<AcAttachmentFrame> Attachments = MakeUnique<AcAttachmentFrame>();
	FMemory::Memzero(Attachments.Get(), sizeof(AcAttachmentFrame));
	Attachments->frame_index = 50;
	Attachments->count = 1;
	Attachments->records[0].object_id = 0x80000010; // a wielded buckler
	Attachments->records[0].parent_id = 0x50000001; // its wielder
	FAcFrameContextV2 Ctx;
	Ctx.Frame = Frame.Get();
	Ctx.Attachments = Attachments.Get();

	Mirror->RebuildHeldObjects(Ctx);
	TestTrue(TEXT("an attachment child is held"), Mirror->IsHeld(0x80000010));
	TestFalse(TEXT("the parent is not held"), Mirror->IsHeld(0x50000001));
	TestFalse(TEXT("an unattached object (a tavern sign) is not held"), Mirror->IsHeld(0x70000020));
	TestEqual(TEXT("a held item names its holder"), Mirror->GetHolder(0x80000010), 0x50000001u);
	TestEqual(TEXT("an unattached object has none"), Mirror->GetHolder(0x70000020), 0u);

	// The camera's fade of the wielder takes what it holds along.
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();
	Effects->Mirror = Mirror;
	Effects->SetCameraDissolve(0x50000001, 0.5f);
	TestEqual(TEXT("a held item fades with its holder"), Effects->CombinedDissolve(0x80000010), 0.5f);
	Effects->SetCameraDissolve(0x50000001, 0.0f);
	TestEqual(TEXT("and comes back with it"), Effects->CombinedDissolve(0x80000010), 0.0f);
	Effects->SetCameraDissolve(0x50000001, 0.9f);

	// A truncated record set keeps last tick's holders rather than flip them to canonical.
	Frame->header.frame_index = Attachments->frame_index = 51;
	Attachments->count = 0;
	Attachments->flags = AC_ATTACHMENT_TRUNCATED;
	Mirror->RebuildHeldObjects(Ctx);
	TestTrue(TEXT("a truncated frame keeps the prior holder"), Mirror->IsHeld(0x80000010));

	// A complete frame without the record is a drop: the item returns to its canonical mesh.
	Frame->header.frame_index = Attachments->frame_index = 52;
	Attachments->flags = 0;
	Mirror->RebuildHeldObjects(Ctx);
	TestFalse(TEXT("a dropped item is no longer held"), Mirror->IsHeld(0x80000010));
	Effects->SetCameraDissolve(0x50000001, 0.9f);
	TestEqual(TEXT("an item dropped during the fade is solid again"), Effects->CombinedDissolve(0x80000010), 0.0f);
	TestEqual(TEXT("while its holder stays faded"), Effects->CombinedDissolve(0x50000001), 0.9f);

	// Records from another publish never pair with this frame.
	Attachments->count = 1;
	Attachments->frame_index = 53;
	Mirror->RebuildHeldObjects(Ctx);
	TestFalse(TEXT("an unpaired attachment frame holds nothing"), Mirror->IsHeld(0x80000010));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcObjectMirrorRetireFencePolicyTest,
	"Mattekar.Rendition.P1.ObjectMirrorRetireFencePolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcObjectMirrorRetireFencePolicyTest::RunTest(const FString&)
{
	const uint8 Character =
		static_cast<uint8>(EAcActorRetireOwnerV1::CharacterPresentation);
	const uint8 Effects = static_cast<uint8>(EAcActorRetireOwnerV1::Effects);
	TestFalse(TEXT("one dependent acknowledgement retains the host"),
		ShouldFinalizeActorRetire(Character | Effects, Character, 10, 11, false));
	TestTrue(TEXT("all dependent acknowledgements release the host"),
		ShouldFinalizeActorRetire(
			Character | Effects, Character | Effects, 10, 11, false));
	TestFalse(TEXT("the bounded grace window retains an unacknowledged host"),
		ShouldFinalizeActorRetire(Character | Effects, 0, 10, 14, false));
	TestTrue(TEXT("the bounded timeout fails closed"),
		ShouldFinalizeActorRetire(Character | Effects, 0, 10, 15, false));
	TestTrue(TEXT("bridge teardown force-finalizes after domain revocation"),
		ShouldFinalizeActorRetire(Character | Effects, 0, 10, 10, true));
	TestTrue(TEXT("an ownerless static host retires immediately"),
		ShouldFinalizeActorRetire(0, 0, 10, 10, false));
	return true;
}

#endif

void UAcObjectMirror::UpdateServerPathFollowers(UWorld* World, bool bEnabled, const FAcServerPathTuning& Tuning)
{
	AcNativeServerPath::SetEnabled(bEnabled);
	if (!bEnabled)
	{
		ServerPathFollowers.Reset();
		ServerPathOffsets.Reset();
		return;
	}
	// The followers hold positions in the current world frame: a world-origin rebase moves every actor but not them.
	const FIntVector WorldOrigin = World ? World->OriginLocation : FIntVector::ZeroValue;
	if (WorldOrigin != ServerPathWorldOrigin)
	{
		ServerPathWorldOrigin = WorldOrigin;
		ServerPathFollowers.Reset();
		ServerPathOffsets.Reset();
	}
	// How each followed creature was drawn last frame, for the worker's presentation locomotion clip.
	{
		const double NowSeconds = FPlatformTime::Seconds();
		TArray<FAcNativeDrawnMotion> Motions;
		Motions.Reserve(ServerPathFollowers.Num());
		for (const TPair<uint32, FAcServerPathFollower>& Entry : ServerPathFollowers)
		{
			if (const TOptional<FAcServerPathDrawnMotion> Motion = Entry.Value.GetDrawnMotion(NowSeconds,
				Tuning.DrawnWindowSeconds))
			{
				Motions.Add({Entry.Key, static_cast<float>(Motion->Forward / 100.0), static_cast<float>(Motion->Side / 100.0),
					static_cast<float>(Motion->TurnRate)});
			}
		}
		AcNativeServerPath::SetDrawnMotions(MoveTemp(Motions));
	}
	TSet<uint32> Published;
	for (const FAcNativeServerSample& Sample : AcNativeServerPath::CopySamples())
	{
		Published.Add(Sample.ObjectId);
		// The same AC->UE rotation convention as the mirror's own placements (AcObjectMirrorObjectTick).
		const FQuat Rotation(Sample.Rotation.X, -Sample.Rotation.Y, Sample.Rotation.Z, -Sample.Rotation.W);
		FAcServerPathFollower& Follower = ServerPathFollowers.FindOrAdd(Sample.ObjectId);
		// The target it is stuck to, else the last one: a creature the server went quiet on runs after it (#7283).
		const uint32 TargetId = Sample.StickyTargetId ? Sample.StickyTargetId : Follower.GetRecentTargetId();
		TOptional<FVector> TargetLocation;
		if (TargetId)
		{
			if (const TWeakObjectPtr<AActor>* Target = Actors.Find(TargetId))
			{
				if (const AActor* TargetActor = Target->Get())
				{
					TargetLocation = TargetActor->GetActorLocation(); // as drawn last frame
				}
			}
		}
		Follower.SetSticky(Sample.StickyTargetId != 0, TargetLocation, Sample.StickyTargetId);
		Follower.Observe(AcUtil::AcWorldToUe(Sample.Position, World), Rotation, Sample.Count,
			Sample.ArrivalSeconds, Tuning);
	}
	// A creature no longer published (gone, out of range) drops its path. One the server has simply not moved keeps
	// it: a creature attacking from where it stands gets no positions for as long as the fight lasts, and dropping
	// its path slid it to the client's simulation.
	for (auto It = ServerPathFollowers.CreateIterator(); It; ++It)
	{
		if (!Published.Contains(It.Key()))
		{
			ServerPathOffsets.Remove(It.Key());
			It.RemoveCurrent();
		}
	}
}
