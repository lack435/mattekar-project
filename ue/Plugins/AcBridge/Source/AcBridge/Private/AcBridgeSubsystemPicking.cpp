// Cursor-ray object picking for UAcBridgeSubsystem (click/use, cursor hover, inventory give).
// The ranking rules and ray tests live in AcWorldPick; this file gathers each mirrored object's
// pick geometry and traces occlusion against the streamed world.
#include "AcBridgeSubsystem.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCreaturePilotComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcObjectMirror.h"
#include "AcOriginalViewProjection.h"
#include "AcParticles.h"
#include "AcRetailUiDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcTargetedUseDomain.h"
#include "AcWorldPickShapes.h"
#include "Util/AcMeshCollision.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "StaticMeshResources.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

using AcWorldPick::EShapeSource;
using AcWorldPick::EVerdict;
using AcWorldPick::FDrawnBody;
using AcWorldPick::FObjectGeometry;
using AcWorldPick::FPickBox;
using AcWorldPick::FSkinnedBasisSources;

static TAutoConsoleVariable<float> CVarPickNearMissPixels(
	TEXT("ac.Pick.NearMissPixels"), 14.0f,
	TEXT("Cursor picking: when the ray touches no object, take the one whose shape passes within this many ")
	TEXT("pixels of the cursor (measured at 1080 lines, scaled with the viewport). 0 disables the fallback."),
	ECVF_Default);

// Retail selects anything it draws; the server enforces use range. The mirror holds only the objects
// the client knows, so this is a sanity bound past any of them rather than a gameplay range.
static constexpr double MaxPickDistanceCm = 100000.0;
// A hit this close behind another object's opaque surface still counts: a rug on a floor or a plaque
// on a wall is coplanar with it. Kept below any wall's thickness so nothing is picked through one.
static constexpr double CoplanarToleranceCm = 2.0;
static constexpr int32 MaxOcclusionSteps = 16;
static constexpr int32 MaxTrianglesPerMesh = 65536;
static constexpr int32 MaxInstancesPerComponent = 64;
static constexpr int32 MaxBoxesPerObject = 48;
// The debug report keeps objects this far from the cursor, so near misses that just failed show up.
static constexpr double ReportToleranceScale = 4.0;
static constexpr double MinReportPixels = 48.0;

namespace
{
	struct FScoredObject
	{
		uint32 Id = 0;
		const AActor* Actor = nullptr;
		bool bCharacter = false;
		FObjectGeometry Geometry;
		AcWorldPick::FCandidate Result;
		FVector NearPoint = FVector::ZeroVector;
		FVector NearRayPoint = FVector::ZeroVector;
		FString OccluderName;
		double OccluderDistance = 0.0;
	};
}

const FAcRuntimeSkeletalBoundsBasis* AcWorldPick::FSkinnedBasisSources::Find(const USkeletalMesh& Mesh) const
{
	const FAcRuntimeSkeletalBoundsBasis* Basis = SkeletalCache ? SkeletalCache->FindBoundsBasis(Mesh) : nullptr;
	return Basis || !Characters ? Basis : Characters->FindRestoredBoundsBasis(Mesh);
}

static FPickBox MakePickBox(const FBox& LocalBox, const FTransform& Transform)
{
	FPickBox Box;
	Box.Center = Transform.TransformPosition(LocalBox.GetCenter());
	Box.Rotation = Transform.GetRotation();
	Box.Extent = LocalBox.GetExtent() * Transform.GetScale3D().GetAbs();
	return Box;
}

/** bProxy: the box only bounds finer geometry (triangles, collision) that the exact test used. */
static void AddBox(FObjectGeometry& Geometry, const FPickBox& Box, bool bProxy)
{
	if (Geometry.Boxes.Num() < MaxBoxesPerObject)
	{
		Geometry.Boxes.Add(Box);
		Geometry.BoxIsProxy.Add(bProxy);
	}
}

/** Record an exact hit when it is the nearest so far, with the source that produced it. */
static bool NoteExactHit(FObjectGeometry& Geometry, double Distance, EShapeSource Source)
{
	if (Geometry.bExactHit && Distance >= Geometry.HitDistance)
	{
		return false;
	}
	Geometry.bExactHit = true;
	Geometry.HitDistance = Distance;
	Geometry.Source = Source;
	Geometry.bHaveTriangle = false;
	return true;
}

static void NoteSource(FObjectGeometry& Geometry, EShapeSource Source)
{
	if (Geometry.Source == EShapeSource::None)
	{
		Geometry.Source = Source;
	}
}

