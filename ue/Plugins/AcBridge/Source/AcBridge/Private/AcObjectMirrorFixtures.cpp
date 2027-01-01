// ============================================================================
// AcObjectMirror fixture reconcile (issue #4019 file-size split; verbatim motion)
// ============================================================================
// The per-tick fixture pass: static fixture flags (camera collision, NODRAW), the authored-prop,
// Remastered item and wall-mount clearance attachments on static mirrors, and the authored shell
// and camera proxies on animated (skeletal) fixtures.

#include "AcObjectMirror.h"
#include "AcFormalGarden.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcFixtureSmokeComponent.h"
#include "AcChestFinish.h"
#include "AcFrameContext.h"
#include "AcObjectMirrorInternal.h"
#include "AcDungeonAmbientChannels.h"
#include "AcOccupantLighting.h"
#include "AcOwnPrimitiveData.h"
#include "AcAuthoredCompositeComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBridgeSubsystem.h"
#include "AcCampfireComponent.h"                  // a camp's bonfire on the fire ring kit
#include "AcFireBurstComponent.h"                 // magma floors under dungeon vents; server Firespurts
#include "AcEffectsDomain.h"
#include "AcGroundItemSettle.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcCharacterPresentationDomain.h"
#include "AcItemReplacementComponent.h"          // Remastered portable items (ADR 0045)
#include "AcWallTorchComponent.h"                 // a server Torch on the wall torch kit (#4615)
#include "AcGharundimLanternComponent.h"          // a server Gharu'ndim Lamp on the terrace lantern (#4660)
#include "AcFireplaceFireComponent.h"            // a server Flames HotSpot hosted as the game's fire (#4660)
#include "AcTextureScroll.h"                      // retail TextureVelocity scrolling on mirrored sheets
#include "AcWallMountClearanceComponent.h"       // hooked items clear Remastered relief (#3973)
#include "AcAnimatedFixtureCamera.h"              // camera proxies on SOLID animated fixtures (#2807)
#include "AcDrudgeDoorHeader.h"
#include "AcDrudgeSecretDoor.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcRestingPropSettleComponent.h"
#include "AcDomainProfile.h"
#include "Util/AcMeshCollision.h"

#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"

void ReconcileMirroredPropChannels(UStaticMeshComponent& Component, const AcObject& Object,
	bool bHeld, FAcActorMirrorState& State)
{
	// Only the root mesh resolved by the mirror. Held items and special presentations
	// have their own receivers. Flags can settle after the mesh arrives, or vice versa.
	constexpr uint32 Excluded = AC_OBJ_IS_ITEM | AC_OBJ_IS_DOOR | AC_OBJ_IS_PORTAL |
		AC_OBJ_IS_MISSILE | AC_OBJ_HOUSE_HOOK;
	const bool bEligible = !bHeld && !(Object.flags & Excluded) && !AcOccupantLighting::IsOccupant(Object) &&
		!State.bStaticMeshPending && !State.bHasSwappedStaticGeometry;
	UStaticMesh* const Mesh = bEligible ? Component.GetStaticMesh() : nullptr;
	if (State.AmbientCandidate == Mesh && (Mesh || !State.bAssignedPropChannels))
	{
		return;
	}
	State.AmbientCandidate = Mesh;
	const uint32 Channels = GetLightingChannelMaskForStruct(Component.LightingChannels);
	const bool bOurs = State.bAssignedPropChannels && Channels == AcDungeonAmbientChannels::PropExact;
	State.bAssignedPropChannels = false;
	if ((!bOurs && Channels != AcDungeonAmbientChannels::Native) ||
		Component.ComponentHasTag(AcDungeonAmbientChannels::RestingPropTag) || AcOwnPrimitiveData::IsOwned(Component))
	{
		return;
	}
	if (Mesh && AcDungeonAmbientChannels::IsAuthoredArt(*Mesh))
	{
		AcDungeonAmbientChannels::SelectProp(Component);
		State.bAssignedPropChannels = true;
	}
	else if (bOurs)
	{
		Component.SetLightingChannels(true, false, false);
	}
}

