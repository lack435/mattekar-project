#include "AcParticlePresentation.h"

#include "AcCharacterSceneVeil.h"
#include "AcPrimitiveDataSlots.h"
#include "Engine/StaticMesh.h"
#include "Util/AcParticleFacingMath.h"

// A particle close to the camera fades out, measured in its own radii from the camera: gone well
// before the camera reaches it, whole from this far off. A lantern's or a fire's sprites beside the
// third-person camera otherwise filled the view, and one cut by the near plane drew as a hard-edged
// wedge (#8270).
static constexpr double NearGoneRadii = 1.5;
static constexpr double NearWholeRadii = 4.;

/** How much of a particle drawn as Mesh at DrawWorld shows to a camera at Viewer (0..1). */
static float NearCameraFade(const UStaticMesh* Mesh, const FTransform& DrawWorld, const FVector& Viewer)
{
	if (!Mesh)
	{
		return 1.f;
	}
	const FBoxSphereBounds Local = Mesh->GetBounds();
	const double Radius = Local.SphereRadius * DrawWorld.GetMaximumAxisScale();
	if (Radius <= 0.)
	{
		return 1.f;
	}
	const double Distance = FVector::Distance(Viewer, DrawWorld.TransformPosition(Local.Origin));
	return static_cast<float>(FMath::SmoothStep(Radius * NearGoneRadii, Radius * NearWholeRadii, Distance));
}

UAcParticlePrimitive::UAcParticlePrimitive()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetMobility(EComponentMobility::Movable);
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCastShadow(false);
	SetAffectDistanceFieldLighting(false);
	bDisallowNanite = true;
	SetAbsolute(true, true, true);
	SetVisibility(false);
	SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, 0.0f);
}

void UAcParticlePrimitive::SetVisual(const FAcParticleVisual& InVisual)
{
	Visual = InVisual;
	PresentationMaterial = nullptr;
	bHasPresentedPose = false;
	SetStaticMesh(Visual.Mesh);
	EmptyOverrideMaterials();
	for (int32 Index = 0; Index < Visual.Surfaces.Num(); ++Index)
	{
		const FAcParticleSurfaceMaterials& Surface = Visual.Surfaces[Index];
		SetMaterial(Index, bFading ? Surface.Fading : Surface.FullOpacity);
	}
}

void UAcParticlePrimitive::SetPresentationMaterial(UMaterialInterface* Material)
{
	if (PresentationMaterial == Material) { return; }
	PresentationMaterial = Material;
	for (int32 Index = 0; Index < Visual.Surfaces.Num(); ++Index)
	{
		const FAcParticleSurfaceMaterials& Surface = Visual.Surfaces[Index];
		SetMaterial(Index, Material ? Material : (bFading ? Surface.Fading.Get() : Surface.FullOpacity.Get()));
	}
}

