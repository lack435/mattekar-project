#pragma once

#include "AcOlthoiAcid.h"
#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcOlthoiAcidBasinMotion.generated.h"

class UAcParticleComponent;
class ULightComponent;
class UMeshComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialParameterCollection;

/** Fixture-only presentation; native simulation, activation and lighting policy retain ownership. */
UCLASS(Transient)
class UAcOlthoiAcidBasinMotion final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiAcidBasinMotion();
	bool Initialize(UMeshComponent& InSource, const TArray<TObjectPtr<UStaticMeshComponent>>& InParts);
	void Update(bool bShown, bool bEffects, float DeltaSeconds);
	static bool FindNativeLightLook(const ULightComponent& Light, float& OutScale, float& OutWhite);
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcOlthoiAcidBasinTest;
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	TArray<TWeakObjectPtr<UAcParticleComponent>> Emitters;
	AcOlthoiAcid::FPhases Phases{};
	double MotionTime = 0;
	float MotionAmount = 1;
	float Emission = 0;
	bool bClockStarted = false;
	bool bHasPhases = false;
	bool bLightStyle = false;
	void RestoreEmitters();
};
