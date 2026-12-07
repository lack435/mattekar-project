#pragma once

#include "Components/ActorComponent.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcHilltopTorchesComponent.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class UAcSetupLightService;

/** One shared layout, evaluated against each streamed basement's actual contents. */
UCLASS()
class UAcHilltopTorchesComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcHilltopTorchesComponent();
	static void Attach(UStaticMeshComponent& Source);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcHilltopTorchesTest;
	uint8 Scan() const;
	void Show(uint8 Mask);
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSetupLightService> Lights = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Flames;
	FAcAuthoredSurfaceTier SurfaceTier;
	float SinceScan = 2.0f;
	uint8 PreviousClear = 0;
	uint8 VisibleMask = 0;
};
