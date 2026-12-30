#include "AcOlthoiCeiling.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Math/Color.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FCeilingPiece
{
	FName Group;
	const TCHAR* Mesh;
	bool bGill = false;
};

struct FCeilingLight
{
	FName Group;
	FVector Emitter = FVector::ZeroVector;
};
}

#include "AcOlthoiCeilingData.inl"

static FString CeilingAsset(const TCHAR* Name)
{
	return FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiCeiling/")) + Name;
}

UAcOlthoiCeiling::UAcOlthoiCeiling()
{
	PrimaryComponentTick.bCanEverTick = true;
}

TArray<FSoftObjectPath> UAcOlthoiCeiling::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FCeilingPiece& Piece : CeilingPieces)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(CeilingAsset(Piece.Mesh)));
	}
	return Result;
}

bool UAcOlthoiCeiling::AreAssetsReady()
{
	for (const FCeilingPiece& Piece : CeilingPieces)
	{
		const UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(CeilingAsset(Piece.Mesh));
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return false;
		}
	}
	return true;
}

bool UAcOlthoiCeiling::Attach(UStaticMeshComponent& SourceMesh, FName Group,
	TArray<UStaticMeshComponent*>& OutAdded)
{
	TArray<UStaticMeshComponent*> Added;
	UStaticMeshComponent* Gill = nullptr;
	for (const FCeilingPiece& Piece : CeilingPieces)
	{
		if (Piece.Group != Group)
		{
			continue;
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(CeilingAsset(Piece.Mesh));
		UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(SourceMesh, SourceMesh,
			Mesh, EAcPresentationLighting::SourceProxy);
		if (!Component)
		{
			for (UStaticMeshComponent* Created : Added)
			{
				Created->DestroyComponent();
			}
			return false;
		}
		Added.Add(Component);
		Component->ComponentTags.Add(TEXT("MattekarOlthoiCeiling"));
		AcUtil::OptOutOfCameraCollision(*Component);
		if (Piece.bGill)
		{
			Component->ComponentTags.Add(TEXT("MattekarOlthoiGill"));
			Component->SetEvaluateWorldPositionOffset(true);
			Gill = Component;
		}
	}
	if (Gill)
	{
		for (const FCeilingLight& Spec : CeilingLights)
		{
			if (Spec.Group == Group)
			{
				UAcOlthoiCeiling* Motion = NewObject<UAcOlthoiCeiling>(SourceMesh.GetOwner());
				Motion->Initialize(SourceMesh, *Gill, Spec.Emitter);
				Motion->RegisterComponent();
				break;
			}
		}
	}
	OutAdded.Append(Added);
	return true;
}

void UAcOlthoiCeiling::Initialize(UStaticMeshComponent& InSource, UStaticMeshComponent& InMembrane,
	const FVector& Emitter)
{
	Source = &InSource;
	Membrane = &InMembrane;
	Weather = FindObject<UMaterialParameterCollection>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	MainLight = NewObject<USpotLightComponent>(GetOwner());
	AttachmentLight = NewObject<UPointLightComponent>(GetOwner());
	for (UPointLightComponent* Light : {static_cast<UPointLightComponent*>(MainLight.Get()), AttachmentLight.Get()})
	{
		Light->SetupAttachment(&InSource);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(Emitter);
		Light->SetIntensityUnits(ELightUnits::Unitless);
		Light->SetUseInverseSquaredFalloff(false);
		Light->SetLightColor(GillColour);
		Light->LightingChannels.bChannel0 = true;
		Light->LightingChannels.bChannel1 = false;
		Light->LightingChannels.bChannel2 = false;
		Light->SetIntensity(0);
		Light->SetVisibility(false);
	}
	MainLight->ComponentTags.Add(TEXT("MattekarOlthoiGillLight"));
	MainLight->SetLightFalloffExponent(1.6f);
	MainLight->SetAttenuationRadius(GillReach);
	MainLight->SetSourceRadius(32);
	MainLight->SetSourceLength(160);
	MainLight->SetCastShadows(true);
	MainLight->SetInnerConeAngle(45);
	MainLight->SetOuterConeAngle(75);
	AttachmentLight->ComponentTags.Add(TEXT("MattekarOlthoiGillAttachmentLight"));
	AttachmentLight->SetLightFalloffExponent(2);
	AttachmentLight->SetAttenuationRadius(AttachmentReach);
	AttachmentLight->SetSourceRadius(24);
	AttachmentLight->SetSourceLength(200);
	AttachmentLight->SetCastShadows(false);
	AttachmentLight->SetIndirectLightingIntensity(0);
	MainLight->RegisterComponent();
	AttachmentLight->RegisterComponent();
}

void UAcOlthoiCeiling::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Source.IsValid() || !Membrane.IsValid())
	{
		DestroyComponent();
		return;
	}
	const bool bShown = Membrane->IsVisible() && !GetOwner()->IsHidden() &&
		UAcHoltburgPresentationComponent::IsDrawn(*Source.Get());
	if (!Weather)
	{
		Weather = FindObject<UMaterialParameterCollection>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	}
	const float ReducedMotion = Weather ? UKismetMaterialLibrary::GetScalarParameterValue(GetWorld(),
		Weather, TEXT("BiomeReducedMotion")) : 0.f;
	if (bShown)
	{
		OrganTime += FMath::Max(0.f, DeltaTime) * (1.f - FMath::Clamp(ReducedMotion, 0.f, 1.f));
	}
	UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Membrane->GetMaterial(0));
	if (!Material)
	{
		Material = Membrane->CreateDynamicMaterialInstance(0);
	}
	if (Material)
	{
		Material->SetScalarParameterValue(TEXT("OrganTime"), static_cast<float>(OrganTime));
	}
	MainLight->SetWorldRotation(FRotator(-90, 0, 0));
	MainLight->SetIntensity(bShown ? GillPower : 0.f);
	MainLight->SetVisibility(bShown);
	AttachmentLight->SetIntensity(bShown ? GillPower * AttachmentShare : 0.f);
	AttachmentLight->SetVisibility(bShown);
}

void UAcOlthoiCeiling::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (MainLight)
	{
		MainLight->DestroyComponent();
	}
	if (AttachmentLight)
	{
		AttachmentLight->DestroyComponent();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