// Per-tick flag reconciliation for a static-mesh mirror (walls, Lifestones, scenery, doors).
// Runs EVERY frame, not just at spawn: an object's flags settle a frame or two after it
// appears, so a spawn-time-only decision can go stale (a creature that briefly looked static
// would keep collision). Each toggle fires only on change so the steady state is cheap.
//  - AC_OBJ_SOLID -> camera collision, so the orbit camera can't pass through fixtures. The
//    bridge sets SOLID only for non-ethereal objects that don't move (no EDGE_SLIDE);
//    creatures, NPCs and the player are movers and are excluded. Never on the cube placeholder.
//  - AC_OBJ_NODRAW -> visibility. The client stops drawing an object that stays in its table:
//    a used monument door fades its only part to NODRAW_DS (issue #1416). Skeletal actors take
//    the same bit through CharacterPresentation's ApplyNoDrawVisibility; this is the fixture
//    side. Collision stays with SOLID -- the client keeps physics authority either way.
static void ReconcileStaticFixtureFlags(
	UStaticMeshComponent& SMC, uint32 Flags, const UStaticMesh* CubeMesh, FAcActorMirrorState& State)
{
	// A missile is never a fixture, though a landed spell projectile reads SOLID again for a while.
	State.bEverMissile |= (Flags & AC_OBJ_IS_MISSILE) != 0;
	const bool bWantSolid = (Flags & AC_OBJ_SOLID) != 0 && !State.bEverMissile &&
		SMC.GetStaticMesh() && SMC.GetStaticMesh() != CubeMesh;
	const bool bHasCollision = SMC.GetCollisionEnabled() != ECollisionEnabled::NoCollision;
	if (bWantSolid && !bHasCollision)
	{
		AcUtil::EnableCameraCollision(&SMC);
	}
	else if (!bWantSolid && bHasCollision)
	{
		SMC.SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	const bool bNoDraw = (Flags & AC_OBJ_NODRAW) != 0;
	// Carried to the animated path when a default-only fixture starts to animate (#3380).
	State.bEverDrawn |= !bNoDraw;
	if (bNoDraw != State.bHidden)
	{
		SMC.SetVisibility(!bNoDraw, false);
		State.bHidden = bNoDraw;
	}
}

void AttachAnimatedFixture(AActor& Actor, const AcObject& Object, bool bMeshPending, bool bRecolored, FName Finish)
{
	// Keep the native skeletal fixture and its interaction; replace its visible shell. A character's parts
	// are its body and gear, never props.
	const uint32 SetupId = Object.setup_id;
	const bool bResting = !bMeshPending && (!bRecolored || !Finish.IsNone() || AcAuthoredProp::AdmitsRecolored(SetupId));
	const bool bNoDraw = (Object.flags & AC_OBJ_NODRAW) != 0;
	const bool bCharacter = (Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0;
	const bool bComposite = !bCharacter && AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::None;
	ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(&Actor);
	if (Skeletal && bCharacter)
	{
		// Flags settle a frame or two after an object appears: one first seen as a fixture may be a creature.
		UAcAuthoredCompositeComponent::Release(*Skeletal->GetSkeletalMeshComponent());
	}
	if (Skeletal && (AcAuthoredProp::HasSkeletalSource(SetupId) || bComposite))
	{
		UAcAuthoredPropComponent::Attach(*Skeletal->GetSkeletalMeshComponent(), SetupId,
			bResting, bNoDraw, 0, nullptr, Finish, Object.object_id);
	}
}

void UAcObjectMirror::ReconcileMirroredFixture(AActor* Actor, const AcObject& Obj, FAcActorMirrorState& State,
	FObjectTickPass& Pass)
{
	UAcFixtureSmokeComponent::ReconcileMirror(*Actor, Obj, State.FixtureSmoke);
	// Only surveyed strongbox recolors have an authored palette. Scope its retained match to this Setup.
	if (State.RecoloredSetupId != Obj.setup_id) { State.ChestFinish = NAME_None; }
	if (State.PaletteTintSetupId != Obj.setup_id)
	{
		State.PaletteTintSetupId = 0;
		State.PaletteCosDelta = 0.0f;
		State.PaletteSinFactor = 0.0f;
	}
	float BaseHueDeg = 0.0f;
	float BaseSat = 0.0f;
	uint32 RampStart = 0u;
	if (Pass.Ctx.Frame &&
		AcAuthoredProp::PaletteTintBase(AcAuthoredProp::Role(Obj.setup_id), BaseHueDeg, BaseSat, RampStart))
	{
		float CosDelta = 0.0f;
		float SinFactor = 0.0f;
		if (ResolvePaletteHueShift(*Pass.Ctx.Frame, Obj.object_id, BaseHueDeg, BaseSat, RampStart, CosDelta, SinFactor))
		{
			State.PaletteTintSetupId = Obj.setup_id;
			State.PaletteCosDelta = CosDelta;
			State.PaletteSinFactor = SinFactor;
		}
	}
	const bool bRecolored = LatchRecolor(State.RecoloredSetupId, Obj, Pass.RecoloredObjects.Contains(Obj.object_id));
	// Camera collision for static world fixtures (walls, Lifestones, scenery) so the orbit
	// camera can't pass through them. The bridge sets SOLID only for non-ethereal objects
	// that don't move (no EDGE_SLIDE) -- creatures, NPCs and the player are movers and are
	// excluded. Reconciled EVERY frame (not just at spawn): an object's flags settle a
	// frame or two after it appears, so a spawn-time-only decision can go stale (a creature
	// that briefly looked static would keep collision). Toggle only on change so it's cheap.
	if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Actor))
	{
		AcDomainProfile::FScopedMs Scope(Pass.bDomainProfile, Pass.MsCollision);
		if (UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent())
		{
			ReconcileStaticFixtureFlags(*SMC, Obj.flags, CubeMesh.Get(), State);
			ReconcileMirroredPropChannels(*SMC, Obj, IsHeld(Obj.object_id), State);
			if ((Obj.setup_id == AcFormalGarden::Tulip || State.Tulip.IsValid()) && Assets && Subsystem)
			{
				AcFormalGarden::ReconcileTulip(*SMC, Obj, Pass.Ctx.Frame, *Assets, *Subsystem, State);
			}
			const bool bResting = !State.bHasSwappedStaticGeometry &&
				CanPresentAuthoredFixture(Obj, IsHeld(Obj.object_id), State.bStaticMeshPending, bRecolored);
			UAcAuthoredPropComponent::Attach(*SMC, Obj.setup_id, bResting, (Obj.flags & AC_OBJ_NODRAW) != 0,
				Obj.weenie_class_id, nullptr, NAME_None, Obj.object_id);
			if (State.PaletteTintSetupId == Obj.setup_id)
			{
				UAcAuthoredPropComponent::SetPaletteTint(*SMC, State.PaletteCosDelta, State.PaletteSinFactor);
			}
			// A server Torch on its wall burns the wall torch kit, as a placed one does (#4615).
			UAcWallTorchComponent::ReconcileMirror(*SMC, Obj, bResting, Assets.Get());
			// So does a Gharu'ndim Lamp hung in a house, on the terrace's lantern (#4660).
			UAcGharundimLanternComponent::ReconcileMirror(*SMC, Obj, bResting, Assets.Get());
			// A server Flames HotSpot burns where a placed game fire would: the campfires' rings and the rest (#4660).
			UAcFireplaceFireComponent::ReconcileMirror(*SMC, Obj, bResting, Assets.Get());
			// A server Firespurt bursts in the Remastered geyser look, as a placed geyser does (#4660).
			UAcFireBurstComponent::ReconcileMirror(*Actor, Obj, bResting,
				Subsystem ? Subsystem->GetDomain<UAcEffectsDomain>() : nullptr, Assets.Get());
			// The Mag-Ma! floor and the acid sheets slide their texture as retail's DefaultScript sets them to.
			if (Assets) { AcTextureScroll::Apply(*SMC, Assets->FindSetupTextureVelocity(Obj.setup_id)); }
			const uint32 Holder = GetHolder(Obj.object_id);
			UAcItemReplacementComponent::Attach(*SMC, Obj.setup_id,
				WieldPlacementVariant(Obj.placement_id, Holder != 0).Get(0), (Obj.flags & AC_OBJ_NODRAW) != 0,
				Holder != 0 && Holder == Pass.Ctx.PlayerGuid, !State.bHasSwappedStaticGeometry, Obj.weenie_class_id);
			// An item on a house hook clears Remastered relief behind it, as a room's hangings do (#3973).
			UAcWallMountClearanceComponent::AttachHooked(*SMC, Obj, State.bStaticMeshPending, *this);
			// A camp's bonfire burns in the fire ring kit wherever its camp spawns.
			UAcCampfireComponent::AttachIfSupported(*SMC, Obj.setup_id, (Obj.flags & AC_OBJ_NODRAW) != 0);
			// A dungeon vent opens through a magma floor's surface.
			UAcFireBurstComponent::TagMagmaFloor(*SMC, Obj.setup_id);
			UAcHoltburgPresentationComponent::ReconcileAcidPool(*SMC, Obj.setup_id,
				(Obj.flags & AC_OBJ_STATIC_PLACEMENT) && !State.bStaticMeshPending &&
				SMC->GetStaticMesh() && SMC->GetStaticMesh() != CubeMesh.Get(), State.AcidPool);
		}
	}
	else
	{
		State.ChestFinish = AcChestFinish::Reconcile(Obj, Pass.Ctx.Frame, bRecolored, State.ChestFinish);
		AttachAnimatedFixture(*Actor, Obj, State.bSkeletalMeshPending, bRecolored, State.ChestFinish);
		// A server Drudge Bonfire, mirrored on a rig, burns the A-frame's fire as a placed one does (#4777).
		if (ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(Actor))
		{
			if (State.PaletteTintSetupId == Obj.setup_id)
			{
				UAcAuthoredPropComponent::SetPaletteTint(*Skeletal->GetSkeletalMeshComponent(),
					State.PaletteCosDelta, State.PaletteSinFactor);
			}
			UAcFireplaceFireComponent::ReconcileMirror(*Skeletal->GetSkeletalMeshComponent(), Obj,
				CanPresentAuthoredFixture(Obj, IsHeld(Obj.object_id), State.bSkeletalMeshPending, bRecolored), Assets.Get());
		}
		ReconcileAnimatedFixtureCamera(*Actor, Obj, State, Pass);
		if (Obj.setup_id == AcDrudgeDoorHeader::DoubleDoorSetup || State.RecessedHeader.IsValid())
		{
			AcDrudgeDoorHeader::Reconcile(*Actor, Obj, *Subsystem, State);
		}
	}
	if (AcDrudgeSecretDoor::IsSecretDoor(Obj.setup_id) || State.SecretDoorFacing.IsValid() ||
		State.SecretDoorOtherFacing.IsValid() || State.SecretDoorSource)
	{
		AcDrudgeSecretDoor::Reconcile(*Actor, Obj, *Subsystem, State);
	}
}

