#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcRetailFlame.h"
#include "AcPropFireProfiles.h"
#include "AcParticles.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

/** Each placement the source draws, in its own frame: every instance of instanced scenery, else the source itself. */
static TArray<FTransform> SourcePlacements(const UMeshComponent& Source)
{
	TArray<FTransform> Placements;
	if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(&Source))
	{
		for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
		{
			FTransform Placement;
			Instances->GetInstanceTransform(Index, Placement, false);
			Placements.Add(Placement);
		}
	}
	else { Placements.Add(FTransform::Identity); }
	return Placements;
}

void UAcAuthoredPropComponent::AttachFires(TConstArrayView<FTransform> Seats, const AcFire::FProfile& Profile)
{
	if (!Fires.IsEmpty() || !Source) { return; }
	// Instanced scenery carries one set of fires per placement it holds.
	for (const FTransform& Placement : SourcePlacements(*Source))
	{
		for (const FTransform& Seat : Seats)
		{
			if (UAcFireComponent* Fire = UAcFireComponent::Attach(*Source, Seat * Placement, Profile))
			{
				Fires.Add(Fire);
			}
		}
	}
}

void UAcAuthoredPropComponent::AttachFireLights(const AcFire::FPropFireLight& Light, const FTransform& Mount)
{
	if (!FireLights.IsEmpty() || !Source) { return; }
	for (const FTransform& Placement : SourcePlacements(*Source))
	{
		UPointLightComponent* FireLight = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(FireLight);
		FireLight->SetupAttachment(Source);
		FireLight->SetMobility(EComponentMobility::Movable);
		FireLight->SetRelativeLocation((Mount * Placement).TransformPosition(Light.Location));
		FireLight->SetLightColor(Light.Colour);
		FireLight->SetIntensityUnits(ELightUnits::Lumens);
		FireLight->SetIntensity(0.f);
		FireLight->SetAttenuationRadius(Light.RadiusCm);
		// A small source: the fixture's openings (the stove's window bars) throw crisp shadows.
		FireLight->SetSourceRadius(4.f);
		FireLight->SetCastShadows(true);
		FireLight->bAffectTranslucentLighting = false;
		FireLight->SetVisibility(false);
		FireLight->ComponentTags.Add(TEXT("MattekarPropFireLight"));
		FireLight->RegisterComponent();
		FireLights.Add(FireLight);
	}
}

void UAcAuthoredPropComponent::UpdateFireLights(bool bBurning, const AcFire::FPropFireLight& Light)
{
	// Restore runs this from OnComponentDestroyed too, when the world may already be gone.
	const UWorld* World = GetWorld();
	bBurning &= World != nullptr;
	const double Time = World ? World->GetTimeSeconds() + Phase : 0.;
	for (int32 Index = 0; Index < FireLights.Num(); ++Index)
	{
		UPointLightComponent* FireLight = FireLights[Index];
		if (!IsValid(FireLight)) { continue; }
		if (FireLight->IsVisible() != bBurning) { FireLight->SetVisibility(bBurning); }
		if (bBurning)
		{
			FireLight->SetIntensity(Light.Lumens * static_cast<float>(AcAuthoredProp::Flicker(Time + Index * 17.3)));
		}
	}
}

void UAcAuthoredPropComponent::LightFires(bool bBurning, UPointLightComponent* PulseLight)
{
	for (UAcFireComponent* Fire : Fires)
	{
		if (!IsValid(Fire)) { continue; }
		Fire->SetPulseLight(PulseLight);
		if (Fire->IsLit() != bBurning) { Fire->SetLit(bBurning); }
	}
}

void UAcAuthoredPropComponent::ShowDarkLights(bool bShow, TConstArrayView<UPointLightComponent*> SourceLights)
{
	if (bShow)
	{
		for (UPointLightComponent* Light : SourceLights)
		{
			if (!Light->IsVisible())
			{
				Light->SetVisibility(true);
				ShownDarkLights.AddUnique(Light);
			}
		}
		return;
	}
	// Back to the server's latest state for each: the mirror tags a light the server lit meanwhile (ServerLitTag).
	for (const TWeakObjectPtr<UPointLightComponent>& Weak : ShownDarkLights)
	{
		if (UPointLightComponent* Light = Weak.Get())
		{
			Light->SetVisibility(Light->ComponentHasTag(AcFixtureLight::ServerLitTag));
		}
	}
	ShownDarkLights.Reset();
}

