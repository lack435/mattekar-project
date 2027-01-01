#pragma once

#include "Components/ActorComponent.h"
#include "AcAuthoredSurfaceTier.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFortGateComponent.generated.h"

class USkeletalMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;

/** Two moving leaves and, on the stone fort, a fixed header follow the native part frames. */
UCLASS()
class UAcFortGateComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFortGateComponent();
	static bool Supports(uint32 SetupId);
	static void AttachIfSupported(AActor& Actor, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcFortGateTest;
	bool CreateParts(UStaticMesh* FirstLeaf, UStaticMesh* SecondLeaf, UStaticMesh* Header);
	void SetPresentationVisible(bool bEnabled);
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	FAcAuthoredSurfaceTier SurfaceTier;
	bool bPalisade = false;
	bool bApplied = false;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
};
