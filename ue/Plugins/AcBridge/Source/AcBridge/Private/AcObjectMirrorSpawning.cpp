// ============================================================================
// AcObjectMirror actor spawning (issue #524 responsibility split)
// ============================================================================

#include "AcObjectMirror.h"
#include "AcRigShadowDomain.h"
#include "AcServerObjectOwner.h"
#include "AcHoltburgCommonPropComponent.h"
#include "AcTownNetworkScrolls.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCore/AcCreateObject.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcAssetLibraryUtilities.h"

#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"

#include "AcBridgeLog.h"

AActor* UAcObjectMirror::SpawnPreWorldPreviewActor(
	uint32 SetupId, const FTransform& InitialTransform, TOptional<uint32> HeldPlacementId)
{
	// The pre-world preview (character creation) has NO per-tick mirror reconcile to assign/bind a
	// late-arriving mesh, so anchor-first does not apply here. Pass bAllowPendingAnchor=false so a
	// still-loading mesh returns null WITHOUT allocating an anchor (rather than spawning one this
	// frame that we destroy and re-spawn the next) -- the preview caller's retry re-attempts once the
	// mesh is resident. A null return with bMeshPending is the gate-on-resident path; otherwise it is a
	// genuine spawn (resident mesh, or the visible static placeholder for an absent one).
	bool bMeshPending = false;
	// Pre-world preview: a character on the creation screen, with no live placement_id. The default is Resting
	// (101) -- a non-self-placement that WieldPlacementVariant maps to the canonical mesh -- so a static
	// fallback preview does not resolve the Default (0) wield variant (issue #1515). An item in the figure's hand
	// says so itself: no attachment record does, and a Training Stick, held by its Default, would lie at rest in it.
	static constexpr uint32 RestingPlacement = 101u;
	AActor* Actor = SpawnSkeletal(0u, SetupId, HeldPlacementId.Get(RestingPlacement), InitialTransform, false, &bMeshPending,
		/*bAllowPendingAnchor=*/false, HeldPlacementId.IsSet());
	if (bMeshPending)
	{
		if (Actor) { Actor->Destroy(); } // defensive: no anchor is allocated when bAllowPendingAnchor is false
		return nullptr;
	}
	return Actor;
}

