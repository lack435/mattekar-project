#include "AcRestingPropSettleComponent.h"

#include "AcAuthoredPropComponent.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcGroundItemSettle.h"
#include "AcWallMountClearanceComponent.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/HitResult.h"
#include "Engine/OverlapResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcMeshGeometry.h"

static TAutoConsoleVariable<bool> CVarPropSettleEnable(TEXT("ac.PropSettle.Enable"), true,
	TEXT("Present resting props on the drawn surface under them, outside Classic."));
// Retail floats tavern goods about 10 cm over their table or shelf (the pies over the shelf in 0x7ACA0110 by
// 9.5, #4328; the steins on its tables by 9.8, which the authored-prop settle reaches with 12).
static TAutoConsoleVariable<float> CVarPropSettleMaxDropCm(TEXT("ac.PropSettle.MaxDropCm"), 12.0f,
	TEXT("Small props only. Close gaps up to this depth in cm."));
static TAutoConsoleVariable<float> CVarPropSettleMaxRaiseCm(TEXT("ac.PropSettle.MaxRaiseCm"), 5.0f,
	TEXT("#3966: the farthest a surface may stand proud of a prop's base and still lift it; deeper is reported."));
static TAutoConsoleVariable<float> CVarPropSettleMaxSizeCm(TEXT("ac.PropSettle.MaxSizeCm"), 50.0f,
	TEXT("Size limit in cm for ordinary small props. Reviewed large outdoor models have separate limits."));

/** How far below a prop's base a surface still counts as the one it was meant to rest on; a gap past the
 *  drop limit but within this is reported, and nothing within it (a hanging lamp) is left silently. */
static constexpr double ReportDepthCm = 30.0;
static constexpr double LargeReportDepthCm = 60.0;
static constexpr double LargeMaxDropCm = 45.0;

// Reviewed outdoor placements with a verified gap (#9849). A bench or barrel
// can carry a separate prop, so eligibility alone never authorizes a drop.
static bool IsLargeRestingModel(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x02000A3F: case 0x02000ADB: case 0x02000ADC: case 0x02000ADE: // Stew pots with integral ladles
	case 0x01000E5F: case 0x02000120: // Loaded wheelbarrow and bench
	case 0x020000A5: case 0x02000295: // Barrel and floor flask
	case 0x0200035E: case 0x0200036E: // Amphora and woven vessel
	case 0x0200040F: // Haystack
	case 0x020003CC: case 0x020003CD: // Loose remains
		return true;
	default:
		return false;
	}
}
/** A gap this small is already resting: no move. */
static constexpr double RestingToleranceCm = 0.2;
/** Another resting prop only counts as a support underneath this one when its native drawn base sits
 *  strictly below this prop's native base by more than this margin; side-by-side neighbors at the same
 *  level (or props above) are ignored so overlapping footprints cannot lift onto each other (#8426). */
static constexpr double PeerSupportMinDeltaCm = 0.5;
/** Columns across the footprint (a 3 x 3 grid, inset from its edges): enough to find a rim or a foot, and
 *  cheap enough to repeat for every prop of a room that streams in. */
static constexpr int32 RayGrid = 3;
static constexpr double GridInset = 0.15;

static double PropSettleGridCoordinate(double Minimum, double Maximum, int32 Index)
{
	return FMath::Lerp(Minimum, Maximum, FMath::Lerp(GridInset, 1.0 - GridInset, Index / double(RayGrid - 1)));
}

/** Walk past this many rejected hits (portal sections, hidden sources, side-by-side peers) before giving up
 *  on a column. */
static constexpr int32 MaxRejectedHits = 16;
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

void UAcRestingPropSettleComponent::AttachOutdoor(AActor& Actor, uint32 ModelId, uint32 LandblockWord)
{
	if (UAcRestingPropSettleComponent* Settle = AttachIfResting(Actor, ModelId))
	{
		Settle->Landblock = LandblockWord;
	}
}

