#pragma once

#include "Components/SceneComponent.h"
#include "Math/RandomStream.h"
#include "AcForgeCinderComponent.generated.h"

class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS(Transient)
class UAcForgeCinderComponent final : public USceneComponent
{
	GENERATED_BODY()
public:
	UAcForgeCinderComponent();
	void Initialize(UStaticMesh& Shape, UMaterialInterface& Material, bool bGreen);
	void SetBurning(bool bBurning);
	void SetWind(const FVector2D& Value) { Wind = Value; }
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	struct FCinder
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		float Age = 0.f;
		float Lifetime = 0.f;
		float Phase = 0.f;
		float Radius = 0.f;
	};

	TArray<FCinder> Cinders;
	FRandomStream Random{0};
	FVector2D Wind = FVector2D::ZeroVector;
	float NextBurst = 0.f;
	bool bAlchemy = false;
};
