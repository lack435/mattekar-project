#include "AcRestingPropSettleComponent.h"

#include "AcBridgeLog.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcWallMountClearanceComponent.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcMeshGeometry.h"

static TAutoConsoleVariable<bool> CVarPropSettleEnable(TEXT("ac.PropSettle.Enable"), true,
	TEXT("#3966: present a small resting prop on the drawn surface under it, outside Classic."));
// Retail floats tavern goods about 10 cm over their table or shelf (the pies over the shelf in 0x7ACA0110 by
// 9.5, #4328; the steins on its tables by 9.8, which the authored-prop settle reaches with 12).
static TAutoConsoleVariable<float> CVarPropSettleMaxDropCm(TEXT("ac.PropSettle.MaxDropCm"), 12.0f,
	TEXT("#3966: the widest gap under a prop that is closed by lowering it; a wider one is reported."));
static TAutoConsoleVariable<float> CVarPropSettleMaxRaiseCm(TEXT("ac.PropSettle.MaxRaiseCm"), 5.0f,
	TEXT("#3966: the farthest a surface may stand proud of a prop's base and still lift it; deeper is reported."));
static TAutoConsoleVariable<float> CVarPropSettleMaxSizeCm(TEXT("ac.PropSettle.MaxSizeCm"), 50.0f,
	TEXT("#3966: a static is a resting prop when its bounds are no larger than this along every axis."));

/** How far below a prop's base a surface still counts as the one it was meant to rest on; a gap past the
 *  drop limit but within this is reported, and nothing within it (a hanging lamp) is left silently. */
static constexpr double ReportDepthCm = 30.0;
/** A gap this small is already resting: no move. */
static constexpr double RestingToleranceCm = 0.2;
/** Columns across the footprint (a 3 x 3 grid, inset from its edges): enough to find a rim or a foot, and
 *  cheap enough to repeat for every prop of a room that streams in. */
static constexpr int32 RayGrid = 3;
static constexpr double GridInset = 0.15;
/** Walk past this many rejected hits (portal sections, hidden sources) before giving up on a column. */
static constexpr int32 MaxRejectedHits = 8;
/** Surfaces become traceable when their owner draws them, a tick or two after the rendition changes; a
 *  freshly streamed room keeps building for a little longer. */
static constexpr double SettleSeconds = 2.0;
static constexpr double FirstSettleSeconds = 5.0;
/** The tag the world streamer puts on each landblock's terrain actor (SpawnTerrain). */
static const FName TerrainSurfaceTag(TEXT("AcTerrainSurface"));

UAcRestingPropSettleComponent::UAcRestingPropSettleComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.25f;
}

UStaticMeshComponent* UAcRestingPropSettleComponent::GetMesh() const
{
	const AActor* Owner = GetOwner();
	return Owner ? Cast<UStaticMeshComponent>(Owner->GetRootComponent()) : nullptr;
}

static uint8 AcEffectiveWorldArt(const UWorld* World)
{
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (Rendition)
	{
		for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				return static_cast<uint8>(Family.Effective);
			}
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

void UAcRestingPropSettleComponent::AttachCell(const AActor& Shell, TConstArrayView<TWeakObjectPtr<AActor>> Actors)
{
	for (const TWeakObjectPtr<AActor>& Weak : Actors)
	{
		AActor* Actor = Weak.Get();
		if (Actor && Actor != &Shell)
		{
			AttachIfResting(*Actor);
		}
	}
}

void UAcRestingPropSettleComponent::AttachOutdoor(AActor& Actor)
{
	AttachIfResting(Actor);
}

UAcRestingPropSettleComponent* UAcRestingPropSettleComponent::AttachIfResting(AActor& Actor)
{
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor.GetRootComponent());
	// A hanging is the wall clearance's; animated scenery moves its own presentation.
	if (!Mesh || !Mesh->GetStaticMesh() || Actor.FindComponentByClass<UAcRestingPropSettleComponent>() ||
		Actor.FindComponentByClass<UAcWallMountClearanceComponent>() ||
		Actor.FindComponentByClass<UAcDefaultAnimatedSceneryComponent>())
	{
		return nullptr;
	}
	const FVector Size = Mesh->GetStaticMesh()->GetBoundingBox().GetSize() * Mesh->GetComponentScale().GetAbs();
	if (Size.GetMax() > CVarPropSettleMaxSizeCm.GetValueOnGameThread() || Size.GetMin() <= 0.0)
	{
		return nullptr;
	}
	UAcRestingPropSettleComponent* Settle = NewObject<UAcRestingPropSettleComponent>(&Actor);
	Settle->NativeLocation = Mesh->GetComponentLocation();
	Actor.AddInstanceComponent(Settle);
	Settle->RegisterComponent();
	return Settle;
}

