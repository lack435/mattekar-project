#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropPolicy.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcParticles.h"
#include "AcGlowSphere.h"
#include "AcLightingController.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "AcParticlePresentation.h"
#include "AcPrimitiveDataSlots.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshGeometry.h"

void UAcAuthoredPropComponent::SetAuthoredGlow(FName Parameter, float Value)
{
	for (UMaterialInstanceDynamic* Material : HeatMaterials)
	{
		if (Material) { Material->SetScalarParameterValue(Parameter, Value); }
	}
}

void UAcAuthoredPropComponent::UpdateFortFixture(bool bEnabled, bool bEffects)
{
	if (!AcAuthoredProp::IsFortFixture(AcAuthoredProp::Role(Identity))) { return; }
	if (!bEnabled)
	{
		ReplaceRetailFlames(false);
		if (Parts.Num() == 4) { Parts[3]->SetVisibility(false); }
		SetAuthoredGlow(TEXT("HeatEnabled"), 0.f);
		return;
	}
	// The native fixture owns indoor eligibility and lighting; its light's intensity carries the
	// exterior night schedule (#3010), so a lamp dark by day hides its flame and coals. The
	// remastered coal glow belongs to World Art (#10587); Effects gates only the authored flame
	// and retail flame suppression so Effects Original never draws double flames.
	bool bLit = false;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	for (const UPointLightComponent* Light : SourceLights)
	{
		bLit |= Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f;
	}
	// A server fort torch (the torch levers, whose light the server never lights) burns while retail's flame would, and
	// that flame, drawn only as native rows, gives way to the kit's as a placed one's program does (#4615).
	const UAcEffectsDomain* NativeFlames = FindNativeFlames();
	if (NativeFlames) { bLit |= NativeFlames->DrawsNativeRows(MirrorObjectId); }
	ReplaceRetailFlames(bEffects && NativeFlames && Parts.Num() == 4);
	if (Parts.Num() == 4) { Parts[3]->SetVisibility(bEffects && bLit); }
	SetAuthoredGlow(TEXT("HeatEnabled"), bLit ? 1.f : 0.f);
}

void UAcAuthoredPropComponent::UpdateLamp(bool bOnlyGlow)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::WallLantern) { return; }
	// Both Effects modes already have native fixture lighting. Follow that light (its
	// visibility, flicker and the exterior night schedule, #3010) without adding to it.
	// Retail's light point is the top of its lantern, which can sit inside an authored
	// ceiling (the general store's north wing, #3080), so the light comes from the flame.
	const UStaticMeshComponent* Flame = Parts.Num() == 5 ? Parts[4] : nullptr;
	float Intensity = 0.f;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	const FVector FlameCentre = Flame ? AcUtil::DrawnGeometryBox(*Flame).GetCenter() : FVector::ZeroVector;
	for (UPointLightComponent* Light : SourceLights)
	{
		if (Flame && !Light->GetComponentLocation().Equals(FlameCentre, 0.1))
		{
			NativeLightLocations.FindOrAdd(Light, Light->GetRelativeLocation());
			Light->SetWorldLocation(FlameCentre);
		}
		if (Light->IsVisible() && !Light->bHiddenInGame)
		{ Intensity = FMath::Max(Intensity, Light->Intensity); }
	}
	const float Glow = AcAuthoredProp::LampGlow(Intensity, UAcLightingController::GetGlowGain());
	// A full tick may have copied the source's data over the parts'.
	if (bOnlyGlow && Glow == LastLampGlow) { return; }
	LastLampGlow = Glow;
	for (UStaticMeshComponent* Part : Parts) { Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, Glow); }
}

// The street lamp's haze: retail's blue glow sprite, about as wide. It fades as the camera comes near, as the glow card
// stand-ins do, so it never fills the view.
static const FLinearColor LampHazeColour(.046f, .066f, .10f);
static constexpr float LampHazeRadiusCm = 60.f;

void UAcAuthoredPropComponent::UpdateLampHaze(bool bEnabled)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::ViamontianStreetLamp || (!bEnabled && !LampHaze)) { return; }
	const UPointLightComponent* Burning = nullptr;
	TInlineComponentArray<UPointLightComponent*> SourceLights(GetOwner());
	for (const UPointLightComponent* Light : SourceLights)
	{
		if (bEnabled && Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0.f) { Burning = Light; }
	}
	if (Burning && !LampHaze)
	{
		LampHaze = AcGlowSphere::Create(*GetOwner(), *Source);
		if (LampHaze) { LampHaze->RegisterComponent(); }
	}
	if (!LampHaze) { return; }
	LampHaze->SetVisibility(Burning != nullptr);
	if (!Burning) { return; }
	const FVector Centre = Burning->GetComponentLocation();
	LampHaze->SetWorldLocation(Centre);
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	const float Fade = bCamera ? FMath::SmoothStep(2.f * LampHazeRadiusCm, 5.f * LampHazeRadiusCm,
		static_cast<float>(FVector::Distance(Camera, Centre))) : 1.f;
	AcGlowSphere::SetShape(*LampHaze, LampHazeRadiusCm, LampHazeColour * Fade, 0.f);
}

