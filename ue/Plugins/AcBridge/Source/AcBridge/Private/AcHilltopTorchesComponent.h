#pragma once

#include "Components/ActorComponent.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcHilltopTorchesComponent.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class UAcSetupLightService;

/** One shared layout, evaluated against each streamed basement's actual contents. */
UCLASS()
class UAcHilltopTorchesComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcHilltopTorchesComponent();
	static void Attach(UStaticMeshComponent& Source);
	/** Attach one conditional warm-low trial wall torch inside a carved-head Sanctuary bunker (050E). */
	static void AttachBunkerTrial(UStaticMeshComponent& Source, const FTransform& Mount, const FBox& RoomBounds,
		bool bStandDownForPortal = false, bool bFixedWallMount = false);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcHilltopTorchesTest;
	uint8 Scan(FTransform* OutBunkerMount = nullptr) const;
	void ApplyBunkerMount(const FTransform& Mount);
	void Show(uint8 Mask);
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSetupLightService> Lights = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Flames;
	FAcAuthoredSurfaceTier SurfaceTier;
	bool bBunkerTrial = false;
	bool bBunkerStandDownForPortal = false;
	bool bBunkerFixedWallMount = false;
	FTransform BunkerMount = FTransform::Identity;
	FTransform ActiveBunkerMount = FTransform::Identity;
	FBox BunkerRoomBounds = FBox(ForceInit);
	float SinceScan = 2.0f;
	uint8 PreviousClear = 0;
	uint8 VisibleMask = 0;
};
