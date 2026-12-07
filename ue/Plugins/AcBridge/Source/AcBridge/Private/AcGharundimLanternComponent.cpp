#include "AcGharundimLanternComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeReaderTypes.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcGharundimTerraceInterior.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static const FVector LanternMountOffset(0, -25, 0);
static const FVector LanternLightOffset(0, 3.1918, 0);
static constexpr uint32 LanternSetupId = 0x02000372;

static FString LanternAsset(const TCHAR* Name)
{
	return FString(AcGharundimTerraceInterior::AssetRoot) + Name;
}

UAcGharundimLanternComponent::UAcGharundimLanternComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

void UAcGharundimLanternComponent::Attach(UAcStaticParticleComponent& Program)
{
	AActor* Actor = Program.GetOwner();
	if (Program.GetSetupId() != LanternSetupId || !Actor || Actor->FindComponentByClass<UAcGharundimLanternComponent>()) { return; }
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh) { return; }
	UAcGharundimLanternComponent* Component = NewObject<UAcGharundimLanternComponent>(Actor);
	Component->Source = &Program;
	Component->NativeMesh = Mesh;
	Component->NativeLight = Actor->FindComponentByClass<UPointLightComponent>();
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcGharundimLanternComponent::IsServerLamp(const AcObject& Object)
{
	// The Gharu'ndim Lamp (wcid 25764, "lampwallgha"), a housing wall decoration Jordan's Apprentice Craftsman sells,
	// on the terrace's own retail lantern. No other weenie draws this setup.
	return !(Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) && Object.weenie_class_id == 25764 &&
		Object.setup_id == LanternSetupId;
}

void UAcGharundimLanternComponent::ReconcileMirror(UStaticMeshComponent& Mesh, const AcObject& Object, bool bResting,
	const UAcAssetLibrary* Assets)
{
	AActor* Actor = Mesh.GetOwner();
	if (!Actor) { return; }
	// A held or pending lamp keeps its retail model, as a placed prop's does (CanPresentAuthoredFixture).
	const bool bWanted = bResting && Actor->GetRootComponent() == &Mesh && IsServerLamp(Object);
	UAcGharundimLanternComponent* Lamp = Actor->FindComponentByClass<UAcGharundimLanternComponent>();
	if (Lamp && (!bWanted || Lamp->Source || Lamp->NativeMesh.Get() != &Mesh || Lamp->ObjectId != Object.object_id))
	{
		Lamp->DestroyComponent();
		Lamp = nullptr;
	}
	if (!bWanted) { return; }
	if (!Lamp)
	{
		Lamp = NewObject<UAcGharundimLanternComponent>(Actor);
		Lamp->ObjectId = Object.object_id;
		Lamp->NativeMesh = &Mesh;
		Lamp->MirrorAssets = Assets;
		Actor->AddInstanceComponent(Lamp);
		Lamp->RegisterComponent();
	}
	Lamp->CellId = Object.cell_id;
}

const UAcAssetLibrary* UAcGharundimLanternComponent::GetAssets() const
{
	return IsValid(Source) ? Source->Assets.Get() : MirrorAssets.Get();
}

