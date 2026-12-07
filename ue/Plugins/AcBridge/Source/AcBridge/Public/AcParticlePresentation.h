#pragma once

#include "Components/StaticMeshComponent.h"
#include "AcParticleFacing.h"
#include "AcParticlePresentation.generated.h"

class UMaterialInterface;
class UStaticMesh;

/** Materials are shared by all particles using this visual; opacity belongs to the primitive. */
USTRUCT()
struct FAcParticleSurfaceMaterials
{
	GENERATED_BODY()
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> FullOpacity = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Fading = nullptr;
};

USTRUCT()
struct FAcParticleVisual
{
	GENERATED_BODY()
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> Mesh = nullptr;
	/** Parallel to the mesh's material slots, not the original DAT surface array. */
	UPROPERTY(Transient)
	TArray<FAcParticleSurfaceMaterials> Surfaces;
};

/** One drawable particle. No clocks, random samples, emitter ownership or simulation live here. */
UCLASS()
class ACBRIDGE_API UAcParticlePrimitive final : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	// Runtime base materials already reserve 0/1 for fixture emission/interior ambient.
	static constexpr int32 OpacityDataIndex = 2;
	/** Expected overlapping quads for the additive gamma-space add (3/4 are the geyser's). */
	static constexpr int32 StackDepthDataIndex = 5;
	UAcParticlePrimitive();
	void SetVisual(const FAcParticleVisual& InVisual);
	/** Fixture-owned presentation only. Clearing restores the current native fade material. */
	void SetPresentationMaterial(UMaterialInterface* Material);
	/** UnfacedWorld includes particle scale, in UE centimeters; sort center is raw AC meters.
	 * Null ViewerPosition preserves the supplied rotation. Opacity is the part material alpha. */
	void Present(const FTransform& UnfacedWorld, const FVector& AcSortCenter,
		EAcParticleFacingMode FacingMode, const FVector* ViewerPosition, float Opacity,
		const FVector* SharedViewerCenter = nullptr);
	void HideParticle();
	FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	UPROPERTY(Transient)
	FAcParticleVisual Visual;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PresentationMaterial = nullptr;
	FVector SortCenterWorld = FVector::ZeroVector;
	/** The draw transform last pushed to the component; an identical pose skips the
	 *  transform, bounds and render-transform writes. Invalid until the first Present. */
	FTransform PresentedDrawWorld;
	bool bHasSortCenter = false;
	bool bHasPresentedPose = false;
	bool bFading = false;
};