UAcRestingPropSettleComponent* UAcRestingPropSettleComponent::AttachIfResting(AActor& Actor, uint32 OutdoorModelId)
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
	if (UAcAuthoredPropComponent::IsHeldLantern(Actor))
	{
		return nullptr;
	}
	const bool bUnheldLantern = UAcAuthoredPropComponent::IsUnheldStandingLantern(Actor);
	const bool bLarge = !bUnheldLantern && Size.GetMax() > CVarPropSettleMaxSizeCm.GetValueOnGameThread();
	if ((bLarge && !IsLargeRestingModel(OutdoorModelId)) || Size.GetMin() <= 0.0)
	{
		return nullptr;
	}
	// Skip buried bases before registering a tick. Use the same triangle as
	// the renderer since a bilinear height can suggest a gap on a steep bank.
	if (bLarge && Actor.GetWorld())
	{
		const UWorld* World = Actor.GetWorld();
		const UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
		const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
		const FBox Native = AcUtil::DrawnGeometryBox(*Mesh);
		const FVector Absolute = Native.GetCenter() + FVector(World->OriginLocation);
		float Height = 0.0f;
		if (Streamer && Streamer->GetTerrainHeightAtAcCm(Absolute.X, -Absolute.Y, Height) &&
			Native.Min.Z + World->OriginLocation.Z <= Height + RestingToleranceCm)
		{
			// Only reject an actual intersection. A ridge under the middle
			// of a bench can be above its feet but below its seat.
			FHitResult Bottom;
			const FVector Center = Native.GetCenter();
			if (Mesh->IsVisible() && Mesh->LineTraceComponent(Bottom,
				FVector(Center.X, Center.Y, Native.Min.Z - 1.0), FVector(Center.X, Center.Y, Native.Max.Z + 1.0),
				FCollisionQueryParams(SCENE_QUERY_STAT(AcLargePropCenter), true)) &&
				Bottom.ImpactPoint.Z + World->OriginLocation.Z <= Height + RestingToleranceCm)
			{
				return nullptr;
			}
		}
	}
	UAcRestingPropSettleComponent* Settle = NewObject<UAcRestingPropSettleComponent>(&Actor);
	Settle->NativeLocation = Mesh->GetComponentLocation();
	Settle->LargeModelId = bLarge ? OutdoorModelId : 0;
	Actor.AddInstanceComponent(Settle);
	Settle->RegisterComponent();
	return Settle;
}

static uint32 GAcSurfaceRevision = 0;

uint32 UAcRestingPropSettleComponent::GetSurfaceRevision()
{
	return GAcSurfaceRevision;
}

void UAcRestingPropSettleComponent::WakeOwner(AActor& Owner)
{
	UAcRestingPropSettleComponent* Settle = Owner.FindComponentByClass<UAcRestingPropSettleComponent>();
	const UWorld* World = Settle ? Settle->GetWorld() : nullptr;
	if (!Settle || !World)
	{
		return;
	}
	Settle->SettleUntilSeconds = FMath::Max(Settle->SettleUntilSeconds, World->GetTimeSeconds() + SettleSeconds);
	Settle->NextMeasureSeconds = 0.0;
}

void UAcRestingPropSettleComponent::NotifySurfaceChanged(const UPrimitiveComponent& Surface)
{
	++GAcSurfaceRevision;
	const UWorld* World = Surface.GetWorld();
	if (!World)
	{
		return;
	}
	const AActor* SurfaceOwner = Surface.GetOwner();
	const UAcRestingPropSettleComponent* Mover =
		SurfaceOwner ? SurfaceOwner->FindComponentByClass<UAcRestingPropSettleComponent>() : nullptr;
	const TOptional<double> MoverBaseZ = Mover ? Mover->GetNativeBaseZ() : TOptional<double>();
	// A prop it could carry sits on top of it, its base no farther above than the report depth.
	FBox Reach = Surface.Bounds.GetBox();
	Reach.Max.Z += ReportDepthCm;
	for (TObjectIterator<UAcRestingPropSettleComponent> It; It; ++It)
	{
		if (!IsValid(*It) || !It->IsRegistered() || It->GetWorld() != World)
		{
			continue;
		}
		const UStaticMeshComponent* Mesh = It->GetMesh();
		if (!Mesh || Mesh == &Surface)
		{
			continue;
		}
		if (It->LargeModelId)
		{
			// A newly drawn neighbor can bear on the top too. Test the native position
			// as well as the settled one. It may have to return there.
			FBox Region = Mesh->Bounds.GetBox();
			Region.Max.Z += ReportDepthCm - It->AppliedLiftCm;
			Region.Min.Z -= LargeReportDepthCm;
			if (!Region.Intersect(Surface.Bounds.GetBox()))
			{
				continue;
			}
		}
		else if (!Reach.Intersect(Mesh->Bounds.GetBox()))
		{
			continue;
		}
		if (Mover)
		{
			// A moved resting prop can only support props strictly above its own native base (#8426).
			const TOptional<double> TargetBaseZ = It->GetNativeBaseZ();
			if (!MoverBaseZ.IsSet() || !TargetBaseZ.IsSet() ||
				TargetBaseZ.GetValue() <= MoverBaseZ.GetValue() + PeerSupportMinDeltaCm)
			{
				continue;
			}
		}
		if (AActor* TargetOwner = It->GetOwner())
		{
			UAcAuthoredPropComponent::RefreshSettledSupport(*TargetOwner);
		}
		It->SettleUntilSeconds = FMath::Max(It->SettleUntilSeconds, World->GetTimeSeconds() + SettleSeconds);
	}
}

