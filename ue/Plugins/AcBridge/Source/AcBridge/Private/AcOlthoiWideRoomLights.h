#pragma once

#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "AcOlthoiWideRoomLights.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

/** The accepted local light/motion preset, tied to the cell's presentation. */
UCLASS()
class UAcOlthoiWideRoomLights final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiWideRoomLights();
	void Initialize(UStaticMeshComponent& Source, const FJsonObject& Record,
		const TArray<UStaticMeshComponent*>& Pieces);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	TWeakObjectPtr<UStaticMeshComponent> Source;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Lights;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> MotionMaterials;
	double MotionTime = 0;
};
