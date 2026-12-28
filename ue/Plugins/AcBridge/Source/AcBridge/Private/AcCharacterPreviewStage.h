#pragma once

#include "AcCharacterPreviewFraming.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END
#include "AcCharacterPreviewStage.generated.h"

class AActor;
class APointLight;
class ASceneCapture2D;
class AStaticMeshActor;
class UAcBridgeSubsystem;
class UAcCharacterPresentationDomain;
class UAcEffectsDomain;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UAcRuntimeSkeletalCacheDomain;
class UMeshComponent;
class UPoseableMeshComponent;
class USkeletalMeshComponent;
class UTextureRenderTarget2D;
class UWorld;
class USceneCaptureComponent2D;
namespace AcCore { struct FTextureMapChange; }

// The character preview recipe shared by the character preview stage (the creator, the barber) and the
// Inventory's paper-doll portrait (UAcPaperDollPortraitDomain): the camera's focus point on a posed
// character, the capture's look, and the key, fill and rim lights.
namespace AcCharacterPreview
{
	// Face framing uses retail's height above the setup origin, independent of animation bounds. Body framing
	// uses the bounds' centre over FallbackOrigin's X/Y, or FallbackOrigin + 145 cm without plausible bounds.
	FVector FocusPoint(AActor* Actor, const FVector& FallbackOrigin, EAcCharacterPreviewFraming Framing,
		uint32 HeritageKey);

	// The preview's look: final LDR colour, FOV AC_PREWORLD_PREVIEW_FOV_DEGREES, no sky, fog, directional
	// lights, bloom, eye adaptation, Lumen GI, reflections or temporal AA (FXAA instead: a turning figure
	// leaves no history smear), exposure and vignette pinned against the world's grade volume. The show
	// flags are the capture's settings, so they outlive a re-register. Never captured every frame: the
	// owner calls CaptureScene when the view changes.
	void ConfigureCapture(USceneCaptureComponent2D& Capture);

	// Spawns whichever of the key, fill and rim point lights around Origin is still null (the camera
	// stands on +X, looking back at Origin), casting no shadows, on the stage's lighting channel alone.
	// A failed spawn leaves that light null.
	void SpawnLights(UWorld& World, const FVector& Origin, TObjectPtr<APointLight>& InOutKey,
		TObjectPtr<APointLight>& InOutFill, TObjectPtr<APointLight>& InOutRim);

	// Puts each of Actor's primitives on the stage's lighting channel alone (channel 2, which the stage
	// lights share), so no world light reaches the figure. A show flag cannot keep the world's sun and moon
	// off it: a Shipping build fixes DirectionalLights on, and that lit the packaged doll near white (#7463).
	// Channel 2's other light, the portal rig's key, is parked kilometres from any stage, beyond its range.
	void LightByStageAlone(AActor& Actor);

	/** Where a camera looks and how far back it stands (on +X of the look point, looking -X). */
	struct FView
	{
		FVector LookAt = FVector::ZeroVector;
		double Distance = 0.0;
	};

	/**
	 * The view that fits each of Parts (world space, the camera on +X of their joint centre looking -X) into a frame of
	 * Aspect (width / height) and horizontal FovDegrees, with about 6% to spare (the Fill framing). Each part's own
	 * box, not their joint one: a head over a deep stance is not framed as if it stood at the stance's front. A part is
	 * round seen from above: the ellipse in its box.
	 */
	FView FitView(TConstArrayView<FBox> Parts, float Aspect, float HorizontalFovDegrees);
}

/** What a preview stage dresses its figure in: the composition the character presentation applies (its own types). */
struct FAcCharacterPreviewComposition
{
	const TArray<AcPartSwap>& PartSwaps;
	const TArray<AcTextureOverride>& TextureOverrides;
	const TArray<AcPalShift>& PaletteShifts;
	const TArray<AcPalette>& Palettes;
	TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {};
};

