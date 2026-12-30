#include "AcFireplaceFireComponent.h"

#include "AcFlameFlicker.h"
#include "Components/PointLightComponent.h"
#include "CoreGlobals.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void UAcFireplaceFireComponent::UpdateArmoryForgeLight(bool bBurning)
{
	if (!bBurning)
	{
		if (ArmoryForgeLight)
		{
			ArmoryForgeLight->SetVisibility(false);
		}
		return;
	}

	constexpr float BaseLumens = 240000.f;
	const bool bWasVisible = ArmoryForgeLight && ArmoryForgeLight->IsVisible();
	if (!ArmoryForgeLight)
	{
		AActor* Owner = GetOwner();
		ArmoryForgeLight = NewObject<UPointLightComponent>(Owner);
		Owner->AddInstanceComponent(ArmoryForgeLight);
		// Relative to the placed fire column. The burning figure sits between this light and the mouth.
		ArmoryForgeLight->SetupAttachment(Owner->GetRootComponent());
		ArmoryForgeLight->SetMobility(EComponentMobility::Movable);
		ArmoryForgeLight->SetRelativeLocation(FVector(-135, 10, 165));
		ArmoryForgeLight->SetIntensityUnits(ELightUnits::Lumens);
		ArmoryForgeLight->SetUseTemperature(true);
		ArmoryForgeLight->SetTemperature(2400.f);
		ArmoryForgeLight->SetSourceRadius(46.f);
		ArmoryForgeLight->SetAttenuationRadius(975.f);
		ArmoryForgeLight->SetVolumetricScatteringIntensity(1.5f);
		ArmoryForgeLight->RegisterComponent();
	}
	ArmoryForgeLight->SetVisibility(true);
	if (!bWasVisible || GFrameCounter % AcFlameFlicker::Stride() == 0)
	{
		const float Strength = FMath::Min(0.85f, 3.f * AcFlameFlicker::Strength());
		const float Wave = AcFlameFlicker::Wave(GetWorld()->GetTimeSeconds(), 11.9f);
		ArmoryForgeLight->SetIntensity(BaseLumens * (1.f + Strength * Wave));
	}
}
