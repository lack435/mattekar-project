#pragma once

#include "Components/ActorComponent.h"
#include "Templates/Function.h"

#include "AcSpireOrbLightComponent.generated.h"

class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcPrefabLightService;
class UPointLightComponent;
struct FAcEnvCell;

/**
 * The spire key for a round spire room (EnvCell family 0x03D3) whose crown hangs no beam, only the gallery's retail
 * orb (#3281): the accepted 0905 key (UAcSanctuarySpireLightComponent::CreateKey) at the height the crown's key
 * hangs, over the orb, under Remastered World Art and Effects. It counts as the light of the rooms it reaches, so
 * the gallery's fallback torch yields; Classic shows retail's dark crown.
 */
UCLASS()
class UAcSpireOrbLightComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcSpireOrbLightComponent();

	/** Fit the key over the orb of a spire gallery cell when its crown (found through FindCell) hangs no beam. */
	static void Attach(uint32 FullCellId, const FAcEnvCell& Cell, const TArray<TWeakObjectPtr<AActor>>& CellActors,
		TFunctionRef<const FAcEnvCell*(uint32)> FindCell, UAcAssetLibrary& Assets, UAcEffectsDomain& Effects,
		UAcPrefabLightService* PrefabLights);

private:
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void SetApplied(bool bEnabled);

	TWeakObjectPtr<UAcAssetLibrary> Assets;
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	TWeakObjectPtr<UAcPrefabLightService> PrefabLights;
	/** The gallery cell the orb stands in, and its building's cells (refreshed each tick). */
	uint32 CellId = 0;
	TArray<uint32> BuildingCells;
	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> Key = nullptr;
	bool bApplied = false;
};
