#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcGharundimTerracePropComponent.generated.h"

class UMeshComponent;
class UStaticMeshComponent;

/** Global native door identity; beams remain scoped to the terrace exterior. */
UCLASS()
class UAcGharundimTerracePropComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcGharundimTerracePropComponent();
	static void Attach(UMeshComponent& Source, uint32 Identity);
	static bool IsDoor(uint32 Identity);
	static void AttachDoor(AActor& Actor, uint32 Identity);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcGharundimTerraceTest;
	static int32 MatchAnchor(const FVector& Position);
	int32 FindAnchor() const;
	void Bind(int32 Anchor);
	void SetDoorRendering(bool bReplaced);
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Leaves;
	FAcPresentationAssetLoad DoorLoad;
	float SearchDelay = 0.0f;
	bool bDoor = false;
	bool bBound = false;
	bool bApplied = false;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
};
