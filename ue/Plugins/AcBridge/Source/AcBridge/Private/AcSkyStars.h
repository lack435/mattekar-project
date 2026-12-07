#pragma once

#include "UObject/Object.h"

#include "AcSkyStars.generated.h"

class AActor;
class UAcAssetLibrary;
class UAcRemasteredSky;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTexture2D;
class UWorld;
struct AcSky;
struct FAcSkyMoonGlare;

/**
 * Auberean's night stars (issue #1832): the retail star layer, GfxObj 0x010015EF, a bottomless
 * half-box around the viewer (four walls from the horizon plus a lid) tiled with the star
 * texture. It is drawn additively at the moon sky distance, behind the moons and the volumetric
 * clouds, in the retail fixed orientation, and faded by the client's own published Transparent
 * keyframes (fully visible 0.96..0.16 of the day, out by 0.27, back from 0.90). Retail draws the
 * box opaque black under its dots; every rendition here shares the physical sky, so black is
 * transparent instead. Classic binds the retail tile; Restored the Local pinpoint tile
 * (restored-sky-stars-pinpoint-v1), both on the same box, so placement, density and timing are
 * retail in both. A Remastered request draws the authored sky instead (UAcRemasteredSky) whenever
 * its set is in Content, under the same fade. Owned and ticked by UAcLightingController right
 * after the moons.
 */
UCLASS()
class UAcSkyStars final : public UObject
{
	GENERATED_BODY()

public:
	/** One in-world frame. Draws the layer when outdoors, the sky snapshot is valid and it
	 *  publishes the star row visibly; hides it otherwise. */
	void Update(UWorld& World, const AcSky& Sky, bool bIndoors, UAcAssetLibrary* Assets,
		const FAcSkyMoonGlare& Moons);
	/** Hide every star layer (indoors, out of world, bridge loss). */
	void Hide();

private:
	/** Hide only the retail box (the Remastered sky may be drawing instead). */
	void HideBox();
	/** Spawn the rig actor and the retail half-box mesh once. False if the world refused. */
	bool EnsureRig(UWorld& World);
	/** Bind the texture for the requested Environment rendition. A switch keeps the previous
	 *  tile drawn until the new one resolves (ADR 0027 section 9). False = nothing bound yet. */
	bool BindTexture(UAcAssetLibrary* Assets);

	UPROPERTY(Transient)
	TObjectPtr<UAcRemasteredSky> RemasteredSky = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Box = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> MaterialParent = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Mid = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> BoundTexture = nullptr;
	/** Requested Environment rendition the bound texture answers; 0xFF = none yet. */
	uint8 BoundRequested = 0xFF;
	/** Effective rendition of the bound texture (for logs). */
	uint8 BoundEffective = 0;
	bool bMaterialMissingLogged = false;
};
