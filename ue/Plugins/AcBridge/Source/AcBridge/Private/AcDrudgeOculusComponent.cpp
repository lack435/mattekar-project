#include "AcDrudgeOculusComponent.h"
#include "AcDrudgeCitadel.h"
#include "AcTownDecorationAssets.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

namespace
{
struct FOculusLight
{
	float Height = 0.f;
	float Size = 0.f;
	float Candelas = 0.f;
	FLinearColor Colour = FLinearColor::White;
	float Reach = 0.f;
	float DoorAngle = 0.f;
	float DoorLength = 0.f;
	bool bLeans = false;
	bool bUp = false;
};
}

// The oculus is an opening to an always-on day outside (the user's direction, 2026-11-15), so it is
// not a noon column: the shaft's foot stands this far from under the glass, in world cm. One sun for
// every such room: the lean is a world direction, whichever way a room is turned.
static const FVector OculusLean(128.0, -43.0, 0.0);
// The shaft's height (cm, from the floor) and its radius at the floor; SM_shaft is a sphere of radius
// 50 stretched to hold the leaning column, as M_shaft's ray march expects.
static constexpr double OculusShaftHeight = 545.0;
static constexpr double OculusFloorRadius = 270.0;

// Heights above the room's floor, sizes, barn doors and reach in cm. The shaft light leans with the
// glowing air, so its pool lies at the shaft's foot; the spill is a faint near-neutral fill for the
// beam fronts and upper walls, which the pooled torches below the beam line do not reach; the rim
// light shines up from under the ring and casts no shadow.
static const FOculusLight OculusLights[] = {
	{532.f, 160.f, 650.f, FLinearColor(.86f, .78f, 1.f), 1400.f, 15.f, 200.f, true, false},
	{532.f, 300.f, 750.f, FLinearColor(1.f, .86f, .92f), 1400.f, 88.f, 20.f, false, false},
	{430.f, 140.f, 560.f, FLinearColor(.84f, .74f, 1.f), 520.f, 88.f, 20.f, false, true},
};

static FString ShaftAsset()
{
	return FString(AcDrudgeCitadel::AssetRoot) + TEXT("SM_shaft");
}

UAcDrudgeOculusComponent::UAcDrudgeOculusComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .1f;
}

TArray<FSoftObjectPath> UAcDrudgeOculusComponent::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(ShaftAsset())};
}

bool UAcDrudgeOculusComponent::AreAssetsReady()
{
	return AcTownDecorationAssets::Resolve<UStaticMesh>(ShaftAsset()) != nullptr;
}

void UAcDrudgeOculusComponent::Attach(UStaticMeshComponent& Roof, UStaticMeshComponent& InLining)
{
	AActor* Actor = Roof.GetOwner();
	UStaticMesh* ShaftMesh = AcTownDecorationAssets::Resolve<UStaticMesh>(ShaftAsset());
	if (!Actor || !ShaftMesh)
	{
		return;
	}
	UAcDrudgeOculusComponent* Component = NewObject<UAcDrudgeOculusComponent>(Actor);
	Component->Lining = &InLining;
	const FQuat ToRoof = Roof.GetComponentQuat().Inverse();
	const double Reach = OculusLean.Size2D();
	const FRotator Leaning(-FMath::RadiansToDegrees(FMath::Atan2(OculusShaftHeight, Reach)),
		FMath::RadiansToDegrees(FMath::Atan2(OculusLean.Y, OculusLean.X)), 0.0);
	for (const FOculusLight& Look : OculusLights)
	{
		URectLightComponent* Light = NewObject<URectLightComponent>(Actor);
		Light->SetupAttachment(&Roof);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(FVector(0.0, 0.0, Look.Height));
		Light->SetRelativeRotation(ToRoof * (Look.bLeans ? Leaning : FRotator(Look.bUp ? 90.0 : -90.0, 0.0, 0.0)).Quaternion());
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(Look.Candelas);
		Light->SetLightColor(Look.Colour, false);
		Light->SetSourceWidth(Look.Size);
		Light->SetSourceHeight(Look.Size);
		Light->SetBarnDoorAngle(Look.DoorAngle);
		Light->SetBarnDoorLength(Look.DoorLength);
		Light->SetAttenuationRadius(Look.Reach);
		Light->SetCastShadows(!Look.bUp);
		Light->SetVisibility(false);
		Light->ComponentTags.Add(TEXT("MattekarDrudgeOculusLight"));
		Light->RegisterComponent();
		Component->Lights.Add(Light);
	}
	UStaticMeshComponent* Air = NewObject<UStaticMeshComponent>(Actor);
	Air->SetupAttachment(&Roof);
	Air->SetMobility(EComponentMobility::Movable);
	Air->SetRelativeLocation(ToRoof.RotateVector(OculusLean * .5) + FVector(0.0, 0.0, OculusShaftHeight * .5));
	const double Wide = (OculusFloorRadius + Reach * .5) * 1.5 / 50.0;
	Air->SetRelativeScale3D(FVector(Wide, Wide, OculusShaftHeight * .75 / 50.0));
	Air->SetStaticMesh(ShaftMesh);
	Air->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Air->SetGenerateOverlapEvents(false);
	Air->SetCanEverAffectNavigation(false);
	Air->SetCastShadow(false);
	Air->SetAffectDistanceFieldLighting(false);
	Air->SetAffectDynamicIndirectLighting(false);
	Air->SetVisibility(false);
	Air->ComponentTags.Add(TEXT("MattekarDrudgeOculusShaft"));
	Air->RegisterComponent();
	Component->Shaft = Air;
	Component->RegisterComponent();
}

bool UAcDrudgeOculusComponent::IsPresented() const
{
	return IsValid(Lining) && Lining->IsVisible() && !GetOwner()->IsHidden();
}

void UAcDrudgeOculusComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const bool bVisible = IsPresented();
	for (URectLightComponent* Light : Lights)
	{
		if (Light && Light->IsVisible() != bVisible)
		{
			Light->SetVisibility(bVisible);
		}
	}
	if (Shaft && Shaft->IsVisible() != bVisible)
	{
		Shaft->SetVisibility(bVisible);
	}
}

void UAcDrudgeOculusComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (URectLightComponent* Light : Lights)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	if (IsValid(Shaft)) { Shaft->DestroyComponent(); }
	Lights.Empty();
	Shaft = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
