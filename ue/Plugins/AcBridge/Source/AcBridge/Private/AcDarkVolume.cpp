#include "AcDarkVolume.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Math/Box.h"
#include "UObject/UObjectGlobals.h"

static const TCHAR* const DarkVolumeMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const DarkVolumeMaterialPath = TEXT("/Game/Mattekar/RuntimeContent/Effects/Glow/M_AcDarkVolume.M_AcDarkVolume");
// The engine sphere's radius at scale 1 (cm).
static constexpr float DarkVolumeMeshRadiusCm = 50.f;
// M_AcDarkVolume's custom primitive data (build_dark_volume.py): radius 0, cell box min 1-3 and
// max 4-6, opacity 7.
static constexpr int32 DarkRadiusIndex = 0;
static constexpr int32 DarkBoxMinIndex = 1;
static constexpr int32 DarkBoxMaxIndex = 4;
static constexpr int32 DarkOpacityIndex = 7;

UStaticMeshComponent* AcDarkVolume::Create(AActor& Owner, USceneComponent& Parent)
{
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, DarkVolumeMeshPath);
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, DarkVolumeMaterialPath);
	if (!Sphere || !Material)
	{
		return nullptr;
	}
	UStaticMeshComponent* Dark = NewObject<UStaticMeshComponent>(&Owner);
	Owner.AddInstanceComponent(Dark);
	Dark->SetupAttachment(&Parent);
	Dark->SetMobility(EComponentMobility::Movable);
	Dark->SetStaticMesh(Sphere);
	Dark->SetMaterial(0, Material);
	Dark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Dark->SetCanEverAffectNavigation(false);
	Dark->SetCastShadow(false);
	return Dark;
}

void AcDarkVolume::SetShape(UStaticMeshComponent& Dark, float RadiusCm, const FBox& Cell, float Opacity)
{
	Dark.SetWorldScale3D(FVector(RadiusCm / DarkVolumeMeshRadiusCm));
	Dark.SetCustomPrimitiveDataFloat(DarkRadiusIndex, RadiusCm);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Dark.SetCustomPrimitiveDataFloat(DarkBoxMinIndex + Axis, static_cast<float>(Cell.Min[Axis]));
		Dark.SetCustomPrimitiveDataFloat(DarkBoxMaxIndex + Axis, static_cast<float>(Cell.Max[Axis]));
	}
	Dark.SetCustomPrimitiveDataFloat(DarkOpacityIndex, Opacity);
}