static bool HasCpuTriangles(const UStaticMesh& Mesh)
{
	// Runtime DAT meshes keep their CPU copy (AcRuntimeStaticMesh); cooked imported meshes do not, and
	// in the editor their copy would make PIE pick differently from a packaged build -- so only
	// bAllowCPUAccess counts.
	const FStaticMeshRenderData* RenderData = Mesh.GetRenderData();
	if (!Mesh.bAllowCPUAccess || !RenderData || RenderData->LODResources.Num() == 0)
	{
		return false;
	}
	const FStaticMeshLODResources& Lod = RenderData->LODResources[0];
	const int32 IndexCount = Lod.IndexBuffer.GetNumIndices();
	return Lod.VertexBuffers.PositionVertexBuffer.GetVertexData() &&
		Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices() > 0 &&
		IndexCount >= 3 && IndexCount / 3 <= MaxTrianglesPerMesh &&
		Lod.IndexBuffer.GetArrayView().Num() == IndexCount;
}

/** Ray against LOD0's triangles under Transform; Mesh must pass HasCpuTriangles. */
static void TraceTriangles(const UStaticMesh& Mesh, const FTransform& Transform,
	const FVector& Origin, const FVector& Direction, FObjectGeometry& Geometry)
{
	const FStaticMeshLODResources& Lod = Mesh.GetRenderData()->LODResources[0];
	const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
	const FIndexArrayView Indices = Lod.IndexBuffer.GetArrayView();
	const uint32 VertexCount = Positions.GetNumVertices();
	// Test in mesh space. Carrying the segment end through the transform keeps a scaled mesh's
	// distances convertible back to world centimetres.
	const FVector LocalStart = Transform.InverseTransformPosition(Origin);
	const FVector LocalSegment = Transform.InverseTransformPosition(Origin + Direction * MaxPickDistanceCm) - LocalStart;
	const double LocalLength = LocalSegment.Size();
	if (LocalLength < UE_KINDA_SMALL_NUMBER)
	{
		return;
	}
	const FVector LocalDirection = LocalSegment / LocalLength;
	double BestLocalT = LocalLength;
	int32 BestFirstIndex = INDEX_NONE;
	for (int32 First = 0; First + 2 < Indices.Num(); First += 3)
	{
		const uint32 I0 = Indices[First];
		const uint32 I1 = Indices[First + 1];
		const uint32 I2 = Indices[First + 2];
		if (I0 >= VertexCount || I1 >= VertexCount || I2 >= VertexCount)
		{
			continue;
		}
		double T = 0.0;
		if (AcWorldPick::IntersectRayTriangle(LocalStart, LocalDirection,
				FVector(Positions.VertexPosition(I0)), FVector(Positions.VertexPosition(I1)),
				FVector(Positions.VertexPosition(I2)), T) && T < BestLocalT)
		{
			BestLocalT = T;
			BestFirstIndex = First;
		}
	}
	if (BestFirstIndex == INDEX_NONE ||
		!NoteExactHit(Geometry, BestLocalT / LocalLength * MaxPickDistanceCm, EShapeSource::Triangles))
	{
		return;
	}
	Geometry.bHaveTriangle = true;
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		Geometry.Triangle[Corner] = Transform.TransformPosition(
			FVector(Positions.VertexPosition(Indices[BestFirstIndex + Corner])));
	}
}

static void AddStaticMeshShapes(UStaticMeshComponent& Component, const FVector& Origin,
	const FVector& Direction, FObjectGeometry& Geometry)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if (!Mesh)
	{
		return;
	}
	if (Geometry.MeshName.IsEmpty())
	{
		Geometry.MeshName = Mesh->GetName();
	}
	const bool bTriangles = HasCpuTriangles(*Mesh);
	const FBox LocalBounds = AcWorldPick::DrawnBounds(*Mesh);
	if (UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(&Component))
	{
		NoteSource(Geometry, bTriangles ? EShapeSource::Triangles : EShapeSource::BoundsBox);
		const int32 Count = FMath::Min(Instanced->GetInstanceCount(), MaxInstancesPerComponent);
		for (int32 Instance = 0; Instance < Count; ++Instance)
		{
			FTransform InstanceTransform;
			if (!Instanced->GetInstanceTransform(Instance, InstanceTransform, /*bWorldSpace*/ true))
			{
				continue;
			}
			const FPickBox Box = MakePickBox(LocalBounds, InstanceTransform);
			AddBox(Geometry, Box, /*bProxy*/ bTriangles);
			double BoxT = 0.0;
			if (!AcWorldPick::IntersectRayBox(Origin, Direction, Box, BoxT) || BoxT > MaxPickDistanceCm)
			{
				continue;
			}
			if (bTriangles)
			{
				TraceTriangles(*Mesh, InstanceTransform, Origin, Direction, Geometry);
			}
			else if (AcWorldPick::IntersectRayBounds(Origin, Direction, Box, BoxT))
			{
				NoteExactHit(Geometry, BoxT, EShapeSource::BoundsBox);
			}
		}
		return;
	}

	const FTransform& Transform = Component.GetComponentTransform();
	const bool bCollision = !bTriangles && CollisionEnabledHasQuery(Component.GetCollisionEnabled());
	NoteSource(Geometry, bTriangles ? EShapeSource::Triangles
		: (bCollision ? EShapeSource::Collision : EShapeSource::BoundsBox));
	const FPickBox Box = MakePickBox(LocalBounds, Transform);
	AddBox(Geometry, Box, /*bProxy*/ bTriangles || bCollision);
	// The exact tests can only hit inside the bounds box, so it doubles as their cheap reject.
	double BoxT = 0.0;
	if (!AcWorldPick::IntersectRayBox(Origin, Direction, Box, BoxT) || BoxT > MaxPickDistanceCm)
	{
		return;
	}
	if (bTriangles)
	{
		TraceTriangles(*Mesh, Transform, Origin, Direction, Geometry);
	}
	else if (bCollision)
	{
		// An imported SOLID prop: its camera body is the render triangles (AcUtil::EnableCameraCollision).
		FHitResult Hit;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(AcUsePickComponent), /*bTraceComplex*/ true);
		if (Component.LineTraceComponent(Hit, Origin, Origin + Direction * MaxPickDistanceCm, Params))
		{
			NoteExactHit(Geometry, FVector::Dist(Origin, Hit.Location), EShapeSource::Collision);
		}
	}
	else if (AcWorldPick::IntersectRayBounds(Origin, Direction, Box, BoxT))
	{
		NoteExactHit(Geometry, BoxT, EShapeSource::BoundsBox);
	}
}