/**
 * A character preview stage (#2903): one DAT-backed figure (UAcObjectMirror::SpawnPreWorldPreviewActor) dressed by a
 * composition (UAcCharacterPresentationDomain::ApplyPreviewComposition), lit by the AcCharacterPreview recipe, and
 * seen by a scene capture into a render target sized to the preview as presented (the creator's square, the barber's
 * tall column). The owner shows the figure material (GetFigureMaterial),
 * which sets the figure straight onto the page under it, with no backdrop or box (#2911). The capture runs only on
 * a change (the camera, the figure's turn or dress, the target's size), a moment longer while textures stream in,
 * and at a modest rate while the figure's own emitters run (an Umbraen's crown, an Undead's flame). Its camera
 * turns, pans and zooms, and frames the whole body or a heritage's face (#2198).
 *
 * Each stage stands at its own spot far below the world (the first at (0, 0, -100000), further ones 20 m apart along
 * -Y), out of the others' lights' reach, and its capture shows only its own figure. It needs only a world and the
 * bridge subsystem, so the pre-world creator owns one and the in-world owners (the barber, the Inventory's paper
 * doll) can too. The paper doll also picks the figure's parts under the pointer (PickPart) and lights them
 * (SetHighlight), as retail's doll does.
 */
UCLASS()
class UAcCharacterPreviewStage final : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Stand SetupId on the stage (a new setup replaces the figure), dress it in Composition whenever Generation
	 * differs from the one applied, aim the camera and capture on a change. Dt is the frame's time.
	 */
	void Update(UWorld& World, UAcBridgeSubsystem& Subsystem, uint32 SetupId, uint64 Generation,
		const FAcCharacterPreviewComposition& Composition, float Dt);
	/** Take the figure, camera, lights and target down; the view goes back to its framing's default. */
	void Teardown();

	/** The turn a new view starts from (ResetView), and the figure's turn now (90: facing the camera). */
	void SetDefaultYawDegrees(float InDegrees);
	void Rotate(float DeltaDegrees);
	/** Moves the view by these world units (right and up on screen), within the pan limit at its distance. */
	void Pan(float DeltaHorizontal, float DeltaVertical);
	/** Zooms by Notches (positive in): each notch is a tenth closer (AcPreWorldZoomPreviewDistance). */
	void Zoom(float Notches);
	/** Back to the current framing's view: its distance and focus, the default turn, no pan. */
	void ResetView();
	/**
	 * Frames the body or the face, from that framing's default view; the same framing again does nothing, except
	 * that the face is framed again for a new heritage, whose head sits elsewhere (#2198).
	 */
	void SetFraming(EAcCharacterPreviewFraming InFraming, uint32 HeritageKey);
	/** The Original View barber uses its DAT room and retail camera. Zero restores ordinary stage framing. */
	void SetBarberEnvironment(uint32 SetupId);
	/**
	 * The size the figure's people have in the world. The camera stands off in proportion, so the picture is the same
	 * and only the figure's effects, placed for the true size, move (#10017). Original View's barber room keeps 1.
	 */
	void SetFigureScale(float InScale) { FigureScale = InScale > 0.0f ? InScale : 1.0f; }
	/**
	 * The size the preview is presented at in screen pixels: the target's width follows Width
	 * (AcPreWorldPreviewTargetEdge) and its height the presented proportion. A view taller than it is wide frames its
	 * top square as a square view would and shows the body below in the rest.
	 */
	void SetPresentedSize(float Width, float Height)
	{
		PresentedWidth = Width;
		PresentedHeight = Height;
	}

	EAcCharacterPreviewFraming GetFraming() const { return Framing; }
	float GetDistance() const { return Distance; }
	float GetYawDegrees() const { return YawDegrees; }
	AActor* GetActor() const { return Actor; }
	/**
	 * What the owner shows: the figure composited onto whatever is under it (M_PreviewFigure over the stage's capture).
	 * Null until the first Update, after Teardown, and when the material cannot load.
	 */
	UMaterialInterface* GetFigureMaterial() const;
	uint64 GetAppliedGeneration() const { return AppliedGeneration; }
	/** The camera for tooling: "yaw,distance,pan_horizontal,pan_vertical,target_edge". */
	FString DescribeCamera() const;
	/** Capture again on the next Update even though nothing the stage tracks changed (and a moment after). */
	void RequestCapture();

	/**
	 * The ray through the point Uv of the presented preview (0..1 across and down) as the capture last saw it:
	 * false before the camera stands.
	 */
	bool DeprojectToRay(const FVector2D& Uv, FVector& OutOrigin, FVector& OutDirection) const;
	/**
	 * The figure's part (its setup's part index) nearest the camera under Uv, its armour included (a part's
	 * follower mesh); INDEX_NONE over nothing. A runtime rig's part is its bone's box at the bone's pose now
	 * (SkeletalCache's bounds basis, the world pick's shape); an armour piece is its mesh's bounds.
	 */
	int32 PickPart(const FVector2D& Uv, const UAcRuntimeSkeletalCacheDomain& SkeletalCache) const;
	/**
	 * Lights Parts (setup part indices) with Intensity (0: none): the base figure's own parts through a posed copy
	 * of it that shows only them, and an armour piece on them through an overlay. Retail's part selection lighting
	 * (gmPaperDollUI ApplyPartSelectionLighting). Applied, and the figure captured again, at the next Update.
	 */
	void SetHighlight(const TArray<int32>& Parts, float Intensity);