void UAcRestingPropSettleComponent::NotifySurfaceChanged(const UPrimitiveComponent& Surface)
{
	const UWorld* World = Surface.GetWorld();
	if (!World)
	{
		return;
	}
	// A prop it could carry sits on top of it, its base no farther above than the report depth.
	FBox Reach = Surface.Bounds.GetBox();
	Reach.Max.Z += ReportDepthCm;
	for (TObjectIterator<UAcRestingPropSettleComponent> It; It; ++It)
	{
		const UStaticMeshComponent* Mesh = It->GetMesh();
		if (It->GetWorld() == World && Mesh && Mesh != &Surface && Reach.Intersect(Mesh->Bounds.GetBox()))
		{
			It->SettleUntilSeconds = FMath::Max(It->SettleUntilSeconds, World->GetTimeSeconds() + SettleSeconds);
		}
	}
}

/** The top of the first drawn, opaque surface on the vertical segment From -> To, skipping Owner; whether
 *  that surface is the terrain. */
static TOptional<double> AcTraceSurfaceTop(const UWorld& World, const AActor& Owner, const FVector& From, const FVector& To,
	bool& bOutTerrain)
{
	bOutTerrain = false;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcPropSettleSurface), true, &Owner);
	Query.bReturnFaceIndex = true;
	for (int32 Rejected = 0; Rejected <= MaxRejectedHits; ++Rejected)
	{
		FHitResult Hit;
		if (!World.LineTraceSingleByChannel(Hit, From, To, ECC_Camera, Query))
		{
			return {};
		}
		// Only what is drawn: a hidden camera stand-in is not the surface the player sees.
		const UPrimitiveComponent* Component = Hit.GetComponent();
		if (Component && Component->IsVisible() && AcUtil::IsOpaqueCameraBlocker(Hit))
		{
			const AActor* Surface = Component->GetOwner();
			bOutTerrain = Surface && Surface->ActorHasTag(TerrainSurfaceTag);
			return Hit.ImpactPoint.Z;
		}
		Query.AddIgnoredComponent(Component);
	}
	return {};
}