void UAcObjectMirror::ReconcileAnimatedFixtureCamera(AActor& Actor, const AcObject& Obj, FAcActorMirrorState& State,
	FObjectTickPass& Pass)
{
	// A runtime rig has no query body, so a closed door let the camera through (#2807). A door's hidden
	// part proxies block like a static fixture: while SOLID and drawn. An opening door turns ethereal in
	// AC, which clears SOLID, so the camera passes an open doorway. A default-only fixture (no motion
	// table, such as the settlement marker) was a static mirror before it animated (#3380), so its
	// proxies block exactly as that static body did: while SOLID, once it has been drawn and never while a missile
	// (AnimatedFixtureBlocksCamera: a spell's projectile has no motion table either, and reads SOLID before it first
	// flies and again where it lands). Other animated fixtures (signs, flames, stationary NPCs) keep letting the
	// camera through, as the follow camera never stops at them.
	ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(&Actor);
	const UAcCharacterPresentationDomain* CharacterPresentation =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	State.bEverDrawn |= (Obj.flags & AC_OBJ_NODRAW) == 0;
	State.bEverMissile |= (Obj.flags & AC_OBJ_IS_MISSILE) != 0;
	const bool bDefaultOnly = CharacterPresentation && CharacterPresentation->IsRuntimeDefaultOnlySetup(Obj.setup_id);
	const bool bBlocks = Skeletal && !State.bSkeletalMeshPending &&
		UAcObjectMirror::AnimatedFixtureBlocksCamera(Obj.flags, bDefaultOnly, State.bEverDrawn, State.bEverMissile);
	// Each animation clip binds its own rig mesh, so blocking proxies reattach to the new mesh's bones.
	// A door re-blocks only after an opening, but a default-only fixture swaps from its carrier to
	// retail's clip while it stays SOLID.
	const USkeletalMesh* RigMesh = Skeletal ? Skeletal->GetSkeletalMeshComponent()->GetSkeletalMeshAsset() : nullptr;
	const bool bRigChanged = bBlocks && State.bCameraProxyBlocking && State.CameraProxyRigMesh.Get() != RigMesh;
	if ((bBlocks == State.bCameraProxyBlocking && !bRigChanged) || !Skeletal)
	{
		return;
	}
	UAcRuntimeContentCacheDomain* Content = Subsystem->GetDomain<UAcRuntimeContentCacheDomain>();
	const UAcRuntimeSkeletalCacheDomain* Rigs = Subsystem->GetDomain<UAcRuntimeSkeletalCacheDomain>();
	if (!Content || !Rigs)
	{
		return;
	}
	AcDomainProfile::FScopedMs Scope(Pass.bDomainProfile, Pass.MsCollision);
	if (AcAnimatedFixtureCamera::SetBlocking(*Skeletal, bBlocks, Rigs->FindSetupCompose(Obj.setup_id), *Content))
	{
		State.bCameraProxyBlocking = bBlocks;
		State.CameraProxyRigMesh = RigMesh;
	}
}