/** One box per bone at the pose drawn now, from boxes each in its bone's space. False when they are another rig's. */
static bool AddPosedBoxes(const USkinnedMeshComponent& Component, const TArray<FBox3f>& BoneBoxes,
	const FVector& Origin, const FVector& Direction, FObjectGeometry& Geometry)
{
	if (BoneBoxes.IsEmpty() || BoneBoxes.Num() != Component.GetNumBones())
	{
		return false;
	}
	NoteSource(Geometry, EShapeSource::BoneBoxes);
	for (int32 Bone = 0; Bone < BoneBoxes.Num(); ++Bone)
	{
		const FBox3f& BoneBox = BoneBoxes[Bone];
		if (!BoneBox.IsValid)
		{
			continue;
		}
		const FPickBox Box = MakePickBox(FBox(BoneBox), Component.GetBoneTransform(Bone));
		AddBox(Geometry, Box, /*bProxy*/ false);
		double T = 0.0;
		if (AcWorldPick::IntersectRayBounds(Origin, Direction, Box, T) && T <= MaxPickDistanceCm)
		{
			NoteExactHit(Geometry, T, EShapeSource::BoneBoxes);
		}
	}
	return true;
}

static void AddSkinnedShapes(const USkinnedMeshComponent& Component, const FSkinnedBasisSources& BasisSources,
	const FVector& Origin, const FVector& Direction, FObjectGeometry& Geometry)
{
	const USkeletalMesh* Mesh = Cast<USkeletalMesh>(Component.GetSkinnedAsset());
	if (Mesh && Geometry.MeshName.IsEmpty())
	{
		Geometry.MeshName = Mesh->GetName();
	}
	// A runtime rig is rigid: every AC part rides one bone, so the part's box at this frame's bone
	// pose is a tight per-part pick shape (head, torso, a door leaf).
	const FAcRuntimeSkeletalBoundsBasis* Basis = Mesh ? BasisSources.Find(*Mesh) : nullptr;
	if (Basis && AddPosedBoxes(Component, Basis->BoneBoxes, Origin, Direction, Geometry))
	{
		return;
	}
	// An imported rig (authored creature, Restored skin): its own bounds, never the actor's, which
	// also wrap particle emitters and attached effects.
	NoteSource(Geometry, EShapeSource::BoundsBox);
	FPickBox Box;
	Box.Center = Component.Bounds.Origin;
	Box.Extent = Component.Bounds.BoxExtent;
	AddBox(Geometry, Box, /*bProxy*/ false);
	double T = 0.0;
	if (AcWorldPick::IntersectRayBounds(Origin, Direction, Box, T) && T <= MaxPickDistanceCm)
	{
		NoteExactHit(Geometry, T, EShapeSource::BoundsBox);
	}
}

bool AcWorldPick::IsPickEffect(const USceneComponent& Component)
{
	for (const USceneComponent* Current = &Component; Current; Current = Current->GetAttachParent())
	{
		if (Current->ComponentHasTag(NoPickTag) || Current->IsA<UAcParticleComponent>())
		{
			return true;
		}
	}
	return false;
}

