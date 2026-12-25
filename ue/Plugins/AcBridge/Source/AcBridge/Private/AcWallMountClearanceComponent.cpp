#include "AcWallMountClearanceComponent.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcObjectMirror.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWallReliefDepth.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"

static TAutoConsoleVariable<bool> CVarWallClearanceEnable(TEXT("ac.WallClearance.Enable"), true,
	TEXT("#3962: move a wall hanging's presentation out in front of Remastered trim it would clip."));
static TAutoConsoleVariable<float> CVarWallClearanceMaxCm(TEXT("ac.WallClearance.MaxCm"), 15.0f,
	TEXT("#3962: the farthest a hanging is moved off its wall; a deeper clash is reported, not moved."));
static TAutoConsoleVariable<float> CVarWallClearanceMarginCm(TEXT("ac.WallClearance.MarginCm"), 0.5f,
	TEXT("#3962: the gap left between a moved hanging's back and the relief in front of its wall."));

/** ACE's Wall Hook weenie (hook, wcid 9686); its item hangs on the wall the hook is mounted on. */
static constexpr uint32 WallHookWeenieClassId = 9686;
/** Thin enough to hang flat on a wall: a scroll, a painting, a plaque, a shield. */
static constexpr double MaxHangingDepthCm = 25.0;
/** A cloth on a rod is deeper: its brackets reach back into the wall and its bounds allow for its swing. */
static constexpr double MaxClothDepthCm = 70.0;
/** A cloth hangs within this of its wall. */
static constexpr double WallSearchCm = 60.0;
/** Authored room geometry: every piece UAcHoltburgPresentationComponent::AddMesh attaches carries it. */
static const FName AuthoredReliefTag(TEXT("MattekarTownSurround"));
/** Rays across the hanging's face: a few columns, inset from its sides, and rows close enough that a
 *  thin horizontal rail or moulding anywhere up its height is crossed (a rail is a few cm tall). */
static constexpr int32 RayColumns = 9;
static constexpr double ColumnInset = 0.1;
static constexpr double RowSpacingCm = 2.0;
static constexpr double RowInsetCm = 0.5;
/** The grid that looks for wall in front of a cloth's face: the corner of one stone can stand through a tear. */
static constexpr double FaceSpacingCm = 1.0;
/** A beam past the cap that crosses this little of a cloth, at the horns of its rod, does not keep the rest hidden. */
static constexpr double IgnoredFaceShare = 0.03;
/** Additions become traceable when their owner draws them, a tick or two after the rendition changes. */
static constexpr double ClearanceSettleSeconds = 2.0;
/** Hangings stop being measured for the frame once this much has gone. A cloth goes on where it stopped on the
 *  next frame (#9177); the rest wait their turn. */
static constexpr double MeasureBudgetMs = 1.0;
/** How often a hanging looks for new walls. */
static constexpr float LookSeconds = 0.25f;
/** One that has to wait looks again within this, however long the queue. */
static constexpr double QueueSeconds = 0.5;
/** Stone is read every few centimetres, so its highest point can stand a little prouder than any reading. */
static constexpr double StoneSlackCm = 1.0;

/** What the hangings have cost this frame, and the most they have cost in one since the last report. */
static uint64 GClearanceFrame = 0;
static double GClearanceFrameMs = 0.0;
static double GClearanceWorstFrameMs = 0.0;

UAcWallMountClearanceComponent::UAcWallMountClearanceComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = LookSeconds;
}

UStaticMeshComponent* UAcWallMountClearanceComponent::GetMesh() const
{
	const AActor* Owner = GetOwner();
	return Owner ? Cast<UStaticMeshComponent>(Owner->GetRootComponent()) : nullptr;
}

static bool AcIsRemasteredWorldArt(const UWorld* World)
{
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Rendition)
	{
		return false;
	}
	for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::WorldArt)
		{
			return Family.Effective == EMattekarRenditionChoiceV1::Remastered;
		}
	}
	return false;
}

