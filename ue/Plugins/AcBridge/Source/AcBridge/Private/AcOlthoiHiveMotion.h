#pragma once

#include "AcOlthoiHiveStyle.h"
#include "Components/ActorComponent.h"
#include "UObject/WeakObjectPtr.h"
#include "AcOlthoiHiveMotion.generated.h"

class UPointLightComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialParameterCollection;

USTRUCT()
struct FAcOlthoiLightState
{
	GENERATED_BODY()
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> Light = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Mesh = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material = nullptr;
	UPROPERTY(Transient) TWeakObjectPtr<UPointLightComponent> Driver;
};

/** Presentation-only colony breathing follows the streamed source and shared owner. */
UCLASS()
class UAcOlthoiHiveMotion final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiHiveMotion();
	void Initialize(UStaticMeshComponent& InSource, UStaticMeshComponent& InAnchor,
		const FAcOlthoiHiveGroup& Group, const TArray<UStaticMeshComponent*>& Pieces);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	void RefreshDrivers();
	double NextDriverRefresh = 0;
	TWeakObjectPtr<UStaticMeshComponent> Source;
	TWeakObjectPtr<UStaticMeshComponent> Anchor;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	UPROPERTY(Transient) TArray<FAcOlthoiHiveLight> Specs;
	UPROPERTY(Transient) TArray<FAcOlthoiLightState> Lights;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> TissueMeshes;
	double TissueTime = 0;
};
