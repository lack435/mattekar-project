// ============================================================================
// D3DService world markers (ADR 0008 B2c)
// Re-emit the bridge's AcMarkers channel (Decal radar arrows / pointers / shapes / text)
// as world-anchored actors. The marker SET is reconciled only when the channel seq changes;
// each live marker is re-posed EVERY tick because it anchors to / orients toward mirrored
// actors that move. Anchors/orients carry AC object guids, resolved to the mirror's actors
// (so a marker tracks the actual UE mesh, not a re-projected screen pixel).
// ============================================================================

#include "AcMarkerMirror.h"
#include "AcBridgeSubsystem.h"
#include "AcHudVisibility.h"
#include "AcObjectMirror.h"
#include "AcBridgeReader.h"
#include "AcDecalMarkersReader.h"
#include "AcLobbyDomain.h"
#include "AcFrameContext.h"
#include "AcMapCoordinates.h"
#include "AcMarkerGeometry.h"
#include "Util/AcFrameMath.h"
#include "ac_decal_markers.h"

#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/MeshComponent.h"          // UMeshComponent base (marker material set across SMC/PMC)
#include "Components/TextRenderComponent.h"   // ADR 0008 B2c text markers
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/IConsoleManager.h"

#include "AcBridgeLog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

using AcUtil::AcToUe;  // AC meters -> UE centimeters (Util/AcFrameMath.h)

namespace
{
	// D3DService world-marker base size in cm at plugin scale 1.0 (ADR 0008 B2c). The engine basic
	// shapes are 100 cm, so the actor scale = (marker.scale * this) / 100. Live-tunable while a marker
	// is on screen (radar arrows read tiny/huge depending on the plugin) -- no rebuild.
	TAutoConsoleVariable<float> CVarMarkerSizeCm(TEXT("ac.MarkerSizeCm"), 60.0f,
		TEXT("D3DService world-marker base size (cm) at plugin scale 1.0 (ADR 0008 B2c)."),
		ECVF_Default);
}

void UAcMarkerMirror::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// The object mirror registers before the markers (ADR 0010), so it exists here: anchors/
	// orients resolve against its mirrored actors.
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	// D3DService world-marker material (ADR 0008 B2c): lit/masked, "Color" vector + "Alpha"
	// scalar params. Absent -> markers still spawn but keep the mesh's default material (uncolored).
	MarkerMaster = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/Mattekar/RuntimeContent/M_AcMarker.M_AcMarker"));
	if (MarkerMaster == nullptr)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("M_AcMarker not found; D3DService markers will be uncolored"));
	}
}

void UAcMarkerMirror::Deinitialize()
{
	DestroyAllMarkers();
	delete NativeMarkers;
	NativeMarkers = nullptr;
	Mirror = nullptr;
	Subsystem = nullptr;
}

void UAcMarkerMirror::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// World-mirroring domain: markers anchor to mirrored actors, which only exist in-world
	// (pre-extraction UpdateMarkers sat after the out-of-world gate and never ran there).
	if (!Ctx.bInWorld)
	{
		if (!TextLabels.IsEmpty())
		{
			TextLabels.Reset(); // the overlay paints nothing out of the world
			TeardownTextOverlay();
		}
		return;
	}
	// D3DService world markers (ADR 0008 B2c): re-emit the bridge's captured Decal markers as
	// world-anchored actors. Runs AFTER object placement + camera so anchors/orients resolve to
	// this frame's actor positions (and ORIENT_CAMERA sees the updated follow camera).
	UpdateMarkers(Ctx);
}

// D3DService world markers (ADR 0008 B2c) anchor to the mirrored actors the subsystem just
// destroyed, so they share the same lifecycle (stall / out-of-world / Deinitialize).
void UAcMarkerMirror::OnBridgeLost()
{
	DestroyAllMarkers();
}

// The arrow and ring have no engine basic-shape equivalent, so B2d generates them procedurally
// (AcBuildMarkerArrow/AcBuildMarkerTorus below) instead of a UStaticMesh. POINTER is D3DService's
// convenience arrow and uses the HArrow profile, implicitly anchored to the player.
static bool AcMarkerIsProcedural(uint32 VisualKind, uint32 Shape)
{
	if (VisualKind == AC_MK_VIS_POINTER) { return true; }
	if (VisualKind == AC_MK_VIS_SHAPE)
	{
		return Shape == AC_SHAPE_HARROW || Shape == AC_SHAPE_VARROW || Shape == AC_SHAPE_RING;
	}
	return false;
}

