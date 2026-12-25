#include "AcGlowSphere.h"

#include "AcOwnPrimitiveData.h"
#include "AcPrimitiveDataSlots.h"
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
	AcOwnPrimitiveData::Mark(*Glow);
	return Glow;
}

void AcGlowSphere::SetShape(UStaticMeshComponent& Glow, float RadiusCm, const FLinearColor& Colour, float Seed)
{
	Glow.SetWorldScale3D(FVector(RadiusCm / GlowSphereMeshRadiusCm));
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereRed, Colour.R);
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereGreen, Colour.G);
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereBlue, Colour.B);
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereRadius, RadiusCm);
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereSeed, Seed);
}

void AcGlowSphere::SetDrift(UStaticMeshComponent& Glow, double Drift)
{
	Glow.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::GlowSphereDrift, static_cast<float>(FMath::Fmod(Drift, GlowDriftWrap)));
}
