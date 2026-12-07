#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcWorldPortalComponent.generated.h"

/** Remastered Effects on the native portal surface; placement and motion stay native. */
UCLASS()
class UAcWorldPortalComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcWorldPortalComponent();
	/** Every colour variant of the native portal: one part, its shared surface (from the runtime rig cache). */
	static bool Supports(const UWorld& World, uint32 SetupId);
	static void AttachIfSupported(AActor& Actor, uint32 SetupId);
	bool IsPresenting() const;
	/** Factor on a portal's native source light: its heart-cycle swell while the replacement
	 *  presents, exactly 1 otherwise and for any other light. The setup-light service applies it. */
	static float GetNativeLightScale(const class ULightComponent& Light);
	/** Whether a light belongs to a world portal's actor, in either effects rendition. */
	static bool IsPortalLight(const class ULightComponent& Light);
	/** Whether a world portal stands within RadiusCm of Location in World. Retail sets a glow card on
	 *  the spot of a building's portal (setup 0x020005BB) as the portal's halo; the portal's own effect
	 *  stands in for it, so that card's glow stand-in gives way while one does. */
	static bool IsNear(const UWorld& World, const FVector& Location, float RadiusCm);
	/** The active native swirl owns color and eligibility, even while its quads are replaced. */
	void SetNativeAppearance(class UMaterialInterface* Material);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcWorldPortalLifecycleTest;
	bool ApplyMaterial();
	bool PrepareSurface();
	void Restore();
	void UpdateLighting(float Phase, float DistanceCm);
	FAcPresentationAssetLoad PresentationLoad;
	float HeartPhase = 0.f;
	UPROPERTY() TObjectPtr<class USkeletalMeshComponent> Source = nullptr;
	UPROPERTY() TArray<TObjectPtr<class UMaterialInterface>> SourceMaterials;
	UPROPERTY() TObjectPtr<class UMaterialInterface> NativeAppearance = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> PortalMaterial = nullptr;
	UPROPERTY() TObjectPtr<class UMaterialInterface> HiddenMaterial = nullptr;
	UPROPERTY() TObjectPtr<class UStaticMeshComponent> Surface = nullptr;
	UPROPERTY() TObjectPtr<class UPointLightComponent> Glow = nullptr;
	UPROPERTY() TObjectPtr<class USpotLightComponent> GroundGlow = nullptr;
};