bool UAcCharacterPresentationDomain::ApplyPreviewComposition(
	AActor* Actor, uint32 SetupId,
	const TArray<AcPartSwap>& PartSwaps,
	const TArray<AcTextureOverride>& TextureOverrides,
	const TArray<AcPalShift>& PaletteShifts,
	const TArray<AcPalette>& Palettes,
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges, uint32 WeenieClassId,
	bool bCharacter, TOptional<uint32> HeldPlacementId)
{
	if (Actor == nullptr ||
		PartSwaps.Num() >
			static_cast<int32>(AC_BRIDGE_MAX_PART_SWAPS) ||
		TextureOverrides.Num() >
			static_cast<int32>(AC_BRIDGE_MAX_OVERRIDES) ||
		PaletteShifts.Num() >
			static_cast<int32>(AC_BRIDGE_MAX_PAL_SHIFTS) ||
		Palettes.Num() >
			static_cast<int32>(AC_BRIDGE_MAX_PALETTES))
	{
		return false;
	}
	// A static item (#8701: an item in a pack as the examine preview's stand-in) takes the world's static item recolor.
	// Any other non-rig actor is a terminal placeholder with no character parts to compose. Runtime skeletal
	// previews use the same idle cache key installed by SpawnPreWorldPreviewActor.
	const AStaticMeshActor* StaticActor = Cast<AStaticMeshActor>(Actor);
	UStaticMeshComponent* StaticComponent = StaticActor ? StaticActor->GetStaticMeshComponent() : nullptr;
	if (Cast<ASkeletalMeshActor>(Actor) == nullptr && StaticComponent == nullptr) { return true; }
	TUniquePtr<AcBridgeFrame> Frame =
		MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(Frame.Get(), sizeof(AcBridgeFrame));
	Frame->header.override_count =
		static_cast<uint32>(TextureOverrides.Num());
	Frame->header.part_swap_count =
		static_cast<uint32>(PartSwaps.Num());
	Frame->header.pal_shift_count =
		static_cast<uint32>(PaletteShifts.Num());
	Frame->header.palette_count =
		static_cast<uint32>(Palettes.Num());
	if (!TextureOverrides.IsEmpty())
	{
		FMemory::Memcpy(
			Frame->overrides, TextureOverrides.GetData(),
			TextureOverrides.Num() * sizeof(AcTextureOverride));
	}
	if (!PartSwaps.IsEmpty())
	{
		FMemory::Memcpy(
			Frame->part_swaps, PartSwaps.GetData(),
			PartSwaps.Num() * sizeof(AcPartSwap));
	}
	if (!PaletteShifts.IsEmpty())
	{
		FMemory::Memcpy(
			Frame->pal_shifts, PaletteShifts.GetData(),
			PaletteShifts.Num() * sizeof(AcPalShift));
	}
	if (!Palettes.IsEmpty())
	{
		FMemory::Memcpy(
			Frame->palettes, Palettes.GetData(),
			Palettes.Num() * sizeof(AcPalette));
	}

	TArray<int32> SwapIndices;
	TArray<int32> OverrideIndices;
	TArray<int32> ShiftIndices;
	for (int32 Index = 0; Index < PartSwaps.Num(); ++Index)
	{
		SwapIndices.Add(Index);
	}
	for (int32 Index = 0; Index < TextureOverrides.Num(); ++Index)
	{
		OverrideIndices.Add(Index);
	}
	for (int32 Index = 0; Index < PaletteShifts.Num(); ++Index)
	{
		ShiftIndices.Add(Index);
	}
	TArray<uint32> PaletteHashes;
	PaletteHashes.Reserve(Palettes.Num());
	for (const AcPalette& Palette : Palettes)
	{
		const uint32 ColorCount = FMath::Min<uint32>(
			Palette.num_colors, AC_PALETTE_MAX_COLORS);
		PaletteHashes.Add(FCrc::MemCrc32(
			Palette.colors,
			ColorCount * sizeof(uint32), Palette.base_did));
	}
	// False keeps the preview generation pending while follower/texture assets load.
	const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Actor);
	if (SkeletalActor == nullptr)
	{
		return ApplyStaticPreviewRecolor(*StaticComponent, SetupId, *Frame, OverrideIndices, ShiftIndices, PaletteHashes, WeenieClassId,
			HeldPlacementId);
	}
	USkeletalMeshComponent* Rig = SkeletalActor->GetSkeletalMeshComponent();
	if (bCharacter && Rig && !PresentPreviewBody(*Rig, SetupId, *Frame, PartTextureChanges))
	{
		return false;
	}
	return ApplyRuntimeRigComposition(Actor, SetupId, RuntimeSkeletalMotionKey,
		&SwapIndices, &OverrideIndices, &ShiftIndices, Frame.Get(), PaletteHashes, PartTextureChanges);
}

