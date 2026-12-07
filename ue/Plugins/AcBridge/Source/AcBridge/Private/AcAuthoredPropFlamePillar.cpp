#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"

void UAcAuthoredPropComponent::UpdateFlamePillar(bool bEnabled)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::FlamePillar) { return; }
	const AActor* Owner = GetOwner();
	const UWorld* World = GetWorld();
	bEnabled &= !Parts.IsEmpty() && Owner && !Owner->IsHidden();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	if (bEnabled && Camera)
	{
		bEnabled = FVector::DistSquared(Camera->GetCameraLocation(), Parts[0]->GetComponentLocation()) < 6500. * 6500.;
	}
	if (bEnabled && Lights.IsEmpty())
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Light);
		Light->SetupAttachment(Parts[0]);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(FVector(0, 0, 700));
		Light->SetRelativeRotation(FRotator(90, 0, 0));
		Light->SetLightColor(FLinearColor(1.f, .012f, .002f));
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetAttenuationRadius(2800.f);
		Light->SetSourceRadius(55.f);
		Light->SetSourceLength(650.f);
		Light->SetCastShadows(false);
		Light->SpecularScale = 0.f;
		Light->bAffectTranslucentLighting = false;
		Light->SetVolumetricScatteringIntensity(0.f);
		Light->MaxDrawDistance = 6500.f;
		Light->MaxDistanceFadeRange = 1000.f;
		Light->ComponentTags.Add(TEXT("MattekarFlamePillarLight"));
		Light->RegisterComponent();
		Lights.Add(Light);
	}
	for (UPointLightComponent* Light : Lights)
	{
		Light->SetVisibility(bEnabled);
		if (bEnabled)
		{
			const float Time = GetWorld()->GetTimeSeconds();
			Light->SetIntensity(240000.f * (1.f + .18f * FMath::Sin(Time * 7.3f) + .12f * FMath::Sin(Time * 15.1f + 1.7f)));
		}
	}
}
