#pragma once

#include "AcFixtureOwnLight.h"
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcStandingCandleComponent.generated.h"

/** Global standing-candle presentation (retail model 0x01001775, and the taller 0x01001774 placed unlit);
 *  the source retains collision and light ownership, and a setup with no light of its own brings its lit
 *  twin's (FAcFixtureOwnLight). */
UCLASS()
class UAcStandingCandleComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcStandingCandleComponent();
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcStandingCandleTest;
	bool LoadPresentation();
	void UpdatePresentation(bool bEnabled, bool bEffects);
	void RestoreLight();
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Parts;
	TWeakObjectPtr<class UStaticMeshComponent> SourceMesh;
	TWeakObjectPtr<class UPointLightComponent> SourceLight;
	FVector OriginalLightLocation = FVector::ZeroVector;
	bool bOriginalHidden = false;
	bool bApplied = false;
	bool bLoadAttempted = false;
	bool bReady = false;
	/** A lightless setup's light, lit while the candle draws. */
	UPROPERTY(Transient) FAcFixtureOwnLight OwnLight;
	/** How much taller this pole is than the kit's (cm): the iron stretches, the rest rides up. */
	float RaiseCm = 0.f;
	/** Retail's desk candle (0x02001951): the kit's dish and candle on the desk, no stand (#3727). */
	bool bDesk = false;
	/** A desk candle's fit, from the kit's dish and wax (cm), and its stretch to retail's pillar. */
	double DishFootCm = 0., WaxFootCm = 0., WaxTopCm = 0.;
	FVector DeskStretch{FVector::OneVector};
	/** How far a desk candle's wick and flame move from the kit's (cm). */
	FVector DeskShift() const;
	/** The wick's top in the setup's frame (cm): where the flame and light stand. */
	FVector WickCm() const;
};
