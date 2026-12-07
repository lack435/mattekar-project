#include "AcDrudgeSecretDoor.h"
#include "AcBridgeSubsystem.h"
#include "AcDrudgeCitadel.h"
#include "AcDungeonFeatures.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Math/RotationMatrix.h"

static constexpr uint32 SecretDoorSetups[] = {0x02000FF1, 0x02000FF2, 0x02000FE7};

// FAcActorMirrorState::SecretDoorSource: the door's own drawing handed to its facings, and what to restore.
static constexpr uint8 SourceHandedOver = 1 << 0;
static constexpr uint8 SourceMainPass = 1 << 1;
static constexpr uint8 SourceDepthPass = 1 << 2;
static constexpr uint8 SourceShadow = 1 << 3;

bool AcDrudgeSecretDoor::IsSecretDoor(uint32 SetupId)
{
	for (const uint32 Setup : SecretDoorSetups)
	{
		if (Setup == SetupId)
		{
			return true;
		}
	}
	return false;
}

namespace
{
	/** The stone for one fitted side of the door's opening, the lining whose ambient it takes, and the way into the
	 *  cell from the opening's plane (world, level). */
	struct FFacing
	{
		const UStaticMeshComponent* Lining = nullptr;
		FTransform Placement;
		FVector Inward = FVector::ZeroVector;
	};
}

// The stone's open face: 3.33 m wide (a passage's width), its middle at -Y of its frame, looking toward +Y.
static constexpr double FaceOffsetCm = 500.0 / 3.0;
static constexpr double FaceWidthM = 2.0 * FaceOffsetCm / 100.0;
static constexpr double FaceWidthToleranceM = 0.1;
// How far a door's origin may stand from the opening's foot in plan (a door stands a little to one side of the
// portal), and from its sill in height.
static constexpr double OpeningReachCm = 40.0;
static constexpr double OpeningFloorToleranceCm = 20.0;
// How far into the one fitted cell a door's origin may stand and still leave its slab behind the stone.
static constexpr double DoorInsideToleranceCm = 2.0;

/** A cell's shape features, extracted once per native input (AcDungeonFeatures::Key) for the few cells around the
 *  secret doors. The key names the shape and the polygons it opens, not the exported geometry, so the cache lasts only
 *  as long as the cells it was read from: one streamer and one env-cell session. Game thread. */
static const AcDungeonFeatures::FShapeFeatures& FeaturesOf(const FAcEnvCell& Cell, const UAcWorldStreamer& Streamer)
{
	static TMap<FSHAHash, AcDungeonFeatures::FShapeFeatures> Cache;
	static TWeakObjectPtr<const UAcWorldStreamer> CacheStreamer;
	static uint32 CacheSession = 0;
	if (CacheStreamer.Get() != &Streamer || CacheSession != Streamer.GetEnvCellSession())
	{
		Cache.Reset();
		CacheStreamer = &Streamer;
		CacheSession = Streamer.GetEnvCellSession();
	}
	const FSHAHash Key = AcDungeonFeatures::Key(Cell);
	if (const AcDungeonFeatures::FShapeFeatures* Known = Cache.Find(Key))
	{
		return *Known;
	}
	return Cache.Add(Key, AcDungeonFeatures::Extract(Cell));
}

/** The stone closing the passage-wide side opening of Cell (built as Shell) that a door at Door stands in, facing
 *  into the cell; none when the kit does not line the cell or no such opening is there. */
