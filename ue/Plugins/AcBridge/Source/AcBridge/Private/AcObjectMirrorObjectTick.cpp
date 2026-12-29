// ============================================================================
// AcObjectMirror per-object tick pass (issue #4019 file-size split; verbatim motion)
// ============================================================================
// TickDomain's per-object phases: road-paving lift and resting-footprint helpers, the per-object
// driver, the budgeted anchor spawn, the pending-mesh/static-placement reconcile, and the
// transform step (presentation override, character snapshot interpolation, target chaser).

#include "AcObjectMirror.h"
#include "AcCorpseFootprint.h"
#include "AcParticlePresentation.h"
#include "AcCrowdTuning.h"
#include "AcMotionCapture.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcObjectMirrorInternal.h"
#include "AcDarkDestinyScenery.h"
#include "AcSandstoneVariation.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcCharacterPresentationDomain.h"       // HasRuntimeRig -> zero-cook runtime skeletal dispatch
#include "AcWorldStreamer.h"
#include "AcFrameContext.h"
#include "AcDomainProfile.h"
#include "Util/AcFrameMath.h"
#include "HAL/PlatformTime.h"

#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/MeshComponent.h"          // UMeshComponent base (material set across SMC/skeletal followers)
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "ReferenceSkeleton.h"

#include "AcBridgeLog.h"

using AcUtil::AcLandblockMeters;  // a landblock is 8x8 cells of 24m

// A creature's corpse (ACE's corpse weenie class). It lies where the creature fell but carries no
// placement, unlike a dropped item, and is drawn in its death pose.
static bool IsCorpse(const AcObject& Object)
{
	constexpr uint32 CorpseWeenieClass = 21;
	return Object.weenie_class_id == CorpseWeenieClass;
}

// An object lying on the ground outdoors: placement Resting (dropped items, resting props) or a corpse,
// never a character. Wielded, held and hooked items carry other placements.
static bool IsRestingOutdoors(const AcObject& Object)
{
	constexpr uint32 RestingPlacement = 101;
	const bool bOutdoorCell = (Object.cell_id & 0xFFFFu) < 0x100u;
	return bOutdoorCell && (Object.placement_id == RestingPlacement || IsCorpse(Object)) &&
		(Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) == 0u;
}

static const UStaticMesh* FindMirroredStaticMesh(const AActor* Actor)
{
	const AStaticMeshActor* MeshActor = Cast<AStaticMeshActor>(Actor);
	const UStaticMeshComponent* MeshComponent = MeshActor ? MeshActor->GetStaticMeshComponent() : nullptr;
	return MeshComponent ? MeshComponent->GetStaticMesh() : nullptr;
}

// Remastered road paving stands a few centimetres above the terrain the client rests objects on, so a
// dropped item on an outdoor road sank between the stones (#2753). Lift an object resting outdoors
// by the largest stone rise under its footprint: a 3x3 grid over its mesh's base, or its origin until
// the mesh resolves. A sample counts only where the object's base sits at the terrain there, so an
// object resting on something above the road keeps its height.
static double LiftOntoRoadPaving(const AcObject& Object, const AActor* Actor, const FQuat& Rotation, float Scale,
	const UAcWorldStreamer* Streamer, FVector& InOutLocation)
{
	constexpr double MaxGroundGapCm = 15.0;
	if (!Streamer || !IsRestingOutdoors(Object))
	{
		return 0.0;
	}
	TArray<FVector, TInlineAllocator<9>> Samples;
	if (const UStaticMesh* Mesh = FindMirroredStaticMesh(Actor))
	{
		const FBox Bounds = Mesh->GetBoundingBox();
		for (int32 X = 0; X <= 2; ++X)
		{
			for (int32 Y = 0; Y <= 2; ++Y)
			{
				const FVector Base(FMath::Lerp(Bounds.Min.X, Bounds.Max.X, X * .5),
					FMath::Lerp(Bounds.Min.Y, Bounds.Max.Y, Y * .5), Bounds.Min.Z);
				Samples.Add(InOutLocation + Rotation.RotateVector(Base * Scale));
			}
		}
	}
	else
	{
		Samples.Add(InOutLocation);
	}
	double Lift = 0.0;
	for (const FVector& Sample : Samples)
	{
		double Rise = 0.0, GroundZ = 0.0;
		if (Streamer->FindRoadPavingRise(Object.cell_id >> 16, Sample, Rise, GroundZ) &&
			FMath::Abs(Sample.Z - GroundZ) <= MaxGroundGapCm)
		{
			Lift = FMath::Max(Lift, Rise);
		}
	}
	InOutLocation.Z += Lift;
	return Lift;
}

// How far a rig's bones reach from the actor's origin in its reference pose: the creature's own size,
// which bounds (twice over, as a body lying flat reaches farther) where its bones can lie (#7893). At least
// MinReachCm, so a rig whose reference pose is collapsed still keeps a corpse-sized patch.
static double RigReachCm(const USkinnedMeshComponent& Skinned, const FVector& Origin)
{
	constexpr double MinReachCm = 150.0;
	const FTransform& ComponentTransform = Skinned.GetComponentTransform();
	const double Scale = ComponentTransform.GetScale3D().GetAbsMax();
	double Reach = MinReachCm * Scale;
	const USkinnedAsset* Asset = Skinned.GetSkinnedAsset();
	if (!Asset)
	{
		return Reach;
	}
	const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
	const TArray<FTransform>& Pose = Skeleton.GetRefBonePose();
	TArray<FTransform, TInlineAllocator<64>> ComponentSpace;
	ComponentSpace.SetNum(Pose.Num());
	const double ComponentOffset = (ComponentTransform.GetLocation() - Origin).Size();
	for (int32 Bone = 0; Bone < Pose.Num(); ++Bone)
	{
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		ComponentSpace[Bone] = Parent >= 0 && Parent < Bone ? Pose[Bone] * ComponentSpace[Parent] : Pose[Bone];
		const double Distance = ComponentOffset + ComponentSpace[Bone].GetLocation().Size() * Scale;
		if (FMath::IsFinite(Distance))
		{
			Reach = FMath::Max(Reach, Distance);
		}
	}
	return Reach;
}

