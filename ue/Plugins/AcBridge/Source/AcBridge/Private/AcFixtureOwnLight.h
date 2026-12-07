#pragma once

#include "Math/Vector.h"
#include "UObject/ObjectPtr.h"
#include "AcFixtureOwnLight.generated.h"

class AActor;
class UAcAssetLibrary;
class UAcSetupLightService;
class UPointLightComponent;
class USceneComponent;

/**
 * The light a remastered fixture brings when its retail setup has none (#3727). Retail often places
 * the same fixture lit and unlit (the same model, one setup with a light, one without); the lit twin's
 * light sets the colour and reach, at the remastered fixture's flame. Enrolled in the shared light
 * policy (interior scale, flicker) through its own UAcSetupLightService, as the generated wall
 * torches' lights are (UAcPrefabLightSlotComponent). A glow card stand-in on the fixture gives way
 * while it is lit (UAcGlowCardLightComponent).
 */
USTRUCT()
struct FAcFixtureOwnLight
{
	GENERATED_BODY()

	/** Whether SetupId carries no light of its own, so its remastered fixture brings one. */
	static bool IsNeeded(const UAcAssetLibrary* Assets, uint32 SetupId);
	/** Whether a remastered fixture's own light lights Actor now. */
	static bool IsLighting(const AActor& Actor);

	/** Show or hide SetupId's light at RelativeCm on Mount; made on first show from LitTwinSetupId's light,
	 *  and taking SetupId's remastered light look (AcFire::FindLightLook) while its fire burns. Call every
	 *  tick the fixture updates: it also advances the light's flicker. */
	void Show(bool bShown, USceneComponent& Mount, const FVector& RelativeCm, const UAcAssetLibrary* Assets,
		uint32 SetupId, uint32 LitTwinSetupId);
	bool IsLit() const;
	UPointLightComponent* Get() const { return Light; }
	void Retire();

private:
	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> Light = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcSetupLightService> Service = nullptr;
};
