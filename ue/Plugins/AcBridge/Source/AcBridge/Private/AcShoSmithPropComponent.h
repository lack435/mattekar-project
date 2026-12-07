#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcShoSmithPropComponent.generated.h"

class UMeshComponent;
class UStaticMeshComponent;
class UAcHoltburgPresentationComponent;

/** Fitted corner suppression and native Part00 door presentation. */
UCLASS()
class UAcShoSmithPropComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcShoSmithPropComponent();
	static void Attach(UMeshComponent& Native, uint32 Identity);
	static void AttachDoor(AActor& Actor, uint32 Identity);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcShoSmithTest;
	friend class FAcShoArchmageTest;
	friend class FAcShoInnTest;
	friend class FAcShoJewelerTest;
	UMeshComponent* FindBuilding() const;
	void Bind();
	void SetDoorRendering(bool bReplaced);
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Leaf = nullptr;
	TWeakObjectPtr<UMeshComponent> Building;
	TWeakObjectPtr<UAcHoltburgPresentationComponent> Presentation;
	FAcPresentationAssetLoad AssetLoad;
	uint32 SourceIdentity = 0;
	uint32 ArchmageSearchGeneration = 0;
	float SearchDelay = 0.0f;
	bool bDoor = false;
	bool bBound = false;
	bool bApplied = false;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
};
