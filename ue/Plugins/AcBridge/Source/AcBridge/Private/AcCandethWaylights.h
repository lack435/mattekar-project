#pragma once

#include "Components/ActorComponent.h"
#include "UObject/SoftObjectPath.h"
#include "AcCandethWaylights.generated.h"

class UPointLightComponent;
class UStaticMeshComponent;

UCLASS()
class UAcCandethWaylights final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcCandethWaylights();
	static bool Supports(uint32 Landblock, uint32 SetupId);
	static TArray<FSoftObjectPath> AssetPaths();
	static void Attach(UStaticMeshComponent& Source, uint32 SetupId);

private:
	void AddLight(UStaticMeshComponent& Fixture, double OffsetY, bool bSpill);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> LampMesh = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Lights;
	bool bPortal = false;
};