void UAcAuthoredPropComponent::AddChandelierFlames(UStaticMeshComponent& Fuel)
{
	FlameCups = NewObject<UInstancedStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(FlameCups);
	FlameCups->SetupAttachment(&Fuel);
	FlameCups->SetMobility(EComponentMobility::Movable);
	FlameCups->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FlameCups->SetCanEverAffectNavigation(false);
	FlameCups->SetVisibility(false);
	FlameCups->RegisterComponent();
	for (const auto& Cup : AcFire::ChandelierCups)
	{
		FlameCups->AddInstance(FTransform(FVector(Cup[0], Cup[1], 0)), false);
	}
	UAcFireComponent::ReplaceFlame(*FlameCups, AcFire::Chandelier());
}

void UAcAuthoredPropComponent::UpdateFlames(bool bEnabled)
{
	// With the fire kit the cups burn in place of the retail flames (this chandelier's own
	// emitters, under its source), lit while they are and in view; the program keeps simulating
	// them, as it does for every replaced fixture flame. A chandelier whose flames come from
	// elsewhere (a building's own GfxObj) keeps the authored retail flame below.
	if (FlameCups)
	{
		bool bLit = false;
		bool bOwnFlames = false;
		FVector Camera = FVector::ZeroVector;
		bool bCamera = false;
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters)
		{
			if (!Source || !Emitter->IsAttachedTo(Source)) { continue; }
			if (!bOwnFlames) { bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera); }
			bOwnFlames = true;
			bLit |= Emitter->IsLit() && bCamera && !Emitter->IsBeyondViewDistance(Camera);
			Emitter->SetPresentationReplaced(bEnabled);
		}
		// A server chandelier (a housing decoration) draws its flames as native rows once the client's census owns
		// them: the cups follow those, and they give way to the cups (#4615).
		const UAcEffectsDomain* NativeFlames = FindNativeFlames();
		if (NativeFlames)
		{
			bOwnFlames = true;
			bLit |= NativeFlames->DrawsNativeRows(MirrorObjectId);
		}
		ReplaceRetailFlames(bEnabled && NativeFlames);
		FlameCups->SetVisibility(bEnabled && bLit);
		if (bOwnFlames) { return; }
	}
	if (!bEnabled)
	{
		for (const TWeakObjectPtr<UAcParticlePrimitive>& Particle : FlamePrimitives)
		{
			if (Particle.IsValid()) { Particle->SetPresentationMaterial(nullptr); }
		}
		FlamePrimitives.Reset();
		FlameMaterials.Reset();
		return;
	}
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::Chandelier) { return; }
	// Only this exact setup's own flame surface. No world scan, new emitters,
	// texture export, or mutation of the native shared particle materials.
	TInlineComponentArray<UAcParticlePrimitive*> Particles(GetOwner());
	for (UAcParticlePrimitive* Particle : Particles)
	{
		const UStaticMesh* Mesh = Particle->GetStaticMesh();
		const UMaterialInterface* Original = Particle->GetMaterial(0);
		if (!Mesh || !Original || Mesh->GetStaticMaterials().Num() != 1 ||
			Mesh->GetStaticMaterials()[0].MaterialSlotName != TEXT("surface_0x08000143")) { continue; }
		UTexture* Texture = nullptr;
		if (!Original->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), Texture) || !Texture) { continue; }
		UMaterialInstanceDynamic* Material = nullptr;
		for (UMaterialInstanceDynamic* Candidate : FlameMaterials)
		{
			if (Candidate->K2_GetTextureParameterValue(TEXT("BaseColor")) == Texture) { Material = Candidate; break; }
		}
		if (!Material)
		{
			UMaterialInterface* Base = AcTownDecorationAssets::Resolve<UMaterialInterface>(
				TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_ChandelierFlame.M_ChandelierFlame"));
			if (!Base) { return; }
			Material = UMaterialInstanceDynamic::Create(Base, this);
			Material->SetTextureParameterValue(TEXT("BaseColor"), Texture);
			FlameMaterials.Add(Material);
		}
		Particle->SetPresentationMaterial(Material);
		FlamePrimitives.AddUnique(Particle);
	}
	FlamePrimitives.RemoveAll([](const TWeakObjectPtr<UAcParticlePrimitive>& Particle) { return !Particle.IsValid(); });
}

