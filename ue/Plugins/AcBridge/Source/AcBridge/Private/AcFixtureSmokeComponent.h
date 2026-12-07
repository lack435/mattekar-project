#pragma once

#include "Components/StaticMeshComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFixtureSmokeComponent.generated.h"

class UAcStaticParticleComponent;
class UAcForgeCinderComponent;
class UAcEffectsDomain;
class UMaterialParameterCollection;
struct AcObject;

/** One volume per source placement. The original program or mirrored object's
 * smoke emitter remains authoritative and can resume drawing at any time. */
UCLASS(Transient)
class UAcFixtureSmokeComponent final : public UStaticMeshComponent
{
	GENERATED_BODY()
public:
	UAcFixtureSmokeComponent();
	static void AttachProgram(UAcStaticParticleComponent& Program);
	static void ReconcileMirror(AActor& Actor, const AcObject& Object, TWeakObjectPtr<UAcFixtureSmokeComponent>& Slot);
	bool ReplacesEmitter(uint32 InfoId) const;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcFixtureSmokeRoutingTest;
	static UAcFixtureSmokeComponent* Attach(USceneComponent& Source, uint32 Setup, uint32 MirrorId);
	bool PrepareVolume();
	bool MatchesEmitter(uint32 InfoId) const;
	void UpdateWind();
	void SetPresenting(bool bEnabled);
	FAcPresentationAssetLoad Load;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcForgeCinderComponent> Cinders = nullptr;
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	struct FSample
	{
		double Time = 0.;
		FLinearColor Wind = FLinearColor::Transparent;
	};
	TArray<FSample> History;
	uint32 SetupId = 0;
	uint32 ObjectId = 0;
	uint32 CellId = 0;
	bool bNoDraw = false;
	bool bPresenting = false;
	bool bTriedAssets = false;
};