bool UAcWallMountClearanceComponent::IsRodHungCloth(const UStaticMesh& Mesh)
{
	const FString Path = Mesh.GetPathName();
	// A banner post carries its own pole and stands away from any wall.
	return (Path.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/TornHangings/")) && !Path.Contains(TEXT("-post/")) &&
		!Path.Contains(TEXT("/great-")) && !Path.Contains(TEXT("/blight-"))) ||
		Path.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/Coverings/scarlet-panel/")) ||
		Path.StartsWith(TEXT("/Game/Mattekar/Rendition/WorldArt/AcademyBanner/"));
}

/** Which way along Axis (world) a cloth faces the room: away from the native wall nearer its pivot. Zero when
 *  neither side has one, or both are as near. A long or bent room's centre can lie behind its own wall. */
static double FindRoomSide(UPrimitiveComponent& Shell, const UStaticMeshComponent& Cloth, const FVector& Axis)
{
	const FVector Center(Cloth.GetComponentLocation().X, Cloth.GetComponentLocation().Y, Cloth.Bounds.Origin.Z);
	const FVector Along = FVector::CrossProduct(FVector::ZAxisVector, Axis);
	const FCollisionQueryParams Trace(SCENE_QUERY_STAT(AcWallClearanceSide), true);
	double Side = 0.0;
	for (const double Across : {-0.3, 0.0, 0.3})
	{
		for (const double Up : {-0.6, 0.0, 0.6})
		{
			const FVector Start = Center + Along * (Across * Cloth.Bounds.BoxExtent.Size2D()) + FVector::ZAxisVector * (Up * Cloth.Bounds.BoxExtent.Z);
			double Gap[2] = {WallSearchCm, WallSearchCm};
			for (const int32 Way : {0, 1})
			{
				FHitResult Hit;
				if (Shell.LineTraceComponent(Hit, Start, Start + Axis * (Way ? WallSearchCm : -WallSearchCm), Trace))
				{
					Gap[Way] = Hit.Distance;
				}
			}
			Side += Gap[1] - Gap[0];
		}
	}
	return Side;
}

void UAcWallMountClearanceComponent::AttachCell(const AActor& Shell, TConstArrayView<TWeakObjectPtr<AActor>> Actors)
{
	if (!Shell.GetRootComponent())
	{
		return;
	}
	// Only a room Remastered presents has relief to clear. Remastered cloth has more depth than the flat card
	// it replaces, so the bare native wall can cut it too, and a room's dressing can arrive after its cloth.
	const bool bDressed = Shell.FindComponentByClass<UAcHoltburgPresentationComponent>() != nullptr;
	for (const TWeakObjectPtr<AActor>& Weak : Actors)
	{
		AActor* Actor = Weak.Get();
		const UStaticMeshComponent* Mesh = Actor ? Cast<UStaticMeshComponent>(Actor->GetRootComponent()) : nullptr;
		if (Mesh && Mesh->GetStaticMesh() && (bDressed || IsRodHungCloth(*Mesh->GetStaticMesh())))
		{
			AttachIfHanging(Shell, *Actor);
		}
	}
}

