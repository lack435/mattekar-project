#include "AcOlthoiAcidBasinMotion.h"

#include "AcParticles.h"
#include "Components/LightComponent.h"
#include "Components/MeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/UObjectGlobals.h"

UAcOlthoiAcidBasinMotion::UAcOlthoiAcidBasinMotion()
{
	PrimaryComponentTick.bCanEverTick = false;
}

bool UAcOlthoiAcidBasinMotion::Initialize(UMeshComponent& InSource, const TArray<TObjectPtr<UStaticMeshComponent>>& InParts)
{
	if (InParts.Num() != 10) { return false; }
	for (int32 Index = 2; Index < 5; ++Index)
	{
		float Value = 0;
		const UMaterialInterface* Material = InParts[Index] ? InParts[Index]->GetMaterial(0) : nullptr;
		if (!Material || !Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("BasinTime")), Value)) { return false; }
	}
	Source = &InSource;
	Parts = InParts;
	Materials.Init(nullptr, Parts.Num());
	for (int32 Index = 2; Index < 5; ++Index)
	{
		Materials[Index] = Parts[Index]->CreateDynamicMaterialInstance(0);
		if (!Materials[Index]) { return false; }
	}
	return true;
}

void UAcOlthoiAcidBasinMotion::RestoreEmitters()
{
	for (const TWeakObjectPtr<UAcParticleComponent>& Emitter : Emitters)
	{
		if (Emitter.IsValid()) { Emitter->SetPresentationReplaced(false); }
	}
	Emitters.Reset();
}

void UAcOlthoiAcidBasinMotion::Update(bool bShown, bool bEffects, float DeltaSeconds)
{
	UWorld* World = GetWorld();
	if (!IsValid(Source) || Parts.Num() != 10 || !World) { bLightStyle = false; RestoreEmitters(); return; }
	if (!Weather)
	{
		Weather = FindObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
	}
	MotionAmount = 1.f - FMath::Clamp(Weather ? UKismetMaterialLibrary::GetScalarParameterValue(World, Weather, TEXT("BiomeReducedMotion")) : 0.f, 0.f, 1.f);
	bool bLightLit = false;
	TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
	for (const UPointLightComponent* Light : Lights)
	{
		bLightLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
		if (!bHasPhases)
		{
			Phases = AcOlthoiAcid::MakePhases(Light->GetComponentLocation() + FVector(World->OriginLocation));
			bHasPhases = true;
		}
	}
	const bool bActive = bShown && bEffects;
	bLightStyle = bActive && bHasPhases;
	if (bActive)
	{
		if (!bClockStarted) { MotionTime = World->GetTimeSeconds(); bClockStarted = true; }
		else { MotionTime += FMath::Max(0.f, DeltaSeconds) * MotionAmount; }
	}
	bool bEmitting = false;
	if (bActive)
	{
		TInlineComponentArray<UAcParticleComponent*> NativeEmitters(GetOwner());
		for (UAcParticleComponent* Emitter : NativeEmitters)
		{
			bEmitting |= Emitter->IsLit() || Emitter->GetLiveParticleCount() > 0;
			Emitter->SetPresentationReplaced(true);
			Emitters.AddUnique(Emitter);
		}
		Emitters.RemoveAll([](const TWeakObjectPtr<UAcParticleComponent>& Emitter) { return !Emitter.IsValid(); });
	}
	else { RestoreEmitters(); }
	Emission = FMath::FInterpConstantTo(Emission, bActive && bEmitting ? 1.f : 0.f, FMath::Max(0.f, DeltaSeconds), 2.f);
	if (!bActive) { Emission = 0; }
	Parts[3]->SetVisibility(bActive);
	Parts[4]->SetVisibility(bActive && Emission > 0.f);
	const float Wave = (AcOlthoiAcid::Brightness(World->GetTimeSeconds(), Phases, MotionAmount) - 1.f) / .08f;
	for (int32 Index = 2; Index < 5; ++Index)
	{
		if (Parts[Index]->GetMaterial(0) != Materials[Index]) { Materials[Index] = Parts[Index]->CreateDynamicMaterialInstance(0); }
		if (UMaterialInstanceDynamic* Material = Materials[Index])
		{
			Material->SetScalarParameterValue(TEXT("BasinTime"), static_cast<float>(MotionTime));
			Material->SetScalarParameterValue(TEXT("BasinMotion"), bActive ? 1.f : 0.f);
			Material->SetScalarParameterValue(TEXT("BasinGlow"), bActive && bLightLit ? 1.12f + .10f * Wave : 1.f);
			Material->SetScalarParameterValue(TEXT("BasinEmission"), Emission);
		}
	}
}

bool UAcOlthoiAcidBasinMotion::FindNativeLightLook(const ULightComponent& Light, float& OutScale, float& OutWhite)
{
	OutScale = 1.f; OutWhite = 0.f;
	const AActor* Owner = Light.GetOwner();
	const UAcOlthoiAcidBasinMotion* Motion = Owner ? Owner->FindComponentByClass<UAcOlthoiAcidBasinMotion>() : nullptr;
	if (!Motion || !Motion->bLightStyle || !Motion->GetWorld()) { return false; }
	const double Seconds = Motion->GetWorld()->GetTimeSeconds();
	OutScale = AcOlthoiAcid::Brightness(Seconds, Motion->Phases, Motion->MotionAmount);
	OutWhite = AcOlthoiAcid::Whitening(Seconds, Motion->Phases, Motion->MotionAmount);
	return true;
}

void UAcOlthoiAcidBasinMotion::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	bLightStyle = false;
	RestoreEmitters();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
