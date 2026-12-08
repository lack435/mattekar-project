#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AcPortalRig.generated.h"

class USceneComponent;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class USceneCaptureComponent2D;
class UPostProcessComponent;
class UPointLightComponent;
class UMaterialInterface;

/**
 * Transient rig actor for the ADR 0012 portal-space visual, spawned per transition by UAcTeleportGate
 * and parked ~5 km up so the funnel never appears in the player's main view; its co-located
 * SceneCapture renders the funnel into a render target the gate composites fullscreen (camera-
 * independent -- see AcTeleportGate.h). This owns the fixed component hierarchy and all the STATIC
 * capture configuration as a proper actor archetype (components created in the constructor, so they
 * are visible/inspectable in the outliner). The gate fills in the per-transition, asset-dependent
 * bits: meshes, materials, the render target, dissolve instances, the show-only list, and the warp
 * blendable.
 */
UCLASS(NotPlaceable, Transient)
class AAcPortalRig : public AActor
{
	GENERATED_BODY()

public:
	AAcPortalRig();

	/** Opaque black sphere: guarantees the capture's unused pixels stay black with alpha=1. */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UStaticMeshComponent> Backdrop;

	/** The swirl funnel band (outer + inner material subsets). */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UStaticMeshComponent> Tunnel;

	/** Legacy second-band component; hidden when the complete DAT Setup owns both parts. */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UStaticMeshComponent> Tunnel2;

	/** Instanced purple shards -- the player dissolve/reform silhouette. */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UInstancedStaticMeshComponent> Dissolve;

	/** Renders only the show-only funnel + shards into the gate's render target. */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<USceneCaptureComponent2D> Capture;

	/** Portal-only key light on channel 2, standing in for a directional light from far along its
	 *  direction. Its range ends kilometres above the world, so the dungeon props and occupants
	 *  that share channel 2 for their own ambient (AcDungeonAmbientChannels.h) never see it. */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UPointLightComponent> KeyLight;

	/** Lights the tunnel centred at Center as a directional light of Lux toward TowardLight would. */
	void AimKeyLight(const FVector& Center, const FVector& TowardLight, float Lux) const;

	/** How far the key light stands from the tunnel, and how far it reaches (cm). Rays across a
	 *  tunnel stay within a few degrees of parallel; the reach stops ~4 km above the rig's origin. */
	static constexpr double KeyLightDistanceCm = 30000.0;
	static constexpr float KeyLightRangeCm = 100000.0f;

	/** Unbound world post-process for the reveal warp (weight 0 until reveal). */
	UPROPERTY(VisibleAnywhere, Category = "Portal")
	TObjectPtr<UPostProcessComponent> WorldWarp;

	/**
	 * Keeps WorldWarp's WarpMaterial blendable from warping the capture: unbound, it reaches every view,
	 * and the capture would warp the live portal a second time on top of the composite's own warp. A
	 * show flag cannot keep it out, since a Shipping build fixes PostProcessMaterial on (#7468).
	 */
	void KeepWorldWarpOutOfCapture(UMaterialInterface& WarpMaterial);
};
