#include "AcGiantMushroomLightComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcSetupLightService.h"
#include "AcWorldStreamerTypes.h"
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshGeometry.h"

// Retail's marker stands within 2.5 m of the mushroom it lights (up the stalk); 3 m holds them all.
static constexpr double MarkerReachM = 3.0;
// Where retail stood it beside the flat cap in the hive corner: a third of the way up (1.61 m of 4.8) and
// 42 cm off the stalk's axis, outside the remastered stalk, so the marker's shadow (ac.LightMarkers) is
// not swallowed by it.
static constexpr double LightHeightFraction = 1.0 / 3.0;
static constexpr double LightOffStalkXCm = -24.0;
static constexpr double LightOffStalkYCm = -35.0;

UAcGiantMushroomLightComponent::UAcGiantMushroomLightComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.25f;
}

bool UAcGiantMushroomLightComponent::IsGiantMushroom(uint32 SetupId)
{
	switch (SetupId)
	{
	case 0x02000B38: case 0x02000ABF: case 0x02000AC0: // parasol
	case 0x02000B39: case 0x02000AC1: case 0x02000AC2: // flat cap
	case 0x02000B3A: case 0x02000AC3: case 0x02000AC4: // bell cap
	case 0x02000B3B: case 0x02000AC5: case 0x02000AC6: // dome
		return true;
	default:
		return false;
	}
}

bool UAcGiantMushroomLightComponent::IsMarkerAtMushroom(const FVector& MarkerAcPos, const FVector& MushroomAcPos)
{
	return FVector::Dist(MarkerAcPos, MushroomAcPos) < MarkerReachM;
}

void UAcGiantMushroomLightComponent::Attach(UStaticMeshComponent& InMesh, const FAcEnvCell& Cell,
	const FAcScenePlacement& Self, TFunctionRef<FTransform(const FVector&, const FQuat&)> Place)
{
	AActor* Actor = InMesh.GetOwner();
	if (!Actor || !IsGiantMushroom(Self.ModelId) || Actor->FindComponentByClass<UAcGiantMushroomLightComponent>())
	{
		return;
	}
	UAcGiantMushroomLightComponent* Component = NewObject<UAcGiantMushroomLightComponent>(Actor);
	Component->Mesh = &InMesh;
	Component->bFlatCap = Self.ModelId == 0x02000B39 || Self.ModelId == 0x02000AC1 || Self.ModelId == 0x02000AC2;
	for (const FAcScenePlacement& Other : Cell.Statics)
	{
		if (Other.ModelId == RetailMarkerSetupId && IsMarkerAtMushroom(Other.AcPos, Self.AcPos))
		{
			Component->bClaimsMarker = true;
			Component->MarkerLocal = InMesh.GetComponentTransform().InverseTransformPosition(
				Place(Other.AcPos, Other.AcRot).GetLocation());
			break;
		}
	}
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

const UAcGiantMushroomLightComponent* UAcGiantMushroomLightComponent::FindMarkerOwner(const ULightComponent& Light)
{
	const AActor* Owner = Light.GetOwner();
	if (!Owner)
	{
		return nullptr;
	}
	for (TObjectIterator<UAcGiantMushroomLightComponent> It; It; ++It)
	{
		const UAcGiantMushroomLightComponent& Mushroom = **It;
		if (Mushroom.GetWorld() == Light.GetWorld() && Mushroom.bClaimsMarker && IsValid(Mushroom.Mesh) &&
			Mushroom.Mesh->GetComponentTransform().TransformPosition(Mushroom.MarkerLocal).Equals(Owner->GetActorLocation(), 1.0))
		{
			return &Mushroom;
		}
	}
	return nullptr;
}

bool UAcGiantMushroomLightComponent::FindUnderlightLocation(const FVector& NativeWorldLocation, FVector& OutLocation) const
{
	if (!bFlatCap || !bDrawnRemastered || !IsValid(Mesh))
	{
		return false;
	}
	const FTransform& Transform = Mesh->GetComponentTransform();
	const FVector Local = Transform.InverseTransformPosition(NativeWorldLocation);
	// A marker inside the flat cap's solid stalk loses its pool to self-shadowing.
	if (Local.SizeSquared2D() >= FMath::Square(23.0) || Local.Z <= 0.0)
	{
		return false;
	}
	OutLocation = Transform.TransformPosition(FVector(LightOffStalkXCm, LightOffStalkYCm, Local.Z));
	return true;
}

void UAcGiantMushroomLightComponent::MakeLight(UAcAssetLibrary& Assets)
{
	const UStaticMesh* Drawn = Mesh->GetStaticMesh();
	Service = NewObject<UAcSetupLightService>(this);
	Service->Initialize(&Assets);
	Service->AttachSetupLights(GetOwner(), RetailMarkerSetupId, /*bActive*/ false, &Lights, /*bOutdoor*/ false,
		/*bFixtureHousing*/ false);
	const FVector LightCm(LightOffStalkXCm, LightOffStalkYCm,
		Drawn ? AcUtil::Lod0GeometryBox(*Drawn).Max.Z * LightHeightFraction : 0.0);
	for (const TWeakObjectPtr<ULightComponent>& Light : Lights)
	{
		if (Light.IsValid())
		{
			Light->AttachToComponent(Mesh, FAttachmentTransformRules::KeepRelativeTransform);
			Light->SetRelativeLocation(LightCm);
		}
	}
}

void UAcGiantMushroomLightComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Mesh))
	{
		DestroyComponent();
		return;
	}
	UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
	// Drawn remastered: Remastered World Art and the mesh on the placement is the authored one.
	const UStaticMesh* Drawn = Mesh->GetStaticMesh();
	const bool bShown = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2 && Drawn &&
		AcDungeonAmbientChannels::IsAuthoredArt(*Drawn) && Mesh->IsVisible() && !GetOwner()->IsHidden();
	UpdateLight(bShown, Assets);
}

void UAcGiantMushroomLightComponent::UpdateLight(bool bShown, UAcAssetLibrary* Assets)
{
	bDrawnRemastered = bShown;
	// A mushroom with retail's marker beside it lights by that marker; it brings a copy only where there is none.
	if (bShown && Assets && !Service && !bClaimsMarker)
	{
		MakeLight(*Assets);
	}
	for (const TWeakObjectPtr<ULightComponent>& Light : Lights)
	{
		if (Light.IsValid() && Light->IsVisible() != bShown)
		{
			Light->SetVisibility(bShown);
		}
	}
	if (Service)
	{
		Service->UpdateSpawnedLights();
	}
}

void UAcGiantMushroomLightComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (const TWeakObjectPtr<ULightComponent>& Light : Lights)
	{
		if (Light.IsValid())
		{
			Light->DestroyComponent();
		}
	}
	Lights.Empty();
	if (Service)
	{
		Service->Reset();
	}
	Service = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
