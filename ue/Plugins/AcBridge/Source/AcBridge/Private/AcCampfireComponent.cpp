#include "AcCampfireComponent.h"

#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcParticles.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

// The stone fire ring kit (the dungeon camps' 0x02000354, without its tripod), authored in the ring's own
// frame with the ground at its origin: the bonfire stands it where the object stands.
static const TCHAR* const RingParts[] = {TEXT("stone"), TEXT("soot"), TEXT("char"), TEXT("ember")};

// Retail's light stands 26 cm over the ground, where the ring's stones and logs would shadow all the ground round
// it: while the kit's fire burns it stands in the flames, over the ring's rim (cm, the bonfire's frame).
static constexpr double LightHeightCm = 55.;

static FString RingPartPath(const TCHAR* Part)
{
	return FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_fire_ring_")) + Part;
}

UAcCampfireComponent::UAcCampfireComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	// Only the renditions and the bonfire's presence change it; the fire animates itself.
	PrimaryComponentTick.TickInterval = .25f;
}

void UAcCampfireComponent::AttachIfSupported(UStaticMeshComponent& Mesh, uint32 SetupId, bool bNoDraw)
{
	AActor* Owner = Mesh.GetOwner();
	if (!Owner) { return; }
	UAcCampfireComponent* Existing = Owner->FindComponentByClass<UAcCampfireComponent>();
	if (SetupId != AcCampfire::Setup)
	{
		if (Existing)
		{
			// The mirror has already applied this frame's NODRAW: tearing down must not show the mesh again.
			Existing->bSourceNoDraw = bNoDraw;
			Existing->DestroyComponent();
		}
		return;
	}
	if (Existing)
	{
		Existing->bSourceNoDraw = bNoDraw;
		return;
	}
	UAcCampfireComponent* Campfire = NewObject<UAcCampfireComponent>(Owner);
	Campfire->Source = &Mesh;
	Campfire->bSourceNoDraw = bNoDraw;
	Owner->AddInstanceComponent(Campfire);
	Campfire->RegisterComponent();
}

bool UAcCampfireComponent::ReplacesRetailSprites(const AActor& Actor)
{
	const UAcCampfireComponent* Campfire = Actor.FindComponentByClass<UAcCampfireComponent>();
	return Campfire && Campfire->bBurning;
}

TArray<FSoftObjectPath> UAcCampfireComponent::AssetPaths()
{
	TArray<FSoftObjectPath> Paths = UAcFireComponent::AssetPaths();
	for (const TCHAR* Part : RingParts)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(RingPartPath(Part)));
	}
	return Paths;
}

void UAcCampfireComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		DestroyComponent();
		return;
	}
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bArt = false;
	bool bEffects = false;
	if (Rendition)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bArt = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
			// Fixture effects follow the user's request, as UAcAuthoredPropComponent's do.
			if (Family.Family == EMattekarRenditionFamily::Effects)
			{
				bEffects = Family.Requested == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	// The ring is art and the fire an effect: half of it would be neither retail's nor ours.
	const bool bEnabled = bArt && bEffects && !bSourceNoDraw && !GetOwner()->IsHidden();
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		PresentationLoad.Request(AssetPaths());
	}
	Present(bEnabled);
}

bool UAcCampfireComponent::Build()
{
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Part : RingParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(RingPartPath(Part));
		if (!Mesh) { return false; }
		Meshes.Add(Mesh);
	}
	Fire = UAcFireComponent::Attach(*Source, FTransform::Identity, AcFire::FireRing());
	if (!Fire) { return false; }
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(Source);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Mesh);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCollisionResponseToAllChannels(ECR_Ignore);
		AcUtil::OptOutOfCameraCollision(*Part);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetVisibility(false);
		Part->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
		AcDungeonAmbientChannels::SelectProp(*Part);
		Part->RegisterComponent();
		Ring.Add(Part);
	}
	return true;
}

void UAcCampfireComponent::Present(bool bEnabled)
{
	if (bEnabled && !bBuildAttempted && PresentationLoad.IsComplete())
	{
		bBuildAttempted = true;
		if (!Build()) { Clear(); }
	}
	const bool bShow = bEnabled && IsValid(Fire) && !Ring.IsEmpty();
	if (bShow != bBurning)
	{
		if (bShow)
		{
			bSourceWasVisible = Source->IsVisible();
			Source->SetVisibility(false);
		}
		else
		{
			Source->SetVisibility(bSourceWasVisible && !bSourceNoDraw);
		}
		UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	}
	bBurning = bShow;
	for (UStaticMeshComponent* Part : Ring)
	{
		if (IsValid(Part) && Part->IsVisible() != bShow) { Part->SetVisibility(bShow); }
	}
	UpdateLights(bShow);
	if (IsValid(Fire))
	{
		// The setup's own light is the fire's (UAcObjectMirror attaches it): the flame pulses with it.
		Fire->SetPulseLight(GetOwner()->FindComponentByClass<UPointLightComponent>());
		if (Fire->IsLit() != bShow) { Fire->SetLit(bShow); }
	}
	// Setup emitters drawn on the actor itself (where the native census has not taken the object) give way too.
	TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
	for (UAcParticleComponent* Emitter : Emitters)
	{
		Emitter->SetPresentationReplaced(bShow);
	}
}

void UAcCampfireComponent::UpdateLights(bool bShow)
{
	if (!bShow)
	{
		for (const TPair<TWeakObjectPtr<UPointLightComponent>, FVector>& Original : LightLocations)
		{
			if (UPointLightComponent* Light = Original.Key.Get()) { Light->SetRelativeLocation(Original.Value); }
		}
		LightLocations.Reset();
		return;
	}
	// The setup light service owns the light's activation, intensity and colour; only its place changes. The
	// mirror may attach the light after the fire lights, so look every update.
	TInlineComponentArray<UPointLightComponent*> Lights(GetOwner());
	const FVector InFlames = Source->GetComponentTransform().TransformPosition(FVector(0, 0, LightHeightCm));
	for (UPointLightComponent* Light : Lights)
	{
		LightLocations.FindOrAdd(Light, Light->GetRelativeLocation());
		if (!Light->GetComponentLocation().Equals(InFlames, .01)) { Light->SetWorldLocation(InFlames); }
	}
}

void UAcCampfireComponent::Clear()
{
	if (bBurning)
	{
		if (IsValid(Source)) { Source->SetVisibility(bSourceWasVisible && !bSourceNoDraw); }
		UAcEffectsDomain::InvalidateNativePresentationFor(*this);
	}
	bBurning = false;
	UpdateLights(false);
	if (AActor* Owner = GetOwner())
	{
		TInlineComponentArray<UAcParticleComponent*> Emitters(Owner);
		for (UAcParticleComponent* Emitter : Emitters)
		{
			Emitter->SetPresentationReplaced(false);
		}
	}
	for (UStaticMeshComponent* Part : Ring)
	{
		if (IsValid(Part)) { Part->DestroyComponent(); }
	}
	Ring.Reset();
	if (IsValid(Fire)) { Fire->DestroyComponent(); }
	Fire = nullptr;
}

void UAcCampfireComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Clear();
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