AActor* UAcObjectMirror::SpawnPlaceholder(uint32 ObjectId, uint32 SetupId, uint32 PlacementId,
	const FTransform& InitialTransform, bool bStaticPlacement, bool* bOutMeshPending,
	bool bAllowPendingAnchor, bool bPreviewHeld)
{
	if (bOutMeshPending) { *bOutMeshPending = false; }
	UWorld* World = Subsystem->GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}

	// Let UE auto-generate the actor name: an explicit "AcObj_<hex>" name trips
	// FName's numeric-suffix handling (the trailing zeros collapse to a shared
	// base) and SpawnActor fails to make it unique. We track actors by object_id.
	// Resolve the Setup mesh for this setup_id -- the wield-posed variant for the object's live
	// placement_id, else the canonical mesh (issue #1515) -- from the authored catalog candidate or
	// runtime corpus route; fall back to the engine cube. Resolving the right variant here (not just
	// canonical) keeps a freshly-sighted wielded item from flashing its resting pose for a frame.
	//
	// Anchor-first (ADR 0014 P2b amendment): a still-loading mesh no longer skips the spawn. The mirror
	// is the anchor every per-object presentation source attaches to (audio emitters today; particles,
	// decals and other remaster effects as we add them), so gating the actor's existence on mesh
	// residency starved all of them for the whole async load. We now spawn the actor immediately with an
	// EMPTY (invisible -- NOT the cube) mesh component and report bOutMeshPending so the caller holds the
	// object out of visual realization; the reconcile assigns the real mesh once it lands. Only a
	// genuinely ABSENT mesh falls back to the cube; a Setup the corpus marks empty by design (no
	// drawable triangles, issue #1532) stays an empty anchor, as retail draws nothing for it.
	bool bMeshPending = false;
	const TOptional<uint32> PlacementVariant = WieldPlacementVariant(PlacementId, bPreviewHeld || IsHeld(ObjectId));
	UStaticMesh* MeshAsset = Assets->ResolveMirroredMesh(SetupId, PlacementVariant, &bMeshPending);
	const bool bPendingAnchor = (MeshAsset == nullptr && bMeshPending);
	if (bOutMeshPending) { *bOutMeshPending = bPendingAnchor; }
	if (bPendingAnchor && !bAllowPendingAnchor)
	{
		return nullptr; // caller (pre-world preview) gates on resident, no anchor allocated -- retries
	}
	const bool bReal = MeshAsset != nullptr;
	if (!bReal && !bPendingAnchor)
	{
		// Genuinely absent -> visible cube; empty by design -> empty anchor (pending -> empty anchor).
		MeshAsset = UnresolvedStaticMesh(SetupId, PlacementVariant);
	}

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.bDeferConstruction = true;

	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(
		AStaticMeshActor::StaticClass(), InitialTransform, Params);
	if (Actor == nullptr)
	{
		return nullptr;
	}

	if (UStaticMeshComponent* Mesh = Actor->GetStaticMeshComponent())
	{
		// A runtime AStaticMeshActor begins registered and Static once SpawnActor returns.
		// SetStaticMesh is rejected in that state after BeginPlay, so perform the one-time
		// asset assignment while Movable and apply the authoritative final mobility afterward.
		Mesh->SetMobility(EComponentMobility::Movable);
		if (MeshAsset)
		{
			Mesh->SetStaticMesh(MeshAsset);
		}
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		// No world has a navigation system, but a component that can affect navigation still calls into it
		// on every move: a crowd's held items moved 168 a frame (#4568).
		Mesh->SetCanEverAffectNavigation(false);
		// Single-sided AC setup geometry must occlude local lights from both sides, or lights
		// inside/behind it leak through (the shadow-path twin of the DF two-sided fix).
		Mesh->bCastShadowAsTwoSided = true;
		Mesh->SetMobility(bStaticPlacement
			? EComponentMobility::Static : EComponentMobility::Movable);
	}
	Actor->FinishSpawning(InitialTransform);
	if (bReal)
	{
		UAcHoltburgCommonPropComponent::AttachIfSupported(*Actor, SetupId);
		if (UStaticMeshComponent* Mesh = Actor->GetStaticMeshComponent()) { AcTownSigns::Attach(*Mesh, SetupId); }
	}

	UE_LOG(LogAcObjectMirror, Verbose, TEXT("spawn 0x%08X setup 0x%08X -> %s"),
		ObjectId, SetupId, bReal ? TEXT("mesh") : MeshAsset ? TEXT("cube") : TEXT("empty"));
	return Actor;
}

