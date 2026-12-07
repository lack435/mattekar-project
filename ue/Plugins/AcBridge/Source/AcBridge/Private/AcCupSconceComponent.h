#pragma once

#include "AcFixtureOwnLight.h"
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcCupSconceComponent.generated.h"

/**
 * Retail's dungeon wall sconce (model 0x010009B3, about 6,100 placements, #3727) drawn as the
 * remastered stone-and-iron cup (SM_cup_sconce_sconce, art-lab dungeon-cup-sconce) under Remastered
 * World Art. Native placement and lighting stay authoritative; retail gives the sconce no collision.
 * Every flame setup burns the kit's fire in the bowl under Remastered Effects; the green, blue and
 * purple ones burn it in their own light's colour (#3855). A lit setup keeps its own light; the
 * unlit 0x02001777 brings its lit twin's (FAcFixtureOwnLight).
 */
UCLASS()
class UAcCupSconceComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcCupSconceComponent();
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcCupSconceTest;
	/** Whether SetupId burns a coloured magic flame (green, blue, purple) rather than ordinary fire. */
	static bool IsMagicFlame(uint32 SetupId);
	bool LoadPresentation();
	void UpdatePresentation(bool bEnabled, bool bEffects);
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Cup = nullptr;
	/** The kit fire's stand-in in the bowl (no mesh); its visibility lights the fire. */
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Flame = nullptr;
	UPROPERTY(Transient) FAcFixtureOwnLight OwnLight;
	TWeakObjectPtr<class UStaticMeshComponent> SourceMesh;
	bool bOriginalHidden = false;
	bool bApplied = false;
	bool bLoadAttempted = false;
	bool bReady = false;
};