UAcWallMountClearanceComponent* UAcWallMountClearanceComponent::AttachIfHanging(const AActor& Shell, AActor& Actor,
	bool bOnWallHook)
{
	UStaticMeshComponent* Mesh = &Actor != &Shell ? Cast<UStaticMeshComponent>(Actor.GetRootComponent()) : nullptr;
	if (!Mesh || !Mesh->GetStaticMesh() || !Shell.GetRootComponent() || Actor.FindComponentByClass<UAcWallMountClearanceComponent>())
	{
		return nullptr;
	}
	const FVector Size = Mesh->GetStaticMesh()->GetBoundingBox().GetSize() * Mesh->GetComponentScale().GetAbs();
	const int32 Flat = Size.X <= Size.Y ? 0 : 1;
	const double Depth = Size[Flat];
	// Flat and upright: a hanging, not a crate, a table or a rug. On a wall hook, flat is enough.
	const bool bBroad = bOnWallHook ? FMath::Max(Size[1 - Flat], Size.Z) >= 2.0 * Depth
		: Size[1 - Flat] >= 2.0 * Depth && Size.Z >= 2.0 * Depth;
	const bool bCloth = IsRodHungCloth(*Mesh->GetStaticMesh());
	if (Depth > (bCloth ? MaxClothDepthCm : MaxHangingDepthCm) || !bBroad)
	{
		return nullptr;
	}
	FVector Outward = FVector::ZeroVector;
	Outward[Flat] = 1.0;
	const FVector OutwardWorld = Mesh->GetComponentTransform().TransformVectorNoScale(Outward);
	UPrimitiveComponent* Walls = bCloth ? Cast<UPrimitiveComponent>(Shell.GetRootComponent()) : nullptr;
	double Side = Walls ? FindRoomSide(*Walls, *Mesh, OutwardWorld) : 0.0;
	if (FMath::IsNearlyZero(Side, 1.0))
	{
		Side = FVector::DotProduct(OutwardWorld, Shell.GetRootComponent()->Bounds.Origin - Mesh->Bounds.Origin);
	}
	if (Side < 0.0)
	{
		Outward[Flat] = -1.0;
	}
	// The measurement traces the hanging itself to find its back. A mesh with no query body gets one that
	// answers no channel, so only that direct trace sees it (no camera, picking or world query does).
	if (Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
	{
		Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
		Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	}
	UAcWallMountClearanceComponent* Clearance = NewObject<UAcWallMountClearanceComponent>(&Actor);
	Clearance->OutwardLocal = Outward;
	Clearance->bCloth = bCloth;
	if (bCloth)
	{
		// The wind blows a cloth out into its room, never into its wall (hanging_cloth_motion.py).
		Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WallSide, Outward[Flat]);
	}
	Clearance->NativeLocation = Mesh->GetComponentLocation();
	Actor.AddInstanceComponent(Clearance);
	Clearance->RegisterComponent();
	return Clearance;
}

void UAcWallMountClearanceComponent::AttachHooked(UStaticMeshComponent& Mesh, const AcObject& Object, bool bMeshPending,
	UAcObjectMirror& Mirror)
{
	const FVector Origin(Object.origin.x, Object.origin.y, Object.origin.z);
	AActor* Owner = Mesh.GetOwner();
	if (!Owner || &Mesh != Owner->GetRootComponent())
	{
		return;
	}
	UAcWallMountClearanceComponent* Watching = Owner->FindComponentByClass<UAcWallMountClearanceComponent>();
	const bool bMoved = Watching && (Watching->HookCellId != Object.cell_id || !Watching->HookOrigin.Equals(Origin));
	// Only a wall hook's item hangs against a wall; floor, ceiling, roof and yard hooks seat theirs elsewhere.
	const bool bOnWallHook = Object.weenie_class_id == WallHookWeenieClassId;
	if (!bOnWallHook || !UAcObjectMirror::IsHookPlacement(Object.placement_id) || bMeshPending || bMoved)
	{
		// Off the hook (ACE gives the hook back its own Setup and placement): restore and stop watching. A
		// client move lets go too; the mirror settles the actor at its new place before the next frame's
		// reconcile, which watches it afresh from there.
		if (Watching)
		{
			Watching->DestroyComponent();
		}
		return;
	}
	if (Watching)
	{
		return;
	}
	UWorld* World = Owner->GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	const AActor* Shell = Streamer ? Streamer->FindEnvCellShellActor(Object.cell_id) : nullptr;
	if (!Shell || !Shell->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		return;
	}
	if (UAcWallMountClearanceComponent* Clearance = AttachIfHanging(*Shell, *Owner, /*bOnWallHook=*/true))
	{
		Clearance->Mirror = &Mirror;
		Clearance->MirroredObjectId = Object.object_id;
		Clearance->HookCellId = Object.cell_id;
		Clearance->HookOrigin = Origin;
	}
}

