#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcBronzeDoorComponent.generated.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;

/** Bronze leaf follows the client's door pose and whole-object dissolve. */
UCLASS()
class UAcBronzeDoorComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcBronzeDoorComponent();
	static bool Supports(uint32 SetupId);
	static void AttachIfSupported(AActor& Actor, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcBronzeDoorTest;
	void CreateLeaf(class UStaticMesh& Shape);
	void SetPresentationVisible(bool bEnabled);
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Leaf = nullptr;
	bool bApplied = false;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
};