void UAcObjectMirror::UpdateRestingSupport(AActor& Actor, const AcObject& Object, const FVector& NativeLocation,
	FAcActorMirrorState& State, bool bTargetChanged) const
{
	const UWorld* World = Actor.GetWorld();
	const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(&Actor);
	if (!Skeletal)
	{
		return; // SettleGroundItem's
	}
	const bool bOnFurniture = World && UAcRestingPropSettleComponent::IsMirroredSupportSettleEnabled(*World);
	const bool bOnGround = World && IsLooseObjectFlags(Object.flags) && AcGroundItemSettle::IsEnabled(*World);
	const bool bTableware = AcAuthoredProp::IsTableware(AcAuthoredProp::Role(Object.setup_id));
	constexpr uint32 RestingPlacement = 101;
	const bool bRestingPose = Object.placement_id == RestingPlacement || Object.placement_id == 0;
	if ((!bOnFurniture && !bOnGround) || State.bSkeletalMeshPending || State.bEverMissile || !bRestingPose ||
		(Object.flags & (AC_OBJ_NODRAW | AC_OBJ_IS_MISSILE | AC_OBJ_HOUSE_HOOK | AC_OBJ_IS_DOOR)) != 0 ||
		(!bTableware && !IsLooseObjectFlags(Object.flags)) || !WantsStaticPlacement(Object.flags, IsHeld(Object.object_id)))
	{
		State.RestingSupportLiftCm = 0.0;
		State.NextRestingSupportCheckSeconds = 0.0;
		return;
	}

	const double Now = World->GetTimeSeconds();
	if (!bTargetChanged && Now < State.NextRestingSupportCheckSeconds)
	{
		return;
	}
	State.NextRestingSupportCheckSeconds = Now + 0.5;
	const USkeletalMeshComponent* Rig = Skeletal->GetSkeletalMeshComponent();
	const USkeletalMesh* Mesh = Rig->GetSkeletalMeshAsset();
	const UAcRuntimeSkeletalCacheDomain* Rigs = Subsystem->GetDomain<UAcRuntimeSkeletalCacheDomain>();
	const FAcRuntimeSkeletalBoundsBasis* Basis = Mesh && Rigs && Rig->ShouldRender() ? Rigs->FindBoundsBasis(*Mesh) : nullptr;
	if (!Basis)
	{
		State.RestingSupportLiftCm = 0.0;
		return;
	}
	// Authored tableware is eligible at its placed scale. Other loose props must be small in
	// their posed frame. Anchor the probe at the client placement, before the visual offset.
	const FBox Posed = FAcRuntimeSkeletalMesh::MeasureComponentPose(*Basis, Rig->GetComponentSpaceTransforms());
	FTransform NativeTransform = Rig->GetComponentTransform();
	NativeTransform.SetLocation(NativeLocation);
	State.RestingSupportLiftCm = Posed.IsValid && bOnFurniture ? UAcRestingPropSettleComponent::MeasureMirroredSupportLift(
		Actor, Posed.TransformBy(NativeTransform), Posed.GetSize() * NativeTransform.GetScale3D().GetAbs(), bTableware) : 0.0;
	if (State.RestingSupportLiftCm == 0.0 && Posed.IsValid && bOnGround)
	{
		NativeTransform.AddToTranslation(FVector(0.0, 0.0, -State.RoadPavingLiftCm));
		State.RestingSupportLiftCm = -AcGroundItemSettle::MeasureDrop(Actor, Posed, NativeTransform,
			AcGroundItemSettle::MeasureBallReach(AcGroundItemSettle::FindBalls(Subsystem, Object.setup_id), NativeTransform), false);
	}
}

