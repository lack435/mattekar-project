#include "AcAuthoredPropComponent.h"

#include "AcWorldPick.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

static const FSoftObjectPath FrostOverlayPath(
	TEXT("/Game/Mattekar/RuntimeContent/Effects/Props/FloralPedestal/M_FloralPedestalFrost.M_FloralPedestalFrost"));
static const FSoftObjectPath SnowSystemPath(
	TEXT("/Game/Mattekar/RuntimeContent/Effects/Props/FloralPedestal/NS_FloralPedestalSnow.NS_FloralPedestalSnow"));

void UAcAuthoredPropComponent::AppendFlowerFrostAssets(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(FrostOverlayPath);
	OutPaths.Add(SnowSystemPath);
}

void UAcAuthoredPropComponent::AddFlowerFrost()
{
	FlowerFrost = Cast<UMaterialInterface>(FrostOverlayPath.ResolveObject());
	UNiagaraSystem* System = Cast<UNiagaraSystem>(SnowSystemPath.ResolveObject());
	if (!System)
	{
		return;
	}

	UStaticMeshComponent& Bouquet = *Parts[0];
	const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Bouquet);
	const int32 PlacementCount = Instances ? Instances->GetInstanceCount() : 1;
	// Height of the upper bloom in the fitted mesh's frame, in centimetres.
	const FTransform SnowOrigin(FVector(0.0, 0.0, 205.0));
	for (int32 PlacementIndex = 0; PlacementIndex < PlacementCount; ++PlacementIndex)
	{
		FTransform Placement = FTransform::Identity;
		if (Instances && !Instances->GetInstanceTransform(PlacementIndex, Placement, false))
		{
			continue;
		}
		UNiagaraComponent* Snow = NewObject<UNiagaraComponent>(GetOwner(), NAME_None, RF_Transient);
		GetOwner()->AddInstanceComponent(Snow);
		Snow->SetAutoActivate(false);
		Snow->SetAutoDestroy(false);
		Snow->SetVisibility(false);
		Snow->SetCullDistance(1200.f);
		Snow->SetCanEverAffectNavigation(false);
		Snow->ComponentTags.Add(AcWorldPick::NoPickTag);
		Snow->SetupAttachment(&Bouquet);
		Snow->SetRelativeTransform(SnowOrigin * Placement);
		Snow->RegisterComponent();
		Snow->SetAsset(System);
		FlowerSnow.Add(Snow);
	}
}

void UAcAuthoredPropComponent::UpdateFlowerFrost(bool bShow)
{
	if (IsValid(FlowerFrost) && !Parts.IsEmpty() && IsValid(Parts[0]))
	{
		UStaticMeshComponent& Bouquet = *Parts[0];
		const UMaterialInterface* Current = Bouquet.GetOverlayMaterial();
		if (bShow && !Current)
		{
			Bouquet.SetOverlayMaterial(FlowerFrost);
		}
		else if (!bShow && Current == FlowerFrost)
		{
			Bouquet.SetOverlayMaterial(nullptr);
		}
	}
	for (UNiagaraComponent* Snow : FlowerSnow)
	{
		if (!IsValid(Snow) || bShow == Snow->IsVisible())
		{
			continue;
		}
		Snow->SetVisibility(bShow);
		if (bShow)
		{
			Snow->Activate(true);
		}
		else
		{
			Snow->DeactivateImmediate();
		}
	}
}

void UAcAuthoredPropComponent::ClearFlowerFrost()
{
	for (UNiagaraComponent* Snow : FlowerSnow)
	{
		if (IsValid(Snow))
		{
			Snow->DestroyComponent();
		}
	}
	FlowerSnow.Reset();
	FlowerFrost = nullptr;
}
