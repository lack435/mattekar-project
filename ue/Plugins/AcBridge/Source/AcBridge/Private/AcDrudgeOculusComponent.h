#pragma once

#include "Components/ActorComponent.h"
#include "UObject/SoftObjectPath.h"
#include "AcDrudgeOculusComponent.generated.h"

class URectLightComponent;
class UStaticMeshComponent;

/** Daylight through the reinforced room's violet oculus (#4173): a shaft of glowing dusty air and three
 *  rect lights for the surfaces it reaches. It follows the room lining's visibility and lifetime. */
UCLASS()
class UAcDrudgeOculusComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcDrudgeOculusComponent();
	static TArray<FSoftObjectPath> AssetPaths();
	static bool AreAssetsReady();
	/** Roof is the room's roof shell. The daylight shows while Lining, one of its saved pieces, does. */
	static void Attach(UStaticMeshComponent& Roof, UStaticMeshComponent& Lining);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcDrudgeCitadelTest;
	bool IsPresented() const;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Lining = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Shaft = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<URectLightComponent>> Lights;
};