void UAcObjectMirror::SettleGroundItem(AActor& Actor, const AcObject& Object, const FTransform& TargetTransform,
	FAcActorMirrorState& State, bool bStaticPlacement)
{
	/** A room or a landblock is whole within this time of the item's coming; later its surfaces say when they change. */
	static constexpr double UnsettledSeconds = 5.0;
	static constexpr double RepeatSeconds = 0.5;
	constexpr uint32 RestingPlacement = 101;
	const UWorld* World = Actor.GetWorld();
	const bool bLoose = IsLooseObjectFlags(Object.flags);
	if (!World || !Actor.IsA<AStaticMeshActor>())
	{
		return; // a rig's is UpdateRestingSupport's
	}
	if (bLoose)
	{
		Actor.Tags.AddUnique(AcGroundItemSettle::LooseItemTag);
	}
	double Lift = 0.0;
	if (!bLoose || (Object.flags & AC_OBJ_NODRAW) != 0 || State.bEverMissile || State.bStaticMeshPending ||
		(Object.placement_id != RestingPlacement && Object.placement_id != 0) || IsHeld(Object.object_id) ||
		PresentationTransformOverrides.Contains(Object.object_id) || !AcGroundItemSettle::IsEnabled(*World) ||
		(State.RestingSupportLiftCm == 0.0 && UAcAuthoredPropComponent::HasSettledSupport(Actor)))
	{
		State.GroundItem.Reset();
	}
	else
	{
		// Road stones have no collision: the drop is measured to the ground under them, and their lift stays on top of it.
		FTransform Native = TargetTransform;
		Native.AddToTranslation(FVector(0.0, 0.0, -State.RoadPavingLiftCm));
		FTransform Place = Native;
		Place.AddToTranslation(FVector(World->OriginLocation));
		const FBox Drawn = AcGroundItemSettle::FindDrawnBox(Actor);
		const double Now = World->GetTimeSeconds();
		const uint32 Revision = UAcRestingPropSettleComponent::GetSurfaceRevision();
		const bool bFalling = !bStaticPlacement;
		const bool bChanged = !State.GroundItem || State.GroundItem->SetupId != Object.setup_id ||
			!State.GroundItem->PlaceAbsolute.Equals(Place, 0.01) ||
			!State.GroundItem->Drawn.Equals(Drawn, 0.01) || State.GroundItem->bFalling != bFalling;
		if (!bChanged && (Now < State.GroundItem->NextSeconds ||
			(State.GroundItem->SurfaceRevision == Revision && Now > State.GroundItem->UnsettledUntilSeconds)))
		{
			return;
		}
		const double UnsettledUntil = bChanged ? Now + UnsettledSeconds : State.GroundItem->UnsettledUntilSeconds;
		State.GroundItem.Emplace(Object.setup_id, Place, Drawn, Revision, bFalling, UnsettledUntil, Now + RepeatSeconds);
		Lift = -AcGroundItemSettle::MeasureDrop(Actor, Drawn, Native,
			AcGroundItemSettle::MeasureBallReach(AcGroundItemSettle::FindBalls(Subsystem, Object.setup_id), Native), bFalling);
	}
	const double Change = Lift - State.RestingSupportLiftCm;
	if (FMath::IsNearlyZero(Change, 0.05))
	{
		return;
	}
	State.RestingSupportLiftCm = Lift;
	Actor.Tags.Remove(AcGroundItemSettle::LoweredItemTag);
	if (Lift < 0.0)
	{
		Actor.Tags.Add(AcGroundItemSettle::LoweredItemTag);
	}
	UE_LOG(LogAcObjectMirror, Verbose, TEXT("item 0x%08X setup 0x%08X drawn %.1f cm lower%s"), Object.object_id, Object.setup_id,
		-Lift, bStaticPlacement ? TEXT("") : TEXT(" (falling)"));
	if (bStaticPlacement)
	{
		FTransform Drawn = TargetTransform;
		Drawn.AddToTranslation(FVector(0.0, 0.0, Lift));
		SettleStaticPlacement(Actor, Object.object_id, State, Drawn, TargetTransform.GetLocation());
	}
	else
	{
		Actor.AddActorWorldOffset(FVector(0.0, 0.0, Change), false, nullptr, ETeleportType::TeleportPhysics);
	}
}