bool UAcGharundimLanternComponent::Prepare()
{
	UStaticMesh* HousingMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(LanternAsset(TEXT("SM_WallLantern")));
	UStaticMesh* FlameMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(LanternAsset(TEXT("SM_BlueFlame")));
	if (!HousingMesh || !FlameMesh || !NativeMesh.IsValid() || !NativeLight.IsValid()) { return false; }
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(NativeMesh.Get());
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetRelativeLocation(LanternMountOffset);
		Part->SetStaticMesh(Index == 0 ? HousingMesh : FlameMesh);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		AcUtil::OptOutOfCameraCollision(*Part);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCastShadow(Index == 0 && NativeMesh->CastShadow);
		AcDungeonAmbientChannels::SelectProp(*Part);
		Part->SetVisibility(false);
		Part->ComponentTags.Add(TEXT("GharundimTerraceLantern"));
		Part->RegisterComponent();
		if (Index == 0) { Housing = Part; }
		else { Flame = Part; }
	}
	NearLight = NewObject<UPointLightComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(NearLight);
	NearLight->SetupAttachment(NativeLight.Get());
	NearLight->SetMobility(EComponentMobility::Movable);
	NearLight->SetIntensityUnits(ELightUnits::Unitless);
	NearLight->SetUseInverseSquaredFalloff(false);
	NearLight->SetLightFalloffExponent(2);
	NearLight->SetAttenuationRadius(90);
	NearLight->SetSourceRadius(3);
	NearLight->SetLightColor(FLinearColor(.10f, .30f, 1));
	NearLight->SetCastShadows(true);
	NearLight->SetIndirectLightingIntensity(0);
	NearLight->SetVolumetricScatteringIntensity(0);
	NearLight->SetLightingChannels(NativeLight->LightingChannels.bChannel0, NativeLight->LightingChannels.bChannel1,
		NativeLight->LightingChannels.bChannel2);
	NearLight->SetVisibility(false);
	NearLight->RegisterComponent();
	return true;
}

void UAcGharundimLanternComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (ObjectId && !NativeLight.IsValid() && !Housing)
	{
		// A server lamp's setup light attaches once the client activates it; until then it stays retail. A light
		// lost after that takes the housing with it, and the mirror fits a fresh one (ReconcileMirror).
		NativeLight = GetOwner()->FindComponentByClass<UPointLightComponent>();
		if (!NativeLight.IsValid()) { return; }
	}
	if ((!ObjectId && !IsValid(Source)) || !NativeMesh.IsValid() || !NativeLight.IsValid()) { DestroyComponent(); return; }
	const UAcAssetLibrary* Assets = GetAssets();
	const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	// The housing moves the bowl 25 cm toward the wall and retail's flame with it. A server lamp's flame is the
	// client's native rows, which stay where the client draws them, so under Classic Effects it keeps retail whole.
	const bool bWanted = bWorld && (IsValid(Source) || bEffects);
	if (bWanted && !Housing)
	{
		// Nothing streams a house's decorations in, so the lamp loads its own (the terrace already has them).
		if (!PresentationLoad.IsRequested())
		{
			PresentationLoad.Request({AcTownDecorationAssets::ObjectPath(LanternAsset(TEXT("SM_WallLantern"))),
				AcTownDecorationAssets::ObjectPath(LanternAsset(TEXT("SM_BlueFlame")))});
		}
		if (PresentationLoad.IsComplete()) { Prepare(); }
	}
	Present(bWanted && Housing && Flame && NearLight, bEffects);
}

void UAcGharundimLanternComponent::Present(bool bEnabled, bool bEffects)
{
	UStaticMeshComponent* Mesh = NativeMesh.Get();
	UPointLightComponent* Light = NativeLight.Get();
	if (!Mesh || !Light) { return; }
	if (bEnabled && !bApplied)
	{
		bOriginalHidden = Mesh->bHiddenInGame;
		OriginalLightLocation = Light->GetRelativeLocation();
		OriginalLightColor = Light->GetLightColor();
		const float Luminance = OriginalLightColor.R * .2126f + OriginalLightColor.G * .7152f + OriginalLightColor.B * .0722f;
		TonedLightColor = OriginalLightColor * .15f + FLinearColor(Luminance, Luminance, Luminance) * .85f;
		Mesh->SetHiddenInGame(true);
		const FVector Delta = Mesh->GetComponentTransform().TransformVectorNoScale(LanternLightOffset);
		Light->AddWorldOffset(Delta);
		Light->SetLightColor(TonedLightColor);
		bApplied = true;
	}
	else if (!bEnabled && bApplied) { Restore(); }
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	const auto IsFlameDrawn = [bCamera, &Camera](const UAcParticleComponent& Emitter)
	{
		return Emitter.IsLit() && bCamera && !Emitter.IsBeyondViewDistance(Camera);
	};
	bool bFlame = false;
	bool bCellEligible = false;
	if (IsValid(Source))
	{
		for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Source->Emitters)
		{
			UAcParticleComponent* Emitter = Entry.Value.Component;
			if (!IsValid(Emitter)) { continue; }
			if (bEnabled && !EmitterLocations.Contains(Emitter))
			{
				EmitterLocations.Add(Emitter, Emitter->GetRelativeLocation());
				Emitter->AddWorldOffset(Mesh->GetComponentTransform().TransformVectorNoScale(LanternMountOffset));
			}
			Emitter->SetPresentationReplaced(bEnabled && bEffects);
			bFlame |= IsFlameDrawn(*Emitter);
		}
		bCellEligible = Source->IsCellEligible();
	}
	else
	{
		// A server lamp: the mirror's own emitters until the client's census owns them, then its native rows only.
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (const UAcParticleComponent* Emitter : Emitters) { bFlame |= IsFlameDrawn(*Emitter); }
		const UAcEffectsDomain* Effects = UAcEffectsDomain::Find(*this);
		bFlame |= Effects && Effects->DrawsNativeRows(ObjectId);
		bCellEligible = Effects && Effects->IsParticleCellEligible(CellId);
	}
	Show(bEnabled, bEffects, bCellEligible, bFlame);
}