void UAcAuthoredPropComponent::UpdateHeat(bool bEnabled, bool bEffects)
{
	if (AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::GharundimSmithFurnace ||
		AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::ShoForge)
	{
		UpdateSmithHeat(bEnabled);
		return;
	}
	const bool bForge = AcAuthoredProp::HasForgeHeat(AcAuthoredProp::Role(Identity));
	const bool bSalvaging = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::SalvagingForge;
	const bool bAlchemy = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::AlchemyForge;
	const bool bSwamp = AcAuthoredProp::Role(Identity) == AcAuthoredProp::ERole::SwampFireplace;
	if (!bForge && !AcAuthoredProp::IsHearth(AcAuthoredProp::Role(Identity))) { return; }
	SetAuthoredGlow(TEXT("HeatEnabled"), bEnabled ? (bSwamp ? .20f : 1.f) : 0.f);
	const auto* Controller = GetWorld()->GetFirstPlayerController();
	const auto* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	bEnabled &= Camera != nullptr && !GetOwner()->IsHidden();
	TArray<FTransform, TInlineAllocator<8>> Nearby;
	if (bEnabled)
	{
		const auto* Instances = Cast<UInstancedStaticMeshComponent>(Source);
		const int32 Count = Instances ? Instances->GetInstanceCount() : 1;
		for (int32 I = 0; I < Count && Nearby.Num() < 8; ++I)
		{
			FTransform Transform = Source->GetComponentTransform();
			if (Instances) { Instances->GetInstanceTransform(I, Transform, true); }
			if (FVector::DistSquared(Camera->GetCameraLocation(), Transform.GetLocation()) < 2500 * 2500)
			{ Nearby.Add(Transform); }
		}
	}
	// A hearth's own fire burns where its lights do, only near the camera: the swamp hearth's
	// while the game lights its own fire (whose drawing it replaces), a fireplace's smoulder
	// while the game lights none in it.
	// A fireplace burning its own program (0x02000BC8) burns its full fire while that program is lit, as the swamp hearth.
	const bool bOwnProgram = bSwamp || AcAuthoredProp::BurnsOwnHearthFire(Identity);
	bool bOwnFireLit = false;
	if (bOwnProgram)
	{
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (const UAcParticleComponent* Emitter : Emitters)
		{
			bOwnFireLit |= Emitter->IsAttachedTo(Source) && Emitter->IsLit();
		}
	}
	if (HearthFire)
	{
		const bool bShown = bEffects && !Nearby.IsEmpty() && (bOwnProgram ? bOwnFireLit : !IsFireplaceBurning());
		HearthFire->SetVisibility(bShown);
		if (AcAuthoredProp::BurnsOwnHearthFire(Identity)) { ReplaceRetailFlames(bShown); }
	}
	// The twin has no light of its own: the hearth's pair lights it only while its fire burns (#4589), the kit's fire
	// drawn or not.
	if (AcAuthoredProp::BurnsOwnHearthFire(Identity) && !bOwnFireLit) { Nearby.Reset(); }
	// The lights stand in the kit's frame, as its parts and fire do: a twin's part frame (RestingMount).
	const FTransform Mount = PartMount();
	while (Lights.Num() > Nearby.Num() * 2)
	{
		Lights.Last()->DestroyComponent();
		Lights.Pop();
	}
	for (int32 I = 0; I < Nearby.Num() * 2; ++I)
	{
		const bool bSpill = (I % 2) != 0;
		if (!Lights.IsValidIndex(I))
		{
			auto* Light = NewObject<UPointLightComponent>(GetOwner());
			GetOwner()->AddInstanceComponent(Light);
			Light->SetupAttachment(Source);
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetLightColor(bSwamp ? FLinearColor(1.f, .12f, .008f) : bAlchemy ? FLinearColor(.12f, 1.f, .28f) :
				bForge ? FLinearColor(1.f, .22f, .045f) : FLinearColor(1.f, .24f, .055f));
			Light->SetIntensityUnits(ELightUnits::Lumens);
			Light->SetAttenuationRadius(bSwamp ? (bSpill ? 480.f : 290.f) : bForge ? (bSpill ? 300.f : 190.f) : (bSpill ? 900.f : 400.f));
			Light->SetSourceRadius(bForge ? (bSpill ? 30.f : 18.f) : (bSpill ? 85.f : 24.f));
			Light->SetCastShadows(true);
			Light->bAffectTranslucentLighting = false;
			Light->ComponentTags.Add(bForge ? TEXT("MattekarForgeLight") : TEXT("MattekarHearthLight"));
			Light->RegisterComponent();
			Lights.Add(Light);
		}
		const double Time = GetWorld()->GetTimeSeconds() + Phase + I / 2 * 17.3;
		const double Flicker = AcAuthoredProp::Flicker(Time);
		const double Shimmer = 1 + .035 * FMath::Sin(Time * 1.7) + .025 * FMath::Sin(Time * 2.8);
		// An open salvaging crucible throws more heat over its lip than the enclosed oven.
		Lights[I]->SetIntensity(static_cast<float>(bSwamp ? (bSpill ? 1700 : 1300) * Flicker : bAlchemy ? (bSpill ? 400 : 240) * Shimmer :
			bSalvaging ? (bSpill ? 900 : 480) * Shimmer :
			bForge ? (bSpill ? 360 : 160) * Shimmer :
			(bSpill ? 2200 * (.5 + .5 * Flicker) : 1600 * Flicker)));
		const FVector Local = bSwamp ? (bSpill ? FVector(1, 12, -88) : FVector(1, -35, -103)) :
			(bSalvaging || bAlchemy) ? (bSpill ? FVector(0, -63, 190) : FVector(0, 0, 177)) :
			bForge ? (bSpill ? FVector(0, -158, 135) : FVector(0, -115, 143)) :
			(bSpill ? FVector(-130, 0, -65) : FVector(-43, 0, -98));
		Lights[I]->SetWorldLocation(Nearby[I / 2].TransformPosition(Mount.TransformPosition(Local)));
	}
}

