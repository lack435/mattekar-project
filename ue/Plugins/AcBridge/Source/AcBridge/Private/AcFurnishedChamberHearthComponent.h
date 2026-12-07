#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFurnishedChamberHearthComponent.generated.h"

/**
 * The remastered hearth (setup 0x0200034D, authored for the furnished chamber, #3398): wherever the
 * fixture stands (dungeons, housing apartments, buildings; #4088), the kit's hearth replaces it under
 * Remastered World Art, and its flame replaces the native fire particles only under Remastered
 * effects. Native placement, collision and the fixture light stay authoritative.
 */
UCLASS()
class UAcFurnishedChamberHearthComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFurnishedChamberHearthComponent();
	/** Attach to a hearth fixture; other setups are ignored. */
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	/** The hearth whose firebox the fire at Fire stands in, if one has streamed in; null elsewhere. */
	static UAcFurnishedChamberHearthComponent* FindHolding(const class USceneComponent& Fire);
	/** Whether the kit's own fire burns in the hearth now: another fire set in it gives way. */
	bool IsBurningKitFire() const { return bKitFireDrawn; }
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcFurnishedChamberHearthTest;
	friend class FAcHearthHeldFireTest;
	bool LoadPresentation();
	void UpdatePresentation(bool bEnabled, bool bEffects);
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Parts;
	TWeakObjectPtr<class UStaticMeshComponent> SourceMesh;
	bool bOriginalHidden = false;
	bool bApplied = false;
	bool bLoadAttempted = false;
	bool bReady = false;
	bool bKitFireDrawn = false;
};