static bool FindFacing(const AActor& Shell, const FAcEnvCell& Cell, const FVector& Door, const UAcWorldStreamer& Streamer,
	FFacing& OutFacing)
{
	const UStaticMeshComponent* Lining = AcDrudgeCitadel::FindLining(Shell);
	if (!Lining)
	{
		return false;
	}
	// The shell's frame takes cell-local AC metres to the world through UE's reflected Y.
	const FTransform& Frame = Shell.GetActorTransform();
	const FVector AcToUe(100.0, -100.0, 100.0);
	// The opening nearest the door: a doorway mouth is a thin cell with an opening at each end, both within reach.
	const AcDungeonFeatures::FOpening* Nearest = nullptr;
	FVector NearestFoot = FVector::ZeroVector;
	double NearestDistance = OpeningReachCm;
	for (const AcDungeonFeatures::FOpening& Opening : FeaturesOf(Cell, Streamer).Openings)
	{
		if (Opening.Kind != AcDungeonFeatures::EOpening::Side || !Opening.bResolved ||
			!FMath::IsNearlyEqual(Opening.Width(), FaceWidthM, FaceWidthToleranceM))
		{
			continue;
		}
		const FVector Foot = Frame.TransformPosition((Opening.JambA + Opening.JambB) * 0.5 * AcToUe);
		const double Distance = FVector::Dist2D(Foot, Door);
		if (Distance <= NearestDistance && FMath::Abs(Foot.Z - Door.Z) <= OpeningFloorToleranceCm)
		{
			Nearest = &Opening;
			NearestFoot = Foot;
			NearestDistance = Distance;
		}
	}
	if (!Nearest)
	{
		return false;
	}
	const FVector Inward = Frame.TransformVectorNoScale(FVector(Nearest->Inward.X, -Nearest->Inward.Y, 0.0)).GetSafeNormal2D();
	// The stone's +Y onto the way into the cell, the middle of its face onto the opening's foot.
	const FQuat Turn = FRotationMatrix::MakeFromYZ(Inward, FVector::UpVector).ToQuat();
	OutFacing = FFacing{Lining, FTransform(Turn, NearestFoot + Turn.RotateVector(FVector(0.0, FaceOffsetCm, 0.0))), Inward};
	return true;
}

/** The stone for each fitted side of the opening a door at Door stands in: from its own cell and the cells it opens
 *  onto, at most one per cell and two in all. */
static TArray<FFacing, TInlineAllocator<2>> FindFacings(uint32 CellId, const FVector& Door, const UAcWorldStreamer& Streamer)
{
	TArray<uint32, TInlineAllocator<8>> Cells{CellId};
	if (const FAcEnvCell* Host = Streamer.FindEnvCellData(CellId))
	{
		for (const FAcEnvCellPortal& Opening : Host->Portals)
		{
			if (Opening.OtherCell != 0xffff)
			{
				Cells.AddUnique((CellId & 0xffff0000u) | Opening.OtherCell);
			}
		}
	}
	TArray<FFacing, TInlineAllocator<2>> Result;
	for (const uint32 Cell : Cells)
	{
		const AActor* Shell = Streamer.FindEnvCellShellActor(Cell);
		const FAcEnvCell* Data = Shell ? Streamer.FindEnvCellData(Cell) : nullptr;
		FFacing Facing;
		if (Data && FindFacing(*Shell, *Data, Door, Streamer, Facing))
		{
			Result.Add(Facing);
			if (Result.Num() == 2)
			{
				break;
			}
		}
	}
	// With one side fitted the slab keeps drawing for the other, so the stone must stand in front of it: a door inside
	// the fitted cell (the cultist pit door, #4729) would show around and above the stone. It keeps its retail face.
	if (Result.Num() == 1)
	{
		const FVector Face = Result[0].Placement.TransformPosition(FVector(0.0, -FaceOffsetCm, 0.0));
		if (FVector::DotProduct(Door - Face, Result[0].Inward) > DoorInsideToleranceCm)
		{
			Result.Reset();
		}
	}
	return Result;
}

static void Release(TWeakObjectPtr<UStaticMeshComponent>& Facing)
{
	if (UStaticMeshComponent* Component = Facing.Get())
	{
		Component->DestroyComponent();
	}
	Facing.Reset();
}

