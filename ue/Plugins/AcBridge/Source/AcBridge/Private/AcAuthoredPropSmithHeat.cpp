#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcPrimitiveDataSlots.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

void UAcAuthoredPropComponent::UpdateSmithHeat(bool bEnabled)
{
	// One local coal light per nearby furnace, following both presentation families
	// and source visibility. Hidden/unloaded sources cannot leave lights or heat behind.
	bEnabled &= !GetOwner()->IsHidden();
	const bool bSho = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::ShoForge;
	if (bSho)
	{
		for (UStaticMeshComponent* Part : Parts)
		{
			Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::HeatEnabled, bEnabled ? 1.f : 0.f);
		}
	}
	for (UMaterialInstanceDynamic* Material : HeatMaterials)
	{
		if (Material) { Material->SetScalarParameterValue(TEXT("HeatEnabled"), bEnabled ? 1.f : 0.f); }
	}
	const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	TArray<FTransform, TInlineAllocator<8>> Nearby;
	if (bEnabled && Camera)
	{
		const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Source);
		const int32 Count = Instances ? Instances->GetInstanceCount() : 1;
		for (int32 Index = 0; Index < Count && Nearby.Num() < 8; ++Index)
		{
			FTransform Transform = Source->GetComponentTransform();
			if (Instances) { Instances->GetInstanceTransform(Index, Transform, true); }
			if (FVector::DistSquared(Camera->GetCameraLocation(), Transform.GetLocation()) < 2500. * 2500.)
			{
				Nearby.Add(Transform);
			}
		}
	}
	while (Lights.Num() > Nearby.Num())
	{
		Lights.Last()->DestroyComponent();
		Lights.Pop();
	}
	for (int32 Index = 0; Index < Nearby.Num(); ++Index)
	{
		if (!Lights.IsValidIndex(Index))
		{
			UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(Source);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetLightColor(FLinearColor(1.f, bSho ? .23f : .22f, .045f));
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetIntensity(700.f);
			Light->SetAttenuationRadius(330.f);
			Light->SetSourceRadius(bSho ? 45.f : 22.f);
			Light->SetSoftSourceRadius(bSho ? 25.f : 0.f);
			Light->SetCastShadows(true);
			Light->SetIndirectLightingIntensity(0.f);
			Light->SetVolumetricScatteringIntensity(0.f);
			Light->bAffectTranslucentLighting = false;
			Light->ComponentTags.Add(TEXT("MattekarSmithCoalLight"));
			Light->RegisterComponent();
			Lights.Add(Light);
		}
		Lights[Index]->SetLightingChannels(Source->LightingChannels.bChannel0,
			Source->LightingChannels.bChannel1, Source->LightingChannels.bChannel2);
		Lights[Index]->SetWorldLocation(Nearby[Index].TransformPosition(bSho ? FVector(-20, 0, 142) : FVector(0, 152, 124)));
		if (bSho)
		{
			const float Time = GetWorld()->GetTimeSeconds();
			Lights[Index]->SetIntensity(800.f * (1.f + .025f * FMath::Sin(Time * 1.6f) + .015f * FMath::Sin(Time * .73f)));
		}
	}
}