void UAcWallMountClearanceComponent::NotifyReliefChanged(const UPrimitiveComponent& Relief)
{
	const UWorld* World = Relief.GetWorld();
	if (!World || !Relief.ComponentHasTag(AuthoredReliefTag))
	{
		return;
	}
	// Anything that could stand in front of a hanging's back lies within its depth plus the cap.
	const FBox Reach = Relief.Bounds.GetBox().ExpandBy(MaxClothDepthCm + CVarWallClearanceMaxCm.GetValueOnGameThread());
	for (TObjectIterator<UAcWallMountClearanceComponent> It; It; ++It)
	{
		const UStaticMeshComponent* Mesh = It->GetMesh();
		if (It->GetWorld() == World && Mesh && Reach.Intersect(Mesh->Bounds.GetBox()))
		{
			It->SettleUntilSeconds = World->GetTimeSeconds() + ClearanceSettleSeconds;
		}
	}
}

UAcWallMountClearanceComponent::FWalls UAcWallMountClearanceComponent::FindWalls() const
{
	FWalls Found;
	const UStaticMeshComponent* Mesh = GetMesh();
	const UWorld* World = GetWorld();
	if (!Mesh || !Mesh->GetStaticMesh() || !World)
	{
		return Found;
	}
	// Look no farther than the hanging's depth plus the largest push allowed.
	const double Reach = (bCloth ? MaxClothDepthCm : MaxHangingDepthCm) + CVarWallClearanceMaxCm.GetValueOnGameThread() + 1.0;
	const FVector Extent = Mesh->Bounds.BoxExtent + FVector(Reach);
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcWallClearance), false, GetOwner());
	World->OverlapMultiByChannel(Overlaps, Mesh->Bounds.Origin, FQuat::Identity, ECC_Camera,
		FCollisionShape::MakeBox(Extent), Query);
	const FName WallTag = bCloth ? FName(AcDungeonAmbientChannels::DungeonShellTag) : AuthoredReliefTag;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		UPrimitiveComponent* Component = Overlap.GetComponent();
		if (Component && Component->ComponentHasTag(WallTag) && Component->IsVisible() && Component->GetOwner() != GetOwner())
		{
			Found.AddUnique(Component);
		}
	}
	if (bCloth)
	{
		// Much of the stone leaves the camera to the native wall behind it, so no query finds it.
		const FBox Region(Mesh->Bounds.Origin - Extent, Mesh->Bounds.Origin + Extent);
		UAcHoltburgPresentationComponent::ForEachDrawnAddition(*World, [this, &Region, &Found](UStaticMeshComponent& Addition)
		{
			if (Addition.GetOwner() != GetOwner() && Region.Intersect(Addition.Bounds.GetBox()))
			{
				Found.AddUnique(&Addition);
			}
		});
	}
	return Found;
}

double UAcWallMountClearanceComponent::MeasureReliefCm(const FWalls& Walls)
{
	if (!bCloth)
	{
		return MeasureBehindCm(Walls);
	}
	BeginHidden(Walls);
	ReadHidden(UE_BIG_NUMBER);
	const double Hidden = GetHiddenCm();
	Front.Reset();
	return Hidden;
}

TSharedRef<FAcWallReliefDepth> UAcWallMountClearanceComponent::MakeGrid() const
{
	const UStaticMeshComponent& Mesh = *GetMesh();
	FTransform Native = Mesh.GetComponentTransform();
	Native.SetLocation(NativeLocation);
	const FVector Outward = Native.TransformVectorNoScale(OutwardLocal).GetSafeNormal();
	const FVector Up = Native.TransformVectorNoScale(FVector::ZAxisVector).GetSafeNormal();
	const FTransform Frame(FRotationMatrix::MakeFromYZ(Outward, Up).ToQuat(), NativeLocation);
	const FBox Box = Mesh.GetStaticMesh()->GetBoundingBox().TransformBy(Native * Frame.Inverse());
	// Look out past the face by the largest push.
	const double Reach = Box.Max.Y + CVarWallClearanceMaxCm.GetValueOnGameThread() + 1.0;
	return MakeShared<FAcWallReliefDepth>(Frame, FVector2D(Box.Min.X, Box.Min.Z), FVector2D(Box.Max.X, Box.Max.Z), FaceSpacingCm, Box.Min.Y, Reach);
}

