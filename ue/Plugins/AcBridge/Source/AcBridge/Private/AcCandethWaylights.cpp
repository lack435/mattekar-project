#include "AcCandethWaylights.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcLightingController.h"
#include "AcTownDecorationAssets.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static constexpr uint32 WaylightSetup = 0x02000F8B;
static constexpr uint32 TreetopGateSetup = 0x02000F8C;
static constexpr const TCHAR* WaylightMeshPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/Waylights/StaticMeshes/CandethWaylight");
static constexpr const TCHAR* TreetopGateMeshPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/Waylights/StaticMeshes/CandethTreetopGate");

UAcCandethWaylights::UAcCandethWaylights()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .25f;
}

bool UAcCandethWaylights::Supports(uint32 Landblock, uint32 SetupId)
{
	return (Landblock == 0x2B11 || Landblock == 0x2B12) && (SetupId == WaylightSetup || SetupId == TreetopGateSetup);
}

TArray<FSoftObjectPath> UAcCandethWaylights::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(WaylightMeshPath), AcTownDecorationAssets::ObjectPath(TreetopGateMeshPath)};
}

void UAcCandethWaylights::Attach(UStaticMeshComponent& Source, uint32 SetupId)
{
	AActor* Actor = Source.GetOwner();
	const bool bIsPortal = SetupId == TreetopGateSetup;
	UStaticMesh* Asset = AcTownDecorationAssets::Resolve<UStaticMesh>(bIsPortal ? TreetopGateMeshPath : WaylightMeshPath);
	if (!Actor || !Asset || Actor->FindComponentByClass<UAcCandethWaylights>()) { return; }
	UStaticMeshComponent* Fixture = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Asset, EAcPresentationLighting::RetainSource);
	if (!Fixture) { return; }
	AcUtil::OptOutOfCameraCollision(*Fixture);
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	UAcCandethWaylights* Owner = NewObject<UAcCandethWaylights>(Actor);
	Actor->AddInstanceComponent(Owner);
	Owner->LampMesh = Fixture;
	Owner->bPortal = bIsPortal;
	const TArray<double> Offsets = bIsPortal ? TArray<double>{-124., 126.} : TArray<double>{15.5};
	for (const double OffsetY : Offsets)
	{
		Owner->AddLight(*Fixture, OffsetY, false);
		Owner->AddLight(*Fixture, OffsetY, true);
	}
	Owner->RegisterComponent();
}

void UAcCandethWaylights::AddLight(UStaticMeshComponent& Fixture, double OffsetY, bool bSpill)
{
	UPointLightComponent* Light = NewObject<UPointLightComponent>(GetOwner());
	GetOwner()->AddInstanceComponent(Light);
	Light->SetupAttachment(&Fixture);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetRelativeLocation(FVector(7.5, OffsetY, 290.));
	Light->SetUseInverseSquaredFalloff(!bSpill);
	Light->SetIntensityUnits(bSpill ? ELightUnits::Unitless : ELightUnits::Lumens);
	Light->SetIntensity(0.f);
	Light->SetLightColor(FLinearColor(.48f, .65f, 1.f), false);
	Light->SetAttenuationRadius(bSpill ? (bPortal ? 2200.f : 4400.f) : (bPortal ? 980.f : 1750.f));
	Light->SetLightFalloffExponent(2.2f);
	Light->SetSourceRadius(42.f);
	Light->SetSourceLength(155.f);
	Light->SetSpecularScale(bSpill ? 0.f : .025f);
	Light->SetVolumetricScatteringIntensity(bSpill ? 0.f : .16f);
	Light->SetIndirectLightingIntensity(bSpill ? 0.f : .5f);
	Light->SetCastShadows(true);
	Light->RegisterComponent();
	Lights.Add(Light);
}

void UAcCandethWaylights::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const float Night = IsValid(LampMesh) && LampMesh->IsVisible() && !GetOwner()->IsHidden()
		? UAcLightingController::GetNightBlend() : 0.f;
	for (UPointLightComponent* Light : Lights)
	{
		const float Peak = Light->bUseInverseSquaredFalloff ? (bPortal ? 9000.f : 72000.f) : (bPortal ? 85.f : 390.f);
		Light->SetIntensity(Peak * Night);
	}
}

void UAcCandethWaylights::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Lights)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	Lights.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
