#include "AcHoltburgPresentationComponent.h"
#include "AcRemasterSourceMaterials.h"
#include "AcBridgeLog.h"
#include "AcTownDecorationAssets.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"

static const TCHAR* const AcidPoolMaterial =
	TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/IncunabulaBridge/M_AcidPool");

// Every Setup that draws retail's scrolling acid sheet (surface 0x080009FB, image 0x050029F8), from
// `datpipe find-surface 0x050029F8` and the ACE world's landblock instances (#4977). Each is one flat
// four-triangle sheet with that surface alone. Server hotspots arrive through the object mirror, dungeon
// statics through the world streamer; both take the shared pool.
static bool IsAcidSheetSetup(uint32 SetupId)
{
	switch (SetupId)
	{
		case 0x020007A7: // Acid hotspots (acidfloor, wcid 6122 and 32029): 558 server placements, 10 m
		case 0x02000DA9: // Acid hotspots (wcid 35929, the Tomb's): 87 server placements and 28 dungeon statics, 10 m
		case 0x02000FB6: // one dungeon static (landblock 0x6049), 10 m
		case 0x0200172A: // one dungeon static (landblock 0x00BC), 10 m
		case 0x02001716: // one dungeon static (landblock 0xC7B7), a 1 m tile
			return true;
		default:
			return false;
	}
}

// The pool's light is sized for a 10 m sheet; a smaller sheet scales it down with its side.
static constexpr double AcidPoolReferenceSideCm = 1000.0;

// Only static pool fixtures participate. Update touching panels when one streams in or out.
static TArray<TWeakObjectPtr<UAcHoltburgPresentationComponent>> AcidPanels;

static bool TouchesPool(const UMeshComponent& A, const UMeshComponent& B)
{
	return A.GetWorld() == B.GetWorld() && A.Bounds.GetBox().ExpandBy(2.).Intersect(B.Bounds.GetBox());
}

void UAcHoltburgPresentationComponent::RefreshAcidBanks()
{
	const FBox Local = Source->CalcBounds(FTransform::Identity).GetBox();
	const FVector Center = Local.GetCenter();
	const FVector Extent = Local.GetExtent();
	FLinearColor Banks(Local.Min.X, Local.Max.X, Local.Min.Y, Local.Max.Y);
	for (const TWeakObjectPtr<UAcHoltburgPresentationComponent>& Panel : AcidPanels)
	{
		const UAcHoltburgPresentationComponent* Other = Panel.Get();
		if (!Other || Other == this || !IsValid(Other->Source) || !TouchesPool(*Source, *Other->Source))
		{
			continue;
		}
		const FBox Neighbor = Other->Source->CalcBounds(FTransform::Identity).GetBox().ExpandBy(1.);
		const FTransform ToNeighbor = Source->GetComponentTransform().GetRelativeTransform(Other->Source->GetComponentTransform());
		// Both ends just across an edge must fall on the other panel at this height.
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const int32 Axis = Side / 2;
			const double Sign = Side % 2 ? 1. : -1.;
			FVector Start = Center;
			Start[Axis] += Sign * (Extent[Axis] + 3.);
			FVector End = Start;
			Start[1 - Axis] -= Extent[1 - Axis] * 0.99;
			End[1 - Axis] += Extent[1 - Axis] * 0.99;
			if (Neighbor.IsInsideOrOn(ToNeighbor.TransformPosition(Start)) &&
				Neighbor.IsInsideOrOn(ToNeighbor.TransformPosition(End)))
			{
				Banks.Component(Side) = Sign * 1.e7f;
			}
		}
	}
	AcidSurface->SetVectorParameterValue(TEXT("PoolBanks"), Banks);
}

void UAcHoltburgPresentationComponent::RegisterAcidBanks()
{
	AcidPanels.RemoveAll([](const auto& Panel) { return !Panel.IsValid(); });
	AcidPanels.Add(this);
	RefreshAcidBanks();
	for (const auto& Panel : AcidPanels)
	{
		if (Panel.Get() != this && IsValid(Panel->Source) && TouchesPool(*Source, *Panel->Source))
		{
			Panel->RefreshAcidBanks();
		}
	}
}

void UAcHoltburgPresentationComponent::UnregisterAcidBanks()
{
	AcidPanels.RemoveAll([this](const auto& Panel) { return !Panel.IsValid() || Panel.Get() == this; });
	for (const auto& Panel : AcidPanels)
	{
		if (IsValid(Panel->Source) && (!IsValid(Source) || TouchesPool(*Source, *Panel->Source)))
		{
			Panel->RefreshAcidBanks();
		}
	}
}