FHitResult UAcRestingPropSettleComponent::TraceSurfaceTop(const UWorld& World, const AActor& Owner,
	double OwnerNativeBaseZ, const FVector& From, const FVector& To)
{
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
			if (Surface && Surface->ActorHasTag(AcGroundItemSettle::LooseItemTag))
			{
				Query.AddIgnoredActor(Surface);
				continue;
			}
			if (const UAcRestingPropSettleComponent* Peer =
				Surface ? Surface->FindComponentByClass<UAcRestingPropSettleComponent>() : nullptr)
			{
				if (IsValid(Peer) && Peer->IsRegistered())
				{
					const TOptional<double> PeerBaseZ = Peer->GetNativeBaseZ();
					if (!PeerBaseZ.IsSet() || PeerBaseZ.GetValue() >= OwnerNativeBaseZ - PeerSupportMinDeltaCm)
					{
						Query.AddIgnoredActor(Surface);
						continue;
					}
				}
			}
			return Hit;
		}
		Query.AddIgnoredComponent(Component);
	}
	return {};
}

bool UAcRestingPropSettleComponent::IsMirroredSupportSettleEnabled(const UWorld& World)
{
	return CVarPropSettleEnable.GetValueOnGameThread() &&
		AcEffectiveWorldArt(&World) == static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
}