const UAcEffectsDomain* UAcAuthoredPropComponent::FindNativeFlames() const
{
	const UAcEffectsDomain* Effects = MirrorObjectId ? UAcEffectsDomain::Find(*this) : nullptr;
	return Effects && Effects->GetNativeParticles().Owns(MirrorObjectId) ? Effects : nullptr;
}

void UAcAuthoredPropComponent::ReplaceRetailFlames(bool bReplaced)
{
	// A server object's flame is drawn from its live emitters' native rows (#4586, #4615).
	AcRetailFlame::SetPresenting(*this, bReplaced);
	if (bReplaced)
	{
		// Every emitter on the owner, wherever its program came from: a cell or landblock static's, a bare part's
		// borrowed one (AcAuthoredProp::EffectsSetup), or a server object's. A program can start after the prop.
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters)
		{
			Emitter->SetPresentationReplaced(true);
			ReplacedEmitters.AddUnique(Emitter);
		}
		ReplacedEmitters.RemoveAll([](const TWeakObjectPtr<UAcParticleComponent>& Emitter) { return !Emitter.IsValid(); });
		return;
	}
	for (const TWeakObjectPtr<UAcParticleComponent>& Weak : ReplacedEmitters)
	{
		if (UAcParticleComponent* Emitter = Weak.Get()) { Emitter->SetPresentationReplaced(false); }
	}
	ReplacedEmitters.Reset();
}

void UAcAuthoredPropComponent::UpdatePropFire(bool bEnabled)
{
	const AcFire::FPropFire PropFire = AcFire::FindPropFire(AcAuthoredProp::Role(Identity));
	if (!PropFire.Profile)
	{
		return;
	}
	// The fire follows the native light, which carries the exterior night schedule (#3010): lit, it burns
	// (#3668, #4423). The light stays the native one; the setup service styles it where FindLightLook says.
	bool bLit = false;
	UPointLightComponent* FireLight = nullptr;
	if (PropFire.OwnLight)
	{
		// A fixture with no native light (the wood stove) burns whenever Effects are Remastered, as its retail program
		// does, and casts its own firelight, which its flames pulse with.
		bLit = true;
	}
	else
	{
		TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
		// A flame retail burns whether or not its light is on (the lever candle's server switches never light theirs):
		// while the kit's flame burns, a light the server left dark shines with it, so the flame lights its wall as its
		// placed twins' do; under Classic it goes dark again, as retail's.
		if (PropFire.bBurnsUnlit) { ShowDarkLights(bEnabled, SourceLights); }
		for (UPointLightComponent* Light : SourceLights)
		{
			bLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
			if (!FireLight) { FireLight = Light; }
		}
		bLit |= PropFire.bBurnsUnlit;
		// A server object's flame burns while retail's would, its light lit or not (#4615).
		if (const UAcEffectsDomain* Effects = FindNativeFlames()) { bLit |= Effects->DrawsNativeRows(MirrorObjectId); }
		// A game fire set on a bowl lights it too (#4898): retail's flame there is that fire, and its sprite gives way to
		// the kit's (UAcFireplaceFireComponent, SetFireplaceBurning). Each bowl's kit fire burns while any of them does.
		bLit |= IsFireplaceBurning();
	}
	const bool bBurning = bEnabled && bLit;
	if (bBurning && PropFire.OwnLight)
	{
		AttachFireLights(*PropFire.OwnLight, PartMount());
		FireLight = FireLights.IsEmpty() ? nullptr : FireLights[0].Get();
	}
	if (PropFire.OwnLight) { UpdateFireLights(bBurning, *PropFire.OwnLight); }
	if (bBurning && Fires.IsEmpty())
	{
		// A magic flame burns in its light's colour, clean (the magical stone braziers', #3855).
		const AcFire::FProfile Profile = PropFire.bMagical && FireLight ?
			AcFire::Tinted(*PropFire.Profile, FireLight->GetLightColor()) : *PropFire.Profile;
		// The seats stand in the authored parts' frame: PartMount carries a twin's or a bare part's mount and the
		// tall brazier's 1.37x.
		const FTransform Mount = PartMount();
		TArray<FTransform> Seats;
		for (const FVector& Seat : PropFire.Seats) { Seats.Add(FTransform(Seat) * Mount); }
		AttachFires(Seats, Profile);
	}
	LightFires(bBurning, FireLight);
	// Retail's flame gives way while the kit can draw its fire; without the kit's assets it stays whole. Its
	// program keeps simulating, so Classic picks it up mid-cycle.
	ReplaceRetailFlames(bEnabled && !Fires.IsEmpty());
}