TOptional<double> UAcRestingPropSettleComponent::MeasureGapCm() const
{
	const UWorld* World = GetWorld();
	const AActor* Owner = GetOwner();
	if (!World || !Owner)
	{
		return {};
	}
	// The prop as drawn: its own mesh, or the authored parts presenting it. An effect riding on the prop (the
	// Snow Pie's falling snow and its glow spheres, metres across, #4328) casts no shadow and is not its body:
	// counted, it stretched the footprint far past the prop, and the columns measured whatever lay under that.
	const UStaticMeshComponent* Root = GetMesh();
	TArray<UStaticMeshComponent*, TInlineAllocator<4>> Drawn;
	FBox Box(ForceInit);
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Owner);
	for (UStaticMeshComponent* Part : Meshes)
	{
		if (Part->IsVisible() && Part->GetStaticMesh() && (Part == Root || Part->CastShadow))
		{
			Drawn.Add(Part);
			Box += AcUtil::DrawnGeometryBox(*Part);
		}
	}
	if (Drawn.IsEmpty() || !Box.IsValid)
	{
		return {};
	}
	// Measure from the client's placement, whatever this component already applied.
	const FVector Lift(0.0, 0.0, AppliedLiftCm);
	Box = Box.ShiftBy(-Lift);
	FCollisionQueryParams ItemQuery(SCENE_QUERY_STAT(AcPropSettleItem), true);
	// Over columns that cross the prop, the gap under its own base there; an untraceable prop (no query
	// body) is measured by its box.
	TOptional<double> SmallestOverItem;
	TOptional<double> SmallestOverBox;
	for (int32 Row = 0; Row < RayGrid; ++Row)
	{
		for (int32 Column = 0; Column < RayGrid; ++Column)
		{
			const double X = FMath::Lerp(Box.Min.X, Box.Max.X,
				FMath::Lerp(GridInset, 1.0 - GridInset, Column / double(RayGrid - 1)));
			const double Y = FMath::Lerp(Box.Min.Y, Box.Max.Y,
				FMath::Lerp(GridInset, 1.0 - GridInset, Row / double(RayGrid - 1)));
			const FVector Below(X, Y, Box.Min.Z - 1.0);
			const FVector Above(X, Y, Box.Max.Z + 1.0);
			TOptional<double> ItemBase;
			TOptional<double> ItemTop;
			for (UStaticMeshComponent* Part : Drawn)
			{
				FHitResult Hit;
				if (Part->LineTraceComponent(Hit, Below + Lift, Above + Lift, ItemQuery))
				{
					ItemBase = FMath::Min(ItemBase.Get(UE_BIG_NUMBER), Hit.ImpactPoint.Z - AppliedLiftCm);
				}
				if (Part->LineTraceComponent(Hit, Above + Lift, Below + Lift, ItemQuery))
				{
					ItemTop = FMath::Max(ItemTop.Get(-UE_BIG_NUMBER), Hit.ImpactPoint.Z - AppliedLiftCm);
				}
			}
			const double Base = ItemBase.Get(Box.Min.Z);
			// Look down from just under the prop's own top there. Anything crossing the prop's body is a
			// surface standing proud of its base, however far (a support proud past the raise limit is
			// found by its upper face, not its underside); whatever rests on a thin prop (the cup on a
			// plate) is above that top, not under it.
			const double Start = FMath::Max(Base + 0.1, ItemTop.Get(Box.Max.Z) - 0.1);
			bool bTerrain = false;
			const TOptional<double> Top = AcTraceSurfaceTop(*World, *Owner,
				FVector(X, Y, Start), FVector(X, Y, Base - ReportDepthCm), bTerrain);
			if (!Top.IsSet())
			{
				continue;
			}
			// Ground crossing the base is where retail set the prop into it (a stone half buried, a chip
			// on a slope): it touches there, and is not lifted out (#4426).
			const double Gap = bTerrain ? FMath::Max(Base - Top.GetValue(), 0.0) : Base - Top.GetValue();
			TOptional<double>& Smallest = ItemBase.IsSet() ? SmallestOverItem : SmallestOverBox;
			Smallest = FMath::Min(Smallest.Get(UE_BIG_NUMBER), Gap);
		}
	}
	return SmallestOverItem.IsSet() ? SmallestOverItem : SmallestOverBox;
}

void UAcRestingPropSettleComponent::Apply(double LiftCm)
{
	UStaticMeshComponent* Mesh = GetMesh();
	if (!Mesh || FMath::IsNearlyEqual(LiftCm, AppliedLiftCm, 0.05))
	{
		return;
	}
	if (LiftCm != 0.0 && Mesh->Mobility != EComponentMobility::Movable)
	{
		// Streamed statics register Static; only a prop that has to move pays for Movable. Making the root
		// Movable makes its attached lights and effects Movable too: remember them all to put back.
		TArray<USceneComponent*> Children;
		Mesh->GetChildrenComponents(true, Children);
		NativeMobility.Reset();
		NativeMobility.Emplace(Mesh, Mesh->Mobility);
		for (USceneComponent* Child : Children)
		{
			NativeMobility.Emplace(Child, Child->Mobility);
		}
		Mesh->SetMobility(EComponentMobility::Movable);
	}
	Mesh->SetWorldLocation(NativeLocation + FVector(0.0, 0.0, LiftCm));
	AppliedLiftCm = LiftCm;
	if (LiftCm == 0.0)
	{
		// Back where the client put it: back to the mobility it streamed with.
		for (const TPair<TWeakObjectPtr<USceneComponent>, EComponentMobility::Type>& Entry : NativeMobility)
		{
			if (USceneComponent* Component = Entry.Key.Get())
			{
				Component->SetMobility(Entry.Value);
			}
		}
		NativeMobility.Reset();
	}
	// A cup on this plate follows it.
	NotifySurfaceChanged(*Mesh);
}

void UAcRestingPropSettleComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const uint8 WorldArt = CVarPropSettleEnable.GetValueOnGameThread()
		? AcEffectiveWorldArt(World) : static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	const double Now = World->GetTimeSeconds();
	if (!bObserved || WorldArt != ObservedWorldArt)
	{
		SettleUntilSeconds = Now + (bObserved ? SettleSeconds : FirstSettleSeconds);
		bObserved = true;
		ObservedWorldArt = WorldArt;
	}
	if (Now > SettleUntilSeconds)
	{
		return;
	}
	if (WorldArt == static_cast<uint8>(EMattekarRenditionChoiceV1::Classic))
	{
		LastGapCm.Reset();
		Apply(0.0);
		return;
	}
	LastGapCm = MeasureGapCm();
	const double Gap = LastGapCm.Get(0.0);
	if (Gap > CVarPropSettleMaxDropCm.GetValueOnGameThread() || -Gap > CVarPropSettleMaxRaiseCm.GetValueOnGameThread())
	{
		if (!bOverLimitReported)
		{
			UE_LOG(LogAcWorldStream, Log, TEXT("[prop-settle] %s at %s: %.1f cm %s the drawn surface, past the limit; "
				"left in place (#3966)."), *DescribeSource(), *NativeLocation.ToCompactString(), FMath::Abs(Gap),
				Gap > 0.0 ? TEXT("above") : TEXT("into"));
			bOverLimitReported = true;
		}
		Apply(0.0);
		return;
	}
	Apply(FMath::Abs(Gap) > RestingToleranceCm ? -Gap : 0.0);
}

void UAcRestingPropSettleComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (!bDestroyingHierarchy && !AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Apply(0.0);
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FString UAcRestingPropSettleComponent::DescribeSource() const
{
	// The streamer tags each static with its retail model (AcSource_0x...); the mesh name is a transient one.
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

void UAcRestingPropSettleComponent::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	Super::ApplyWorldOffset(InOffset, bWorldShift);
	// An origin rebase moves the mesh; the native place it is measured from moves with it.
	NativeLocation += InOffset;
}

struct FAcRestingPropSettleReport
{
	static void Run(UWorld* World)
	{
		int32 Watched = 0;
		int32 Lowered = 0;
		int32 Raised = 0;
		int32 OverLimit = 0;
		const double MaxDrop = CVarPropSettleMaxDropCm.GetValueOnGameThread();
		const double MaxRaise = CVarPropSettleMaxRaiseCm.GetValueOnGameThread();
		for (TObjectIterator<UAcRestingPropSettleComponent> It; It; ++It)
		{
			const UAcRestingPropSettleComponent& Settle = **It;
			if (Settle.GetWorld() != World)
			{
				continue;
			}
			++Watched;
			const double Gap = Settle.LastGapCm.Get(0.0);
			const bool bOverLimit = Gap > MaxDrop || -Gap > MaxRaise;
			Lowered += Settle.AppliedLiftCm < 0.0 ? 1 : 0;
			Raised += Settle.AppliedLiftCm > 0.0 ? 1 : 0;
			OverLimit += bOverLimit ? 1 : 0;
			if (Settle.AppliedLiftCm != 0.0 || bOverLimit)
			{
				UE_LOG(LogAcWorldStream, Display, TEXT("[prop-settle] %s at %s: gap %.1f cm, moved %+.1f cm%s"),
					*Settle.DescribeSource(), *Settle.NativeLocation.ToCompactString(), Gap, Settle.AppliedLiftCm,
					bOverLimit ? TEXT(" (past the limit: left in place)") : TEXT(""));
			}
		}
		UE_LOG(LogAcWorldStream, Display, TEXT("[prop-settle] %d prop(s) watched, %d lowered, %d raised, %d past the limit"),
			Watched, Lowered, Raised, OverLimit);
	}
};

static FAutoConsoleCommandWithWorldAndArgs GAcPropSettleReport(TEXT("ac.PropSettle.Report"),
	TEXT("#3966: list the props settled onto or lifted out of the surface under them, and any past the limits."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		FAcRestingPropSettleReport::Run(World);
	}));