// Engine basic mesh for the SOLID shapes (sphere/cylinder/cube; tilted cube reuses the cube).
// Arrow/ring are procedural (AcMarkerIsProcedural) and text/icon have no shape mesh -> null.
UStaticMesh* UAcMarkerMirror::ResolveMarkerMesh(uint32 VisualKind, uint32 Shape)
{
	if (VisualKind != AC_MK_VIS_SHAPE) { return nullptr; }
	uint32 Key; // 1 Sphere, 2 Cylinder, 3 Cube
	switch (Shape)
	{
	case AC_SHAPE_SPHERE:                          Key = 1; break;
	case AC_SHAPE_CYLINDER:                        Key = 2; break;
	case AC_SHAPE_CUBE: case AC_SHAPE_TILTED_CUBE: Key = 3; break;
	default:                                       return nullptr; // arrow/ring -> procedural
	}
	if (const TObjectPtr<UStaticMesh>* Cached = MarkerShapeMeshes.Find(Key))
	{
		return *Cached;
	}
	const TCHAR* Path =
		Key == 1 ? TEXT("/Engine/BasicShapes/Sphere.Sphere") :
		Key == 2 ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") :
		           TEXT("/Engine/BasicShapes/Cube.Cube");
	UStaticMesh* CubeMesh = Mirror ? Mirror->GetCubeMesh() : nullptr;
	UStaticMesh* Mesh = (Key == 3 && CubeMesh) ? CubeMesh : LoadObject<UStaticMesh>(nullptr, Path);
	MarkerShapeMeshes.Add(Key, Mesh); // cache even null (don't retry a missing engine shape)
	return Mesh;
}

static FColor AcMarkerColor(uint32 Argb)
{
	const uint8 Alpha = (Argb >> 24) & 0xFF;
	// Some plugins leave alpha zero and toggle their separate visibility property.
	return FColor((Argb >> 16) & 0xFF, (Argb >> 8) & 0xFF, Argb & 0xFF, Alpha == 0 ? 255 : Alpha);
}

void UAcMarkerMirror::VisitVisibleWorldText(TFunctionRef<void(const UTextRenderComponent&)> Visit) const
{
	for (const TPair<uint32, FAcMarkerSpec>& Entry : MarkerSpecs)
	{
		const FAcMarkerSpec& Spec = Entry.Value;
		if (Spec.VisualKind != AC_MK_VIS_TEXT || (Spec.Flags & AC_MK_TEXT_3D) == 0)
		{
			continue;
		}
		const TWeakObjectPtr<AActor>* Marker = MarkerActors.Find(Entry.Key);
		const AActor* Actor = Marker ? Marker->Get() : nullptr;
		if (Actor && !Actor->IsHidden())
		{
			if (const UTextRenderComponent* Text = Actor->FindComponentByClass<UTextRenderComponent>())
			{
				Visit(*Text);
			}
		}
	}
}

void UAcMarkerMirror::VisitVisibleWorldShapes(TFunctionRef<void(uint32, const FTransform&, FColor)> Visit) const
{
	for (const TPair<uint32, FAcMarkerSpec>& Entry : MarkerSpecs)
	{
		const FAcMarkerSpec& Spec = Entry.Value;
		if (Spec.VisualKind != AC_MK_VIS_SHAPE && Spec.VisualKind != AC_MK_VIS_POINTER)
		{
			continue;
		}
		const TWeakObjectPtr<AActor>* Marker = MarkerActors.Find(Entry.Key);
		const AActor* Actor = Marker ? Marker->Get() : nullptr;
		if (Actor && !Actor->IsHidden())
		{
			const uint32 Shape = Spec.VisualKind == AC_MK_VIS_POINTER ? AC_SHAPE_HARROW : Spec.Shape;
			Visit(Shape, Actor->GetActorTransform(), AcMarkerColor(Spec.Color));
		}
	}
}

