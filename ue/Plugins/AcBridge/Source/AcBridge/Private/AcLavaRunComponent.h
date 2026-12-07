#pragma once

#include "Components/ActorComponent.h"
#include "UObject/SoftObjectPath.h"
#include "AcLavaRunComponent.generated.h"

class UAcStaticParticleComponent;

/**
 * The lava run on the 1554 volcano's west flank (#3707): 28 retail fire sprites (0x02000485) stand
 * in a line down a steep gully below a steam vent. Under Remastered World Art and Effects a flow of
 * lava pours down the gully in their place (SM_lava_run, authored in the run's frame: art-lab
 * source/assets/lava-run), molten at the vent and crusting over below, with two broad lights and
 * glowing air over the cascade (the dark volcanic rock round it takes little light); every fire's
 * sprites give way while it shows. The fire by the vent lays the flow, so it streams with
 * the run. The fireplace kit leaves these fires to it (UAcFireplaceFireComponent).
 */
UCLASS()
class UAcLavaRunComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcLavaRunComponent();
	static void Attach(UAcStaticParticleComponent& Program, uint32 SetupId);
	/** Whether Program is one of the run's fires (0x02000485 down the 1554 volcano's west gully). */
	static bool IsRunFire(const UAcStaticParticleComponent& Program);
	static FSoftObjectPath FlowMeshPath();
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcLavaRunTest;
	/** The fire by the vent lays the flow and its lights, and shows them while bShown. */
	void UpdateFlow(bool bShown);
	bool IsFlowShown() const;
	UPROPERTY(Transient) TObjectPtr<UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Flow = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UPointLightComponent>> Lights;
	/** Glowing air over the cascade (M_AcGlowSphere), so the lava's light shows in it. */
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Glows;
	/** Another fire's run, the one laying the flow. */
	TWeakObjectPtr<UAcLavaRunComponent> Host;
	bool bChecked = false;
	bool bHost = false;
	float SearchCooldown = 0.f;
};
