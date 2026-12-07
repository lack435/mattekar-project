#include "AcCupSconceComponent.h"

#include "AcAssetLibrary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamer.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static const FString CupPath = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_cup_sconce_sconce");
// The orange sconce with a light of its own; 0x02001777 is the same sconce without one.
static constexpr uint32 LitTwinSetupId = 0x020001F6;

UAcCupSconceComponent::UAcCupSconceComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

bool UAcCupSconceComponent::IsMagicFlame(uint32 SetupId)
{
	switch (SetupId)
	{
	case 0x020005C0: case 0x020005C1: case 0x020005C2: case 0x020005C3: case 0x02001A7D: return true;
	default: return false;
	}
}

void UAcCupSconceComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	// Every setup on the sconce model with a flame: orange (and the unlit 1777), green (05C0, 05C3),
	// blue (05C1, 05C2) and purple (1A7D).
	static const TSet<uint32> Sconces{0x02001777, 0x020001F6, 0x020001F7, 0x020001F8, 0x0200031C,
		0x020005C0, 0x020005C1, 0x020005C2, 0x020005C3, 0x02001A7D};
	if (!Sconces.Contains(SetupId)) { return; }
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	if (UAcCupSconceComponent* Existing = Actor->FindComponentByClass<UAcCupSconceComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh) { return; }
	UAcCupSconceComponent* Component = NewObject<UAcCupSconceComponent>(Actor);
	Component->Source = &Program;
	Component->SourceMesh = Mesh;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcCupSconceComponent::LoadPresentation()
{
	UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(CupPath);
	if (!Shape || !SourceMesh.IsValid()) { return false; }
	Cup = NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Cup);
	// The payload stands in the setup's own frame.
	Cup->SetupAttachment(SourceMesh.Get());
	Cup->SetMobility(EComponentMobility::Movable);
	Cup->SetStaticMesh(Shape);
	// The drawn cup stops the camera (#2804); retail gives the sconce no collision.
	AcUtil::PrepareCameraBody(*Cup);
	Cup->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Cup->SetGenerateOverlapEvents(false);
	Cup->SetCanEverAffectNavigation(false);
	// A small housing must not swallow the light over it.
	Cup->SetCastShadow(false);
	Cup->ComponentTags.Add(TEXT("MattekarLampGlow"));
	// The remastered cup takes the props' dungeon ambient, not the retail shells' (#3873).
	AcDungeonAmbientChannels::SelectProp(*Cup);
	Cup->SetVisibility(false);
	Cup->RegisterComponent();
	{
		Flame = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Flame);
		Flame->SetupAttachment(SourceMesh.Get());
		Flame->SetMobility(EComponentMobility::Movable);
		Flame->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Flame->SetCanEverAffectNavigation(false);
		AcUtil::OptOutOfCameraCollision(*Flame);
		Flame->SetVisibility(false);
		Flame->RegisterComponent();
		// The kit's fire burns in the bowl while this owner shows it; a magic flame (#3855) in its own
		// light's colour, as retail's sprite was.
		const UAcAssetLibrary* Assets = Source->Assets.Get();
		const TArray<FAcLight>* Lights = Assets ? Assets->SetupLightDefs.Find(Source->GetSetupId()) : nullptr;
		const bool bMagic = IsMagicFlame(Source->GetSetupId()) && Lights && Lights->Num() > 0;
		UAcFireComponent::ReplaceFlame(*Flame, bMagic ? AcFire::Tinted(AcFire::CupSconce(), (*Lights)[0].Color) : AcFire::CupSconce());
	}
	// A sconce on an outdoor wall takes its placement's weather (#4596); a roofed or indoor one stays dry.
	UStaticMeshComponent* Weathered = Cup;
	UAcWorldStreamer::BindPlacedPartsWeather(*SourceMesh, MakeArrayView(&Weathered, 1), TEXT("CupSconceExterior"));
	return true;
}

void UAcCupSconceComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source) || !SourceMesh.IsValid()) { DestroyComponent(); return; }
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	if (bWorld && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths{AcTownDecorationAssets::ObjectPath(CupPath)};
		Paths.Append(UAcFireComponent::AssetPaths());
		PresentationLoad.Request(Paths);
	}
	if (bWorld && !bLoadAttempted && PresentationLoad.IsComplete())
	{
		bLoadAttempted = true;
		bReady = LoadPresentation();
	}
	UpdatePresentation(bWorld && bReady, bEffects);
}

void UAcCupSconceComponent::UpdatePresentation(bool bEnabled, bool bEffects)
{
	UStaticMeshComponent* Mesh = SourceMesh.Get();
	if (!Mesh) { return; }
	if (bEnabled && !bApplied)
	{
		bOriginalHidden = Mesh->bHiddenInGame;
		Mesh->SetHiddenInGame(true);
		bApplied = true;
	}
	else if (!bEnabled && bApplied)
	{
		Mesh->SetHiddenInGame(bOriginalHidden);
		bApplied = false;
	}
	const bool bDraw = bEnabled && !bOriginalHidden && Mesh->GetVisibleFlag() &&
		!GetOwner()->IsHidden() && Source->IsCellEligible();
	bool bBurning = false;
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	for (const auto& Pair : Source->Emitters)
	{
		if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
		{
			bBurning |= Emitter->IsLit() && bCamera && !Emitter->IsBeyondViewDistance(Camera);
			Emitter->SetPresentationReplaced(bEnabled && bEffects);
		}
	}
	// The unlit sconce brings its lit twin's light, in the flame where a lit one's burns (the setup
	// light service moves that one, AcFire::FindLightLook).
	const bool bOwnLight = FAcFixtureOwnLight::IsNeeded(Source->Assets.Get(), Source->GetSetupId());
	OwnLight.Show(bOwnLight && bDraw, *Mesh, AcFire::CupSconceLightCm, Source->Assets.Get(), Source->GetSetupId(), LitTwinSetupId);
	if (OwnLight.Get()) { SetComponentTickInterval(0.f); }
	bool bLit = OwnLight.IsLit();
	if (!bOwnLight)
	{
		TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
		bLit = Lights.ContainsByPredicate([](const UPointLightComponent* Light) { return Light->IsVisible(); });
	}
	if (IsValid(Cup)) { AcUtil::SetDrawnWithCameraBody(*Cup, bDraw); }
	if (IsValid(Flame)) { Flame->SetVisibility(bDraw && bEffects && bBurning && bLit); }
}

void UAcCupSconceComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (SourceMesh.IsValid() && bApplied) { SourceMesh->SetHiddenInGame(bOriginalHidden); }
	OwnLight.Retire();
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(false); }
		}
	}
	if (IsValid(Flame))
	{
		UAcFireComponent::Retire(*Flame);
		Flame->DestroyComponent();
	}
	if (IsValid(Cup)) { Cup->DestroyComponent(); }
	Flame = nullptr;
	Cup = nullptr;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