AActor* UAcObjectMirror::SpawnSkeletal(uint32 ObjectId, uint32 SetupId, uint32 PlacementId,
	const FTransform& InitialTransform, bool bStaticPlacement, bool* bOutMeshPending,
	bool bAllowPendingAnchor, bool bPreviewHeld)
{
	if (bOutMeshPending) { *bOutMeshPending = false; }
	UWorld* World = Subsystem->GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}
	// Anchor-first, skeletal path (ADR 0014 P2a amendment): the runtime rig/idle mesh loads
	// asynchronously. Rather than returning null while it loads (which left a just-sighted creature with
	// no anchor, so any per-object effect sourced from it -- a cast/impact sound, a status particle -- was
	// dropped until the rig landed, the same starvation #1472 fixed for the static path), spawn the actor
	// IMMEDIATELY as an anchor even while the mesh loads. Skeletal has one extra constraint the static
	// path lacks: an unposed mesh would flash a ref/T-pose, so the pending anchor is spawned HIDDEN with
	// NO bound mesh (nothing to flash) and reported via bOutMeshPending; ReconcileMirroredSkeletalMesh
	// binds and reveals it once the rig resolves, and the caller holds the object out of visual
	// realization (the ADR 0012 portal gate) until then. Only a genuinely ABSENT skeletal asset falls
	// back to static.
	bool bMeshPending = false;
	UAcCharacterPresentationDomain* CharacterPresentation =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	if (CharacterPresentation == nullptr)
	{
		return SpawnPlaceholder(ObjectId, SetupId, PlacementId, InitialTransform, bStaticPlacement,
			bOutMeshPending, bAllowPendingAnchor, bPreviewHeld);
	}
	if (!CharacterPresentation->HasRuntimeRig(SetupId))
	{
		return SpawnPlaceholder(ObjectId, SetupId, PlacementId, InitialTransform, bStaticPlacement,
			bOutMeshPending, bAllowPendingAnchor, bPreviewHeld);
	}
	USkeletalMesh* Mesh = CharacterPresentation->ResolveRuntimeSkeletalIdleMesh(SetupId, &bMeshPending);
	if (Mesh == nullptr && !bMeshPending)
	{
		return SpawnPlaceholder(ObjectId, SetupId, PlacementId, InitialTransform, bStaticPlacement,
			bOutMeshPending, bAllowPendingAnchor, bPreviewHeld);
	}
	const bool bPendingAnchor = (Mesh == nullptr && bMeshPending);
	if (bPendingAnchor && !bAllowPendingAnchor)
	{
		// The caller (pre-world preview) has no per-tick reconcile to bind + reveal a pending skeletal
		// anchor, so gate on resident: report pending and allocate nothing; the caller retries next frame.
		if (bOutMeshPending) { *bOutMeshPending = true; }
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.bDeferConstruction = true;
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(
		ASkeletalMeshActor::StaticClass(), InitialTransform, Params);
	if (Actor == nullptr)
	{
		return nullptr;
	}

	if (USkeletalMeshComponent* SMC = Actor->GetSkeletalMeshComponent())
	{
		SMC->SetMobility(EComponentMobility::Movable); // spawned actors must move to follow the AC object
		if (UAcRigShadowDomain* RigShadows = Subsystem->GetDomain<UAcRigShadowDomain>()) { RigShadows->Keep(*SMC); }
		// A pending anchor spawns with NO mesh bound; the per-tick reconcile binds + reveals it once the
		// rig resolves. Binding now would need a resident mesh we do not have yet.
		if (!bPendingAnchor && !CharacterPresentation->BindRuntimeSkeletalIdleMesh(*SMC, SetupId, ObjectId))
		{
			Actor->Destroy();
			return nullptr;
		}
		SMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		SMC->SetCanEverAffectNavigation(false);
	}
	if (bPendingAnchor)
	{
		// Hidden so a still-empty (or, defensively, a partway-bound) skeletal component never shows a
		// ref/T-pose before the reconcile poses it. Audio/particle emitters attach to the actor and are
		// unaffected by actor-hidden, so the anchor still plays effects while the rig loads.
		Actor->SetActorHiddenInGame(true);
		if (bOutMeshPending) { *bOutMeshPending = true; }
	}
	Actor->FinishSpawning(InitialTransform);
	if (USkeletalMeshComponent* SMC = Actor->GetSkeletalMeshComponent(); SMC != nullptr && !bPendingAnchor)
	{
		SMC->InitAnim(/*bForceReinit=*/true);
	}
	if (bPendingAnchor)
	{
		UE_LOG(LogAcObjectMirror, Verbose,
			TEXT("spawn 0x%08X setup 0x%08X -> skeletal anchor (rig pending, hidden)"), ObjectId, SetupId);
		return Actor;
	}
	AttachSkeletalPresentation(*Actor, SetupId);
	UE_LOG(LogAcObjectMirror, Verbose, TEXT("spawn 0x%08X setup 0x%08X -> skeletal"), ObjectId, SetupId);
	return Actor;
}

void UAcObjectMirror::AttachSkeletalPresentation(AActor& Actor, uint32 SetupId)
{
	AcServerObjectOwner::AttachSkeletal(Actor, SetupId);
}

void UAcObjectMirror::SettleStaticPlacement(AActor& Actor, uint32 ObjectId, FAcActorMirrorState& State,
	const FTransform& TargetTransform, const FVector& Location)
{
	// Static placements are initialized at their authoritative transform and then left
	// untouched. If the client ever moves one despite the classification, promote it for
	// the mutation, apply the authoritative transform once, and settle it back to Static.
	// This keeps the cache correct without silently freezing a server-driven relocation.
	State.CharacterMotion.Reset();
	State.InterpLastTargetLoc = Location;
	if (!Actor.GetActorTransform().Equals(TargetTransform, 0.01f))
	{
		if (USceneComponent* Root = Actor.GetRootComponent())
		{
			Root->SetMobility(EComponentMobility::Movable);
		}
		Actor.SetActorTransform(TargetTransform, false, nullptr, ETeleportType::TeleportPhysics);
		++StaticPlacementTransformCorrections;
		UE_LOG(LogAcObjectMirror, Verbose,
			TEXT("static placement 0x%08X changed transform; shadow cache invalidated once"),
			ObjectId);
	}
	if (USceneComponent* Root = Actor.GetRootComponent())
	{
		Root->SetMobility(EComponentMobility::Static);
	}
}
