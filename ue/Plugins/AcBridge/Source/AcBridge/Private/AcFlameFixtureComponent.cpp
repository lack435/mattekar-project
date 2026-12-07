#include "AcFlameFixtureComponent.h"

#include "AcAssetLibrary.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcPropFireProfiles.h"
#include "AcParticles.h"
#include "AcStaticParticles.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

UAcFlameFixtureComponent::UAcFlameFixtureComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

void UAcFlameFixtureComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	if (!AcFire::FindFlameFixture(SetupId).Profile) { return; }
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	if (UAcFlameFixtureComponent* Existing = Actor->FindComponentByClass<UAcFlameFixtureComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh) { return; }
	UAcFlameFixtureComponent* Component = NewObject<UAcFlameFixtureComponent>(Actor);
	Component->Source = &Program;
	Component->SourceMesh = Mesh;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

// What draws the fixture: a default-animated setup's rig, which PresentOver hides the static mesh under (the wax
// pillar candles bob), else the static mesh itself.
static UMeshComponent& DrawnMesh(UStaticMeshComponent& Mesh)
{
	for (USceneComponent* Child : Mesh.GetAttachChildren())
	{
		if (UAcDefaultAnimatedSceneryComponent* Rig = Cast<UAcDefaultAnimatedSceneryComponent>(Child)) { return *Rig; }
	}
	return Mesh;
}

// The kit fire rides part 0 of a rig, as the candle it burns on does; on the static mesh it stands in the setup's frame.
static const FName FlamePartSocket(TEXT("Part00"));

bool UAcFlameFixtureComponent::LoadPresentation()
{
	const AcFire::FFlameFixture Fixture = AcFire::FindFlameFixture(Source->GetSetupId());
	if (!Fixture.Profile || !SourceMesh.IsValid()) { return false; }
	Flame = NewObject<UStaticMeshComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Flame);
	// The profile stands in the setup's own frame: retail's model is the fixture's root.
	Flame->SetupAttachment(SourceMesh.Get());
	Flame->SetMobility(EComponentMobility::Movable);
	Flame->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Flame->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*Flame);
	Flame->SetVisibility(false);
	Flame->RegisterComponent();
	// A magic flame burns in its own light's colour, as retail's sprite did (#3855).
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const TArray<FAcLight>* Lights = Assets ? Assets->SetupLightDefs.Find(Source->GetSetupId()) : nullptr;
	const bool bTinted = Fixture.bMagical && Lights && Lights->Num() > 0;
	// A fixture with no light of its own carries its magic colour itself (the corrupted red of the magma ball, the altar).
	const AcFire::FProfile Profile = Fixture.Tint.A > 0.f ? AcFire::Tinted(*Fixture.Profile, Fixture.Tint) :
		bTinted ? AcFire::Tinted(*Fixture.Profile, (*Lights)[0].Color) : *Fixture.Profile;
	if (!UAcFireComponent::ReplaceFlame(*Flame, Profile))
	{
		Flame->DestroyComponent();
		Flame = nullptr;
		return false;
	}
	return true;
}

void UAcFlameFixtureComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source) || !SourceMesh.IsValid()) { DestroyComponent(); return; }
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	if (bEffects && !PresentationLoad.IsRequested())
	{
		PresentationLoad.Request(UAcFireComponent::AssetPaths());
	}
	if (bEffects && !bLoadAttempted && PresentationLoad.IsComplete())
	{
		bLoadAttempted = true;
		bReady = LoadPresentation();
	}
	UpdatePresentation(bEffects && bReady);
}

void UAcFlameFixtureComponent::UpdatePresentation(bool bEffects)
{
	UStaticMeshComponent* Mesh = SourceMesh.Get();
	if (!Mesh) { return; }
	if (!bEffects)
	{
		HandBackEmitters();
		if (IsValid(Flame)) { Flame->SetVisibility(false); }
		return;
	}
	// The kit's fire burns while retail's would draw: an emitter lit (not dark by day, #3010) and in view.
	bool bBurning = false;
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	for (const auto& Pair : Source->Emitters)
	{
		if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
		{
			bBurning |= Emitter->IsLit() && bCamera && !Emitter->IsBeyondViewDistance(Camera);
			Emitter->SetPresentationReplaced(true);
		}
	}
	// A fixture with a light of its own burns only while it is on; the unlit coal pit (0x020017CF) has none and
	// follows its flame.
	TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
	const bool bLit = Lights.IsEmpty() ||
		Lights.ContainsByPredicate([](const UPointLightComponent* Light) { return Light->IsVisible(); });
	UMeshComponent& Drawn = DrawnMesh(*Mesh);
	const FName Socket = &Drawn != Mesh && Drawn.DoesSocketExist(FlamePartSocket) ? FlamePartSocket : NAME_None;
	if (IsValid(Flame) && (Flame->GetAttachParent() != &Drawn || Flame->GetAttachSocketName() != Socket))
	{
		// A rig can arrive, or be rebuilt, after the fire: the fire follows whatever draws the fixture.
		Flame->AttachToComponent(&Drawn, FAttachmentTransformRules::KeepRelativeTransform, Socket);
	}
	const bool bDraw = Drawn.GetVisibleFlag() && !Drawn.bHiddenInGame && !GetOwner()->IsHidden() && Source->IsCellEligible();
	if (IsValid(Flame)) { Flame->SetVisibility(bDraw && bBurning && bLit); }
}

void UAcFlameFixtureComponent::HandBackEmitters()
{
	if (!IsValid(Source)) { return; }
	for (const auto& Pair : Source->Emitters)
	{
		if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(false); }
	}
}

void UAcFlameFixtureComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	HandBackEmitters();
	if (IsValid(Flame))
	{
		UAcFireComponent::Retire(*Flame);
		Flame->DestroyComponent();
	}
	Flame = nullptr;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