TSharedRef<FAcWallReliefDepth> UAcWallMountClearanceComponent::FindFace() const
{
	using FFaceKey = TTuple<TObjectKey<UStaticMesh>, FVector, FVector>;
	static TMap<FFaceKey, TWeakPtr<FAcWallReliefDepth>> Faces;
	const UStaticMeshComponent& Mesh = *GetMesh();
	TWeakPtr<FAcWallReliefDepth>& Known = Faces.FindOrAdd(FFaceKey(Mesh.GetStaticMesh(), OutwardLocal, Mesh.GetComponentScale()));
	if (const TSharedPtr<FAcWallReliefDepth> Shared = Known.Pin())
	{
		return Shared.ToSharedRef();
	}
	FTransform Native = Mesh.GetComponentTransform();
	Native.SetLocation(NativeLocation);
	const TSharedRef<FAcWallReliefDepth> New = MakeGrid();
	New->Add(Mesh, Native, /*bWithCutouts=*/true);
	Known = New;
	return New;
}

void UAcWallMountClearanceComponent::BeginHidden(const FWalls& Walls)
{
	Front.Reset();
	const UStaticMeshComponent* Mesh = GetMesh();
	if (!Mesh || !Mesh->GetStaticMesh() || Walls.IsEmpty())
	{
		return;
	}
	Face = FindFace();
	Front = MakeGrid();
	for (const TWeakObjectPtr<UPrimitiveComponent>& Weak : Walls)
	{
		if (const UStaticMeshComponent* Wall = Cast<UStaticMeshComponent>(Weak.Get()))
		{
			Front->Add(*Wall);
		}
	}
}

bool UAcWallMountClearanceComponent::ReadHidden(double UntilSeconds)
{
	return !Front || (Face->Read(UntilSeconds) && Front->Read(UntilSeconds));
}

double UAcWallMountClearanceComponent::GetHiddenCm() const
{
	if (!Front || !Face->HasRead())
	{
		return 0.0;
	}
	const double Farthest = CVarWallClearanceMaxCm.GetValueOnGameThread() - CVarWallClearanceMarginCm.GetValueOnGameThread();
	double Hidden = 0.0;
	double Deepest = 0.0;
	int32 Drawn = 0;
	int32 PastCap = 0;
	for (int32 Index = 0; Index < Face->Num(); ++Index)
	{
		if (Face->GetDepth(Index) == FAcWallReliefDepth::Nothing)
		{
			continue;
		}
		++Drawn;
		const double Behind = Front->GetDepth(Index) - Face->GetDepth(Index);
		Deepest = FMath::Max(Deepest, Behind);
		if (Behind > Farthest)
		{
			++PastCap;
		}
		else
		{
			Hidden = FMath::Max(Hidden, Behind);
		}
	}
	return PastCap > IgnoredFaceShare * Drawn ? Deepest : Hidden;
}

