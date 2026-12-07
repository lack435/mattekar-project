#include "AcGlowSphere.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/UObjectGlobals.h"

static const TCHAR* const GlowSphereMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const GlowSphereMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/Glow/M_AcGlowSphere.M_AcGlowSphere");
// The engine sphere's radius at scale 1 (cm).
static constexpr float GlowSphereMeshRadiusCm = 50.f;
// M_AcGlowSphere's custom primitive data (build_glow_sphere.py): colour 0-2, radius 3, seed 4,
// drift 5.
static constexpr int32 GlowRedIndex = 0;
static constexpr int32 GlowGreenIndex = 1;
static constexpr int32 GlowBlueIndex = 2;
static constexpr int32 GlowRadiusIndex = 3;
static constexpr int32 GlowSeedIndex = 4;
static constexpr int32 GlowDriftIndex = 5;
// The drift wraps here so a long session keeps float precision in the material's noise.
static constexpr double GlowDriftWrap = 3600.;

UStaticMeshComponent* AcGlowSphere::Create(AActor& Owner, USceneComponent& Parent)
{
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, GlowSphereMeshPath);
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, GlowSphereMaterialPath);
	if (!Sphere || !Material)
	{
		return nullptr;
	}
	UStaticMeshComponent* Glow = NewObject<UStaticMeshComponent>(&Owner);
	Owner.AddInstanceComponent(Glow);
	Glow->SetupAttachment(&Parent);
	Glow->SetMobility(EComponentMobility::Movable);
	Glow->SetStaticMesh(Sphere);
	Glow->SetMaterial(0, Material);
	Glow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Glow->SetCanEverAffectNavigation(false);
	Glow->SetCastShadow(false);
	return Glow;
}

void AcGlowSphere::SetShape(UStaticMeshComponent& Glow, float RadiusCm, const FLinearColor& Colour, float Seed)
{
	Glow.SetWorldScale3D(FVector(RadiusCm / GlowSphereMeshRadiusCm));
	Glow.SetCustomPrimitiveDataFloat(GlowRedIndex, Colour.R);
	Glow.SetCustomPrimitiveDataFloat(GlowGreenIndex, Colour.G);
	Glow.SetCustomPrimitiveDataFloat(GlowBlueIndex, Colour.B);
	Glow.SetCustomPrimitiveDataFloat(GlowRadiusIndex, RadiusCm);
	Glow.SetCustomPrimitiveDataFloat(GlowSeedIndex, Seed);
}

void AcGlowSphere::SetDrift(UStaticMeshComponent& Glow, double Drift)
{
	Glow.SetCustomPrimitiveDataFloat(GlowDriftIndex, static_cast<float>(FMath::Fmod(Drift, GlowDriftWrap)));
}
