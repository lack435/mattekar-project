#pragma once

#include "Components/ActorComponent.h"
#include "AcTombChandelierComponent.generated.h"

class UMeshComponent;

/** Keep a placed chandelier's plate at its surveyed ceiling while its authored ring is lowered. */
UCLASS()
class UAcTombChandelierComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcTombChandelierComponent();
	static void Attach(UMeshComponent& Source, const UMeshComponent& Shell);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	void SetLowered(bool bEnabled);
	TWeakObjectPtr<UMeshComponent> Fixture;
	TWeakObjectPtr<const UMeshComponent> Room;
	TEnumAsByte<EComponentMobility::Type> OriginalMobility = EComponentMobility::Static;
	bool bLowered = false;
};
