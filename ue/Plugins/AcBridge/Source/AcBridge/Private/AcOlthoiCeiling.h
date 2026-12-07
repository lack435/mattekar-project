#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Math/Vector.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"
#include "AcOlthoiCeiling.generated.h"

class UMaterialParameterCollection;
class UPointLightComponent;
class USpotLightComponent;
class UStaticMeshComponent;

/** Saved gallery ceiling dressing and the three independently owned gill lights. */
UCLASS()
class UAcOlthoiCeiling final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiCeiling();
	static TArray<FSoftObjectPath> AssetPaths();
	static bool AreAssetsReady();
	static bool Attach(UStaticMeshComponent& Source, FName Group, TArray<UStaticMeshComponent*>& OutAdded);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	void Initialize(UStaticMeshComponent& InSource, UStaticMeshComponent& InMembrane, const FVector& Emitter);
	TWeakObjectPtr<UStaticMeshComponent> Source;
	TWeakObjectPtr<UStaticMeshComponent> Membrane;
	UPROPERTY(Transient) TObjectPtr<USpotLightComponent> MainLight = nullptr;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> AttachmentLight = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	double OrganTime = 0;
};