void UAcMarkerMirror::ApplyMarkerVisual(AActor* Actor, const FAcMarkerSpec& Spec)
{
	if (Actor == nullptr) { return; }

	const FColor Color = AcMarkerColor(Spec.Color);

	if (Spec.VisualKind == AC_MK_VIS_TEXT)
	{
		if (UTextRenderComponent* Txt = Actor->FindComponentByClass<UTextRenderComponent>())
		{
			Txt->SetText(FText::FromString(Spec.Text));
			Txt->SetTextRenderColor(FColor(Color.R, Color.G, Color.B, 255));
			// Decal's 3D text stands about a metre tall per unit of scale (UtilityBelt's Nametags size
			// their tags this way); 2D text keeps the billboard's default size.
			if ((Spec.Flags & AC_MK_TEXT_3D) != 0)
			{
				Txt->SetWorldSize(static_cast<float>(FMath::Max(0.01, Spec.Scale.X) * AcToUe));
			}
		}
		return;
	}

	// UMeshComponent covers both the StaticMeshComponent (solid shapes) and the
	// ProceduralMeshComponent (arrow/ring) paths. Each marker actor has exactly one mesh component
	// (single-mesh), so first-match is the right one; revisit if a marker ever gains a second.
	UMeshComponent* MC = Actor->FindComponentByClass<UMeshComponent>();
	if (MC == nullptr) { return; }
	if (MarkerMaster == nullptr)
	{
		return; // no marker material imported: leave the mesh's default material (still placed, uncolored)
	}
	// One MID per marker (color/alpha differ per marker); reuse it across recolors of the same marker.
	UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(MC->GetMaterial(0));
	if (MID == nullptr || MID->Parent != MarkerMaster)
	{
		MID = UMaterialInstanceDynamic::Create(MarkerMaster, this);
		MC->SetMaterial(0, MID);
	}
	MID->SetVectorParameterValue(TEXT("Color"), FLinearColor::FromSRGBColor(FColor(Color.R, Color.G, Color.B, 255)));
	MID->SetScalarParameterValue(TEXT("Alpha"), Color.A / 255.0f);
}

AActor* UAcMarkerMirror::SpawnMarker(uint32 Id, const FAcMarkerSpec& Spec)
{
	UWorld* World = GetWorld();
	if (World == nullptr) { return nullptr; }

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;

	AActor* Actor = nullptr;
	if (Spec.VisualKind == AC_MK_VIS_TEXT)
	{
		Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (Actor == nullptr) { return nullptr; }
		UTextRenderComponent* Txt = NewObject<UTextRenderComponent>(Actor);
		Actor->SetRootComponent(Txt);
		Txt->SetMobility(EComponentMobility::Movable);
		Txt->SetHorizontalAlignment(EHTA_Center);
		Txt->SetVerticalAlignment(EVRTA_TextCenter);
		Txt->RegisterComponent();
	}
	else if (AcMarkerIsProcedural(Spec.VisualKind, Spec.Shape))
	{
		// Pointer / HArrow / VArrow or ring -> a regenerated procedural mesh (B2d/B2e).
		const uint32 Shape = Spec.VisualKind == AC_MK_VIS_POINTER ? AC_SHAPE_HARROW : Spec.Shape;
		const FAcMarkerGeometry& Geometry = GetAcMarkerGeometry(Shape);
		const TArray<FVector>& Pos = Geometry.Positions;
		TArray<int32> Tris = Geometry.Triangles;
		// The authored builders use mathematical outward CCW winding. ProceduralMeshComponent's
		// renderer treats the opposite winding as front-facing, so flip every rendered triangle.
		// Normals below deliberately use the reverse cross-product order to remain outward after
		// this index flip; otherwise culling would be correct but the lighting would be inside-out.
		for (int32 T = 0; T + 2 < Tris.Num(); T += 3)
		{
			Swap(Tris[T + 1], Tris[T + 2]);
		}
		Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (Actor == nullptr) { return nullptr; }
		UProceduralMeshComponent* PMC = NewObject<UProceduralMeshComponent>(Actor);
		// MUST be Movable: PoseMarker re-transforms markers every tick. A NewObject'd component
		// defaults to Static, and moving a registered Static component leaves its render proxy at
		// the origin (where it was spawned) while GetActorLocation reports the moved pose -- the
		// marker is then invisible. (The StaticMeshComponent marker path sets this too.)
		PMC->SetMobility(EComponentMobility::Movable);
		Actor->SetRootComponent(PMC);
		PMC->RegisterComponent();
		// Per-vertex normals (accumulate face normals) + zeroed UVs -- a section built with EMPTY
		// normal/UV arrays renders nothing, so populate them. Consistent outward triangle winding is
		// required because the marker material is lit and backface-culled.
		TArray<FVector> Nrm; Nrm.Init(FVector::ZeroVector, Pos.Num());
		for (int32 t = 0; t + 2 < Tris.Num(); t += 3)
		{
			const int32 a = Tris[t], b = Tris[t + 1], c = Tris[t + 2];
			const FVector N = FVector::CrossProduct(Pos[c] - Pos[a], Pos[b] - Pos[a]).GetSafeNormal();
			Nrm[a] += N; Nrm[b] += N; Nrm[c] += N;
		}
		for (FVector& N : Nrm) { N = N.GetSafeNormal(); }
		TArray<FVector2D> UV; UV.Init(FVector2D::ZeroVector, Pos.Num());
		const TArray<FLinearColor> NoColors; const TArray<FProcMeshTangent> NoTangents;
		PMC->CreateMeshSection_LinearColor(0, Pos, Tris, Nrm, UV, NoColors, NoTangents, /*bCreateCollision*/ false);
		PMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		PMC->SetCastShadow(false);
	}
	else
	{
		UStaticMesh* Mesh = ResolveMarkerMesh(Spec.VisualKind, Spec.Shape);
		if (Mesh == nullptr) { return nullptr; } // icon / unknown visual -> skip (deferred)
		AStaticMeshActor* SMA = World->SpawnActor<AStaticMeshActor>(
			AStaticMeshActor::StaticClass(), FTransform::Identity, Params);
		if (SMA == nullptr) { return nullptr; }
		if (UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent())
		{
			SMC->SetMobility(EComponentMobility::Movable);
			SMC->SetStaticMesh(Mesh);
			SMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			SMC->SetCastShadow(false);
		}
		Actor = SMA;
	}

	ApplyMarkerVisual(Actor, Spec);
	return Actor;
}

