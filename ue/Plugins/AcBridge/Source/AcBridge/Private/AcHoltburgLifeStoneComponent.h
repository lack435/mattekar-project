#pragma once
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcHoltburgLifeStoneComponent.generated.h"

/** Global presentation for the original Life Stone setup, authored in Holtburg. */
UCLASS()
class UAcHoltburgLifeStoneComponent : public UActorComponent
{
    GENERATED_BODY()
public:
	UAcHoltburgLifeStoneComponent();
	static void AttachIfSupported(AActor& Actor, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcLifeStoneLifecycleTest;
	friend class FAcRemasterSourceMaterialSlotsTest;
	bool HasSourceGeometry() const;
	void HideSource();
	bool PrepareAssets();
	bool LoadParts();
	void Restore();
	void UpdatePresentation(bool bEffects, float DistanceCm);
	void SetVisible(bool bVisible);
	/** Rebuild the support MID on the current surface shader tier, keeping its parameters. */
	void RefreshSupportTier(class UAcAssetLibrary& Assets);
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY() TObjectPtr<class USkeletalMeshComponent> Source = nullptr;
	UPROPERTY() TArray<TObjectPtr<class UStaticMeshComponent>> Parts;
	UPROPERTY() TObjectPtr<class UPointLightComponent> Glow = nullptr;
	UPROPERTY() TObjectPtr<class USpotLightComponent> GroundGlow = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInterface> HiddenMaterial = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> CrystalMaterial = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> FarMaterial = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> SupportMaterial = nullptr;
	/** The saved support master SupportMaterial follows at the current tier. */
	UPROPERTY() TObjectPtr<class UMaterialInterface> SupportAuthored = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> EnergyMaterial = nullptr;
	UPROPERTY() TArray<TObjectPtr<class UMaterialInterface>> SourceMaterials;
	bool bLoadAttempted = false;
	bool bApplied = false;
	bool bFar = false;
	// The supports take the life stone's own weather once its source wears a wrapper (#2770).
	bool bSupportWeather = false;
	FAcAuthoredSurfaceTier SurfaceTier;
};