void UAcGharundimLanternComponent::Show(bool bEnabled, bool bEffects, bool bCellEligible, bool bFlame)
{
	UStaticMeshComponent* Mesh = NativeMesh.Get();
	UPointLightComponent* Light = NativeLight.Get();
	if (!Mesh || !Light) { return; }
	const bool bDraw = bEnabled && !bOriginalHidden && Mesh->GetVisibleFlag() && !GetOwner()->IsHidden() && bCellEligible;
	if (ObjectId)
	{
		// A server lamp hands retail's flame over only while its housing draws in its place: a hidden (NODRAW) or
		// ineligible lamp leaves both to the client's own drawing.
		const bool bReplaced = bDraw && bEffects;
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters) { Emitter->SetPresentationReplaced(bReplaced); }
		AcRetailFlame::SetPresenting(*this, bReplaced);
	}
	const bool bLit = Light->IsVisible() && !Light->bHiddenInGame && Light->Intensity > 0;
	if (Housing) { Housing->SetVisibility(bDraw); }
	// Retail burns a server lamp's flame whether or not the server lit its light.
	if (Flame) { Flame->SetVisibility(bDraw && bEffects && bFlame && (bLit || ObjectId)); }
	if (NearLight)
	{
		NearLight->SetVisibility(bDraw && bLit);
		const float Intensity = Light->Intensity * .75f;
		if (!FMath::IsNearlyEqual(NearLight->Intensity, Intensity)) { NearLight->SetIntensity(Intensity); }
	}
}

void UAcGharundimLanternComponent::Restore()
{
	if (NativeMesh.IsValid() && bApplied) { NativeMesh->SetHiddenInGame(bOriginalHidden); }
	if (UPointLightComponent* Light = NativeLight.Get(); Light && bApplied)
	{
		Light->SetRelativeLocation(OriginalLightLocation);
		Light->SetLightColor(OriginalLightColor);
	}
	for (const TPair<TWeakObjectPtr<UAcParticleComponent>, FVector>& Entry : EmitterLocations)
	{
		if (UAcParticleComponent* Emitter = Entry.Key.Get()) { Emitter->SetRelativeLocation(Entry.Value); }
	}
	EmitterLocations.Reset();
	if (IsValid(Source))
	{
		for (const TPair<uint32, FAcStaticParticleEmitter>& Entry : Source->Emitters)
		{
			if (IsValid(Entry.Value.Component)) { Entry.Value.Component->SetPresentationReplaced(false); }
		}
	}
	else if (ObjectId && GetOwner())
	{
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters) { Emitter->SetPresentationReplaced(false); }
		AcRetailFlame::SetPresenting(*this, false);
	}
	bApplied = false;
}

void UAcGharundimLanternComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Restore();
	if (Housing) { Housing->DestroyComponent(); }
	if (Flame) { Flame->DestroyComponent(); }
	if (NearLight) { NearLight->DestroyComponent(); }
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