double UAcWallMountClearanceComponent::MeasureBehindCm(const FWalls& Walls) const
{
	const UStaticMeshComponent* Mesh = GetMesh();
	if (!Mesh || !Mesh->GetStaticMesh())
	{
		return 0.0;
	}
	FTransform Native = Mesh->GetComponentTransform();
	Native.SetLocation(NativeLocation);
	const FBox Box = Mesh->GetStaticMesh()->GetBoundingBox();
	const int32 Flat = FMath::Abs(OutwardLocal.X) > 0.5 ? 0 : 1;
	const int32 Across = 1 - Flat;
	const double Sign = OutwardLocal[Flat];
	const double Back = Sign > 0.0 ? Box.Min[Flat] : Box.Max[Flat];
	const FVector Outward = Native.TransformVectorNoScale(OutwardLocal).GetSafeNormal();
	const double ScaleAlong = FMath::Max(Native.GetScale3D().GetAbs()[Flat], UE_KINDA_SMALL_NUMBER);
	// Look no farther in front of the back than the hanging's depth plus the largest push allowed.
	const double ReachLocal = (Box.GetSize()[Flat] * ScaleAlong + CVarWallClearanceMaxCm.GetValueOnGameThread() + 1.0) / ScaleAlong;

	TArray<UPrimitiveComponent*, TInlineAllocator<8>> Relief;
	for (const TWeakObjectPtr<UPrimitiveComponent>& Weak : Walls)
	{
		if (UPrimitiveComponent* Component = Weak.Get()) { Relief.Add(Component); }
	}
	if (Relief.IsEmpty())
	{
		return 0.0;
	}
	FCollisionQueryParams Trace(SCENE_QUERY_STAT(AcWallClearanceRay), true, GetOwner());
	UStaticMeshComponent* Item = GetMesh();
	// The relief in front of the box's back on any ray (the fallback when the item cannot be traced), and,
	// on rays that cross the item itself, how far the relief stands in front of the item's own back there.
	double DeepestOverBox = 0.0;
	double DeepestOverItem = 0.0;
	bool bItemTraced = false;
	const double ScaleZ = FMath::Max(Native.GetScale3D().GetAbs().Z, UE_KINDA_SMALL_NUMBER);
	const double Bottom = Box.Min.Z + RowInsetCm / ScaleZ;
	const double Top = Box.Max.Z - RowInsetCm / ScaleZ;
	const int32 Rows = FMath::Clamp(FMath::CeilToInt32((Top - Bottom) * ScaleZ / RowSpacingCm), 1, 256) + 1;
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		for (int32 Column = 0; Column < RayColumns; ++Column)
		{
			const double U = FMath::Lerp(ColumnInset, 1.0 - ColumnInset, Column / double(RayColumns - 1));
			FVector Local;
			Local[Across] = FMath::Lerp(Box.Min[Across], Box.Max[Across], U);
			Local.Z = FMath::Lerp(Bottom, Top, Row / double(Rows - 1));
			Local[Flat] = Back;
			const FVector BackPoint = Native.TransformPosition(Local);
			Local[Flat] = Back + Sign * ReachLocal;
			const FVector Start = Native.TransformPosition(Local);
			// Just behind the back: the wall it hangs on is not relief.
			const FVector End = BackPoint - Outward * 1.0;
			TOptional<double> ReliefDepth;
			for (UPrimitiveComponent* Component : Relief)
			{
				FHitResult Hit;
				if (Component->LineTraceComponent(Hit, Start, End, Trace))
				{
					ReliefDepth = FMath::Max(ReliefDepth.Get(-UE_BIG_NUMBER), FVector::DotProduct(Hit.ImpactPoint - BackPoint, Outward));
				}
			}
			// The item's back on this ray, seen from the wall; the item may already be pushed, so measure it
			// from its native place.
			FHitResult ItemHit;
			const bool bOnItem = Item->LineTraceComponent(ItemHit, End, Start, Trace);
			bItemTraced |= bOnItem;
			if (!ReliefDepth.IsSet())
			{
				continue;
			}
			DeepestOverBox = FMath::Max(DeepestOverBox, ReliefDepth.GetValue());
			if (bOnItem)
			{
				const double ItemBack = FVector::DotProduct(ItemHit.ImpactPoint - BackPoint, Outward) - AppliedOffsetCm;
				DeepestOverItem = FMath::Max(DeepestOverItem, ReliefDepth.GetValue() - ItemBack);
			}
		}
	}
	// A sparse hanging (a bow's two limbs) fills little of its box: relief crossing the empty part does not
	// touch it. Only an item that cannot be traced is measured by its box.
	return bItemTraced ? DeepestOverItem : DeepestOverBox;
}

void UAcWallMountClearanceComponent::PushMirrorOverride() const
{
	UAcObjectMirror* Owner = Mirror.Get();
	const AActor* Actor = GetOwner();
	if (!Owner || !Actor)
	{
		return;
	}
	if (AppliedOffsetCm <= 0.0)
	{
		Owner->ClearPresentationTransformOverride(MirroredObjectId);
		return;
	}
	FTransform Pushed = Actor->GetActorTransform();
	Pushed.SetLocation(NativeLocation + Pushed.TransformVectorNoScale(OutwardLocal).GetSafeNormal() * AppliedOffsetCm);
	Owner->SetPresentationTransformOverride(MirroredObjectId, Pushed);
}