void AcWorldPick::GatherObjectGeometry(const AActor& Actor, const FDrawnBody& Body, const FSkinnedBasisSources& BasisSources,
	const FVector& Origin, const FVector& Direction, FObjectGeometry& Geometry)
{
	// Each vertex once, with the bone that moves it most: a skirt that follows several bones is not whole on each.
	const bool bBodyShapes = Body.Component && Body.Basis && Body.Component->bRenderInMainPass &&
		AddPosedBoxes(*Body.Component, Body.Basis->GetFigureBoxes(), Origin, Direction, Geometry);
	if (bBodyShapes)
	{
		Geometry.MeshName = GetNameSafe(Body.Component->GetSkinnedAsset());
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives(&Actor);
	for (UPrimitiveComponent* Primitive : Primitives)
	{
		if (!Primitive || !Primitive->IsRegistered() || !Primitive->ShouldRender() ||
			AcWorldPick::IsPickEffect(*Primitive))
		{
			continue;
		}
		if (const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Primitive))
		{
			if (bBodyShapes && !Skinned->bRenderInMainPass)
			{
				continue; // the rig the body is drawn in place of; one that still draws worn layers stays
			}
			AddSkinnedShapes(*Skinned, BasisSources, Origin, Direction, Geometry);
		}
		else if (UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(Primitive))
		{
			AddStaticMeshShapes(*StaticMesh, Origin, Direction, Geometry);
		}
	}
}

/**
 * The first opaque world surface between Start and End. EnvCell meshes carry portal and other
 * render-only translucent faces on the camera channel, so walk past them as the follow camera does;
 * a picker that stopped there rejected every object inside a building and fell through to whatever
 * stood behind it.
 */
static bool FindOpaqueBlocker(const UWorld& World, const FVector& Start, const FVector& End,
	const FCollisionQueryParams& Query, FHitResult& OutHit)
{
	const FVector Direction = (End - Start).GetSafeNormal();
	FVector From = Start;
	for (int32 Step = 0; Step < MaxOcclusionSteps; ++Step)
	{
		if (FVector::DotProduct(End - From, Direction) <= 0.0 ||
			!World.LineTraceSingleByChannel(OutHit, From, End, ECC_Camera, Query))
		{
			return false;
		}
		if (AcUtil::IsOpaqueCameraBlocker(OutHit))
		{
			return true;
		}
		From = OutHit.Location + Direction;
	}
	// Out of steps with surfaces still ahead: fail closed at the last one, so a long ray through
	// many portal faces never picks something behind a wall it did not reach.
	return true;
}

static FString DescribeBlocker(const FHitResult& Hit)
{
	const AActor* Actor = Hit.GetActor();
	const UPrimitiveComponent* Component = Hit.GetComponent();
	return FString::Printf(TEXT("%s/%s"), Actor ? *Actor->GetName() : TEXT("?"),
		Component ? *Component->GetName() : TEXT("?"));
}

AcWorldPick::EPurpose UAcBridgeSubsystem::GetCursorPickPurpose() const
{
	// #7464: while an item is armed, the click aims it, and the hover cursor, the world tooltip and the
	// pick debug display read the same pick, so none of them names an object the click would not take.
	const UAcTargetedUseDomain* TargetedUse = GetDomain<UAcTargetedUseDomain>();
	return TargetedUse && TargetedUse->IsArmed() ? AcWorldPick::EPurpose::TargetedUse : AcWorldPick::EPurpose::Use;
}

uint32 UAcBridgeSubsystem::PickUseTargetUnderCursor(uint32 PlayerObjectId, FAcWorldPickReport* OutReport) const
{
	return PickTargetUnderCursor(PlayerObjectId, GetCursorPickPurpose(), nullptr, OutReport);
}

uint32 UAcBridgeSubsystem::PickUseTargetAtScreenPosition(uint32 PlayerObjectId, const FVector2D& ScreenPosition,
	FAcWorldPickReport* OutReport) const
{
	return PickTargetUnderCursor(PlayerObjectId, GetCursorPickPurpose(), &ScreenPosition, OutReport);
}

static TOptional<FVector2D> OriginalViewPickPoint(const UGameViewportClient& Viewport,
	const UAcRetailUiDomain* RetailUi, const FVector2D* ScreenPosition, bool bLockedCursor)
{
	if (bLockedCursor)
	{
		// A held cursor aims at the middle of the 3D view, which is the SmartBox's box rather than the viewport (#7206).
		FVector2D ViewportSize = FVector2D::ZeroVector;
		Viewport.GetViewportSize(ViewportSize);
		const FIntPoint ViewportPixels(FMath::RoundToInt32(ViewportSize.X), FMath::RoundToInt32(ViewportSize.Y));
		FIntRect ViewBox(FIntPoint::ZeroValue, ViewportPixels);
		if (RetailUi)
		{
			RetailUi->FindSmartBoxViewBox(ViewportPixels, ViewBox);
		}
		return AcOriginalViewProjection::GetBoxCenterFraction(ViewportPixels, ViewBox);
	}
	if (ScreenPosition)
	{
		const TSharedPtr<SViewport> Widget = Viewport.GetGameViewportWidget();
		if (Widget)
		{
			const FGeometry& Geometry = Widget->GetCachedGeometry();
			const FVector2D Size = Geometry.GetLocalSize();
			if (Size.X > 0.0 && Size.Y > 0.0)
			{
				const FVector2D Position = Geometry.AbsoluteToLocal(*ScreenPosition);
				return FVector2D(Position.X / Size.X, Position.Y / Size.Y);
			}
		}
		return {};
	}
	FVector2D Size = FVector2D::ZeroVector;
	FVector2D Position = FVector2D::ZeroVector;
	Viewport.GetViewportSize(Size);
	if (Size.X > 0.0 && Size.Y > 0.0 && Viewport.GetMousePosition(Position))
	{
		return FVector2D(Position.X / Size.X, Position.Y / Size.Y);
	}
	return {};
}