void UAcParticlePrimitive::Present(const FTransform& UnfacedWorld, const FVector& AcSortCenter,
	EAcParticleFacingMode FacingMode, const FVector* ViewerPosition, float Opacity,
	const FVector* SharedViewerCenter)
{
	if (TranslucencySortPriority != UAcCharacterSceneVeil::FigureSortPriority)
	{
		Opacity *= UAcCharacterSceneVeil::GetPlaceShare();
	}
	if (!FMath::IsFinite(Opacity) || Opacity <= 0.0f || UnfacedWorld.ContainsNaN() || AcSortCenter.ContainsNaN())
	{
		HideParticle();
		return;
	}
	Opacity = FMath::Clamp(Opacity, 0.0f, 1.0f);
	// Retail computes CYpt before billboarding, from the root Gfx's authored sort center.
	const FVector NewSortCenterWorld = SharedViewerCenter ? *SharedViewerCenter :
		UnfacedWorld.TransformPosition(FVector(AcSortCenter.X, -AcSortCenter.Y, AcSortCenter.Z) * 100.0);
	const bool bSortCenterMoved = !bHasSortCenter || NewSortCenterWorld != SortCenterWorld;
	SortCenterWorld = NewSortCenterWorld;
	bHasSortCenter = true;
	FTransform DrawWorld = UnfacedWorld;
	if (ViewerPosition && FacingMode != EAcParticleFacingMode::Fixed)
	{
		DrawWorld.SetRotation(AcUtil::ParticleFacingRotation(
			FacingMode, UnfacedWorld.GetRotation(), *ViewerPosition - SortCenterWorld));
	}
	if (ViewerPosition)
	{
		Opacity *= NearCameraFade(Visual.Mesh, DrawWorld, *ViewerPosition);
		if (Opacity <= 0.0f)
		{
			HideParticle();
			return;
		}
	}
	const bool bNewFading = Opacity < 1.0f;
	if (bFading != bNewFading)
	{
		bFading = bNewFading;
		for (int32 Index = 0; Index < Visual.Surfaces.Num(); ++Index)
		{
			const FAcParticleSurfaceMaterials& Surface = Visual.Surfaces[Index];
			SetMaterial(Index, PresentationMaterial ? PresentationMaterial.Get() :
				(bFading ? Surface.Fading.Get() : Surface.FullOpacity.Get()));
		}
	}
	// The bounds depend on the draw transform and the sort center only (CalcBounds), so an
	// identical pose leaves both the component and its render proxy exactly as they are. The
	// client publishes at its own rate and UE ticks at its own, so a tick that lands between
	// two publishes re-presents every particle unchanged; the compare is exact, never a
	// tolerance, so a moving particle is never held.
	const bool bPoseMoved = !bHasPresentedPose || bSortCenterMoved ||
		PresentedDrawWorld.GetTranslation() != DrawWorld.GetTranslation() ||
		PresentedDrawWorld.GetRotation() != DrawWorld.GetRotation() ||
		PresentedDrawWorld.GetScale3D() != DrawWorld.GetScale3D();
	if (bPoseMoved)
	{
		// A particle is absolute, collides with nothing and carries no children, so its pose is written straight
		// through: SetWorldTransform's move worked the transform and the bounds out two or three times over (#10333).
		// The bounds also follow a pre-facing center that changed alone (the final draw transform may match).
		SetRelativeTransform_Direct(DrawWorld);
		SetComponentToWorld(DrawWorld);
		UpdateBounds();
		MarkRenderTransformDirty();
		PresentedDrawWorld = DrawWorld;
		bHasPresentedPose = true;
	}
	// Both engine setters are change-detected: an unchanged opacity or visibility writes nothing.
	SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, Opacity);
	SetVisibility(Visual.Mesh != nullptr);
}

void UAcParticlePrimitive::HideParticle()
{
	SetVisibility(false);
	SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::ParticleOpacity, 0.0f);
	// A recycled primitive re-poses on its next Present whatever slot it comes back as.
	bHasPresentedPose = false;
}

FBoxSphereBounds UAcParticlePrimitive::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBoxSphereBounds Geometry = Super::CalcBounds(LocalToWorld);
	if (!bHasSortCenter)
	{
		return Geometry;
	}
	// UE globally sorts translucent primitives by Bounds.Origin. Keep that origin authored,
	// while expanding both bounds so off-center particles cannot be incorrectly frustum-culled.
	const FVector Difference = Geometry.Origin - SortCenterWorld;
	return FBoxSphereBounds(SortCenterWorld, Geometry.BoxExtent + Difference.GetAbs(),
		Geometry.SphereRadius + Difference.Size());
}

void UAcParticlePrimitive::ApplyWorldOffset(const FVector& InOffset, bool bWorldShift)
{
	if (bHasSortCenter)
	{
		SortCenterWorld += InOffset;
	}
	bHasPresentedPose = false;
	Super::ApplyWorldOffset(InOffset, bWorldShift);
}