void UAcWallMountClearanceComponent::Apply(double OffsetCm)
{
	UStaticMeshComponent* Mesh = GetMesh();
	if (!Mesh || FMath::IsNearlyEqual(OffsetCm, AppliedOffsetCm, 0.05))
	{
		return;
	}
	if (Mirror.IsValid())
	{
		// The mirror settles a static placement back to the client transform every tick; it applies an
		// override on that same tick instead (#1504).
		AppliedOffsetCm = OffsetCm;
		PushMirrorOverride();
		return;
	}
	if (OffsetCm > 0.0 && Mesh->Mobility != EComponentMobility::Movable)
	{
		// Streamed statics register Static; only a hanging that has to move pays for Movable.
		Mesh->SetMobility(EComponentMobility::Movable);
	}
	const FVector Outward = Mesh->GetComponentTransform().TransformVectorNoScale(OutwardLocal).GetSafeNormal();
	Mesh->SetWorldLocation(NativeLocation + Outward * OffsetCm);
	AppliedOffsetCm = OffsetCm;
}

void UAcWallMountClearanceComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bNow = CVarWallClearanceEnable.GetValueOnGameThread() && AcIsRemasteredWorldArt(World);
	const double Now = World->GetTimeSeconds();
	if (!bObserved || bNow != bRemastered)
	{
		bObserved = true;
		bRemastered = bNow;
		SettleUntilSeconds = Now + ClearanceSettleSeconds;
	}
	if (Now > SettleUntilSeconds && !Front)
	{
		return;
	}
	if (bRemastered)
	{
		// Reading a room's stone costs milliseconds: measure once for each set of walls, and share a
		// frame's budget out, so a hall of banners streams in without a hitch and torches do not hold it up.
		if (GClearanceFrame != GFrameCounter)
		{
			GClearanceFrame = GFrameCounter;
			GClearanceFrameMs = 0.0;
		}
		if (GClearanceFrameMs >= MeasureBudgetMs)
		{
			SettleUntilSeconds = FMath::Max(SettleUntilSeconds, Now + QueueSeconds);
			return;
		}
		const double Start = FPlatformTime::Seconds();
		const bool bGoingOn = Front.IsValid();
		bool bNewWalls = bGoingOn;
		if (!bGoingOn)
		{
			FWalls Walls = FindWalls();
			bNewWalls = !bMeasured || Walls != Measured;
			Measured = MoveTemp(Walls);
			if (bNewWalls)
			{
				LastMeasureMs = 0.0;
				if (bCloth)
				{
					BeginHidden(Measured);
				}
			}
		}
		const bool bRead = ReadHidden(Start + (MeasureBudgetMs - GClearanceFrameMs) / 1000.0);
		if (bNewWalls && bRead)
		{
			LastReliefCm = bCloth ? GetHiddenCm() : MeasureBehindCm(Measured);
			Front.Reset();
		}
		const double SpentMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		LastMeasureMs += bNewWalls ? SpentMs : 0.0;
		GClearanceFrameMs += SpentMs;
		GClearanceWorstFrameMs = FMath::Max(GClearanceWorstFrameMs, GClearanceFrameMs);
		if (!bRead)
		{
			SettleUntilSeconds = FMath::Max(SettleUntilSeconds, Now + QueueSeconds);
		}
		if (bRead == bGoingOn)
		{
			// A reading under way goes on every frame.
			SetComponentTickIntervalAndCooldown(bRead ? LookSeconds : 0.0f);
		}
		if (!bRead || !bNewWalls)
		{
			return;
		}
	}
	else
	{
		LastReliefCm = 0.0;
		if (Front)
		{
			Front.Reset();
			SetComponentTickIntervalAndCooldown(LookSeconds);
		}
	}
	bMeasured = bRemastered;
	const double Wanted = LastReliefCm > 0.0 ? LastReliefCm + CVarWallClearanceMarginCm.GetValueOnGameThread() : 0.0;
	if (Wanted > CVarWallClearanceMaxCm.GetValueOnGameThread())
	{
		if (!bOverCapReported)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("[wall-clearance] %s at %s: the wall stands %.1f cm in front of it, "
				"past ac.WallClearance.MaxCm; left in place (#3962)."), *DescribeSource(), *NativeLocation.ToCompactString(), LastReliefCm);
			bOverCapReported = true;
		}
		Apply(0.0);
		return;
	}
	Apply(bCloth && Wanted > 0.0 ? FMath::Min(Wanted + StoneSlackCm, static_cast<double>(CVarWallClearanceMaxCm.GetValueOnGameThread())) : Wanted);
}

void UAcWallMountClearanceComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (UAcObjectMirror* Owner = Mirror.Get())
	{
		// Always let go of a mirrored push: an actor the mirror rebuilds for the same object must start
		// from the client transform, not inherit this one.
		Owner->ClearPresentationTransformOverride(MirroredObjectId);
	}
	else if (!bDestroyingHierarchy && !AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Apply(0.0);
	}
	// A room can go while its walls are still being read (#9177).
	Front.Reset();
	Face.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FString UAcWallMountClearanceComponent::DescribeSource() const
{
	// The streamer tags each static with its retail model (AcSource_0x...); the mesh name is a transient one.
	if (MirroredObjectId != 0)
	{
		return FString::Printf(TEXT("hooked object 0x%08X"), MirroredObjectId);
	}
	if (const UStaticMeshComponent* Mesh = GetMesh())
	{
		for (const FName& Tag : Mesh->ComponentTags)
		{
			if (Tag.ToString().StartsWith(TEXT("AcSource_")))
			{
				return Tag.ToString();
			}
		}
	}
	return GetNameSafe(GetOwner());
}

void UAcWallMountClearanceComponent::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	Super::ApplyWorldOffset(InOffset, bWorldShift);
	// An origin rebase moves the mesh; the native place it is measured from moves with it, and so does a
	// mirrored push, which the mirror holds as a world transform.
	NativeLocation += InOffset;
	if (Mirror.IsValid() && AppliedOffsetCm > 0.0)
	{
		PushMirrorOverride();
	}
}

struct FAcWallMountClearanceReport
{
	static void Run(UWorld* World)
	{
		int32 Hangings = 0;
		int32 Moved = 0;
		int32 OverCap = 0;
		const double Cap = CVarWallClearanceMaxCm.GetValueOnGameThread();
		for (TObjectIterator<UAcWallMountClearanceComponent> It; It; ++It)
		{
			const UAcWallMountClearanceComponent& Clearance = **It;
			if (Clearance.GetWorld() != World)
			{
				continue;
			}
			++Hangings;
			const bool bOverCap = Clearance.LastReliefCm + CVarWallClearanceMarginCm.GetValueOnGameThread() > Cap;
			Moved += Clearance.AppliedOffsetCm > 0.0 ? 1 : 0;
			OverCap += bOverCap ? 1 : 0;
			if (Clearance.AppliedOffsetCm > 0.0 || bOverCap)
			{
				UE_LOG(LogAcWorldStream, Display, TEXT("[wall-clearance] %s at %s: relief %.1f cm, moved %.1f cm, measured in %.1f ms%s"),
					*Clearance.DescribeSource(), *Clearance.NativeLocation.ToCompactString(),
					Clearance.LastReliefCm, Clearance.AppliedOffsetCm, Clearance.LastMeasureMs, bOverCap ? TEXT(" (over the cap: left in place)") : TEXT(""));
			}
		}
		UE_LOG(LogAcWorldStream, Display, TEXT("[wall-clearance] %d hanging(s) watched, %d moved, %d over the cap, at most %.1f ms in one frame since the last report"),
			Hangings, Moved, OverCap, GClearanceWorstFrameMs);
		GClearanceWorstFrameMs = 0.0;
	}
};

static FAutoConsoleCommandWithWorldAndArgs GAcWallClearanceReport(TEXT("ac.WallClearance.Report"),
	TEXT("#3962: list the wall hangings moved in front of Remastered relief, and any past the cap."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		FAcWallMountClearanceReport::Run(World);
	}));