void UAcAuthoredPropComponent::ApplyLightProfile(bool bEnabled)
{
	if (!bEnabled)
	{
		for (const TPair<TWeakObjectPtr<UPointLightComponent>, FRotator>& Profiled : ProfiledLights)
		{
			if (UPointLightComponent* Light = Profiled.Key.Get())
			{
				Light->SetIESTexture(nullptr);
				Light->SetRelativeRotation(Profiled.Value);
			}
		}
		ProfiledLights.Reset();
		return;
	}
	if (Parts.IsEmpty()) { return; }
	if (!LightProfile)
	{
		const FString ProfilePath = AcAuthoredPropCatalog::LightProfilePath(AcAuthoredProp::Role(Identity));
		LightProfile = ProfilePath.IsEmpty() ? nullptr : AcTownDecorationAssets::Resolve<UTextureLightProfile>(ProfilePath);
		if (!LightProfile) { return; }
	}
	TInlineComponentArray<UPointLightComponent*> OwnerLights(GetOwner());
	for (UPointLightComponent* Light : OwnerLights)
	{
		if (ProfiledLights.Contains(Light)) { continue; }
		ProfiledLights.Add(Light, Light->GetRelativeRotation());
		// The profile's zero is along the light, so the light looks straight down its lamp and turns with it.
		Light->SetWorldRotation(Parts[0]->GetComponentQuat() * FRotator(-90.0, 0.0, 0.0).Quaternion());
		Light->SetIESTexture(LightProfile);
	}
}

void UAcAuthoredPropComponent::UpdateHangingLantern(bool bEnabled)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::GharundimHangingLantern) { return; }
	// Retail supplies glowing panes but no setup light. The shared service owns exposure,
	// flicker, radius and intensity policy; this overlay owns only its lifetime and visibility.
	if (bEnabled && Lights.IsEmpty() && Source)
	{
		HangingLanternService = NewObject<UAcSetupLightService>(this);
		UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Light);
		Light->SetupAttachment(Source);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(FVector(0, 0, 20));
		Light->SetVisibility(false);
		Light->ComponentTags.Add(TEXT("MattekarGharundimHangingLantern"));
		// Retail hangs some outside (#3768): those take the outdoor policy.
		HangingLanternService->RegisterAuthoredLight(*Light, FLinearColor(1.f, .76f, .45f),
			UAcSetupLightService::IsOutdoorPlacement(*GetOwner()));
		Light->RegisterComponent();
		Lights.Add(Light);
	}
	for (UPointLightComponent* Light : Lights) { Light->SetVisibility(bEnabled); }
	if (HangingLanternService) { HangingLanternService->UpdateSpawnedLights(); }
	const float Intensity = bEnabled && !Lights.IsEmpty() ? Lights[0]->Intensity : 0.f;
	const float Glow = .25f * AcAuthoredProp::LampGlow(Intensity, UAcLightingController::GetGlowGain());
	for (UStaticMeshComponent* Part : Parts) { Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, Glow); }
}
