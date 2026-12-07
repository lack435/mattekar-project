#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFlameFixtureComponent.generated.h"

class UAcStaticParticleComponent;
class UStaticMeshComponent;

/**
 * The kit's fire on a retail fixture that keeps its retail model and burns its own flame program (#4566): the
 * mossy stone fire blocks' blue magical flame, the wax pillar candles, the square coal pits (AcFire::FindFlameFixture).
 * Under Remastered Effects the fire burns where retail's did while the program's emitters are lit and in view and the
 * fixture's light is on; retail's emitters give way meanwhile and keep simulating. A magical fire burns in its own
 * light's colour. The light stays the native one. A default-animated fixture (the bobbing candles) draws on its rig
 * over a hidden static mesh: the fire rides the rig's part 0.
 */
UCLASS(Transient)
class UAcFlameFixtureComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFlameFixtureComponent();
	/** Called for every static particle program; attaches only to a setup FindFlameFixture names. */
	static void Attach(UAcStaticParticleComponent& Program, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcFlameFixtureTest;
	bool LoadPresentation();
	void UpdatePresentation(bool bEffects);
	void HandBackEmitters();
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<UAcStaticParticleComponent> Source = nullptr;
	/** The kit fire's stand-in (no mesh) in the setup's frame; its visibility lights the fire. */
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Flame = nullptr;
	TWeakObjectPtr<UStaticMeshComponent> SourceMesh;
	bool bLoadAttempted = false;
	bool bReady = false;
};
