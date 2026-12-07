#pragma once

#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"
#include "AcOlthoiAcidGeyserMotion.generated.h"

class UAcParticleComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialParameterCollection;
class UMeshComponent;
class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;

/** One fixture clock drives bead release, gravity, splash and the pool's landing inputs. */
UCLASS(Transient)
class UAcOlthoiAcidGeyserMotion final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcOlthoiAcidGeyserMotion();
	static TArray<FSoftObjectPath> AssetPaths();
	static bool AreAssetsReady();
	bool Initialize(UMeshComponent& InSource, UStaticMeshComponent& Pool);
	void Update(bool bShown, bool bEffects, float DeltaSeconds);
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcOlthoiAcidGeyserTest;
	friend class FAcOlthoiAcidGeyserSequenceTest;
	struct FBlob
	{
		FTransform Pose = FTransform::Identity;
		float Opacity = 0.f;
	};
	struct FSample
	{
		TArray<FBlob> Drops;
		TArray<FBlob> Necks;
		TArray<FLinearColor> Impacts;
	};
	static FSample Evaluate(double Seconds, const FVector& Down, float Emission);
	static void Place(UInstancedStaticMeshComponent& Component, const TArray<FBlob>& Blobs);
	UInstancedStaticMeshComponent* CreateFlow(UStaticMesh& Mesh, UMaterialInterface& Material, int32 Count);
	void RestoreEmitters();
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> Drops = nullptr;
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> Necks = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> PoolMaterial = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	TArray<TWeakObjectPtr<UAcParticleComponent>> Emitters;
	double MotionSeconds = 0.;
	double Phase = 0.;
};
