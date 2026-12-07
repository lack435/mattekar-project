#pragma once
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcHoltburgFixtureComponent.generated.h"

/** Saved authored fixtures share source streaming and particle-program lifetime. */
UCLASS()
class UAcHoltburgFixtureComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UAcHoltburgFixtureComponent();
    static void AttachIfSupported(class UAcStaticParticleComponent& Program, uint32 SetupId, uint32 CellId);
    void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcHoltburgFixtureRoutingTest;
	FAcPresentationAssetLoad PresentationLoad;
	bool PrepareAssets();
    bool LoadPresentation();
    UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
    UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Parts;
    TWeakObjectPtr<class UStaticMeshComponent> SourceMesh;
    TMap<TWeakObjectPtr<class ULightComponent>, bool> SourceLights;
    /** The retail light moved to the remastered lamp head, and where it came from. */
    TWeakObjectPtr<class ULightComponent> LampLight;
    FVector LampLightRelative = FVector::ZeroVector;
    void RestoreLampLight();
    bool bSourceVisible = true;
    bool bLoaded = false;
    bool bReady = false;
    bool bApplied = false;
};
