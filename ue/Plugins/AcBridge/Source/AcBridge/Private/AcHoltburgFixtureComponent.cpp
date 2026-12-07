#include "AcHoltburgFixtureComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcTownDecorationAssets.h"
#include "AcStaticParticles.h"
#include "AcAssetLibrary.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

// The remastered lamp head over the post's foot.
static const FVector LampHeadCm(0, 0, 174);

UAcHoltburgFixtureComponent::UAcHoltburgFixtureComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHoltburgFixtureComponent::AttachIfSupported(UAcStaticParticleComponent& Program, uint32 SetupId, uint32 CellId)
{
    // Retail's tall standing candle (model 0x01001774) is the street lamp outdoors (lit 05D8, 16B3): an
    // open flame does not belong in the rain. Indoors, and placed without a light (1AAE), it stays a
    // candle: UAcStandingCandleComponent.
    const bool bOutdoorCell = (CellId & 0xFFFF) < 0x100;
    const bool bStandingLamp = bOutdoorCell && (SetupId == 0x020005D8 || SetupId == 0x020016B3);
    if (!bStandingLamp) { return; }
    AActor* Actor = Program.GetOwner();
    if (!Actor) { return; }
    // A program replaced on the actor (its setup changed) takes a fresh fixture with it.
    if (UAcHoltburgFixtureComponent* Existing = Actor->FindComponentByClass<UAcHoltburgFixtureComponent>())
    {
        if (Existing->Source == &Program) { return; }
        Existing->DestroyComponent();
    }
    auto* Component = NewObject<UAcHoltburgFixtureComponent>(Actor);
    Component->Source = &Program;
    Component->SourceMesh = Actor->FindComponentByClass<UStaticMeshComponent>();
    Actor->AddInstanceComponent(Component);
    Component->RegisterComponent();
    Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcHoltburgFixtureComponent::PrepareAssets()
{
	if (!PresentationLoad.IsRequested())
	{
		const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/");
		TArray<FSoftObjectPath> Paths;
		for (const TCHAR* Name : {TEXT("SM_iron"), TEXT("SM_glass"), TEXT("SM_flame")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(Root + Name));
		}
		// The lamp's fire is optional: without it the lamp keeps its own flame.
		Paths.Append(UAcFireComponent::AssetPaths());
		PresentationLoad.Request(Paths);
	}
	return PresentationLoad.IsComplete();
}

bool UAcHoltburgFixtureComponent::LoadPresentation()
{
    bLoaded = true;
    const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/SM_");
    TArray<UStaticMesh*> Shapes;
    const TArray<FString> Names = {TEXT("iron"), TEXT("glass"), TEXT("flame")};
    for (const FString& Name : Names)
    {
        auto* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(Root + Name + TEXT(".SM_") + Name);
        if (!Shape) { return false; }
        Shapes.Add(Shape);
    }
    AActor* Actor = GetOwner();
    for (int32 Index = 0; Index < Shapes.Num(); ++Index)
    {
        UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
        Actor->AddInstanceComponent(Part);
        Part->SetupAttachment(Source);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetStaticMesh(Shapes[Index]);
        if (Index == 0 && SourceMesh.IsValid() && SourceMesh->GetMaterial(0))
        {
            auto* Material = Part->CreateDynamicMaterialInstance(0);
            if (Material) { Material->CopyMaterialUniformParameters(SourceMesh->GetMaterial(0)); }
        }
        // The drawn lamp stops the camera (#2804); its flame and the smoke are not surfaces.
        AcUtil::PrepareCameraBody(*Part);
        if (Index == 2) { AcUtil::OptOutOfCameraCollision(*Part); }
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetCastShadow(Index == 0);
        AcDungeonAmbientChannels::SelectProp(*Part);
        Part->RegisterComponent();
        Parts.Add(Part);
    }
    // The kit's fire burns in place of the lamp's flame while the tick shows it (lit,
    // Effects Remastered, in view).
    if (Parts.Num() == 3) { UAcFireComponent::ReplaceFlame(*Parts[2], AcFire::StreetLamp()); }
    return true;
}

void UAcHoltburgFixtureComponent::TickComponent(float DeltaTime, ELevelTick TickType,
    FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (!IsValid(Source)) { DestroyComponent(); return; }
    UAcAssetLibrary* Assets = Source->Assets.Get();
    const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
    const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
    const bool bRequested = bWorld;
    if (bRequested && !bLoaded && PrepareAssets()) { bReady = LoadPresentation(); }
    const bool bEnabled = bRequested && bReady;
    FVector Camera = FVector::ZeroVector;
    const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
    bool bEmitting = false, bInRange = false;
    for (const auto& Pair : Source->Emitters)
    {
        if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
        {
            bEmitting |= Emitter->IsLit();
            bInRange |= bCamera && !Emitter->IsBeyondViewDistance(Camera);
            Emitter->SetPresentationReplaced(bEnabled && bEffects);
        }
    }
    const bool bDraw = bEnabled && Source->IsCellEligible() && !GetOwner()->IsHidden();
    for (int32 Index = 0; Index < Parts.Num(); ++Index)
    { AcUtil::SetDrawnWithCameraBody(*Parts[Index], bDraw && (Index != 2 || (bEffects && bEmitting && bInRange))); }
    if (bEnabled && !bApplied)
    {
        if (SourceMesh.IsValid())
        { bSourceVisible = SourceMesh->IsVisible(); SourceMesh->SetVisibility(false); }
        bApplied = true;
    }
    else if (!bEnabled && bApplied)
    {
        if (SourceMesh.IsValid()) { SourceMesh->SetVisibility(bSourceVisible); }
        bApplied = false;
    }
    TInlineComponentArray<ULightComponent*> Lights(GetOwner());
    const bool bReplaceLights = bEnabled && bEffects;
    if (bReplaceLights && !LampLight.IsValid())
    {
        // The remastered lamp keeps the retail light rather than standing in for it: the
        // brightest point light moves to the new lamp head (it sits ~2.8 m off the new post)
        // and stays under the setup-light service, so live cvars, flicker and shadows all keep
        // working. A separate stand-in light went stale the moment its source was hidden (the
        // service only flickers visible lights) and was a fixed 100 lm glow before that.
        UPointLightComponent* Brightest = nullptr;
        for (ULightComponent* Light : Lights)
        {
            UPointLightComponent* Point = Cast<UPointLightComponent>(Light);
            if (Point && (Brightest == nullptr || Point->Intensity > Brightest->Intensity)) { Brightest = Point; }
        }
        if (Brightest)
        {
            LampLight = Brightest;
            LampLightRelative = Brightest->GetRelativeLocation();
            Brightest->SetWorldLocation(Source->GetComponentTransform().TransformPosition(LampHeadCm));
        }
    }
    else if (!bReplaceLights && LampLight.IsValid())
    {
        RestoreLampLight();
    }
    for (ULightComponent* Light : Lights)
    {
        if (Light == LampLight.Get()) { continue; }
        if (bEnabled && bEffects)
        {
            if (!SourceLights.Contains(Light)) { SourceLights.Add(Light, Light->IsVisible()); }
            Light->SetVisibility(false);
        }
        else if (bool* Visible = SourceLights.Find(Light))
        { Light->SetVisibility(*Visible); SourceLights.Remove(Light); }
    }
}

void UAcHoltburgFixtureComponent::RestoreLampLight()
{
    if (ULightComponent* Light = LampLight.Get()) { Light->SetRelativeLocation(LampLightRelative); }
    LampLight.Reset();
}

void UAcHoltburgFixtureComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	PresentationLoad.Reset();
    if (SourceMesh.IsValid() && bApplied) { SourceMesh->SetVisibility(bSourceVisible); }
    RestoreLampLight();
    for (const auto& Pair : SourceLights) { if (Pair.Key.IsValid()) { Pair.Key->SetVisibility(Pair.Value); } }
    if (IsValid(Source))
    {
        for (const auto& Pair : Source->Emitters)
        { if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(false); } }
    }
    for (const auto& Part : Parts)
    {
        if (IsValid(Part))
        {
            UAcFireComponent::Retire(*Part);
            Part->DestroyComponent();
        }
    }
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}