bool UAcRestingPropSettleComponent::IsWorldArtRedrawn(const UWorld& World)
{
	return AcEffectiveWorldArt(&World) != static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

TOptional<double> UAcRestingPropSettleComponent::FindHighestSurface(const AActor& Item, const FBox& DrawnBox,
	const FTransform& Native, double LowestZ)
{
	const UWorld* World = Item.GetWorld();
	TOptional<double> Highest;
	if (!World)
	{
		return Highest;
	}
	const FBox Drawn = DrawnBox.TransformBy(Native);
	for (int32 Row = 0; Row < RayGrid; ++Row)
	{
		for (int32 Column = 0; Column < RayGrid; ++Column)
		{
			const FVector Point = Native.TransformPosition(FVector(
				PropSettleGridCoordinate(DrawnBox.Min.X, DrawnBox.Max.X, Column),
				PropSettleGridCoordinate(DrawnBox.Min.Y, DrawnBox.Max.Y, Row), DrawnBox.Min.Z));
			const FHitResult Hit = TraceSurfaceTop(*World, Item, Drawn.Min.Z,
				FVector(Point.X, Point.Y, Drawn.Max.Z + 0.1), FVector(Point.X, Point.Y, LowestZ));
			if (Hit.bBlockingHit)
			{
				Highest = FMath::Max(Highest.Get(-UE_BIG_NUMBER), Hit.ImpactPoint.Z);
			}
		}
	}
	return Highest;
}

double UAcRestingPropSettleComponent::MeasureMirroredSupportLift(const AActor& Owner, const FBox& NativeBox,
	const FVector& PosedSize, bool bTableware)
{
	const UWorld* World = Owner.GetWorld();
	if (!World || !NativeBox.IsValid || PosedSize.GetMin() <= 0.0 ||
		(!bTableware && PosedSize.GetMax() > CVarPropSettleMaxSizeCm.GetValueOnGameThread()))
	{
		return 0.0;
	}
	const double Base = NativeBox.Min.Z;
	const double MaxRaise = CVarPropSettleMaxRaiseCm.GetValueOnGameThread();
	const double MaxDrop = CVarPropSettleMaxDropCm.GetValueOnGameThread();
	TOptional<double> Highest;
	for (int32 Row = 0; Row < RayGrid; ++Row)
	{
		for (int32 Column = 0; Column < RayGrid; ++Column)
		{
			const double X = PropSettleGridCoordinate(NativeBox.Min.X, NativeBox.Max.X, Column);
			const double Y = PropSettleGridCoordinate(NativeBox.Min.Y, NativeBox.Max.Y, Row);
			const FHitResult Hit = TraceSurfaceTop(*World, Owner, Base,
				FVector(X, Y, FMath::Max(NativeBox.Max.Z - 0.1, Base + MaxRaise)), FVector(X, Y, Base - MaxDrop));
			const UPrimitiveComponent* Surface = Hit.GetComponent();
			const AActor* SupportOwner = Surface ? Surface->GetOwner() : nullptr;
			if (SupportOwner && !SupportOwner->IsHidden() && !Surface->bHiddenInGame && Hit.ImpactNormal.Z >= 0.75 &&
				UAcAuthoredPropComponent::IsSupportPart(*Surface))
			{
				Highest = FMath::Max(Highest.Get(-UE_BIG_NUMBER), Hit.ImpactPoint.Z);
			}
		}
	}
	const double Lift = Highest.Get(Base) - Base;
	return FMath::Abs(Lift) > RestingToleranceCm && Lift <= MaxRaise ? Lift : 0.0;
}

bool UAcRestingPropSettleComponent::ComputeNativeDrawnBounds(FBox& OutNativeBox,
	TArray<UStaticMeshComponent*, TInlineAllocator<4>>* OutDrawn) const
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return false;
	}
	// The prop as drawn: its own mesh, or the authored parts presenting it. An effect riding on the prop (the
	// Snow Pie's falling snow and its glow spheres, metres across, #4328) casts no shadow and is not its body:
	// counted, it stretched the footprint far past the prop, and the columns measured whatever lay under that.
	// Authored lamp housings (MattekarLampHousing) also disable shadows so the cage never shadows its own light,
	// yet they are the lamp's physical body (#10305).
	const UStaticMeshComponent* Root = GetMesh();
	FBox Box(ForceInit);
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Owner);
	for (UStaticMeshComponent* Part : Meshes)
	{
		if (Part->IsVisible() && Part->GetStaticMesh() &&
			(Part == Root || Part->CastShadow || Part->ComponentHasTag(TEXT("MattekarLampHousing"))))
		{
			if (OutDrawn)
			{
				OutDrawn->Add(Part);
			}
			Box += AcUtil::DrawnGeometryBox(*Part);
		}
	}
	if (!Box.IsValid)
	{
		return false;
	}
	// Measure from the client's placement, whatever this component already applied.
	OutNativeBox = Box.ShiftBy(FVector(0.0, 0.0, -AppliedLiftCm));
	return true;
}

TOptional<double> UAcRestingPropSettleComponent::GetNativeBaseZ() const
{
	FBox NativeBox(ForceInit);
	return ComputeNativeDrawnBounds(NativeBox) ? TOptional<double>(NativeBox.Min.Z) : TOptional<double>();
}