// The plan footprint ground cover bends around (#2827, corpses #2833): the bounds of every rendered mesh on the actor,
// static or skeletal (a multi-part item draws as a rig), boxed about the object's yaw, so a Remastered
// item replacement (a posed overlay under the hidden Classic mesh) or an authored prop's parts are what
// the grass makes room for, framed by the
// actor where it is presented this frame (an interpolating mover lags its target). A corpse drawn as a
// rig is boxed around its posed bones instead, with neither size limit, but ignoring a bone that reads
// wrong (not finite, or past twice the creature's own reach), and held: a new box replaces it only
// when it covers more ground while the corpse lies where it fell (#7893: a frame that read the rig
// unposed changed the box, and the grass under the corpse flickered). A rig the character domain has not
// posed yet (this domain runs first, so a new actor shows its reference pose for its first frame) is not
// measured: the corpse keeps its held box, or has none until it is posed. False until a
// mesh shows, for a hidden object, for a prop wider than MaxHalfExtentCm, whose own body already hides
// the grass under it, and for one taller than MaxHeightCm (a signpost, a lamp), whose bounds would
// press grass under parts that never touch it.
static bool MakeRestingFootprint(const AcObject& Object, const AActor* Actor, const FIntVector& WorldOrigin,
	FAcCorpseFootprintHoldsV1& CorpseHolds, FAcRestingFootprintV1& OutFootprint)
{
	constexpr float MaxHalfExtentCm = 150.0f;
	constexpr double MaxHeightCm = 100.0;
	// A rig's bones sit at its parts' joints; this much past them covers a limb's thickness and ends.
	constexpr double CorpseLimbCm = 25.0;
	if (!Actor || !IsRestingOutdoors(Object) || (Object.flags & AC_OBJ_NODRAW) != 0u)
	{
		return false;
	}
	const bool bCorpse = IsCorpse(Object);
	const FTransform& Transform = Actor->GetActorTransform();
	float Yaw = FMath::DegreesToRadians(Transform.Rotator().Yaw);
	const FVector AxisX(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
	const FVector AxisY(-AxisX.Y, AxisX.X, 0.0);
	const FVector Origin = Transform.GetLocation();
	FVector2D Min(TNumericLimits<double>::Max()), Max(TNumericLimits<double>::Lowest());
	double Bottom = TNumericLimits<double>::Max(), Top = TNumericLimits<double>::Lowest();
	bool bAnyMesh = false;
	bool bUnposedRig = false;
	TInlineComponentArray<UMeshComponent*> Components(Actor);
	for (const UMeshComponent* Component : Components)
	{
		// A particle effect on the object (smoke, sparks) is not its body: its bounds span the whole effect
		// (#7893: one on a corpse pressed the grass flat across tens of metres).
		if (!Component || !Component->ShouldRender() || Component->IsA<UAcParticlePrimitive>())
		{
			continue;
		}
		// A corpse drawn as a rig is boxed around where its bones lie in the death pose: a rig's mesh
		// bounds are padded far past the body, and a large creature's ran past the width limit.
		const USkinnedMeshComponent* Skinned = bCorpse ? Cast<USkinnedMeshComponent>(Component) : nullptr;
		if (Skinned && Skinned->GetNumBones() > 0)
		{
			// The character domain poses a rig by binding a clip to it: the death clip, or its carrier while
			// that loads. The mirror binds none, so a rig with no clip has never been posed and shows its
			// reference pose.
			const USkeletalMeshComponent* Rig = Cast<USkeletalMeshComponent>(Skinned);
			const UAnimSingleNodeInstance* Clip = Rig ? Rig->GetSingleNodeInstance() : nullptr;
			if (Rig && !(Clip && Clip->GetAnimationAsset()))
			{
				bUnposedRig = true;
				continue;
			}
			FAcCorpseBoneBoxV1 Bones(RigReachCm(*Skinned, Origin), CorpseLimbCm * Transform.GetScale3D().GetMax());
			for (int32 Bone = 0; Bone < Skinned->GetNumBones(); ++Bone)
			{
				Bones.AddBone(Skinned->GetBoneLocation(Skinned->GetBoneName(Bone)) - Origin, AxisX, AxisY);
			}
			if (!Bones.IsEmpty())
			{
				bAnyMesh = true;
				Min = FVector2D::Min(Min, Bones.GetMin());
				Max = FVector2D::Max(Max, Bones.GetMax());
			}
			continue;
		}
		const FBox Bounds = Component->CalcLocalBounds().GetBox();
		if (!Bounds.IsValid || Bounds.GetSize().IsNearlyZero())
		{
			continue;
		}
		bAnyMesh = true;
		const FTransform& ComponentTransform = Component->GetComponentTransform();
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Local((Corner & 1) ? Bounds.Max.X : Bounds.Min.X, (Corner & 2) ? Bounds.Max.Y : Bounds.Min.Y,
				(Corner & 4) ? Bounds.Max.Z : Bounds.Min.Z);
			const FVector Offset = ComponentTransform.TransformPosition(Local) - Origin;
			Bottom = FMath::Min(Bottom, Offset.Z);
			Top = FMath::Max(Top, Offset.Z);
			const FVector2D Along(FVector::DotProduct(Offset, AxisX), FVector::DotProduct(Offset, AxisY));
			Min = FVector2D::Min(Min, Along);
			Max = FVector2D::Max(Max, Along);
		}
	}
	// A corpse lies on the ground and should flatten its patch however big the creature was, so neither
	// limit applies to it; its box is held instead.
	FVector OriginAbsolute = Origin + FVector(WorldOrigin);
	if (bCorpse && bUnposedRig)
	{
		if (!CorpseHolds.Keep(Object.object_id, OriginAbsolute, Yaw, Min, Max))
		{
			return false;
		}
	}
	else if (!bAnyMesh)
	{
		return false;
	}
	else if (bCorpse)
	{
		CorpseHolds.Hold(Object.object_id, OriginAbsolute, Yaw, Min, Max);
	}
	const FVector2D Half = (Max - Min) * .5;
	if (!bCorpse && (Half.GetMax() > MaxHalfExtentCm || Top - Bottom > MaxHeightCm))
	{
		return false;
	}
	const FVector2D Middle = (Max + Min) * .5;
	const FVector HeldAxisX(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
	const FVector HeldAxisY(-HeldAxisX.Y, HeldAxisX.X, 0.0);
	OutFootprint.ObjectId = Object.object_id;
	OutFootprint.CenterAbsoluteCm = OriginAbsolute + HeldAxisX * Middle.X + HeldAxisY * Middle.Y;
	OutFootprint.YawRadians = Yaw;
	OutFootprint.HalfExtentCm = FVector2f(Half);
	return true;
}

void UAcObjectMirror::TickMirroredObject(const FAcAnimatedObjectPresentationFrameV1& PresentedObject,
	FObjectTickPass& Pass)
{
	const AcObject& Obj = PresentedObject.Object;
	if (Obj.cell_id == 0)
	{
		return; // contained / not placed in the world
	}
	Pass.Seen.Add(Obj.object_id);
	if ((Obj.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0u)
	{
		Pass.GiveTargets.Add(Obj.object_id);
	}
	else if (IsLooseObjectFlags(Obj.flags))
	{
		Pass.LooseObjects.Add(Obj.object_id);
	}
	// Published objects remain active residency even when this frame's spawn budget
	// defers them. The asset owner filters first-sight skeletal setups, while retaining
	// a tracked static fallback that a prior SpawnSkeletal attempt already started.
	{
		AcDomainProfile::FScopedMs Scope(Pass.bDomainProfile, Pass.MsTouch);
		// Keep the wield-variant mesh resident too (issue #1515): a stable wielded item does not
		// re-resolve every tick, so touch the same variant key ResolveMirroredMesh caches under.
		Assets->TouchMirroredSetupMeshResidency(
			Obj.setup_id, WieldPlacementVariant(Obj.placement_id, IsHeld(Obj.object_id)));
	}
	// (The player-derived context fields the loop computed here inline -- SeenLandblocks,
	// PlayerLandblock/PlayerCellId, the player UE pose + heading feed -- moved to the
	// subsystem's pre-scan, which runs before dispatch; ADR 0010 P6.)

	// AC global position (meters) = landblock offset + cell-local origin.
	const float LandblockX = static_cast<float>((Obj.cell_id >> 24) & 0xFF);
	const float LandblockY = static_cast<float>((Obj.cell_id >> 16) & 0xFF);
	const FVector AcWorld(
		LandblockX * AcLandblockMeters + Obj.origin.x,
		LandblockY * AcLandblockMeters + Obj.origin.y,
		Obj.origin.z);

	// Single AC->UE convention C = (x, -y, z): AC is right-handed Z-up (m), UE is
	// left-handed Z-up (cm); negating Y flips handedness, Z stays up. The SAME C
	// governs the imported meshes -- datpipe bakes (x,y,z)->(x,z,-y) and UE's glTF
	// importer then applies (x,y,z)->(x,z,y); the composition is exactly C -- so
	// mesh, position, and rotation all live in one frame (no per-object fudge).
	// Minus the world-origin rebase offset (shadow fix) so objects render numerically near the
	// origin where CSM shadow-map precision holds -- see UAcBridgeSubsystem::MaybeRebaseWorldOrigin.
	FVector Location = AcUtil::AcWorldToUe(AcWorld, Pass.Ctx.World);
	// Rotation = AcQuat conjugated by C. For the reflection C=diag(1,-1,1) a rotation
	// (w,x,y,z) maps to (w,-x,y,-z); FQuat(x,-y,z,-w) is its negation, i.e. the same
	// rotation (q == -q). Verified live: player AC yaw -43 deg about Z -> UE yaw +43 deg
	// (matched the follow camera). Objects mirror correctly upright (pitch/roll ~ 0).
	const FQuat Rotation(Obj.rotation.x, -Obj.rotation.y, Obj.rotation.z, -Obj.rotation.w);
	// Imported AC meshes are already in UE units (Interchange meters->cm); the cube
	// fallback is 1 m. Apply the object's AC scale at spawn so a Static primitive never
	// needs a post-registration initialization transform.
	const float ObjScale = (Obj.scale > 0.0f) ? Obj.scale : 1.0f;
	double RoadPavingLift = 0.0;
	{
		const TWeakObjectPtr<AActor>* Known = Actors.Find(Obj.object_id);
		RoadPavingLift = LiftOntoRoadPaving(Obj, Known ? Known->Get() : nullptr, Rotation, ObjScale, Pass.WeatherStreamer, Location);
	}
	const FTransform TargetTransform(Rotation, Location, FVector(ObjScale));
	const bool bWantsStaticPlacement = WantsStaticPlacement(Obj.flags, IsHeld(Obj.object_id));
	const bool bCharacterMover = (Obj.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0u;
	const uint64 PublishedObjectEpoch = PresentedObject.ObjectEpoch;
	if (Actors.Contains(Obj.object_id) &&
		ActorObjectEpochs.FindRef(Obj.object_id) != PublishedObjectEpoch)
	{
		if (Pass.WeatherStreamer)
		{
			Pass.WeatherStreamer->ReleaseSurfaceWeatherInstance(Obj.object_id);
		}
		BeginActorRetire(Obj.object_id, Pass.Presentation.SourceFrameIndex);
		// A new identity draws from its own position: drop the old one's smoothing offset (#7283).
		ForgetRemoteDrawing(Obj.object_id);
		// ... and its corpse patch is measured afresh, not inherited (#7893).
		CorpseFootprintHolds.Forget(Obj.object_id);
	}
	const TWeakObjectPtr<AActor>* Existing = Actors.Find(Obj.object_id);
	AActor* Actor = Existing ? Existing->Get() : nullptr;
	const bool bJustSpawned = (Actor == nullptr);
	bool bSpawnedMeshPending = false; // anchor spawned but its static mesh still async-loading
	if (Actor == nullptr)
	{
		if (!SpawnMirroredActor(Obj, PublishedObjectEpoch, TargetTransform, bWantsStaticPlacement, Pass,
			Actor, bSpawnedMeshPending))
		{
			return; // budget-deferred or a genuine spawn failure: retried next tick, portal held
		}
	}
	// One entry per mirrored object (ADR 0010 P6): all the bookkeeping the old parallel
	// per-object maps carried, erased in a single Remove at despawn. Created here on first
	// sight, exactly where the old maps got their first Add/FindOrAdd.
	FAcActorMirrorState& State = MirrorState.FindOrAdd(Obj.object_id);
	State.RoadPavingLiftCm = RoadPavingLift;
	if (bJustSpawned || State.bRigAwaitsPlayback)
	{
		// #8556: an item sent static for want of playback respawns on its rig once playback appears (native can
		// publish an object a frame before its first cursor). Only this flag retires it, so no other static actor
		// of a rigged Setup (a stranded rig's fallback) can loop.
		const UAcCharacterPresentationDomain* CharPres = Subsystem->GetDomain<UAcCharacterPresentationDomain>();
		const bool bSetupHasRig = CharPres != nullptr && CharPres->HasRuntimeRig(Obj.setup_id);
		const bool bWantsRig = bSetupHasRig &&
			WantsRuntimeRig(Obj, true, CharPres->HasRuntimeDefaultAnimation(Obj.setup_id));
		if (bJustSpawned)
		{
			State.bRigAwaitsPlayback = bSetupHasRig && !bWantsRig && Actor->IsA<AStaticMeshActor>();
		}
		else if (bWantsRig)
		{
			if (Pass.WeatherStreamer)
			{
				Pass.WeatherStreamer->ReleaseSurfaceWeatherInstance(Obj.object_id);
			}
			BeginActorRetire(Obj.object_id, Pass.Presentation.SourceFrameIndex);
			return; // respawns on its rig next tick
		}
	}
	bool bStaticPlacement = false;
	if (!ReconcileMirroredActorState(Obj, Actor, State, bJustSpawned, bSpawnedMeshPending,
		bWantsStaticPlacement, Pass, bStaticPlacement))
	{
		return; // a stranded skeletal anchor was retired; it respawns next tick as the static placeholder
	}

	MoveMirroredActor(Actor, Obj, State, TargetTransform, Location, Rotation, ObjScale,
		bStaticPlacement, bCharacterMover, bJustSpawned, Pass);
	const uint32 PresentationSetupId = AcDarkDestinyScenery::PresentationSetup(Obj.setup_id);
	if (AcSandstoneVariation::IsSupported(PresentationSetupId))
	{
		if (UStaticMeshComponent* Component = Actor->FindComponentByClass<UStaticMeshComponent>())
		{
			// The native placement, not the road-lifted Location: the hidden streamed
			// copy hashes the same point, so ownership changes keep the pattern.
			AcSandstoneVariation::BindStatic(*Component, PresentationSetupId, Obj.cell_id >> 16,
				FVector(Obj.origin.x, Obj.origin.y, Obj.origin.z));
		}
	}

	FAcRestingFootprintV1 Footprint;
	if (MakeRestingFootprint(Obj, Actor, Pass.Ctx.World ? Pass.Ctx.World->OriginLocation : FIntVector::ZeroValue,
		CorpseFootprintHolds, Footprint))
	{
		// Seen from the play camera, grass hides an item drawn lower from about this much farther in front of it.
		constexpr double PressPerLoweredCm = 2.5;
		if (IsLooseObjectFlags(Obj.flags) && State.RestingSupportLiftCm < 0.0)
		{
			Footprint.HalfExtentCm += FVector2f(static_cast<float>(-State.RestingSupportLiftCm * PressPerLoweredCm));
		}
		RestingFootprints.Add(Footprint);
	}

	// Animated render composition is applied later by CharacterPresentation.

	ReconcileMirroredFixture(Actor, Obj, State, Pass);
	SettleGroundItem(*Actor, Obj, TargetTransform, State, bStaticPlacement);
}

bool UAcObjectMirror::SpawnMirroredActor(const AcObject& Obj, uint64 PublishedObjectEpoch,
	const FTransform& TargetTransform, bool bWantsStaticPlacement, FObjectTickPass& Pass,
	AActor*& OutActor, bool& bOutSpawnedMeshPending)
{
	// Frame budget (ADR 0014 P1): once this tick's spawn budget is spent, defer new objects to a
	// later tick. The player is exempt (it gates portal-space release); the floor (MirrorSpawns > 0)
	// guarantees >= 1 spawn/tick. The object stays in Seen (added above) so it is not despawned.
	if (Pass.bDeferNewSpawns || (Obj.object_id != Pass.Ctx.PlayerGuid && Pass.MirrorSpawns > 0 && Pass.MirrorBudgetSec > 0.0
		&& FPlatformTime::Seconds() - Pass.MirrorBudgetStart >= Pass.MirrorBudgetSec))
	{
		Pass.PendingLandblocks.Add((Obj.cell_id >> 16) & 0xFFFFu); // not spawned yet -> hold the portal
		return false; // retried next tick
	}
	// Animated mirrors use the accepted cookless rig corpus; an item that never animates stays static (#8556).
	UAcCharacterPresentationDomain* CharPres =
		Subsystem->GetDomain<UAcCharacterPresentationDomain>();
	const bool bWantsSkeletal = CharPres != nullptr &&
		WantsRuntimeRig(Obj, CharPres->HasRuntimeRig(Obj.setup_id), CharPres->HasRuntimeDefaultAnimation(Obj.setup_id));
	OutActor = bWantsSkeletal
		? SpawnSkeletal(Obj.object_id, Obj.setup_id, Obj.placement_id, TargetTransform, bWantsStaticPlacement, &bOutSpawnedMeshPending)
		: SpawnPlaceholder(Obj.object_id, Obj.setup_id, Obj.placement_id, TargetTransform, bWantsStaticPlacement, &bOutSpawnedMeshPending);
	if (OutActor == nullptr)
	{
		// A genuine spawn failure (World/SpawnActor null, or a skeletal bind failure). Both the
		// static and skeletal paths now return an anchor even while their mesh loads, so a merely
		// PENDING mesh no longer reaches here -- it is held below via bStaticMeshPending /
		// bSkeletalMeshPending. Only an actual failure to produce an actor falls through here.
		Pass.PendingLandblocks.Add((Obj.cell_id >> 16) & 0xFFFFu); // hold the portal until it spawns
		return false;
	}
	Actors.Add(Obj.object_id, OutActor);
	if ((Obj.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0u)
	{
		OutActor->Tags.AddUnique(TEXT("AcCharacterMover"));
	}
	if (NextActorHostGeneration == MAX_uint64)
	{
		UE_LOG(LogAcObjectMirror, Fatal, TEXT("actor host generation exhausted"));
	}
	ActorHostGenerations.Add(Obj.object_id, NextActorHostGeneration++);
	ActorObjectEpochs.Add(Obj.object_id, PublishedObjectEpoch);
	++Pass.MirrorSpawns; // cold-stream profiler
	return true;
}

bool UAcObjectMirror::ReconcileMirroredActorState(const AcObject& Obj, AActor* Actor,
	FAcActorMirrorState& State, bool bJustSpawned, bool bSpawnedMeshPending, bool bWantsStaticPlacement,
	FObjectTickPass& Pass, bool& bOutStaticPlacement)
{
	if (bJustSpawned)
	{
		// Anchor-first (ADR 0014 P2a/P2b amendments): if a spawn path handed us an anchor whose mesh
		// is still loading, remember it so the mesh reconcile below assigns/binds the real mesh once
		// resident and holds the object out of visual realization (portal) until then. The actor's
		// class disambiguates which path is pending -- the skeletal anchor spawns hidden.
		if (Actor->IsA<ASkeletalMeshActor>())
		{
			State.bSkeletalMeshPending = bSpawnedMeshPending;
		}
		else
		{
			State.bStaticMeshPending = bSpawnedMeshPending;
		}
	}
	// Client physics owns the static-vs-mover decision. Skeletal actors always remain
	// Movable because bone animation updates their render state even when their placement
	// does not translate. Static-mesh fixtures stay Static across steady-state ticks so
	// Unreal can retain movable-light shadow caches.
	const bool bStaticPlacement = bWantsStaticPlacement && Actor->IsA<AStaticMeshActor>();
	bOutStaticPlacement = bStaticPlacement;
	const bool bWasStaticPlacement = State.bStaticPlacement;
	if (bWasStaticPlacement && !bStaticPlacement)
	{
		if (USceneComponent* Root = Actor->GetRootComponent())
		{
			Root->SetMobility(EComponentMobility::Movable);
		}
	}
	State.bStaticPlacement = bStaticPlacement;
	bool bSkeletalStranded = false; // a pending skeletal rig resolved to a genuine absence -> retire below
	{
		AcDomainProfile::FScopedMs Scope(Pass.bDomainProfile, Pass.MsMesh);
		// Both reconciles are class-guarded internally (static casts to AStaticMeshActor, skeletal to
		// ASkeletalMeshActor), so exactly one can hold; either holding keeps the object pending.
		const bool bHoldStatic =
			!ApplySwappedStaticMesh(*Actor, Obj, State, Pass, bStaticPlacement) &&
			ReconcileMirroredStaticMesh(Actor, Obj.setup_id, Obj.placement_id, IsHeld(Obj.object_id), State,
				bJustSpawned, bStaticPlacement);
		const bool bHoldSkeletal =
			ReconcileMirroredSkeletalMesh(Actor, Obj.setup_id, Obj.object_id, State, &bSkeletalStranded);
		if (bHoldStatic || bHoldSkeletal)
		{
			Pass.PendingLandblocks.Add((Obj.cell_id >> 16) & 0xFFFFu); // anchor's mesh still loading -> hold portal
		}
	}
	if (bSkeletalStranded)
	{
		// Anchor-first (ADR 0014 P2a): a pending skeletal rig resolved to a genuine absence. Retire the
		// hidden meshless anchor (safe here -- State is unused below) so the still-published object
		// respawns next tick as the visible static placeholder. Release the weather instance first, as
		// the epoch/despawn retires do, since a held pending anchor can acquire a wrapper by object_id.
		if (Pass.WeatherStreamer) { Pass.WeatherStreamer->ReleaseSurfaceWeatherInstance(Obj.object_id); }
		BeginActorRetire(Obj.object_id, Pass.Presentation.SourceFrameIndex);
		return false;
	}
	return true;
}

void UAcObjectMirror::MoveMirroredActor(AActor* Actor, const AcObject& Obj, FAcActorMirrorState& State,
	const FTransform& TargetTransform, const FVector& Location, const FQuat& Rotation, float ObjScale,
	bool bStaticPlacement, bool bCharacterMover, bool bJustSpawned, FObjectTickPass& Pass)
{
	// Transform: an owner's presentation override wins (issue #1504); otherwise static
	// placements settle at their authoritative transform, characters interpolate behind
	// the newest sample, and other movers chase their target.
	const double MoveStart = Pass.bDomainProfile ? FPlatformTime::Seconds() : 0.0;
	const FAcNativeRemoteLandingSample* Landing = Pass.LandingInputs && (Obj.flags & AC_OBJ_NODRAW) == 0
		? Pass.LandingInputs->RemoteLandings.Find(Obj.object_id) : nullptr;
	if (ApplyPresentationTransformOverride(*Actor, Obj.object_id, State, bStaticPlacement))
	{
		// Rendered transform substituted by its owner; nothing else to move.
		RemoteRunningJumps.Remove(Obj.object_id);
		State.RestingSupportLiftCm = 0.0;
		State.NextRestingSupportCheckSeconds = 0.0;
	}
	else if (bStaticPlacement)
	{
		RemoteRunningJumps.Remove(Obj.object_id);
		const FVector Lift(0.0, 0.0, State.RestingSupportLiftCm);
		FTransform Drawn = TargetTransform;
		Drawn.AddToTranslation(Lift);
		SettleStaticPlacement(*Actor, Obj.object_id, State, Drawn, Location);
	}
	else if (bCharacterMover)
	{
		// The bridge can publish at ~100 Hz, but AC advances object transforms at roughly
		// 20-30 Hz. Buffer character observations and interpolate between authoritative poses.
		// The native local player uses a shorter display delay to respond to input without
		// quantizing its visible motion to the physics cadence.
		// SourceEpoch includes bridge, world, and accepted teleport identity; its change above
		// flushes every buffer and makes a real discontinuity an immediate cut.
		State.InterpLastTargetLoc.Reset();
		FTransform Drawn = TargetTransform;
		if (bJustSpawned || State.CharacterMotion.Num() == 0)
		{
			State.CharacterMotion.Reset(TargetTransform, Pass.Ctx.CharacterSourceTimeSeconds(Obj.object_id));
		}
		else
		{
			State.CharacterMotion.Push(TargetTransform, Pass.Ctx.CharacterSourceTimeSeconds(Obj.object_id));
			Drawn = State.CharacterMotion.Sample(Pass.Ctx.CharacterDisplayTimeSeconds(Obj.object_id));
		}
		// #7283 modern remote motion, remote characters only: the local player's own sticky pull feeds what we
		// send, and its view is a later switch. A respawned actor for the same object carries the smoothing on;
		// a new motion source (teleport, world) has already flushed it.
		const FVector Sampled = Drawn.GetLocation();
		const double SampledYaw = Drawn.Rotator().Yaw;
		const bool bRemote = Obj.object_id != Pass.Presentation.PlayerGuid;
		// #7283 option A: draw along the server's own path when there is one; the smoother still glides between
		// that and the simulation.
		FAcServerPathFollower* Path =
			Pass.bModernServerPath && bRemote ? ServerPathFollowers.Find(Obj.object_id) : nullptr;
		if (Path && (Obj.anim_state & 0xFFFFu) == 0x0007u)
		{
			Path->NoteRunSpeed(400.0 * Obj.anim_speed); // RunForward covers 4 m/s per unit of rate
		}
		const TOptional<FAcServerPathPose> OnPath = Path
			? Path->Sample(Pass.ServerPathNowSeconds, Sampled, Pass.ServerPathTuning, Drawn.GetRotation())
			: TOptional<FAcServerPathPose>();
		if (OnPath)
		{
			// Facing too: the client's own heading follows its own path, which is not the one drawn here.
			Drawn.SetLocation(OnPath->Location);
			Drawn.SetRotation(OnPath->Rotation);
		}
		const FAcRemoteErrorSmoother* Smoother = nullptr;
		if (Pass.bModernRemoteSmoothing && bRemote)
		{
			FAcRemoteErrorSmoother& Smoothing = RemoteSmoothers.FindOrAdd(Obj.object_id);
			Drawn.SetLocation(Smoothing.Apply(Drawn.GetLocation(), Pass.Ctx.PresentationNowSeconds,
				AcCrowdTuning::GetSmoother()));
			Smoother = &Smoothing;
		}
		else
		{
			RemoteSmoothers.Remove(Obj.object_id);
		}
		if (OnPath)
		{
			ServerPathOffsets.Add(Obj.object_id, Drawn.GetLocation() - Sampled);
		}
		else
		{
			ServerPathOffsets.Remove(Obj.object_id);
		}
		FAcRemoteRunningJump* Jump = nullptr;
		if (Landing)
		{
			// Keep the prediction in absolute coordinates so rebasing cannot move it.
			const FVector WorldOrigin = Pass.Ctx.World ? FVector(Pass.Ctx.World->OriginLocation) : FVector::ZeroVector;
			Jump = &RemoteRunningJumps.FindOrAdd(Obj.object_id);
			// Absolute UE X/Y are AC centimetres with Y mirrored; the streamer answers in absolute UE centimetres.
			const UAcWorldStreamer* Streamer = Pass.WeatherStreamer;
			const auto GroundHeight = [Streamer](double X, double Y) -> TOptional<double>
			{
				float Height = 0.0f;
				if (Streamer && Streamer->GetTerrainHeightAtAcCm(X, -Y, Height))
				{
					return static_cast<double>(Height);
				}
				return {};
			};
			const FVector Predicted = Jump->Apply(Drawn.GetLocation() + WorldOrigin,
				TargetTransform.GetLocation() + WorldOrigin, Obj, *Landing, Pass.Ctx.PresentationNowSeconds, GroundHeight);
			Drawn.SetLocation(Predicted - WorldOrigin);
		}
		else
		{
			RemoteRunningJumps.Remove(Obj.object_id);
		}
		// #7283 modern landing ease: it bends the local player's drawn path only on Smooth Own Movement's
		// continuous path, adding no delay; on the stepped faithful path every step would read as an impact.
		if (Obj.object_id == Pass.Presentation.PlayerGuid)
		{
			if (Pass.bModernLandingEase && !bJustSpawned && Pass.Ctx.IsSmoothingLocalPlayer(Obj.object_id))
			{
				// On the display clock: a stalled sim holds the path and the ease with it.
				Drawn.SetLocation(LocalPlayerLandingEase.Apply(Drawn.GetLocation(),
					Pass.Ctx.CharacterDisplayTimeSeconds(Obj.object_id), FAcLandingEaseTuning{}));
			}
			else
			{
				LocalPlayerLandingEase.Reset();
			}
			// #7283 modern sticky melee ease, on the same continuous path: the sim's one-step sticky turn and hop.
			if (Pass.bModernStickyEase && !bJustSpawned && Pass.Ctx.IsSmoothingLocalPlayer(Obj.object_id))
			{
				const FAcStickyEasePose Eased = LocalPlayerStickyEase.Apply(Drawn.GetLocation(), Drawn.Rotator().Yaw,
					Pass.Presentation.LocalPlayerStickyTargetId, Pass.Presentation.LocalPlayerSimTimeSeconds,
					Pass.Ctx.CharacterDisplayTimeSeconds(Obj.object_id), FAcStickyEaseTuning::FromConsole());
				FRotator EasedRotation = Drawn.Rotator();
				EasedRotation.Yaw = Eased.Yaw;
				Drawn.SetLocation(Eased.Location);
				Drawn.SetRotation(EasedRotation.Quaternion());
			}
			else
			{
				LocalPlayerStickyEase.Reset();
			}
		}
		if (AcMotionCapture::IsRecording())
		{
			const TOptional<FAcRemoteRunningJumpTrace> Trace = Jump ? Jump->GetTrace() : TOptional<FAcRemoteRunningJumpTrace>();
			AcMotionCapture::RecordCharacter(Obj.object_id, Obj.object_id == Pass.Presentation.PlayerGuid,
				TargetTransform.GetLocation(), Sampled, Drawn.GetLocation(),
				{TargetTransform.Rotator().Yaw, SampledYaw, Drawn.Rotator().Yaw,
					Path ? Path->GetLastState() : EAcServerPathState::None,
					Smoother ? AcMotionCapture::SmootherName(Smoother->GetLastResult()) : TEXT("off"), Trace});
		}
		Actor->SetActorTransform(Drawn);
	}
	else
	{
		RemoteRunningJumps.Remove(Obj.object_id);
		// Preserve the low-latency target chaser for non-character movers. Its distance snap is useful
		// for projectiles and other presentation objects that should not ride the character delay.
		State.CharacterMotion.Reset();
		const bool bTargetJumped = State.InterpLastTargetLoc.IsSet()
			&& FVector::DistSquared(State.InterpLastTargetLoc.GetValue(), Location) > Pass.MirrorSnapStepSq;
		const bool bSnapTransform = bJustSpawned || !State.InterpLastTargetLoc.IsSet() || bTargetJumped;
		const bool bTargetChanged = !State.InterpLastTargetLoc.IsSet() || !State.InterpLastTargetLoc->Equals(Location);
		const FVector PreviousLift(0.0, 0.0, State.RestingSupportLiftCm);
		UpdateRestingSupport(*Actor, Obj, Location, State, bTargetChanged);
		State.InterpLastTargetLoc = Location;

		FVector NewLoc;
		FQuat NewRot;
		if (bSnapTransform)
		{
			NewLoc = Location;
			NewRot = Rotation;
		}
		else
		{
			NewLoc = FMath::VInterpTo(Actor->GetActorLocation() - PreviousLift, Location, Pass.Dt, Pass.MirrorLocInterpSpeed);
			NewRot = FMath::QInterpTo(Actor->GetActorQuat(), Rotation, Pass.Dt, Pass.MirrorRotInterpSpeed);
		}
		NewLoc.Z += State.RestingSupportLiftCm;
		// A converged chaser returns its exact current pose; do not re-dirty the actor's
		// transform (and its render/physics state) for a write that changes nothing.
		if (bSnapTransform || !Actor->GetActorLocation().Equals(NewLoc, KINDA_SMALL_NUMBER) ||
			!Actor->GetActorQuat().Equals(NewRot, KINDA_SMALL_NUMBER) ||
			!Actor->GetActorScale3D().Equals(FVector(ObjScale), KINDA_SMALL_NUMBER))
		{
			Actor->SetActorTransform(FTransform(NewRot, NewLoc, FVector(ObjScale)));
		}
	}
	if (Pass.bDomainProfile) { Pass.MsMove += (FPlatformTime::Seconds() - MoveStart) * 1000.0; }
}

double UAcObjectMirror::GetRestingSupportLift(uint32 ObjectId) const
{
	const FAcActorMirrorState* State = MirrorState.Find(ObjectId);
	return State ? State->RestingSupportLiftCm : 0.0;
}

TOptional<FAcAnimationCursorSampler::FSample> UAcObjectMirror::GetRemoteLandingRunPose(uint32 ObjectId) const
{
	const FAcRemoteRunningJump* Jump = RemoteRunningJumps.Find(ObjectId);
	return Jump ? Jump->GetRunPose() : TOptional<FAcAnimationCursorSampler::FSample>();
}

bool UAcObjectMirror::ApplyPresentationTransformOverride(AActor& Actor, uint32 ObjectId,
	FAcActorMirrorState& State, bool bStaticPlacement)
{
	// Presentation transform override (issue #1504): a creature replacement re-seats this child
	// object on its own fitted hand. Applied here, on the mirror's tick, so neither the chaser nor
	// the static-placement settle fights the owner. Motion history is dropped so a released
	// override snaps back to the client transform, and a static placement is promoted to Movable
	// for as long as the override lasts.
	const FTransform* Override = PresentationTransformOverrides.Find(ObjectId);
	if (Override == nullptr)
	{
		return false;
	}
	State.CharacterMotion.Reset();
	State.InterpLastTargetLoc.Reset();
	if (bStaticPlacement)
	{
		if (USceneComponent* Root = Actor.GetRootComponent())
		{
			Root->SetMobility(EComponentMobility::Movable);
		}
	}
	State.bStaticPlacement = false;
	if (!Actor.GetActorTransform().Equals(*Override, KINDA_SMALL_NUMBER))
	{
		Actor.SetActorTransform(*Override, false, nullptr, ETeleportType::TeleportPhysics);
	}
	return true;
}

bool UAcObjectMirror::IsCorpseHeldForDeath(const FAcCoherentPresentationFrameV1& Presentation, uint32 CorpseId) const
{
	const uint32* DyingId = Presentation.HiddenCorpses.Find(CorpseId);
	if (!DyingId)
	{
		return false;
	}
	const AActor* Dying = FindDyingCreatureActor(*DyingId);
	if (!Dying)
	{
		Dying = FindMirroredActor(*DyingId);
	}
	return Dying && !Dying->IsHidden();
}

void UAcObjectMirror::ShowMirroredActor(uint32 ObjectId)
{
	AActor* Actor = FindMirroredActor(ObjectId);
	if (!Actor)
	{
		return;
	}
	const bool bUnseen = IsInUnseenRoom(ObjectId);
	Actor->SetActorHiddenInGame(bUnseen);
	if (bUnseen)
	{
		Actor->SetActorEnableCollision(false);
		ActorsHiddenInUnseenRooms.Add(Actor);
	}
}

void UAcObjectMirror::HideObjectsInUnseenRooms(const FAcCoherentPresentationFrameV1& Presentation,
	const UAcWorldStreamer* Streamer)
{
	TSet<TWeakObjectPtr<AActor>> Released = MoveTemp(ActorsHiddenInUnseenRooms);
	ActorsHiddenInUnseenRooms.Reset();
	ObjectsInUnseenRooms.Reset();
	const auto IsUnseen = [Streamer](const AcObject& Object)
	{
		return (Object.cell_id & 0xFFFFu) >= 0x100u && Streamer && Streamer->IsRoomUnseenFromOutside(Object.cell_id);
	};
	const auto Hide = [this, &Released](AActor* Actor)
	{
		if (!Actor || (!Released.Remove(Actor) && Actor->IsHidden()))
		{
			return; // not mirrored yet, or another owner hides it
		}
		Actor->SetActorHiddenInGame(true);
		Actor->SetActorEnableCollision(false);
		ActorsHiddenInUnseenRooms.Add(Actor);
	};
	for (const FAcAnimatedObjectPresentationFrameV1& Published : Presentation.Objects)
	{
		if (Published.Object.object_id != Presentation.PlayerGuid && IsUnseen(Published.Object))
		{
			ObjectsInUnseenRooms.Add(Published.Object.object_id);
			Hide(FindMirroredActor(Published.Object.object_id));
		}
	}
	TSet<const AActor*> Dying;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Body : DyingCreatureActors)
	{
		Dying.Add(Body.Value.Get());
	}
	for (const TPair<uint32, FAcAnimatedObjectPresentationFrameV1>& Body : Presentation.DyingCreatures)
	{
		if (IsUnseen(Body.Value.Object))
		{
			Hide(FindDyingCreatureActor(Body.Key));
		}
	}
	for (const TWeakObjectPtr<AActor>& Entry : Released)
	{
		if (AActor* Actor = Entry.Get())
		{
			Actor->SetActorHiddenInGame(false);
			Actor->SetActorEnableCollision(!Dying.Contains(Actor)); // a death pose never collides
		}
	}
}
