#pragma once

#include "AcItemStudio.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/EngineTypes.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "RHIShaderPlatform.h"

class AActor;
class AStaticMeshActor;
class UMaterialInterface;
class UPrimitiveComponent;
class USceneCaptureComponent2D;
class UStaticMesh;
class UTexture;
class UTextureRenderTarget2D;
class UWorld;
struct FImage;

/**
 * The item studio's stage and camera (AcItemStudio::Render): readying an item's materials, placing its meshes far
 * above the map, and photographing one at a time over the studio's flat ground.
 */

/** Far above any map: the studio's lights reach nothing else and nothing else reaches the item. */
inline const FVector GAcItemStudioOrigin(0.0, 0.0, 2000000.0);
inline constexpr double GAcItemStudioFieldOfView = 30.0;

/** Everything a render spawns, destroyed together. */
struct FAcStudioStage
{
	TArray<AActor*> Actors;
	/**
	 * Released here, not at the next garbage collection: a full-size render's targets are hundreds of megabytes,
	 * and the Item Studio tab renders many times a second while the view is dragged (tens of gigabytes piled up
	 * between collections).
	 */
	TArray<UTexture*> Textures;

	~FAcStudioStage();
};

/** The studio camera: one scene capture and its picture and ground targets, shared by every panel of a render. */
struct FAcStudioCamera
{
	USceneCaptureComponent2D* Capture = nullptr;
	UTextureRenderTarget2D* Picture = nullptr;
	/** Where the background is found: the scene colour (its alpha) for a lit picture, else the depth. */
	UTextureRenderTarget2D* Background = nullptr;
	ESceneCaptureSource PictureSource = SCS_FinalColorLDR;
	int32 Size = 0;
	/** Twice Size, downsampled afterwards (there is no TAA). */
	int32 RenderSize = 0;
	bool bStripes = false;
};

/** A first-use material can still be compiling even after its textures have finished. */
bool AcPrepareStudioMaterial(UMaterialInterface& Material, EShaderPlatform ShaderPlatform, FString& OutError);
bool AcPrepareStudioMaterials(const UStaticMesh& Mesh, EShaderPlatform ShaderPlatform, FString& OutError);

/** Mesh at the studio origin, drawn at LOD Lod and seen only by scene captures. */
AStaticMeshActor* AcSpawnStudioMesh(UWorld& World, UStaticMesh& Mesh, int32 Lod, FAcStudioStage& Stage);

bool AcSpawnStudioCamera(UWorld& World, const FTransform& Transform, const AcItemStudio::FOptions& Options,
	FAcStudioStage& Stage, FAcStudioCamera& OutCamera);

/**
 * One panel, Shown alone (with ShownEffect, its element effect, when it has one), over the studio's ground. The other
 * studio meshes stand in the same place and leave the scene for the shot.
 */
bool AcCaptureStudio(const FAcStudioCamera& Camera, double FarthestSubject, UPrimitiveComponent& Shown,
	TConstArrayView<UPrimitiveComponent*> Meshes, const AcItemStudio::FOptions& Options, FImage& OutImage,
	UPrimitiveComponent* ShownEffect = nullptr);