TOptional<double> UAcRestingPropSettleComponent::MeasureLargeGapCm()
{
	const UWorld* World = GetWorld();
	const UStaticMeshComponent* Mesh = GetMesh();
	TArray<UStaticMeshComponent*, TInlineAllocator<4>> Drawn;
	FBox Box(ForceInit);
	LargeSkipReason = TEXT("no support");
	if (!World || !Mesh || !ComputeNativeDrawnBounds(Box, &Drawn))
	{
		return {};
	}

	// Use an upright box aligned with the drawing. A world-axis box catches
	// the torch beside the brown stew pot in 1DB6. Work from the native pose.
	const FQuat Rotation(FVector::UpVector, FMath::DegreesToRadians(Mesh->GetComponentRotation().Yaw));
	const FTransform Frame(Rotation, NativeLocation);
	const FTransform Current(Rotation, Mesh->GetComponentLocation());
	FBox Local(ForceInit);
	for (const UStaticMeshComponent* Part : Drawn)
	{
		Local += AcUtil::Lod0GeometryBox(*Part->GetStaticMesh()).TransformBy(
			Part->GetComponentTransform().GetRelativeTransform(Current));
	}
	const UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	// The platform at 21B1 can stream after its pots.
	if (Streamer && !Streamer->IsLandblockSceneBuilt(Landblock))
	{
		LargeSkipReason = TEXT("streaming");
		SettleUntilSeconds = World->GetTimeSeconds() + SettleSeconds;
		return {};
	}
	const FVector Origin(World->OriginLocation);
	TOptional<double> Gap;
	// Keep an actual low point in each part of the footprint. On a bench
	// the center may see the seat or open air, while the feet stand either
	// side of a ridge. Never project the feet's height into that space.
	// Rank vertices along the ground normal. Even on a flat-bottomed
	// foot the uphill edge can touch before the downhill one. This plane
	// only selects samples. Check the actual terrain under each below.
	const FVector Center = Box.GetCenter();
	const FHitResult Surface = TraceSurfaceTop(*World, *GetOwner(), Box.Min.Z,
		FVector(Center.X, Center.Y, Box.Max.Z + LargeReportDepthCm),
		FVector(Center.X, Center.Y, Box.Min.Z - LargeReportDepthCm));
	const FVector Up = Surface.bBlockingHit && Surface.ImpactNormal.Z > 0.0
		? Rotation.UnrotateVector(Surface.ImpactNormal) : FVector::UpVector;
	TOptional<FVector> Bases[RayGrid][RayGrid];
	const FVector Size = Local.GetSize().ComponentMax(FVector(0.01));
	bool bTraceBases = false;
	for (const UStaticMeshComponent* Part : Drawn)
	{
		const FStaticMeshRenderData* Data = Part->GetStaticMesh()->GetRenderData();
		if (!Data || Data->LODResources.IsEmpty())
		{
			return {};
		}
		const FPositionVertexBuffer& Positions = Data->LODResources[0].VertexBuffers.PositionVertexBuffer;
		if (!Positions.GetAllowCPUAccess() || !Positions.GetVertexData())
		{
			bTraceBases = true;
			break;
		}
		const FTransform Relative = Part->GetComponentTransform().GetRelativeTransform(Current);
		for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
		{
			const FVector Vertex = Relative.TransformPosition(FVector(Positions.VertexPosition(Index)));
			const FVector Cell = (Vertex - Local.Min) / Size * RayGrid;
			const int32 Row = FMath::Clamp(int32(Cell.Y), 0, RayGrid - 1);
			const int32 Column = FMath::Clamp(int32(Cell.X), 0, RayGrid - 1);
			TOptional<FVector>& Base = Bases[Row][Column];
			if (!Base.IsSet() || FVector::DotProduct(Vertex - Base.GetValue(), Up) < 0.0)
			{
				Base = Vertex;
			}
		}
	}
	FCollisionQueryParams BaseQuery(SCENE_QUERY_STAT(AcLargePropBase), true);
	for (int32 Row = 0; Row < RayGrid; ++Row)
	{
		for (int32 Column = 0; Column < RayGrid; ++Column)
		{
			const FVector Sample = Frame.TransformPosition(FVector(
				PropSettleGridCoordinate(Local.Min.X, Local.Max.X, Column),
				PropSettleGridCoordinate(Local.Min.Y, Local.Max.Y, Row), Local.Min.Z));
			float WaterHeight = 0.0f;
			const FVector Edge = Frame.TransformPosition(FVector(
				FMath::Lerp(Local.Min.X, Local.Max.X, Column * 0.5),
				FMath::Lerp(Local.Min.Y, Local.Max.Y, Row * 0.5), Local.Min.Z));
			if (Streamer && Streamer->GetWaterSurfaceHeightAtAcCm(Edge.X + Origin.X, -Edge.Y - Origin.Y, WaterHeight))
			{
				LargeSkipReason = TEXT("water");
				return {};
			}
			TOptional<FVector> Base;
			if (bTraceBases)
			{
				// Cooked meshes can discard CPU vertices. Use the same complex
				// underside traces as the small props, ignoring empty columns.
				const FVector Lift(0, 0, AppliedLiftCm);
				const FVector Below(Sample.X, Sample.Y, Box.Min.Z - 1.0);
				const FVector Above(Sample.X, Sample.Y, Box.Max.Z + 1.0);
				for (UStaticMeshComponent* Part : Drawn)
				{
					FHitResult Underside;
					if (Part->LineTraceComponent(Underside, Below + Lift, Above + Lift, BaseQuery) &&
						(!Base.IsSet() || Underside.ImpactPoint.Z - AppliedLiftCm < Base->Z))
					{
						Base = Underside.ImpactPoint - Lift;
					}
				}
			}
			else if (Bases[Row][Column].IsSet())
			{
				Base = Frame.TransformPosition(Bases[Row][Column].GetValue());
			}
			if (!Base.IsSet())
			{
				continue;
			}
			const FVector Point = Base.GetValue();
			// On a steep bank a thin prop's top may itself be below terrain
			// at the uphill edge. A downward ray there would miss the bank.
			float GroundHeight = 0.0f;
			if (Streamer && Streamer->GetTerrainHeightAtAcCm(Point.X + Origin.X, -Point.Y - Origin.Y, GroundHeight) &&
				GroundHeight >= Point.Z + Origin.Z - RestingToleranceCm)
			{
				LargeSkipReason = TEXT("bank contact");
				return 0.0;
			}
			const FHitResult Hit = TraceSurfaceTop(*World, *GetOwner(), Box.Min.Z,
				FVector(Point.X, Point.Y, Box.Max.Z), Point - FVector(0, 0, LargeReportDepthCm));
			if (!Hit.bBlockingHit)
			{
				continue;
			}
			const double Distance = Point.Z - Hit.ImpactPoint.Z;
			if (Distance <= RestingToleranceCm)
			{
				LargeSkipReason = TEXT("touching");
				return 0.0;
			}
			Gap = FMath::Min(Gap.Get(UE_BIG_NUMBER), Distance);
		}
	}
	if (!Gap.IsSet() || Gap.GetValue() > LargeMaxDropCm)
	{
		LargeSkipReason = Gap.IsSet() ? TEXT("past limit") : TEXT("no support");
		return Gap;
	}

	// Separate body contact from cargo. In 99E6 a roof tie passes above
	// the pot. It is part of the shelter, not a prop resting on the rim.
	Local.Min.Z -= Gap.GetValue() - RestingToleranceCm;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcLargePropContact), true, GetOwner());
	TArray<FOverlapResult> Overlaps;
	for (bool bAbove : {false, true})
	{
		if (bAbove)
		{
			Local.Min.Z = Local.Max.Z;
			Local.Max.Z += CVarPropSettleMaxDropCm.GetValueOnGameThread();
		}
		World->OverlapMultiByChannel(Overlaps, Frame.TransformPosition(Local.GetCenter()), Rotation, ECC_Camera,
			FCollisionShape::MakeBox(Local.GetExtent()), Query);
		for (const FOverlapResult& Overlap : Overlaps)
		{
			const UPrimitiveComponent* Part = Overlap.GetComponent();
			const AActor* Other = Part ? Part->GetOwner() : nullptr;
			if (!Other || Other->IsHidden() || Other->ActorHasTag(TerrainSurfaceTag) ||
				((!Part->IsVisible() || Part->bHiddenInGame) && !AcUtil::IsHiddenCameraBody(*Part)))
			{
				continue;
			}
			if (!bAbove || Part->Bounds.GetBox().Min.Z >= Box.Max.Z - RestingToleranceCm)
			{
				LargeSkipReason = bAbove ? TEXT("loaded") : TEXT("held");
				return Gap;
			}
		}
	}
	LargeSkipReason = nullptr;
	return Gap;
}