static bool ResolveMapMarkerPosition(const FVector& Coordinates, const FIntVector& WorldOrigin, FVector& Out)
{
	FVector AcWorldMeters = FVector::ZeroVector;
	if (!AcMapCoordinates::ToWorldMeters(Coordinates.Y, Coordinates.X, Coordinates.Z, AcWorldMeters))
	{
		return false;
	}
	Out = AcUtil::AcWorldToUe(AcWorldMeters, WorldOrigin);
	return true;
}

static FRotator MakeDirectedMarkerRotation(uint32 VisualKind, uint32 Shape, const FVector& Direction)
{
	if (VisualKind == AC_MK_VIS_SHAPE)
	{
		if (Shape == AC_SHAPE_CUBE)
		{
			// VTank stretches its coordinate-aimed segment along the cube's local Y axis.
			return FRotationMatrix::MakeFromY(Direction).Rotator();
		}
		if (Shape == AC_SHAPE_VARROW)
		{
			return FRotationMatrix::MakeFromY(-Direction).Rotator();
		}
	}
	return FRotationMatrix::MakeFromZ(Direction).Rotator();
}

void UAcMarkerMirror::PoseMarker(uint32 Id, const FAcMarkerSpec& Spec, uint32 PlayerGuid)
{
	const TWeakObjectPtr<AActor>* Found = MarkerActors.Find(Id);
	if (Found == nullptr) { return; } // no actor (icon/unknown visual) -- nothing to pose
	AActor* Actor = Found->Get();
	if (Actor == nullptr) { return; }
	const UWorld* World = Actor->GetWorld();
	const FIntVector WorldOrigin = World ? World->OriginLocation : FIntVector::ZeroValue;

	auto ActorFractionLocation = [](AActor* Target, float Fraction)
	{
		const FVector Loc = Target->GetActorLocation();
		const FBox Box = Target->GetComponentsBoundingBox(true);
		if (!Box.IsValid) { return Loc; }
		return FVector(Loc.X, Loc.Y, FMath::Lerp(Box.Min.Z, Box.Max.Z, Fraction));
	};

	// Anchor location. OBJECT: the mirrored actor + fractHeight up its bounds. COORDS: AC coords
	// mapped to UE. If an OBJECT anchor isn't currently mirrored (target out of range), hide it.
	// A POINTER creator may carry the authored player anchor captured from its nested ID3DObj
	// setters. Older or partial producers may carry only the Orient* destination; that fallback uses
	// the same implicit player source at fractional height 0.8. Do not restore the old arbitrary
	// TopZ + 80 cm placement.
	FVector AnchorLoc;
	bool bHaveAnchor = false;
	const bool bConveniencePointer = Spec.VisualKind == AC_MK_VIS_POINTER;
	if (Spec.AnchorKind == AC_MK_ANCHOR_OBJECT)
	{
		if (AActor* A = Mirror->FindMirroredActor(Spec.AnchorGuid))
		{
			AnchorLoc = ActorFractionLocation(A, Spec.AnchorFrac);
			bHaveAnchor = true;
		}
	}
	else if (Spec.AnchorKind == AC_MK_ANCHOR_COORDS)
	{
		bHaveAnchor = ResolveMapMarkerPosition(Spec.AnchorCoords, WorldOrigin, AnchorLoc);
	}
	else if (Spec.VisualKind == AC_MK_VIS_POINTER)
	{
		if (AActor* P = Mirror->FindMirroredActor(PlayerGuid))
		{
			AnchorLoc = ActorFractionLocation(P, 0.8f);
			bHaveAnchor = true;
		}
	}
	if (!bHaveAnchor)
	{
		Actor->SetActorHiddenInGame(true);
		return;
	}
	// AC-frame world offset -> UE.
	AnchorLoc += FVector(Spec.AnchorOffset.X * AcToUe, -Spec.AnchorOffset.Y * AcToUe, Spec.AnchorOffset.Z * AcToUe);

	// Orientation target (where the arrow/text should point/face).
	FVector TargetLoc;
	bool bHaveTarget = false;
	switch (Spec.OrientKind)
	{
	case AC_MK_ORIENT_OBJECT:
		if (AActor* T = Mirror->FindMirroredActor(Spec.OrientGuid))
		{
			// PointTo presentation deliberately targets the actor midpoint, matching the retail
			// convenience contract even if a plugin later authors another recorded fraction.
			TargetLoc = ActorFractionLocation(T, bConveniencePointer ? 0.5f : Spec.OrientFrac);
			bHaveTarget = true;
		}
		break;
	case AC_MK_ORIENT_PLAYER:
		if (AActor* T = Mirror->FindMirroredActor(PlayerGuid)) { TargetLoc = T->GetActorLocation(); bHaveTarget = true; }
		break;
	case AC_MK_ORIENT_CAMERA:
		if (AActor* C = Subsystem->GetFollowCameraActor()) { TargetLoc = C->GetActorLocation(); bHaveTarget = true; }
		break;
	case AC_MK_ORIENT_COORDS:
		bHaveTarget = ResolveMapMarkerPosition(Spec.OrientCoords, WorldOrigin, TargetLoc);
		break;
	default:
		break;
	}

	FRotator Rot = FRotator::ZeroRotator;
	if (Spec.VisualKind == AC_MK_VIS_TEXT && (Spec.Flags & AC_MK_TEXT_3D) == 0)
	{
		// 2D text billboards to the camera (keep upright). TextRender lays its glyphs along -Y in
		// the YZ plane, so it reads left to right only from its +X side: point +X at the camera.
		if (AActor* C = Subsystem->GetFollowCameraActor())
		{
			FVector Toward = C->GetActorLocation() - AnchorLoc;
			Toward.Z = 0.0f;
			if (!Toward.IsNearlyZero()) { Rot = FRotationMatrix::MakeFromX(Toward).Rotator(); }
		}
	}
	else if (Spec.VisualKind == AC_MK_VIS_TEXT && bHaveTarget)
	{
		// Directed 3D text (OrientToCamera/Player/...) turns its readable +X side to the target,
		// upright unless the plugin asked for tilt.
		FVector Toward = TargetLoc - AnchorLoc;
		if ((Spec.Flags & AC_MK_TILT) == 0) { Toward.Z = 0.0f; }
		if (!Toward.IsNearlyZero()) { Rot = FRotationMatrix::MakeFromX(Toward).Rotator(); }
	}
	else if (bHaveTarget)
	{
		FVector Dir = TargetLoc - AnchorLoc;
		if ((Spec.Flags & AC_MK_TILT) == 0 && !bConveniencePointer) { Dir.Z = 0.0f; }
		if (!Dir.IsNearlyZero())
		{
			Rot = MakeDirectedMarkerRotation(Spec.VisualKind, Spec.Shape, Dir);
		}
	}
	// The tilted cube is a cube stood on its point (Decal's TiltedCube); add a fixed 45deg yaw.
	if (Spec.VisualKind == AC_MK_VIS_SHAPE && Spec.Shape == AC_SHAPE_TILTED_CUBE)
	{
		Rot = (Rot.Quaternion() * FQuat(FVector::UpVector, FMath::DegreesToRadians(45.f))).Rotator();
	}

	// D3DService's convenience pointer creator exposes the default scale 1.0 even though its
	// rendered arrow is 4x the shared marker baseline in the live client. Apply that calibrated
	// implicit factor only to POINTER; explicit SHAPE markers already carry their authored scale.
	const float PointerScale = Spec.VisualKind == AC_MK_VIS_POINTER ? 4.0f : 1.0f;
	const bool bCoordinateShape = Spec.VisualKind == AC_MK_VIS_SHAPE && Spec.AnchorKind == AC_MK_ANCHOR_COORDS;
	const double BaseScale = bCoordinateShape ? 1.0
		: PointerScale * FMath::Max(1.0f, CVarMarkerSizeCm.GetValueOnGameThread()) / 100.0f;
	Actor->SetActorHiddenInGame((Spec.Flags & AC_MK_VISIBLE) == 0 || AcHudVisibility::IsCleanFeedActive(GetWorld()));
	Actor->SetActorLocationAndRotation(AnchorLoc, Rot);
	if (Spec.VisualKind != AC_MK_VIS_TEXT)
	{
		Actor->SetActorScale3D(Spec.Scale.ComponentMax(FVector(0.01)) * BaseScale);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalWorldMarkerCoordinatesTest, "Mattekar.NativeCore.DecalMarkers.WorldCoordinates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalWorldMarkerCoordinatesTest::RunTest(const FString& Parameters)
{
	const FIntVector Origin(3806280, -3245065, 0);
	FVector Checkpoint = FVector::ZeroVector;
	FVector NextCheckpoint = FVector::ZeroVector;
	TestTrue(TEXT("D3DService checkpoint at the Arwic gate maps into the local world"),
		ResolveMapMarkerPosition(FVector(33.261655, 56.645590, 42.055), Origin, Checkpoint));
	TestTrue(TEXT("an orientation target uses the same frame"),
		ResolveMapMarkerPosition(FVector(33.302725, 56.645021, 42.055), Origin, NextCheckpoint));
	TestTrue(TEXT("map north/east become rebased UE east/negative north, and altitude stays in metres"),
		NextCheckpoint.Equals(FVector(0.504, -1000.4, 4205.5), 1.0));
	TestTrue(TEXT("route direction points along the neighbouring north checkpoint"),
		(NextCheckpoint - Checkpoint).Equals(FVector(-13.656, -985.68, 0.0), 1.0));
	const FVector Direction = (NextCheckpoint - Checkpoint).GetSafeNormal();
	const FRotator SegmentRotation = MakeDirectedMarkerRotation(AC_MK_VIS_SHAPE, AC_SHAPE_CUBE, Direction);
	TestTrue(TEXT("the VTank segment's local length follows both checkpoints"),
		SegmentRotation.RotateVector(FVector::RightVector).Equals(Direction, 0.001));
	TestFalse(TEXT("invalid map coordinates have no world position"),
		ResolveMapMarkerPosition(FVector(342.0, 56.645021, 42.055), Origin, NextCheckpoint));
	return true;
}
#endif

void UAcMarkerMirror::RebuildMarkerSet(const TArray<AcDecal::FWorldMarker>& Fresh)
{
	TSet<uint32> FreshIds;
	FreshIds.Reserve(Fresh.Num());
	for (const AcDecal::FWorldMarker& Record : Fresh)
	{
		const AcMarker& M = Record.Marker;
		FreshIds.Add(M.id);

		FAcMarkerSpec Spec;
		Spec.Flags = M.flags;
		Spec.AnchorKind = M.anchor_kind;
		Spec.AnchorGuid = M.anchor_guid;
		Spec.AnchorCoords = FVector(M.anchor_coords.x, M.anchor_coords.y, M.anchor_coords.z);
		Spec.AnchorFrac = M.anchor_frac;
		Spec.AnchorOffset = FVector(M.anchor_offset.x, M.anchor_offset.y, M.anchor_offset.z);
		Spec.OrientKind = M.orient_kind;
		Spec.OrientGuid = M.orient_guid;
		Spec.OrientCoords = FVector(M.orient_coords.x, M.orient_coords.y, M.orient_coords.z);
		Spec.OrientFrac = M.orient_frac;
		Spec.VisualKind = M.visual_kind;
		Spec.Shape = M.shape;
		Spec.Color = M.color;
		Spec.Color2 = M.color2;
		Spec.Scale = FVector(M.scale, Record.ScaleY, Record.ScaleZ);
		Spec.Text = FString(UTF8_TO_TCHAR(M.text)); // text[] is NUL-terminated UTF-8

		const FAcMarkerSpec* Old = MarkerSpecs.Find(M.id);
		const TWeakObjectPtr<AActor>* ActorPtr = MarkerActors.Find(M.id);
		AActor* Actor = ActorPtr ? ActorPtr->Get() : nullptr;
		// The actor's KIND (text vs which shape mesh) is fixed at spawn -- respawn if it changed.
		const bool bKindChanged = (Old == nullptr) || Old->VisualKind != Spec.VisualKind || Old->Shape != Spec.Shape;
		if (Actor != nullptr && bKindChanged)
		{
			Actor->Destroy();
			Actor = nullptr;
			MarkerActors.Remove(M.id);
		}
		if (Actor == nullptr)
		{
			if (AActor* Spawned = SpawnMarker(M.id, Spec))
			{
				MarkerActors.Add(M.id, Spawned);
			}
		}
		else
		{
			ApplyMarkerVisual(Actor, Spec); // color/text may have changed
		}
		MarkerSpecs.Add(M.id, Spec);
	}

	// Drop markers no longer in the live set.
	for (auto It = MarkerActors.CreateIterator(); It; ++It)
	{
		if (!FreshIds.Contains(It.Key()))
		{
			if (AActor* A = It.Value().Get()) { A->Destroy(); }
			It.RemoveCurrent();
		}
	}
	for (auto It = MarkerSpecs.CreateIterator(); It; ++It)
	{
		if (!FreshIds.Contains(It.Key())) { It.RemoveCurrent(); }
	}
	UE_LOG(LogAcObjectMirror, Verbose, TEXT("[markers] rebuild: %d fresh -> %d actors, %d specs"),
		Fresh.Num(), MarkerActors.Num(), MarkerSpecs.Num());
}

bool UAcMarkerMirror::ReadNativeMarkers(UAcLobbyDomain& Lobby, TArray<AcDecal::FWorldMarker>& Fresh)
{
	const FString Endpoint = Lobby.GetNativeDecalEndpoint();
	if (Endpoint.IsEmpty())
	{
		if (NativeMarkers == nullptr || !NativeMarkers->IsOpen())
		{
			return false;
		}
		NativeMarkers->Close(); // the session ended: drop its sidecar's marks
		return true;
	}
	if (NativeMarkers == nullptr)
	{
		NativeMarkers = new FAcDecalMarkersReader();
	}
	bool bChanged = false;
	if (NativeMarkers->GetEndpoint() != Endpoint)
	{
		const bool bHadSection = NativeMarkers->IsOpen();
		NativeMarkers->Open(Endpoint);
		bChanged = bHadSection; // a new session never shows the last one's marks
	}
	return NativeMarkers->Read(Fresh) || bChanged;
}

void UAcMarkerMirror::UpdateMarkers(const FAcFrameContextV2& Ctx)
{
	// Reconcile the set only when it changed (spawn/despawn/recolor); cheap no-op otherwise. The
	// native backend's markers come from its Decal sidecar (#5544), the retail one's from the bridge.
	TArray<AcDecal::FWorldMarker> Fresh;
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		if (ReadNativeMarkers(*Lobby, Fresh))
		{
			RebuildMarkerSet(Fresh);
		}
	}
	else
	{
		FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
		if (Reader == nullptr) { return; }
		TArray<AcMarker> Retail;
		if (Reader->ReadMarkers(MarkersLastSeq, Retail))
		{
			Fresh.Reserve(Retail.Num());
			for (const AcMarker& Marker : Retail)
			{
				Fresh.Add({Marker, Marker.scale, Marker.scale});
			}
			RebuildMarkerSet(Fresh);
		}
	}
	// Re-pose every live marker each tick (anchors/orients track moving actors).
	for (const TPair<uint32, FAcMarkerSpec>& Pair : MarkerSpecs)
	{
		PoseMarker(Pair.Key, Pair.Value, Ctx.PlayerGuid);
	}
	// #7898: the posed text markers, for the overlay that paints them after the upscaler.
	UpdateTextLabels(Ctx.PlayerGuid);
}

void UAcMarkerMirror::DestroyAllMarkers()
{
	for (TPair<uint32, TWeakObjectPtr<AActor>>& Pair : MarkerActors)
	{
		if (AActor* A = Pair.Value.Get()) { A->Destroy(); }
	}
	MarkerActors.Reset();
	MarkerSpecs.Reset();
	MarkersLastSeq = 0; // next connect re-reads the set from scratch
	if (NativeMarkers != nullptr)
	{
		NativeMarkers->Close(); // the next tick reopens the session's section and reads it whole
	}
	// Dev test markers (ac.MarkerTest) share the mirror's lifecycle so they don't linger past teardown.
	for (TWeakObjectPtr<AActor>& W : DebugMarkerActors) { if (AActor* A = W.Get()) { A->Destroy(); } }
	DebugMarkerActors.Reset();
	TextLabels.Reset();
	TextSight.Reset();
	TeardownTextOverlay();
}

// Dev-only (ac.MarkerTest): spawn one marker of every shape in a row in front of the follow camera,
// decoupled from Decal -- so the regenerated meshes can be verified without the live plugin's
// transient arrows / repopulating radar list. Reuses the exact SpawnMarker path. Tracked in
// DebugMarkerActors and cleared on each call so repeats don't pile up. Compiled out of Shipping.
#if !UE_BUILD_SHIPPING
void UAcMarkerMirror::DebugSpawnTestMarkers()
{
	// Clear any previous test set first (no pileup across repeated ac.MarkerTest calls).
	for (TWeakObjectPtr<AActor>& W : DebugMarkerActors) { if (AActor* A = W.Get()) { A->Destroy(); } }
	DebugMarkerActors.Reset();

	AActor* Cam = Subsystem ? Subsystem->GetFollowCameraActor() : nullptr;
	const FVector CamLoc = Cam ? Cam->GetActorLocation() : FVector::ZeroVector;
	const FRotator CamRot = Cam ? Cam->GetActorRotation() : FRotator::ZeroRotator;
	const FVector Fwd = CamRot.Vector();
	const FVector Right = FRotationMatrix(CamRot).GetScaledAxis(EAxis::Y);

	// Engine shapes first (left), procedural arrow/ring in the visible RIGHT slots -- so a missing
	// procedural mesh can't be mistaken for the row running off the left edge (diagnostic ordering).
	const uint32 Shapes[] = { AC_SHAPE_CUBE, AC_SHAPE_SPHERE, AC_SHAPE_CYLINDER, AC_SHAPE_TILTED_CUBE,
		AC_SHAPE_RING, AC_SHAPE_VARROW, AC_SHAPE_HARROW };
	const int32 N = UE_ARRAY_COUNT(Shapes);
	for (int32 i = 0; i < N; ++i)
	{
		FAcMarkerSpec Spec;
		Spec.Flags = AC_MK_VISIBLE;
		Spec.VisualKind = AC_MK_VIS_SHAPE;
		Spec.Shape = Shapes[i];
		Spec.Color = 0xffff7f50; // coral
		AActor* A = SpawnMarker(0xD000 + i, Spec); // id unused by SpawnMarker; not tracked in MarkerActors
		if (A == nullptr) { continue; }
		// A row ~550cm ahead of the camera, tight enough that all 7 fit the FOV; orient each shape's
		// +Z UP so the arrow shows its side profile (not an end-on blob) and shapes read clearly.
		const FVector Loc = CamLoc + Fwd * 550.f + Right * (float)(i - N / 2) * 120.f + FVector(0, 0, 20.f);
		FRotator Rot = FRotationMatrix::MakeFromZ(FVector::UpVector).Rotator();
		A->SetActorScale3D(FVector(0.6f));
		A->SetActorLocationAndRotation(Loc, Rot);
		A->SetActorHiddenInGame(false);
		DebugMarkerActors.Add(A);
		UE_LOG(LogAcObjectMirror, Log, TEXT("[markers] test shape=%u -> %s at (%.0f,%.0f,%.0f)"),
			Shapes[i], *A->GetName(), Loc.X, Loc.Y, Loc.Z);
	}
}
#endif // !UE_BUILD_SHIPPING

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorld GAcMarkerTestCmd(
	TEXT("ac.MarkerTest"),
	TEXT("Spawn one marker of every shape in front of the camera (ADR 0008 B2d mesh check)."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		if (World)
		{
			if (UAcBridgeSubsystem* Sub = World->GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcMarkerMirror* Markers = Sub->GetDomain<UAcMarkerMirror>())
				{
					Markers->DebugSpawnTestMarkers();
				}
			}
		}
	}));
#endif // !UE_BUILD_SHIPPING
