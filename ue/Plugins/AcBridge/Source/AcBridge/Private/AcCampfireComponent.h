#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcCampfireComponent.generated.h"

class UAcFireComponent;
class UPointLightComponent;
class UStaticMeshComponent;

namespace AcCampfire
{
	/** The flat fire: retail's sprites and a light, no fuel. The server's bonfire (wcid 4179, which some
	 *  eighty camp generators set beside their creatures: banderlings, drudges, monougas, tumeroks, bandits
	 *  and the rest) and its Campfire (wcid 4128) draw it. */
	inline constexpr uint32 Setup = 0x020005AE;
}

/**
 * A camp's bonfire, spawned by the server where its camp rolls (#3668's follow-up): under Remastered
 * World Art and Effects it burns as the fire ring kit, the ring's stones, soot, charred logs and embers on
 * the ground where the object stands with the kit's fire on them, in place of retail's sprites (the
 * native particle rows and any setup emitters give way while it burns, UAcEffectsDomain). The setup's own
 * light stays the fire's; the flame pulses with it.
 *
 * Only a mirrored object takes it (UAcObjectMirror's static fixture pass): the same flat fire placed in the
 * DAT (the 0567 huts' rings, the burning dungeon) belongs to UAcFireplaceFireComponent. Classic, either
 * rendition, keeps retail's sprites whole.
 */
UCLASS(Transient)
class UAcCampfireComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcCampfireComponent();
	/** The object mirror's per-tick call on a static mirror: a bonfire takes the campfire, and loses it when its setup changes. */
	static void AttachIfSupported(UStaticMeshComponent& Mesh, uint32 SetupId, bool bNoDraw);
	/** True while Actor's campfire burns in place of its retail sprites. */
	static bool ReplacesRetailSprites(const AActor& Actor);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcCampfireTest;
	static TArray<FSoftObjectPath> AssetPaths();
	/** The ring's parts on the bonfire's frame and the kit's fire on them, unlit and hidden; false while an asset is missing. */
	bool Build();
	/** Show the ring and burn its fire (or hand the bonfire back to retail), with its sprites giving way while it burns. */
	void Present(bool bEnabled);
	/** The setup's own light stands in the flames while the fire burns, and goes back where retail put it after. */
	void UpdateLights(bool bShow);
	void Clear();
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Ring;
	UPROPERTY(Transient) TObjectPtr<UAcFireComponent> Fire = nullptr;
	/** The setup's lights this fire moved into its flames, with where retail put them. */
	TMap<TWeakObjectPtr<UPointLightComponent>, FVector> LightLocations;
	FAcPresentationAssetLoad PresentationLoad;
	bool bBuildAttempted = false;
	bool bSourceNoDraw = false;
	bool bBurning = false;
	/** Whether the bonfire's own mesh (if it has one) was visible before the ring took its place. */
	bool bSourceWasVisible = true;
};