void UAcHoltburgPresentationComponent::ReconcileAcidPool(UStaticMeshComponent& SourceMesh,
	uint32 SetupId, bool bPlacedMesh, TWeakObjectPtr<UAcHoltburgPresentationComponent>& InOutOwner)
{
	const bool bSupported = IsAcidSheetSetup(SetupId) && bPlacedMesh &&
		SourceMesh.GetNumMaterials() > 0;
	if (UAcHoltburgPresentationComponent* Existing = InOutOwner.Get())
	{
		if (!bSupported || Existing->Source != &SourceMesh)
		{
			Existing->DestroyComponent();
			InOutOwner.Reset();
		}
		else
		{
			return;
		}
	}
	if (bSupported)
	{
		InOutOwner = CreateAcidPool(SourceMesh);
	}
}

void UAcHoltburgPresentationComponent::AttachPlacedAcidPool(UStaticMeshComponent& SourceMesh, uint32 SetupId)
{
	// A dungeon static lives as long as its cell's actors, so nothing has to reconcile it later.
	if (IsAcidSheetSetup(SetupId) && SourceMesh.GetStaticMesh() && SourceMesh.GetNumMaterials() > 0)
	{
		CreateAcidPool(SourceMesh);
	}
}

UAcHoltburgPresentationComponent* UAcHoltburgPresentationComponent::CreateAcidPool(UStaticMeshComponent& SourceMesh)
{
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor || Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		return nullptr;
	}
	UAcHoltburgPresentationComponent* Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
	Component->Source = &SourceMesh;
	Component->PrimaryComponentTick.TickInterval = 0.25f;
	Component->bAcidPoolPending = true;
	Component->FixtureLoad.Request({AcTownDecorationAssets::ObjectPath(AcidPoolMaterial)});
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	return Component;
}

void UAcHoltburgPresentationComponent::FinishAcidPool()
{
	if (!bAcidPoolPending || !FixtureLoad.IsComplete())
	{
		return;
	}
	bAcidPoolPending = false;
	UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(AcidPoolMaterial);
	if (!Material || !IsValid(Source))
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Acid pool surface unavailable; retaining native acid"));
		return;
	}
	AcidSurface = UMaterialInstanceDynamic::Create(Material, this);
	RegisterAcidBanks();
	AcRemasterSourceMaterials::Visit(*Source, [this](int32 Slot)
	{
		AddSurface(*Source, Slot, AcidSurface);
	});
	// The sheet's shorter side, as placed, against the 10 m pool the light was tuned on: the same glow per
	// area on a smaller sheet.
	const FVector Side = Source->CalcBounds(FTransform::Identity).BoxExtent * 2.0 * Source->GetComponentScale().GetAbs();
	const float Scale = static_cast<float>(FMath::Clamp(FMath::Min(Side.X, Side.Y) / AcidPoolReferenceSideCm, 0.05, 4.0));
	AcidPoolLight = NewObject<URectLightComponent>(GetOwner());
	AcidPoolLight->SetMobility(EComponentMobility::Movable);
	AcidPoolLight->SetupAttachment(Source);
	AcidPoolLight->SetWorldLocationAndRotation(Source->Bounds.Origin + FVector(0., 0., 12.), FRotator(90., 0., 0.));
	AcidPoolLight->SetIntensityUnits(ELightUnits::Candelas);
	AcidPoolLight->SetIntensity(7600.0f * Scale * Scale);
	AcidPoolLight->SetLightColor(FLinearColor(0.62f, 0.98f, 0.24f), false);
	AcidPoolLight->SetSourceWidth(740.0f * Scale);
	AcidPoolLight->SetSourceHeight(740.0f * Scale);
	AcidPoolLight->SetBarnDoorAngle(88.0f);
	AcidPoolLight->SetBarnDoorLength(10.0f);
	AcidPoolLight->SetAttenuationRadius(FMath::Max(1180.0f * Scale, 200.0f));
	AcidPoolLight->SetCastShadows(true);
	AcidPoolLight->SetVolumetricScatteringIntensity(0.06f);
	AcidPoolLight->SetLightingChannels(true, true, false);
	AcidPoolLight->SetVisibility(false);
	GetOwner()->AddInstanceComponent(AcidPoolLight);
	AcidPoolLight->RegisterComponent();
}
