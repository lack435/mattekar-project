#include "AcStandingCandleComponent.h"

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
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcMeshGeometry.h"

static const FVector CandleWick(0.12 * 25.93 / 14, -2.29 - 0.04 * 20.21 / 14, 164);
static const FString CandleRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/StandingCandle/");
static const FString TorchFlame = TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_flame");
// The torch's flame mesh drawn on the wick.
static const FVector CandleFlameScale(0.35, 0.35, 0.32);
// Retail's standing candle (model 0x01001775) with a light of its own; 0x0200190D is the same lit, and
// 0x02001AAF the same without a light (#3727).
static constexpr uint32 CandleLitTwinSetupId = 0x020005D9;
// The same candle on a pole half a metre taller (model 0x01001774, its flame at 2.15 m, not 1.65 m):
// placed without a light (0x02001AAE, #3727), or lit (0x020005D8, 0x020016B3) indoors; outdoors the lit
// ones are the Holtburg street lamp (UAcHoltburgFixtureComponent).
// Its iron is the kit's with only the stem lengthened (SM_iron_tall); the rest rides up.
static constexpr uint32 TallSetupId = 0x02001AAE;
static constexpr uint32 TallLitTwinSetupId = 0x020005D8;
static constexpr float TallRaiseCm = 50.f;
// Retail's desk candle (model 0x0100068F, setup 0x02001951 with no light, #3727): a wax pillar about
// 17 cm across and 39 cm tall, standing on its origin. It is the kit's candle on its dish without the
// stand, set on the desk at that foot and stretched to the pillar's size.
static constexpr uint32 DeskSetupId = 0x02001951;
static const FVector KitAxis(CandleWick.X, CandleWick.Y, 0);
static constexpr double DeskFootCm = 0., DeskHeightCm = 39., DeskWidthCm = 17.;

UAcStandingCandleComponent::UAcStandingCandleComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

void UAcStandingCandleComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	const bool bLitTall = SetupId == TallLitTwinSetupId || SetupId == 0x020016B3;
	const bool bIndoors = (Program.ParentCellId & 0xFFFF) >= 0x100;
	if (SetupId != CandleLitTwinSetupId && SetupId != 0x0200190D && SetupId != 0x02001AAF && SetupId != TallSetupId &&
		SetupId != DeskSetupId && !(bLitTall && bIndoors)) { return; }
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	if (UAcStandingCandleComponent* Existing = Actor->FindComponentByClass<UAcStandingCandleComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh) { return; }
	UAcStandingCandleComponent* Component = NewObject<UAcStandingCandleComponent>(Actor);
	Component->Source = &Program;
	Component->SourceMesh = Mesh;
	Component->RaiseCm = SetupId == TallSetupId || bLitTall ? TallRaiseCm : 0.f;
	Component->bDesk = SetupId == DeskSetupId;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcStandingCandleComponent::LoadPresentation()
{
	TArray<UStaticMesh*> Shapes;
	for (const TCHAR* Name : {RaiseCm > 0.f ? TEXT("iron_tall") : TEXT("iron"), TEXT("brass"), TEXT("wax"), TEXT("wick")})
	{
		UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(CandleRoot + TEXT("SM_") + Name);
		if (!Shape) { return false; }
		Shapes.Add(Shape);
	}
	UStaticMesh* Flame = AcTownDecorationAssets::Resolve<UStaticMesh>(TorchFlame);
	UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(CandleRoot + TEXT("M_flame"));
	if (!Flame || !Finish || !SourceMesh.IsValid()) { return false; }
	Shapes.Add(Flame);
	if (bDesk)
	{
		// The dish's and the wax's heights, from the saved kit.
		const FBox Dish = AcUtil::Lod0GeometryBox(*Shapes[1]), Wax = AcUtil::Lod0GeometryBox(*Shapes[2]);
		DishFootCm = Dish.Min.Z;
		WaxFootCm = Wax.Min.Z;
		WaxTopCm = Wax.Max.Z;
		const double Across = DeskWidthCm / FMath::Max(1., Wax.GetSize().X);
		DeskStretch = FVector(Across, Across, (DeskHeightCm - (WaxFootCm - DishFootCm)) / FMath::Max(1., WaxTopCm - WaxFootCm));
	}
	for (int32 Index = 0; Index < Shapes.Num(); ++Index)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(SourceMesh.Get());
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Shapes[Index]);
		// The drawn candle stops the camera (#2804); its flame is light, not a surface.
		AcUtil::PrepareCameraBody(*Part);
		if (Index == 4) { AcUtil::OptOutOfCameraCollision(*Part); }
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(false);
		// The setup light service must not retake shadow ownership of these tiny housings.
		Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
		AcDungeonAmbientChannels::SelectProp(*Part);
		Part->SetVisibility(false);
		// On the taller stem, everything the iron holds rides up with it.
		if (Index > 0 && Index < 4) { Part->SetRelativeLocation(FVector(0, 0, RaiseCm)); }
		if (bDesk && Index == 0) { Part->SetVisibility(false); Part->SetHiddenInGame(true); }
		if (bDesk && (Index == 1 || Index == 2))
		{
			// The dish widens; the wax widens and stretches up from its foot. Each about the kit's
			// axis, which lands on the setup's.
			const FVector Scale = Index == 1 ? FVector(DeskStretch.X, DeskStretch.Y, 1.) : DeskStretch;
			const FVector Anchor(KitAxis.X, KitAxis.Y, Index == 1 ? DishFootCm : WaxFootCm);
			const FVector Target(0, 0, DeskFootCm + (Index == 1 ? 0. : WaxFootCm - DishFootCm));
			Part->SetRelativeScale3D(Scale);
			Part->SetRelativeLocation(Target - Anchor * Scale);
		}
		if (bDesk && Index == 3) { Part->SetRelativeLocation(DeskShift()); }
		if (Index == 4)
		{
			const FBox Bounds = AcUtil::Lod0GeometryBox(*Flame);
			const FVector& Scale = CandleFlameScale;
			const FVector Base(Bounds.GetCenter().X * Scale.X, Bounds.GetCenter().Y * Scale.Y, Bounds.Min.Z * Scale.Z);
			Part->SetRelativeScale3D(Scale);
			Part->SetRelativeLocation(WickCm() - Base - FVector(0, 0, 0.4));
			Part->SetMaterial(0, Finish);
		}
		Part->RegisterComponent();
		Parts.Add(Part);
	}
	// The kit's fire burns on the wick while the flame part is shown (lit, Effects Remastered,
	// in view). The candle profile is in world cm; ReplaceFlame draws at the part's scale.
	UAcFireComponent::ReplaceFlame(*Parts[4], AcFire::Scaled(AcFire::StandingCandle(), 1.f / CandleFlameScale.GetMax()));
	// A candle standing outdoors takes its placement's weather (#4596); a roofed or indoor one stays dry.
	TArray<UStaticMeshComponent*, TInlineAllocator<5>> Weathered;
	for (UStaticMeshComponent* Part : Parts) { Weathered.Add(Part); }
	UAcWorldStreamer::BindPlacedPartsWeather(*SourceMesh, Weathered, TEXT("StandingCandleExterior"));
	return true;
}

void UAcStandingCandleComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source) || !SourceMesh.IsValid()) { DestroyComponent(); return; }
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	if (bWorld && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths;
		for (const TCHAR* Name : {RaiseCm > 0.f ? TEXT("SM_iron_tall") : TEXT("SM_iron"), TEXT("SM_brass"), TEXT("SM_wax"),
			TEXT("SM_wick"), TEXT("M_flame")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(CandleRoot + Name));
		}
		Paths.Add(AcTownDecorationAssets::ObjectPath(TorchFlame));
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

void UAcStandingCandleComponent::UpdatePresentation(bool bEnabled, bool bEffects)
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
	bool bFlame = false;
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	for (const auto& Pair : Source->Emitters)
	{
		if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
		{
			bFlame |= Emitter->IsLit() && bCamera && !Emitter->IsBeyondViewDistance(Camera);
			Emitter->SetPresentationReplaced(bEnabled && bEffects);
		}
	}
	// A setup with no light of its own brings its lit twin's; any other light on the owner then
	// belongs to someone else (the glow card stand-in), not to this candle.
	const bool bOwnLight = FAcFixtureOwnLight::IsNeeded(Source->Assets.Get(), Source->GetSetupId());
	if (bEnabled && !bOwnLight)
	{
		if (!SourceLight.IsValid())
		{
			if (UPointLightComponent* Light = GetOwner()->FindComponentByClass<UPointLightComponent>())
			{
				SourceLight = Light;
				OriginalLightLocation = Light->GetRelativeLocation();
			}
		}
		if (UPointLightComponent* Light = SourceLight.Get())
		{
			Light->SetWorldLocation(Mesh->GetComponentTransform().TransformPosition(WickCm() + FVector(0, 0, 4)));
		}
	}
	else { RestoreLight(); }
	OwnLight.Show(bOwnLight && bDraw, *Mesh, WickCm() + FVector(0, 0, 4), Source->Assets.Get(),
		Source->GetSetupId(), RaiseCm > 0.f ? TallLitTwinSetupId : CandleLitTwinSetupId);
	// Its flicker follows the shared policy every frame.
	if (OwnLight.Get()) { SetComponentTickInterval(0.f); }
	const bool bLit = (SourceLight.IsValid() && SourceLight->IsVisible()) || OwnLight.IsLit();
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		// A desk candle stands on the desk: no stand.
		AcUtil::SetDrawnWithCameraBody(*Parts[Index], bDraw && !(bDesk && Index == 0) && (Index != 4 || (bEffects && bFlame && bLit)));
	}
}

FVector UAcStandingCandleComponent::DeskShift() const
{
	// The wax's top lands where the stretched wax ends; the wick stands on it as on the kit's.
	const double DeskWaxTop = DeskFootCm + (WaxFootCm - DishFootCm) + (WaxTopCm - WaxFootCm) * DeskStretch.Z;
	return FVector(-KitAxis.X, -KitAxis.Y, DeskWaxTop - WaxTopCm);
}

FVector UAcStandingCandleComponent::WickCm() const
{
	return CandleWick + (bDesk ? DeskShift() : FVector(0, 0, RaiseCm));
}

void UAcStandingCandleComponent::RestoreLight()
{
	if (UPointLightComponent* Light = SourceLight.Get()) { Light->SetRelativeLocation(OriginalLightLocation); }
	SourceLight.Reset();
}

void UAcStandingCandleComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (SourceMesh.IsValid() && bApplied) { SourceMesh->SetHiddenInGame(bOriginalHidden); }
	RestoreLight();
	OwnLight.Retire();
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(false); }
		}
	}
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	Parts.Reset();
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
