#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcParticlePresentation.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

void UAcAuthoredPropComponent::UpdateStandingLantern(bool bEnabled, bool bEffects)
{
	if (!bEnabled)
	{
		if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::StandingLantern)
		{
			if (Parts.Num() == 3) { Parts[2]->SetVisibility(false); }
			SetAuthoredGlow(TEXT("FixtureLit"), 0.f);
		}
		for (const auto& Entry : StandingLights)
		{
			if (UPointLightComponent* Light = Entry.Key.Get())
			{
				const FStandingLight& Original = Entry.Value;
				Light->SetLightFunctionMaterial(Original.Filter.Get());
			}
		}
		StandingLights.Reset();
	}
	if (!bEnabled || !bEffects)
	{
		for (const auto& Particle : StandingFlames)
		{
			if (Particle.IsValid()) { Particle->SetPresentationMaterial(nullptr); }
		}
		StandingFlames.Reset();
	}
	if (!bEnabled || AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::StandingLantern) { return; }
	const FString Root = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/");
	UMaterialInterface* Filter = AcTownDecorationAssets::Resolve<UMaterialInterface>(Root + TEXT("M_OutputFilter"));
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(Root + TEXT("M_NativeHidden"));
	bool bLit = false;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	for (UPointLightComponent* Light : SourceLights)
	{
		FStandingLight* Original = StandingLights.Find(Light);
		if (!Original)
		{
			Original = &StandingLights.Add(Light);
			Original->Filter.Reset(Light->LightFunctionMaterial);
		}
		// The setup service retains intensity, flicker and the exterior night schedule.
		// A light function attenuates its output without racing that writer. The filter belongs
		// to the bounded interior throw; a street lantern keeps the outdoor policy (#3765).
		UMaterialInterface* LightFilter = UAcSetupLightService::IsOutdoorPlacement(*GetOwner()) ? Original->Filter.Get() : Filter;
		if (Light->LightFunctionMaterial != LightFilter) { Light->SetLightFunctionMaterial(LightFilter); }
		bLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
	}
	// Authored glass glow belongs to the remastered model (#10587); Effects gates only the
	// authored flame and retail flame suppression so Effects Original never draws double flames.
	if (Parts.Num() == 3) { Parts[2]->SetVisibility(bEffects && bLit); }
	SetAuthoredGlow(TEXT("FixtureLit"), bLit ? 1.f : 0.f);
	if (bEffects && Hidden)
	{
		TInlineComponentArray<UAcParticlePrimitive*> Particles(GetOwner());
		for (UAcParticlePrimitive* Particle : Particles)
		{
			Particle->SetPresentationMaterial(Hidden);
			StandingFlames.AddUnique(Particle);
		}
	}
	StandingFlames.RemoveAll([](const auto& Particle) { return !Particle.IsValid(); });
}
