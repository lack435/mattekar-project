#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcMarkerMirror.generated.h"

class AActor;
class UAcBridgeSubsystem;
class UAcObjectMirror;
class UStaticMesh;
class UMaterialInterface;
class UTextRenderComponent;
namespace AcDecal { struct FWorldMarker; }

/**
 * One D3DService world marker's semantic state (ADR 0008 B2c), copied out of the bridge's
 * AcMarkers channel into a UE-native struct so the protocol header stays out of this
 * UHT-parsed header. Cached per marker id: the SET is refreshed only when the channel seq
 * changes, but the marker's transform is re-evaluated every tick (it anchors to / orients
 * toward mirrored actors that move). Coordinate anchors and targets are signed map north/east
 * followed by altitude in metres. Object offsets are relative AC world metres.
 */
struct FAcMarkerSpec
{
	uint32 Flags = 0;         // AcMarkerFlags (VISIBLE / TILT / TEXT_3D)
	uint32 AnchorKind = 0;    // AcMarkerAnchor (NONE / OBJECT / COORDS)
	uint32 AnchorGuid = 0;    // AC object id (OBJECT)
	FVector AnchorCoords = FVector::ZeroVector; // map north/east and altitude (COORDS)
	float AnchorFrac = 0.0f;  // fractional height up the anchor object's bounds
	FVector AnchorOffset = FVector::ZeroVector; // AC-frame world offset
	uint32 OrientKind = 0;    // AcMarkerOrient (NONE / CAMERA / PLAYER / OBJECT / COORDS)
	uint32 OrientGuid = 0;    // AC object id (OBJECT)
	FVector OrientCoords = FVector::ZeroVector; // map north/east and altitude (COORDS)
	float OrientFrac = 0.0f;  // fractional height up the orient target's bounds
	uint32 VisualKind = 0;    // AcMarkerVisual (SHAPE / ICON / TEXT / POINTER)
	uint32 Shape = 0;         // AcMarkerShape (SHAPE) or icon id (ICON)
	uint32 Color = 0;         // ARGB
	uint32 Color2 = 0;        // ARGB (secondary)
	FVector Scale = FVector::OneVector;
	FString Text;             // TEXT payload
};

/**
 * The D3DService world-marker domain (ADR 0010; ADR 0008 B2c): re-emits the bridge's
 * AcMarkers channel (Decal radar arrows / pointers / shapes / text) as world-anchored
 * actors. Registered AFTER the object mirror in tick order because anchors/orients carry
 * AC object guids resolved against the mirror's actors (so a marker tracks the actual UE
 * mesh, not a re-projected screen pixel) -- it reaches those through the object-mirror
 * domain's FindMirroredActor (cached at Initialize; the mirror registers earlier) and the
 * owner subsystem's GetFollowCameraActor.
 */
UCLASS()
class ACBRIDGE_API UAcMarkerMirror : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	int32 GetMarkerActorCount() const { return MarkerActors.Num(); }
	void VisitVisibleWorldText(TFunctionRef<void(const UTextRenderComponent&)> Visit) const;
	void VisitVisibleWorldShapes(TFunctionRef<void(uint32, const FTransform&, FColor)> Visit) const;

	/** Dev-only (ac.MarkerTest console cmd): spawn one persistent marker of every shape in front of
	 *  the camera, decoupled from Decal, to verify the regenerated meshes (ADR 0008 B2d). */
	void DebugSpawnTestMarkers();

private:
	/** Read the marker channel; reconcile the spawned actor set on a set change; then re-pose
	 *  every live marker from its cached spec + current anchor/orient actor positions. */
	void UpdateMarkers(const FAcFrameContextV2& Ctx);
	/** Reconcile MarkerActors/MarkerSpecs against a freshly-read marker set (spawn new, destroy
	 *  removed, re-apply visuals on the ones whose shape/color/text changed). */
	void RebuildMarkerSet(const TArray<AcDecal::FWorldMarker>& Fresh);
	/** Pose one live marker actor from its spec: anchor location (mirrored actor + fractHeight,
	 *  or coords), orientation (toward target/player/camera, yaw-only unless TILT), scale, and
	 *  visibility. Hides the actor when its anchor object isn't currently mirrored. */
	void PoseMarker(uint32 Id, const FAcMarkerSpec& Spec, uint32 PlayerGuid);
	/** The engine basic-shape mesh for a marker's visual/shape (Sphere/Cylinder/Cube for the
	 *  solid shapes); null for procedural arrow/ring/pointer, text, and icon. Lazily cached. */
	UStaticMesh* ResolveMarkerMesh(uint32 VisualKind, uint32 Shape);
	/** Create the actor for a marker (a StaticMeshComponent for solid shapes, a
	 *  ProceduralMeshComponent for arrows/rings/pointers, or TextRenderComponent for text) and
	 *  apply its visual (mesh + color MID, or text). */
	AActor* SpawnMarker(uint32 Id, const FAcMarkerSpec& Spec);
	/** Apply a marker's color/scale-independent visual to its existing actor (MID color + alpha,
	 *  or text string/color) -- called when the set changes but the actor kind is unchanged. */
	void ApplyMarkerVisual(AActor* Actor, const FAcMarkerSpec& Spec);
	void DestroyAllMarkers();

	/** Owner subsystem, cached at Initialize (ADR 0010): the follow camera (GetFollowCameraActor)
	 *  and the marker channel, read through its shared-memory Reader. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** The object-mirror domain, cached at Initialize (registered before the markers -> non-null
	 *  here; ADR 0010 backward-only dependency): anchors/orients resolve against its mirrored
	 *  actors (FindMirroredActor), and the cube marker shape reuses its placeholder cube mesh. */
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;

	/** Last marker-channel seq we consumed (dirty check on the SET; transforms update every tick). */
	uint32 MarkersLastSeq = 0;
	/** The native backend's markers come from the Decal sidecar's section (#5544), not the retail
	 *  bridge; heap like the overlay reader so the Windows section stays out of this header. */
	class FAcDecalMarkersReader* NativeMarkers = nullptr;
	/** Reads the set the native sidecar published into Fresh; true when it changed. */
	bool ReadNativeMarkers(class UAcLobbyDomain& Lobby, TArray<AcDecal::FWorldMarker>& Fresh);
	/** marker id -> its spawned actor (StaticMeshComponent for shapes/pointers, TextRender for text). */
	TMap<uint32, TWeakObjectPtr<AActor>> MarkerActors;
	/** marker id -> cached spec (re-posed every tick against the live anchor/orient actors). */
	TMap<uint32, FAcMarkerSpec> MarkerSpecs;
	/** Lit/masked marker material (M_AcMarker, "Color" vector + "Alpha" scalar params); per
	 *  marker we make a MID off it. Null if the asset is absent -> markers fall back to the mesh's
	 *  default material (still placed, just uncolored). */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> MarkerMaster;
	/** Engine basic-shape meshes by a small key (1 Sphere, 2 Cylinder, 3 Cube), loaded lazily. */
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UStaticMesh>> MarkerShapeMeshes;
	/** Dev-only: actors spawned by DebugSpawnTestMarkers (ac.MarkerTest). Tracked separately from the
	 *  real MarkerActors so a repeat invocation clears the previous set (no pileup) and teardown reaps
	 *  them. Not shipped (the harness is compiled out of Shipping builds). */
	TArray<TWeakObjectPtr<AActor>> DebugMarkerActors;
};