private:
	/** The body framing shows the whole figure, head to feet with room around it (a tall Lugian included). */
	static constexpr float DefaultDistance = 400.0f;
	/** The target holds this many pixels per presented pixel: the capture has no anti-aliasing of its own. */
	static constexpr int32 Supersample = 2;
	/** A tall target's height is held under this (texels). */
	static constexpr int32 MaxTargetHeight = 4096;
	static constexpr float SettleSeconds = 1.0f;
	/** While the figure's emitters run, the capture keeps up with them at this rate (not every frame). */
	static constexpr float EmitterCaptureSeconds = 1.0f / 15.0f;

	/** RequestCapture keeps capturing this long: what changed reaches the renderer at the end of a frame. */
	static constexpr float RequestedCaptureSeconds = 0.15f;
	/** While a runtime particle mesh is still building, the figure's emitters are attached again this often. */
	static constexpr float EmitterRetrySeconds = 0.25f;

	/** Where this stage stands: its own spot, claimed when it first stands a figure and given up on Teardown. */
	FVector ClaimOrigin();
	void UpdateBarberEnvironment(UWorld& World, UAcBridgeSubsystem& Subsystem, const FVector& Origin);
	/**
	 * The figure as it stands now, for the Fill framing: each shown part's box at its bone's pose (SkeletalCache's
	 * bounds basis, PickPart's shapes) and each shown armour piece's, in world space. Not the rig's own bounds, which
	 * wrap every pose of its motions and frame the doll's figure at half its size. None when the rig has no bounds
	 * basis.
	 */
	void CollectPosedFigureParts(const UAcRuntimeSkeletalCacheDomain& SkeletalCache, TArray<FBox>& OutParts) const;
	/** Attaches the figure's setup emitters, all or none: none while a mesh is still building (retried). */
	void AttachEmitters(UAcEffectsDomain& Effects);
	/** Brings the lit copy and the armour overlays in line with the highlight (AcCharacterPreviewStageHighlight.cpp). */
	void ApplyHighlight();
	UPoseableMeshComponent* CreateHighlightMesh(USkeletalMeshComponent& Mesh, const TCHAR* Name);
	/** Gives a lit copy the figure's body and drawn pose, and shows its material slots [FirstSlot, EndSlot). False when
	 *  the figure has no pose to copy yet. */
	bool PoseHighlightMesh(UPoseableMeshComponent& Copy, const USkeletalMeshComponent& Mesh, int32 FirstSlot, int32 EndSlot);
	/** Poses the lit copies as the figure stands now, showing only the lit parts the figure shows. */
	void RefreshHighlightPose();
	/** Takes the lit copy down and every overlay off (a new figure, or none). */
	void ClearHighlight();
	/**
	 * Gives each of the figure's meshes materials of its own, out of the world's weather (#7373): the dress comes as the
	 * shared cached instances the world's actors wear, and the world writes an actor's surface weather (its snow history,
	 * its response) onto those, which turned the doll white partway through a session.
	 */
	void IsolateFigureMaterials();

	UPROPERTY(Transient) TObjectPtr<AActor> Actor = nullptr;
	UPROPERTY(Transient) TObjectPtr<AStaticMeshActor> BarberEnvironment = nullptr;
	UPROPERTY(Transient) TObjectPtr<ASceneCapture2D> Capture = nullptr;
	UPROPERTY(Transient) TObjectPtr<APointLight> KeyLight = nullptr;
	UPROPERTY(Transient) TObjectPtr<APointLight> FillLight = nullptr;
	UPROPERTY(Transient) TObjectPtr<APointLight> RimLight = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> Target = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> FigureMaterial = nullptr;
	/** The highlight's lit copy of the figure (on the figure's actor) and its material (M_PreviewHighlight). */
	UPROPERTY(Transient) TObjectPtr<UPoseableMeshComponent> HighlightMesh = nullptr;
	/** ...and the copy that lights a garment, whole. */
	UPROPERTY(Transient) TObjectPtr<UPoseableMeshComponent> GarmentHighlightMesh = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> HighlightMaterial = nullptr;
	/** The parts lit (sorted) and how brightly; the overlays they were last given (to take off). */
	TArray<int32> HighlightParts;
	float HighlightIntensity = 0.0f;
	bool bHighlightDirty = false;
	TArray<TWeakObjectPtr<UMeshComponent>> HighlightOverlays;
	float DefaultYawDegrees = 90.0f;
	bool bCaptureRequested = false;
	/** The stage's spot (ClaimOrigin), INDEX_NONE while it holds none. */
	int32 Slot = INDEX_NONE;
	uint64 AppliedGeneration = 0u;
	/** UAcCharacterPresentationDomain::GetPreviewBodyRevision when it was dressed. */
	uint32 AppliedBodyRevision = 0u;
	/** Where an outfit body's part boxes live. */
	TWeakObjectPtr<const UAcCharacterPresentationDomain> Characters;
	uint32 AppliedSetupId = 0u;
	uint32 BarberEnvironmentSetupId = 0u;
	uint32 AppliedBarberEnvironmentSetupId = 0u;
	float YawDegrees = DefaultYawDegrees;
	float Distance = DefaultDistance;
	float FigureScale = 1.0f;
	float PanHorizontal = 0.0f;
	float PanVertical = 0.0f;
	EAcCharacterPreviewFraming Framing = EAcCharacterPreviewFraming::Body;
	/** The heritage the preview was last framed for (SetFraming): the Face framing follows it. */
	uint32 FramedHeritage = 0u;
	float PresentedWidth = 0.0f;
	float PresentedHeight = 0.0f;
	/** What the preview was last captured for (the camera, the figure's turn and dress, the target's size). */
	FString CapturedKey;
	/** Keep capturing this long after a change, while textures stream in (the Inventory portrait's rule). */
	float SettleSecondsLeft = 0.0f;
	/** Time until the next capture for running emitters. */
	float EmitterCaptureSecondsLeft = 0.0f;
	/** The figure's emitters are still to attach (a runtime particle mesh was building), next in this long. */
	bool bEmittersPending = false;
	float EmitterRetrySecondsLeft = 0.0f;
};