TOptional<double> UAcRestingPropSettleComponent::MeasureGapCm() const
{
	const UWorld* World = GetWorld();
	const AActor* Owner = GetOwner();
	if (!World || !Owner)
	{
		return {};
	}
	TArray<UStaticMeshComponent*, TInlineAllocator<4>> Drawn;
	FBox Box(ForceInit);
	if (!ComputeNativeDrawnBounds(Box, &Drawn) || Drawn.IsEmpty())
	{
		return {};
	}
	const FVector Lift(0.0, 0.0, AppliedLiftCm);
	const double NativeBaseZ = Box.Min.Z;
	FCollisionQueryParams ItemQuery(SCENE_QUERY_STAT(AcPropSettleItem), true);
	// Over columns that cross the prop, the gap under its own base there; an untraceable prop (no query
	// body) is measured by its box.
	TOptional<double> SmallestOverItem;
	TOptional<double> SmallestOverBox;
	for (int32 Row = 0; Row < RayGrid; ++Row)
	{
		for (int32 Column = 0; Column < RayGrid; ++Column)
		{
			const double X = PropSettleGridCoordinate(Box.Min.X, Box.Max.X, Column);
			const double Y = PropSettleGridCoordinate(Box.Min.Y, Box.Max.Y, Row);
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
			const FHitResult Surface = TraceSurfaceTop(*World, *Owner, NativeBaseZ,
				FVector(X, Y, Start), FVector(X, Y, Base - ReportDepthCm));
			if (!Surface.bBlockingHit)
			{
				continue;
			}
			// Ground crossing the base is where retail set the prop into it (a stone half buried, a chip
			// on a slope): it touches there, and is not lifted out (#4426).
			const double Gap = Base - Surface.ImpactPoint.Z;
			const UPrimitiveComponent* SurfaceComponent = Surface.GetComponent();
			const AActor* SurfaceOwner = SurfaceComponent ? SurfaceComponent->GetOwner() : nullptr;
			TOptional<double>& Smallest = ItemBase.IsSet() ? SmallestOverItem : SmallestOverBox;
			Smallest = FMath::Min(Smallest.Get(UE_BIG_NUMBER),
				SurfaceOwner && SurfaceOwner->ActorHasTag(TerrainSurfaceTag) ? FMath::Max(Gap, 0.0) : Gap);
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
	StepSettle(WorldArt);
}

void UAcRestingPropSettleComponent::StepSettle(uint8 WorldArt)
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (!bObserved || WorldArt != ObservedWorldArt)
	{
		// Large props explicitly wait for their landblock, so they only
		// need the usual retry window after its scene is built.
		SettleUntilSeconds = Now + (bObserved || LargeModelId ? SettleSeconds : FirstSettleSeconds);
		bObserved = true;
		ObservedWorldArt = WorldArt;
		NextMeasureSeconds = 0.0;
	}
	if (Now > SettleUntilSeconds)
	{
		return;
	}
	if (WorldArt == static_cast<uint8>(EMattekarRenditionChoiceV1::Classic) ||
		(GetOwner() && (UAcAuthoredPropComponent::HasSettledSupport(*GetOwner()) ||
			UAcAuthoredPropComponent::IsHeldLantern(*GetOwner()))))
	{
		LastGapCm.Reset();
		LargeSkipReason = TEXT("disabled or separately supported");
		Apply(0.0);
		return;
	}
	if (LargeModelId)
	{
		if (Now < NextMeasureSeconds)
		{
			return;
		}
		NextMeasureSeconds = Now + 1.0;
		LastGapCm = MeasureLargeGapCm();
		Apply(LargeSkipReason ? 0.0 : -LastGapCm.GetValue());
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
			if (!IsValid(*It) || !It->IsRegistered())
			{
				continue;
			}
			const UAcRestingPropSettleComponent& Settle = **It;
			if (Settle.GetWorld() != World)
			{
				continue;
			}
			++Watched;
			const double Gap = Settle.LastGapCm.Get(0.0);
			const bool bOverLimit = Settle.LargeModelId ? Gap > LargeMaxDropCm : Gap > MaxDrop || -Gap > MaxRaise;
			Lowered += Settle.AppliedLiftCm < 0.0 ? 1 : 0;
			Raised += Settle.AppliedLiftCm > 0.0 ? 1 : 0;
			OverLimit += bOverLimit ? 1 : 0;
			if (Settle.LargeModelId)
			{
				const FVector Absolute = Settle.NativeLocation + FVector(World->OriginLocation);
				UE_LOG(LogAcWorldStream, Display, TEXT("[prop-settle] large 0x%08X at %.1f %.1f %.1f cm: gap %.2f cm, moved %+.2f cm (%s)"),
					Settle.LargeModelId, Absolute.X, -Absolute.Y, Absolute.Z, Gap, Settle.AppliedLiftCm,
					Settle.LargeSkipReason ? Settle.LargeSkipReason : TEXT("settled"));
			}
			else if (Settle.AppliedLiftCm != 0.0 || bOverLimit)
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
	TEXT("List small prop corrections and over-limit gaps, plus each watched large outdoor prop and its result."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
	{
		FAcRestingPropSettleReport::Run(World);
	}));