uint32 UAcBridgeSubsystem::PickTargetUnderCursor(uint32 PlayerObjectId, AcWorldPick::EPurpose Purpose,
	const FVector2D* ScreenPosition, FAcWorldPickReport* OutReport) const
{
	const bool bGiveTargetsOnly = Purpose == AcWorldPick::EPurpose::GiveTarget;
	const double StartSeconds = FPlatformTime::Seconds();
	UWorld* World = GetWorld(); // non-const: the occlusion trace below is a physics query
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC || !Mirror)
	{
		return 0;
	}

	UGameViewportClient* Viewport = World->GetGameViewport();
	if (const UAcLegacyViewDomain* LegacyView = GetDomain<UAcLegacyViewDomain>();
		LegacyView && LegacyView->UsesEmulatedWorldPicking())
	{
		const bool bLockedCursor = Input && (Input->IsMouseLook() || Input->IsCameraOrbitDragging());
		const TOptional<FVector2D> Point = Viewport
			? OriginalViewPickPoint(*Viewport, GetDomain<UAcRetailUiDomain>(), ScreenPosition, bLockedCursor)
			: TOptional<FVector2D>{};
		const uint32 Hit = Point ? LegacyView->PickEmulatedWorldObject(*Point, [&](uint32 Id)
		{
			// Retail's own pick takes the drawn part under the pointer, so a targeted use needs no extra rule here.
			if (Purpose == AcWorldPick::EPurpose::PlayerCheck)
			{
				// A world-object drop checks the player under the item being dragged.
				return Id == PlayerObjectId;
			}
			return !bGiveTargetsOnly || (Id != PlayerObjectId && Mirror->IsInventoryGiveTarget(Id));
		}) : 0;
		if (OutReport)
		{
			*OutReport = {};
			OutReport->ChosenId = Hit;
			OutReport->bCursorRay = !bLockedCursor;
			OutReport->PickMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
		}
		return Hit;
	}

	// Pick ray: the cursor when it's free; the screen center while mouse-look holds it
	// captured/hidden (F still works as a crosshair use there).
	FVector RayOrigin = FVector::ZeroVector, RayDir = FVector::ForwardVector;
	bool bHaveRay = false;
	const FIntPoint PixelSize = Viewport && Viewport->Viewport ? Viewport->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
	if (!(Input && (Input->IsMouseLook() || Input->IsCameraOrbitDragging())))
	{
		if (ScreenPosition)
		{
			const TSharedPtr<SViewport> ViewportWidget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
			if (ViewportWidget.IsValid() && PixelSize.X > 0 && PixelSize.Y > 0)
			{
				const FGeometry& Geometry = ViewportWidget->GetCachedGeometry();
				const FVector2D LocalSize = Geometry.GetLocalSize();
				const FVector2D LocalPosition = Geometry.AbsoluteToLocal(*ScreenPosition);
				if (LocalSize.X > 0.0 && LocalSize.Y > 0.0)
				{
					bHaveRay = PC->DeprojectScreenPositionToWorld(
						LocalPosition.X * static_cast<double>(PixelSize.X) / LocalSize.X,
						LocalPosition.Y * static_cast<double>(PixelSize.Y) / LocalSize.Y,
						RayOrigin, RayDir);
				}
			}
		}
		else
		{
			bHaveRay = PC->DeprojectMousePositionToWorld(RayOrigin, RayDir);
		}
	}
	if (!bHaveRay)
	{
		FRotator ViewRot;
		PC->GetPlayerViewPoint(RayOrigin, ViewRot);
		RayDir = ViewRot.Vector();
	}

	// Screen scale: a point Gap off the ray at distance T sits Gap / T * PixelsPerTan pixels from the
	// cursor. The tolerance is set at 1080 lines so it covers the same share of any screen.
	const double FovDegrees = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetFOVAngle() : 90.0;
	const double ViewportWidth = PixelSize.X > 0 ? PixelSize.X : 1920.0;
	const double ViewportHeight = PixelSize.Y > 0 ? PixelSize.Y : 1080.0;
	const double PixelsPerTan = ViewportWidth * 0.5 /
		FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(FovDegrees, 5.0, 170.0) * 0.5));
	const double TolerancePixels = FMath::Max(0.0f, CVarPickNearMissPixels.GetValueOnGameThread()) *
		ViewportHeight / 1080.0;
	const double KeepPixels = OutReport
		? FMath::Max(TolerancePixels * ReportToleranceScale, MinReportPixels) : TolerancePixels;

	// Occlusion: the first opaque surface along the ray. Streamed buildings/terrain/envcells and SOLID
	// mirrored statics block ECC_Camera with complex render-triangle bodies (AcUtil::EnableCameraCollision).
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AcUsePickOcclusion), /*bTraceComplex*/ true);
	Query.bReturnFaceIndex = true; // IsOpaqueCameraBlocker reads the hit section's material
	if (AActor* PlayerActor = Mirror->FindMirroredActor(PlayerObjectId))
	{
		Query.AddIgnoredActor(PlayerActor); // the ray starts near/inside the player
	}
	FHitResult Blocker;
	const bool bBlocked = FindOpaqueBlocker(*World, RayOrigin, RayOrigin + RayDir * MaxPickDistanceCm, Query, Blocker);
	const double BlockerDistance = bBlocked ? FVector::Dist(RayOrigin, Blocker.Location) : MaxPickDistanceCm;

	// Live objects mostly have NO collision (only SOLID statics carry a camera-only body), so the
	// mirror's actors -- exactly the usable set: doors, NPCs, items, never terrain or scenery -- are
	// tested against their own geometry instead.
	const FSkinnedBasisSources BasisSources{RuntimeSkeletalCache, CharacterPresentation};
	TMap<uint32, const UAcCreaturePilotComponent*> Bodies;
	UAcCreaturePilotComponent::GetPresenting(*World, Bodies);
	TArray<FScoredObject, TInlineAllocator<8>> Scored;
	int32 Considered = 0;
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
	{
		const AActor* Actor = Pair.Value.Get();
		if (!Actor || Actor->IsHidden())
		{
			continue;
		}
		const bool bCharacter = Mirror->IsInventoryGiveTarget(Pair.Key);
		if (bGiveTargetsOnly && (!bCharacter || Pair.Key == PlayerObjectId))
		{
			continue;
		}
		// A smoothed remote creature is drawn off where the game has it; pick it there (#7283).
		const FVector DrawOffset = Mirror->GetRemoteSmoothingOffset(Pair.Key);
		const FVector ObjectRayOrigin = AcWorldPick::RayOriginForDrawnOffset(RayOrigin, DrawOffset);
		// Broad phase on the whole actor (effects included, so it only over-admits): in range, and
		// its bounding sphere within the kept pixel band of the ray.
		FVector Center, Extent;
		Actor->GetActorBounds(/*bOnlyCollidingComponents*/ false, Center, Extent);
		FDrawnBody Body;
		if (const UAcCreaturePilotComponent* Pilot = Bodies.FindRef(Pair.Key))
		{
			Body.Component = Pilot;
			Body.Basis = Pilot->GetBoundsBasis();
			(FBox::BuildAABB(Center, Extent) + Pilot->Bounds.GetBox()).GetCenterAndExtents(Center, Extent);
		}
		const double Radius = Extent.Size();
		const FVector ToCenter = Center - ObjectRayOrigin;
		const double AlongRay = FVector::DotProduct(ToCenter, RayDir);
		if (AlongRay + Radius < 0.0 || AlongRay - Radius > MaxPickDistanceCm)
		{
			continue;
		}
		++Considered;
		const double SphereGap = FMath::Sqrt(FMath::Max(0.0, ToCenter.SizeSquared() - AlongRay * AlongRay)) - Radius;
		if (SphereGap > 0.0 && (AlongRay <= 0.0 || SphereGap / AlongRay * PixelsPerTan > KeepPixels))
		{
			continue;
		}

		FScoredObject Object;
		Object.Id = Pair.Key;
		Object.Actor = Actor;
		Object.bCharacter = bCharacter;
		AcWorldPick::GatherObjectGeometry(*Actor, Body, BasisSources, ObjectRayOrigin, RayDir, Object.Geometry);
		Object.Result.bSelf = Pair.Key == PlayerObjectId;
		Object.Result.bExactHit = Object.Geometry.bExactHit;
		Object.Result.HitDistance = Object.Geometry.HitDistance;
		// The ray crossed the object's bounds but none of its surface: never a near miss, but the
		// debug report keeps it -- "why didn't that select?" is the question it answers.
		bool bThroughHole = false;
		if (!Object.Geometry.bExactHit)
		{
			for (int32 BoxIndex = 0; BoxIndex < Object.Geometry.Boxes.Num(); ++BoxIndex)
			{
				double RayT = 0.0;
				FVector BoxPoint;
				const double Gap = AcWorldPick::RayBoxGap(ObjectRayOrigin, RayDir, Object.Geometry.Boxes[BoxIndex], RayT, BoxPoint);
				if (RayT < 1.0)
				{
					continue; // beside the eye: no meaningful screen distance
				}
				if (Gap <= 0.0 && Object.Geometry.BoxIsProxy[BoxIndex])
				{
					bThroughHole = true;
					continue; // through a hole (an arch, a ring) the exact test already found empty
				}
				const double Pixels = Gap / RayT * PixelsPerTan;
				if (!Object.Result.bNearMiss || Pixels < Object.Result.MissPixels)
				{
					Object.Result.bNearMiss = true;
					Object.Result.MissPixels = Pixels;
					Object.Result.NearDistance = FVector::Dist(ObjectRayOrigin, BoxPoint);
					Object.NearPoint = BoxPoint - DrawOffset; // where the game has it, for the occlusion trace
					Object.NearRayPoint = RayOrigin + RayDir * RayT;
				}
			}
		}
		const bool bNearEnough = Object.Result.bNearMiss && Object.Result.MissPixels <= KeepPixels;
		if (Object.Result.bExactHit || bNearEnough ||
			(OutReport && (bThroughHole || Object.Geometry.Boxes.Num() == 0)))
		{
			Scored.Add(MoveTemp(Object));
		}
	}

	for (FScoredObject& Object : Scored)
	{
		if (Object.Result.bExactHit)
		{
			Object.Result.bExactVisible = !bBlocked ||
				Blocker.GetActor() == Object.Actor || // its own camera body
				Object.Result.HitDistance <= BlockerDistance + CoplanarToleranceCm;
			if (!Object.Result.bExactVisible)
			{
				Object.OccluderName = DescribeBlocker(Blocker);
				Object.OccluderDistance = BlockerDistance;
			}
		}
		else if (Object.Result.bNearMiss && Object.Result.MissPixels <= TolerancePixels)
		{
			// Off the ray, so the ray's blocker says nothing: trace to the shape's nearest point, past the
			// object's own body, stopping just short so the floor it stands on does not count.
			const FVector ToNear = Object.NearPoint - RayOrigin;
			const double NearLength = ToNear.Size();
			FCollisionQueryParams NearQuery = Query;
			NearQuery.AddIgnoredActor(Object.Actor);
			FHitResult NearBlocker;
			const bool bNearBlocked = NearLength > CoplanarToleranceCm && FindOpaqueBlocker(*World, RayOrigin,
				RayOrigin + ToNear * ((NearLength - CoplanarToleranceCm) / NearLength), NearQuery, NearBlocker);
			Object.Result.bNearVisible = !bNearBlocked;
			if (!Object.Result.bNearVisible)
			{
				Object.OccluderName = DescribeBlocker(NearBlocker);
				Object.OccluderDistance = FVector::Dist(RayOrigin, NearBlocker.Location);
			}
		}
	}

	TArray<AcWorldPick::FCandidate, TInlineAllocator<8>> Candidates;
	for (const FScoredObject& Object : Scored)
	{
		Candidates.Add(Object.Result);
	}
	const AcWorldPick::FChoice Choice = AcWorldPick::Choose(Candidates, TolerancePixels,
		AcWorldPick::RanksSelfFirst(Purpose, bHaveRay));
	const uint32 ChosenId = Choice.Index != INDEX_NONE ? Scored[Choice.Index].Id : 0u;
	if (ChosenId != 0)
	{
		UE_LOG(LogAcBridge, Verbose, TEXT("use pick: 0x%08X by %s (%d weighed)"),
			ChosenId, AcWorldPick::RuleName(Choice.Rule), Scored.Num());
	}

	if (OutReport)
	{
		FAcWorldPickReport& Report = *OutReport;
		Report = FAcWorldPickReport();
		Report.RayOrigin = RayOrigin;
		Report.RayDirection = RayDir;
		Report.bCursorRay = bHaveRay;
		Report.TolerancePixels = TolerancePixels;
		Report.bHaveBlocker = bBlocked;
		if (bBlocked)
		{
			Report.BlockerPoint = Blocker.Location;
			Report.BlockerDistance = BlockerDistance;
			Report.BlockerName = DescribeBlocker(Blocker);
		}
		Report.ConsideredCount = Considered;
		Report.ChosenId = ChosenId;
		Report.Rule = Choice.Rule;
		for (int32 Index = 0; Index < Scored.Num(); ++Index)
		{
			const FScoredObject& Object = Scored[Index];
			const AcWorldPick::FCandidate& R = Object.Result;
			FAcWorldPickCandidateReport& C = Report.Candidates.AddDefaulted_GetRef();
			C.Id = Object.Id;
			C.ActorName = Object.Actor->GetName();
			C.MeshName = Object.Geometry.MeshName;
			C.bSelf = R.bSelf;
			C.bCharacter = Object.bCharacter;
			C.Source = Object.Geometry.Source;
			C.Result = R;
			C.Boxes.Append(Object.Geometry.Boxes);
			C.HitPoint = RayOrigin + RayDir * R.HitDistance;
			C.bHaveTriangle = Object.Geometry.bHaveTriangle;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				C.Triangle[Corner] = Object.Geometry.Triangle[Corner];
			}
			C.NearPoint = Object.NearPoint;
			C.NearRayPoint = Object.NearRayPoint;
			C.OccluderName = Object.OccluderName;
			C.OccluderDistance = Object.OccluderDistance;
			if (Index == Choice.Index)
			{
				C.Verdict = EVerdict::Chosen;
			}
			else if (!R.bExactHit && Object.Geometry.Boxes.Num() == 0)
			{
				C.Verdict = EVerdict::NoGeometry;
			}
			else if (R.bExactHit)
			{
				C.Verdict = !R.bExactVisible ? EVerdict::Occluded
					: (R.bSelf ? EVerdict::SelfDeferred : EVerdict::Behind);
			}
			else if (R.bNearMiss && R.MissPixels <= TolerancePixels && !R.bSelf)
			{
				C.Verdict = R.bNearVisible ? EVerdict::NearMissLost : EVerdict::NearMissOccluded;
			}
			else
			{
				C.Verdict = EVerdict::Missed;
			}
			if (R.bExactHit)
			{
				C.LabelLocation = C.HitPoint;
			}
			else if (R.bNearMiss)
			{
				C.LabelLocation = C.NearPoint;
			}
			else if (C.Boxes.Num() > 0)
			{
				C.LabelLocation = C.Boxes[0].Center;
			}
			else
			{
				FVector Center, Extent;
				Object.Actor->GetActorBounds(false, Center, Extent);
				C.LabelLocation = Center;
			}
		}
		// Chosen first, then in depth order: the overlay and the dump read top-down.
		Report.Candidates.Sort([](const FAcWorldPickCandidateReport& A, const FAcWorldPickCandidateReport& B)
		{
			const bool bAChosen = A.Verdict == EVerdict::Chosen;
			const bool bBChosen = B.Verdict == EVerdict::Chosen;
			if (bAChosen != bBChosen)
			{
				return bAChosen;
			}
			const double DepthA = A.Result.bExactHit ? A.Result.HitDistance : A.Result.NearDistance;
			const double DepthB = B.Result.bExactHit ? B.Result.HitDistance : B.Result.NearDistance;
			return DepthA < DepthB;
		});
		Report.PickMilliseconds = (FPlatformTime::Seconds() - StartSeconds) * 1000.0;
	}
	return ChosenId;
}

