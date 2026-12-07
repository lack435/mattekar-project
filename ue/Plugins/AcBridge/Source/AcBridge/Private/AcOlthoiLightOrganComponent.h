#pragma once

#include "Components/ActorComponent.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Transform.h"
#include "UObject/SoftObjectPath.h"
#include "AcOlthoiLightOrganComponent.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class ULightComponent;
struct FAcEnvCell;

struct FAcOlthoiOrganLightLook
{
	FVector Location = FVector::ZeroVector;
	FLinearColor Colour = FLinearColor::White;
};

/** Small light-bearing tissue follows the shared tunnel presentation's visibility/lifetime. */
UCLASS()
class UAcOlthoiLightOrganComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiLightOrganComponent();
	static TArray<FSoftObjectPath> AssetPaths();
	static bool AreAssetsReady();
	static bool Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, FName Profile,
		const FTransform& Frame = FTransform::Identity, double Grade = 0.);
	/** The setup-light service remains the sole writer of a reused native marker. */
	static bool FindNativeLightLook(const ULightComponent& Light, FAcOlthoiOrganLightLook& OutLook);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcOlthoiLightOrganTest;
	bool IsPresented() const;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Meshes;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Lights;
	bool bHasNative = false;
	FVector NativeMarker = FVector::ZeroVector;
	FVector NativeEmitter = FVector::ZeroVector;
	FLinearColor NativeTint = FLinearColor::White;
};
