#include "AcFixtureOwnLight.h"

#include "AcAssetLibrary.h"
#include "AcPrefabLightSlots.h"
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/Actor.h"

static const FName OwnLightTag(TEXT("MattekarFixtureOwnLight"));

bool FAcFixtureOwnLight::IsNeeded(const UAcAssetLibrary* Assets, uint32 SetupId)
{
	return Assets && !Assets->SetupLightDefs.Contains(SetupId);
}

bool FAcFixtureOwnLight::IsLighting(const AActor& Actor)
{
	TInlineComponentArray<UPointLightComponent*> Lights(&Actor);
	for (const UPointLightComponent* Light : Lights)
	{
		if (Light->ComponentHasTag(OwnLightTag) && Light->IsVisible()) { return true; }
	}
	return false;
}

void FAcFixtureOwnLight::Show(bool bShown, USceneComponent& Mount, const FVector& RelativeCm,
	const UAcAssetLibrary* Assets, uint32 SetupId, uint32 LitTwinSetupId)
{
	AActor* Owner = Mount.GetOwner();
	if (bShown && !Light && Owner)
	{
		// Without a lit twin, the generated wall torch's light. A retail falloff reaches half as far
		// again (AcSetupLightService).
		const TArray<FAcLight>* Twin = Assets ? Assets->SetupLightDefs.Find(LitTwinSetupId) : nullptr;
		const bool bTwin = Twin && Twin->Num() > 0;
		Service = NewObject<UAcSetupLightService>(Owner);
		Light = NewObject<UPointLightComponent>(Owner);
		Owner->AddInstanceComponent(Light);
		Light->SetupAttachment(&Mount);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(RelativeCm);
		Light->ComponentTags.Add(OwnLightTag);
		Service->RegisterAuthoredLight(*Light, bTwin ? (*Twin)[0].Color : AcWallTorchFlameColor, /*bOutdoor*/ false,
			bTwin ? (*Twin)[0].FalloffM * 1.5f : 7.5f, SetupId);
		Light->RegisterComponent();
	}
	if (IsValid(Light)) { Light->SetVisibility(bShown); }
	if (Service) { Service->UpdateSpawnedLights(); }
}

bool FAcFixtureOwnLight::IsLit() const
{
	return IsValid(Light) && Light->IsVisible();
}

void FAcFixtureOwnLight::Retire()
{
	if (IsValid(Light)) { Light->DestroyComponent(); }
	Light = nullptr;
	if (Service) { Service->Reset(); }
	Service = nullptr;
}