/** Keep Facing drawn at Placement with Lining's dungeon ambient channels, creating it on Actor when missing. */
static void Present(TWeakObjectPtr<UStaticMeshComponent>& Facing, AActor& Actor, UStaticMesh& Mesh,
	const UStaticMeshComponent& Lining, const FTransform& Placement)
{
	UStaticMeshComponent* Component = Facing.Get();
	if (!Component)
	{
		Component = NewObject<UStaticMeshComponent>(&Actor, NAME_None, RF_Transient);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(&Mesh);
		// Presentation only: the door's own body keeps its collision, its camera proxies and its use.
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		// Shallow dressing, as the kit's linings are: no Lumen cards or distance field.
		Component->bAffectDistanceFieldLighting = false;
		Component->bAffectDynamicIndirectLighting = false;
		// One-sided stone: light from the far side must not leak through its joints, nor between two back to back.
		Component->bCastShadowAsTwoSided = true;
		Component->SetupAttachment(Actor.GetRootComponent());
		Component->SetUsingAbsoluteLocation(true);
		Component->SetUsingAbsoluteRotation(true);
		Component->SetUsingAbsoluteScale(true);
		Component->RegisterComponent();
		Facing = Component;
	}
	Component->SetLightingChannels(Lining.LightingChannels.bChannel0, Lining.LightingChannels.bChannel1,
		Lining.LightingChannels.bChannel2);
	if (!Component->GetComponentTransform().Equals(Placement, 0.01))
	{
		Component->SetWorldTransform(Placement);
	}
}

/** With both sides closed by stone the door's own slab, which stands just inside the arm, would show in front of the
 *  arm's stone: its drawing is handed over. It keeps animating, colliding and taking its use. */
static void HandOverSource(AActor& Actor, FAcActorMirrorState& State, bool bHandOver)
{
	UPrimitiveComponent* Source = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
	const bool bApplied = (State.SecretDoorSource & SourceHandedOver) != 0;
	if (!Source || bHandOver == bApplied)
	{
		return;
	}
	if (bHandOver)
	{
		State.SecretDoorSource = SourceHandedOver | (Source->bRenderInMainPass ? SourceMainPass : 0) |
			(Source->bRenderInDepthPass ? SourceDepthPass : 0) | (Source->CastShadow ? SourceShadow : 0);
		Source->SetRenderInMainPass(false);
		Source->SetRenderInDepthPass(false);
		Source->SetCastShadow(false);
		return;
	}
	Source->SetRenderInMainPass((State.SecretDoorSource & SourceMainPass) != 0);
	Source->SetRenderInDepthPass((State.SecretDoorSource & SourceDepthPass) != 0);
	Source->SetCastShadow((State.SecretDoorSource & SourceShadow) != 0);
	State.SecretDoorSource = 0;
}

bool AcDrudgeSecretDoor::ClosesFittedMouth(uint32 CellId, const FVector& Door, const UAcWorldStreamer& Streamer)
{
	return !FindFacings(CellId, Door, Streamer).IsEmpty();
}

void AcDrudgeSecretDoor::Reconcile(AActor& Actor, const AcObject& Object, UAcBridgeSubsystem& Bridge, FAcActorMirrorState& State)
{
	const UAcWorldStreamer* Streamer = Bridge.GetDomain<UAcWorldStreamer>();
	// An open secret door is NODRAW (and ethereal) in AC: the wall is gone, and so is its stone.
	const bool bClosed = IsSecretDoor(Object.setup_id) && !(Object.flags & AC_OBJ_NODRAW) && !State.bSkeletalMeshPending &&
		!Actor.IsHidden();
	TArray<FFacing, TInlineAllocator<2>> Facings;
	if (bClosed && Streamer)
	{
		Facings = FindFacings(Object.cell_id, Actor.GetActorLocation(), *Streamer);
	}
	UStaticMesh* Mesh = Facings.IsEmpty() ? nullptr : AcDrudgeCitadel::SecretDoorFacing();
	TWeakObjectPtr<UStaticMeshComponent>* Slots[] = {&State.SecretDoorFacing, &State.SecretDoorOtherFacing};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Slots); ++Index)
	{
		if (Mesh && Facings.IsValidIndex(Index))
		{
			Present(*Slots[Index], Actor, *Mesh, *Facings[Index].Lining, Facings[Index].Placement);
		}
		else
		{
			Release(*Slots[Index]);
		}
	}
	HandOverSource(Actor, State, State.SecretDoorFacing.IsValid() && State.SecretDoorOtherFacing.IsValid());
}
