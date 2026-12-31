#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcParticlePresentation.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

void UAcAuthoredPropComponent::UpdateStoneBrazier(bool bEnabled, bool bEffects)
{
	if (!bEnabled)
	{
		if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::StoneBrazier)
		{
			for (int32 Index = 2; Index < Parts.Num(); ++Index) { Parts[Index]->SetVisibility(false); }
			SetAuthoredGlow(TEXT("FixtureLit"), 0.f);
		}
		for (const TPair<TWeakObjectPtr<UPointLightComponent>, FVector>& Original : BrazierLightLocations)
		{
			if (UPointLightComponent* Light = Original.Key.Get())
			{
				Light->SetRelativeLocation(Original.Value);
			}
		}
		BrazierLightLocations.Reset();
	}
	if (!bEnabled || !bEffects)
	{
		for (const TWeakObjectPtr<UAcParticlePrimitive>& Particle : BrazierParticles)
		{
			if (Particle.IsValid()) { Particle->SetPresentationMaterial(nullptr); }
		}
		BrazierParticles.Reset();
		for (UAcFireComponent* Fire : Fires) { if (IsValid(Fire)) { Fire->SetLit(false); } }
	}
	if (!bEnabled || AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::StoneBrazier) { return; }
	bool bLit = false;
	UPointLightComponent* FireLight = nullptr;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	for (UPointLightComponent* Light : SourceLights)
	{
		BrazierLightLocations.FindOrAdd(Light, Light->GetRelativeLocation());
		// Only position changes. The setup service retains activation, intensity,
		// range, color and flicker. Stone braziers burn around the clock outdoors (#4044).
		const FVector Position = Source->GetComponentTransform().TransformPosition(FVector(0, 0, 260));
		if (!Light->GetComponentLocation().Equals(Position, .01)) { Light->SetWorldLocation(Position); }
		bLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
		if (!FireLight) { FireLight = Light; }
	}
	// A game fire set in the bowl lights it too (#3668): the bare setup 0x02000104 has no light of its
	// own, and its fire is that one (UAcFireplaceFireComponent, SetFireplaceBurning).
	bLit |= IsFireplaceBurning();
	// Authored embers and coal glow belong to the remastered model (#10587); Effects gates only
	// the kit fire and retail particle suppression so Effects Original never draws double flames.
	const bool bFireVisible = bEffects && bLit;
	const bool bMagic = AcAuthoredProp::IsMagicalStoneBrazier(Identity);
	const bool bEmbersVisible = bLit && !bMagic;
	for (int32 Index = 2; Index < Parts.Num(); ++Index)
	{
		Parts[Index]->SetVisibility(bEmbersVisible);
	}
	// The kit supplies tinted embers; the saved orange coals stay cold under magical fire.
	SetAuthoredGlow(TEXT("FixtureLit"), bEmbersVisible ? 1.f : 0.f);
	// The fire kit draws the flame, embers, crackle and smoke; this fixture only says when it
	// burns. Instanced scenery carries one fire per brazier it places.
	if (Fires.IsEmpty() && bFireVisible)
	{
		const AcFire::FProfile Profile = bMagic && FireLight ?
			AcFire::Tinted(AcFire::StoneBrazier(), FireLight->GetLightColor()) : AcFire::StoneBrazier();
		const FTransform Seat[] = {FTransform::Identity};
		AttachFires(Seat, Profile);
	}
	LightFires(bFireVisible, FireLight);
	if (bEffects)
	{
		UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(
			TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/M_NativeHidden"));
		TInlineComponentArray<UAcParticlePrimitive*> Particles(GetOwner());
		for (UAcParticlePrimitive* Particle : Particles)
		{
			Particle->SetPresentationMaterial(Hidden);
			BrazierParticles.AddUnique(Particle);
		}
	}
	BrazierParticles.RemoveAll([](const TWeakObjectPtr<UAcParticlePrimitive>& Particle) { return !Particle.IsValid(); });
}
