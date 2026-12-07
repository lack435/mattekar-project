#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcTownBannerFrameLoadComponent.generated.h"

class UMeshComponent;

/** Wait for the Aluvian frame and its native-slot mask as a unit. */
UCLASS()
class UAcTownBannerFrameLoadComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcTownBannerFrameLoadComponent();
	static void Attach(UMeshComponent& Source, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
private:
	FAcPresentationAssetLoad Load;
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
};
