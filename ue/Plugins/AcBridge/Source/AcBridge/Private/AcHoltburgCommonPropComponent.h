#pragma once
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcWorldStreamerTypes.h"
#include "AcHoltburgCommonPropComponent.generated.h"

/** Saved common props follow the source actor, its transform and rendition lifetime. */
UCLASS()
class UAcHoltburgCommonPropComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UAcHoltburgCommonPropComponent();
    static void AttachIfSupported(AActor& Actor, uint32 SetupId);
    void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
    void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	FAcPresentationAssetLoad PresentationLoad;
	bool PrepareAssets();
    UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Source = nullptr;
    UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Well = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> BannerMaterial = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> BannerAuthored = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> NativeCloth = nullptr;
	// Keeps the source in the set-aside weather key reachable while the cloth is covered.
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> NativeWeatherSource = nullptr;
	FAcWeatherMaterialKey NativeWeatherKey{};
	int32 ClothSlot = INDEX_NONE;
    bool bBanner = false;
    bool bLoaded = false;
    bool bApplied = false;
    bool bSourceVisible = true;
    /** The hidden native well blocked the camera before the drawn well took it over. */
    bool bSourceBlockedCamera = false;
	bool bBannerWeather = false;
    FAcAuthoredSurfaceTier SurfaceTier;
    class UAcWorldStreamer* GetWeatherStreamer() const;
    /** Rebuild the banner MIDs on the current tier's material, keeping their parameters. */
    void RefreshBannerTier(class UAcAssetLibrary& Assets);
    void Restore();
    void ApplyBanner();
};