void UAcBridgeSubsystem::LogEmptyClickPick(uint32 PlayerObjectId, const FAcWorldPickReport* DebugReport) const
{
	// #8422: a click whose pick found no object says what the pick saw (the ray's source, the objects in range, the
	// blocker and the nearest candidates), so a player's log tells a stuck cursor ray from a real miss. Clearing the
	// selection by clicking empty ground is ordinary, hence the rate limit.
	static FAcRepeatLogThrottle Throttle(5.0, 5.0);
	if (!Throttle.ShouldLog(FString(), FPlatformTime::Seconds()))
	{
		return;
	}
	FAcWorldPickReport Report;
	if (DebugReport)
	{
		Report = *DebugReport;
	}
	else
	{
		PickUseTargetUnderCursor(PlayerObjectId, &Report);
	}
	FVector2D Cursor = FVector2D::ZeroVector;
	FIntPoint ViewportSize = FIntPoint::ZeroValue;
	const UWorld* World = GetWorld();
	if (UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr)
	{
		Viewport->GetMousePosition(Cursor);
		ViewportSize = Viewport->Viewport ? Viewport->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
	}
	TArray<FString> Lines;
	Report.Describe(Lines);
	UE_LOG(LogAcBridge, Log, TEXT("World select/use picked no object: cursor (%.0f, %.0f) in %dx%d, mouse-look %d, orbit %d"),
		Cursor.X, Cursor.Y, ViewportSize.X, ViewportSize.Y, Input && Input->IsMouseLook() ? 1 : 0,
		Input && Input->IsCameraOrbitDragging() ? 1 : 0);
	// The summary and the three nearest candidates: enough to name the cause without the full dump.
	for (int32 Index = 0; Index < FMath::Min(Lines.Num(), 4); ++Index)
	{
		UE_LOG(LogAcBridge, Log, TEXT("%s"), *Lines[Index]);
	}
}

uint32 UAcBridgeSubsystem::PickInventoryGiveTargetUnderCursor(
	uint32 PlayerObjectId, const FVector2D& ScreenPosition) const
{
	return PickTargetUnderCursor(PlayerObjectId, AcWorldPick::EPurpose::GiveTarget, &ScreenPosition, nullptr);
}

uint32 UAcBridgeSubsystem::PickWorldObjectAt(uint32 PlayerObjectId, const FVector2D& ScreenPosition) const
{
	return PickTargetUnderCursor(PlayerObjectId, AcWorldPick::EPurpose::Use, &ScreenPosition, nullptr);
}

bool UAcBridgeSubsystem::IsPlayerAt(uint32 PlayerObjectId, const FVector2D& ScreenPosition) const
{
	return PlayerObjectId != 0u &&
		PickTargetUnderCursor(PlayerObjectId, AcWorldPick::EPurpose::PlayerCheck, &ScreenPosition, nullptr) ==
			PlayerObjectId;
}
