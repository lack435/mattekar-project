#include "AcHoltburgLifeStoneComponent.h"
#include "AcRemasterSourceMaterials.h"
#include "AcDungeonAmbientChannels.h"
#include "AcLifeStoneMotion.h"
#include "AcTownDecorationAssets.h"
#include "AcEffectsDomain.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcLightingController.h"
#include "AcWorldStreamer.h"
#include "AcWorldPick.h"
#include "AcBridgeLog.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

static const FString LifeStoneRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/LifeStone/");

UAcHoltburgLifeStoneComponent::UAcHoltburgLifeStoneComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHoltburgLifeStoneComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
    UAcHoltburgLifeStoneComponent* Existing = Actor.FindComponentByClass<UAcHoltburgLifeStoneComponent>();
    if (!AcLifeStone::Supports(SetupId))
    {
        if (Existing) { Existing->DestroyComponent(); }
        return;
    }
    if (Existing) { return; }
    UAcHoltburgLifeStoneComponent* Component = NewObject<UAcHoltburgLifeStoneComponent>(&Actor);
    Component->Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
    if (!Component->Source) { return; }
    Actor.AddInstanceComponent(Component);
    Component->RegisterComponent();
    Component->AddTickPrerequisiteComponent(Component->Source);
}

bool UAcHoltburgLifeStoneComponent::PrepareAssets()
{
    if (!PresentationLoad.IsRequested())
    {
        TArray<FSoftObjectPath> Paths;
        for (const TCHAR* Name : {TEXT("M_HiddenSupports"), TEXT("M_CrystalFar"), TEXT("SM_crystal"),
            TEXT("SM_support_a"), TEXT("SM_support_b"), TEXT("SM_energy")})
        {
            Paths.Add(AcTownDecorationAssets::ObjectPath(LifeStoneRoot + Name));
        }
        PresentationLoad.Request(Paths);
    }
    return PresentationLoad.IsComplete();
}

bool UAcHoltburgLifeStoneComponent::LoadParts()
{
    HiddenMaterial = AcTownDecorationAssets::Resolve<UMaterialInterface>(LifeStoneRoot + TEXT("M_HiddenSupports"));
    UMaterialInterface* Far = AcTownDecorationAssets::Resolve<UMaterialInterface>(LifeStoneRoot + TEXT("M_CrystalFar"));
    TArray<UStaticMesh*> Meshes;
    for (const TCHAR* Name : {TEXT("SM_crystal"), TEXT("SM_support_a"), TEXT("SM_support_b"), TEXT("SM_energy")})
    {
        UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(LifeStoneRoot + Name);
        if (!Mesh || !Mesh->GetMaterial(0)) { return false; }
        Meshes.Add(Mesh);
    }
    if (!HiddenMaterial || !Far) { return false; }
    AActor* Actor = GetOwner();
    for (UStaticMesh* Mesh : Meshes)
    {
        UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
        Actor->AddInstanceComponent(Part);
        Part->SetupAttachment(Source);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetStaticMesh(Mesh);
        // Keep the crystal's full levitation envelope below low dungeon ceilings.
        // The supports stay at native scale; the arcs and lights follow the scaled heart.
        if (Parts.IsEmpty())
        {
            Part->SetRelativeScale3D(FVector(.75f));
        }
        // The drawn crystal and supports stop the camera (#2804); the energy arcs are light, not a surface,
        // so they neither stop it nor take a click meant for a neighbour (#3517).
        AcUtil::PrepareCameraBody(*Part);
        if (Parts.Num() == 3)
        {
            AcUtil::OptOutOfCameraCollision(*Part);
            Part->ComponentTags.Add(AcWorldPick::NoPickTag);
        }
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        Part->SetVisibility(false);
        Part->ComponentTags.Add(TEXT("MattekarLifeStone"));
        AcDungeonAmbientChannels::SelectProp(*Part);
        Part->RegisterComponent();
        Parts.Add(Part);
    }
    // Root attachment avoids double-applying the bone pose. Tick reads Part03
    // after the native animation, then applies levitation exactly once.
    CrystalMaterial = Parts[0]->CreateAndSetMaterialInstanceDynamic(0);
    FarMaterial = UMaterialInstanceDynamic::Create(Far, this);
    // The supports are a gated exterior finish (#2770); their MID follows the surface shader tier.
    SupportAuthored = Parts[1]->GetMaterial(0);
    const UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
    UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
    SupportMaterial = UMaterialInstanceDynamic::Create(
        Assets ? Assets->ResolveSurfaceShaderMaterial(SupportAuthored) : SupportAuthored.Get(), this);
    Parts[1]->SetMaterial(0, SupportMaterial);
    Parts[2]->SetMaterial(0, SupportMaterial);
    EnergyMaterial = Parts[3]->CreateAndSetMaterialInstanceDynamic(0);
    Parts[3]->SetCastShadow(false);
    Parts[3]->SetBoundsScale(1.5f);
    Glow = NewObject<UPointLightComponent>(Actor, TEXT("LifeStoneGlow"));
    GroundGlow = NewObject<USpotLightComponent>(Actor, TEXT("LifeStoneGroundGlow"));
    for (UPointLightComponent* Light : {Glow.Get(), static_cast<UPointLightComponent*>(GroundGlow.Get())})
    {
        Actor->AddInstanceComponent(Light);
        Light->SetupAttachment(Source);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetSpecularScale(0.f);
        Light->SetCastShadows(false);
        Light->bAffectTranslucentLighting = false;
        Light->SetVisibility(false);
        Light->RegisterComponent();
    }
    Glow->SetLightColor(FLinearColor(.018f, .22f, 1.f));
    Glow->SetAttenuationRadius(480.f);
    Glow->SetSourceRadius(40.f);
    GroundGlow->SetLightColor(FLinearColor(.012f, .20f, 1.f));
    GroundGlow->SetAttenuationRadius(700.f);
    GroundGlow->SetSourceRadius(60.f);
    GroundGlow->SetInnerConeAngle(70.f);
    GroundGlow->SetOuterConeAngle(86.f);
    UE_LOG(LogAcWorldStream, Log, TEXT("Global Life Stone bound to %s; four LOD meshes, source collision retained"), *Actor->GetName());
    return true;
}

void UAcHoltburgLifeStoneComponent::RefreshSupportTier(UAcAssetLibrary& Assets)
{
    if (!SupportMaterial || !SupportAuthored) { return; }
    UMaterialInterface* Parent = Assets.ResolveSurfaceShaderMaterial(SupportAuthored);
    if (!Parent || SupportMaterial->Parent == Parent) { return; }
    // The copy keeps the bound weather; UpdatePresentation installs the new MID.
    UMaterialInstanceDynamic* Current = UMaterialInstanceDynamic::Create(Parent, this);
    Current->CopyMaterialUniformParameters(SupportMaterial);
    SupportMaterial = Current;
}

void UAcHoltburgLifeStoneComponent::SetVisible(bool bVisible)
{
    for (int32 Index = 0; Index < Parts.Num(); ++Index)
    {
        // UpdatePresentation alone enables arcs; avoid waking a culled render
        // state just to hide it again later in the same tick.
        if ((!bVisible || Index != 3) && IsValid(Parts[Index])) { AcUtil::SetDrawnWithCameraBody(*Parts[Index], bVisible); }
    }
    if (!bVisible)
    {
        if (Glow) { Glow->SetVisibility(false); }
        if (GroundGlow) { GroundGlow->SetVisibility(false); }
    }
}

void UAcHoltburgLifeStoneComponent::Restore()
{
    if (bApplied && IsValid(Source))
    {
        for (int32 Index = 0; Index < SourceMaterials.Num(); ++Index)
        {
            if (AcRemasterSourceMaterials::MatchesInstalledMaterial(Source->GetMaterial(Index), HiddenMaterial) && SourceMaterials[Index])
            {
                Source->SetMaterial(Index, SourceMaterials[Index]);
            }
        }
    }
    SetVisible(false);
    bApplied = false;
}

void UAcHoltburgLifeStoneComponent::UpdatePresentation(bool bEffects, float DistanceCm)
{
    const AcLifeStone::FMotion Motion = AcLifeStone::Evaluate(GetWorld()->GetTimeSeconds());
    const FTransform Bone = Source->GetSocketTransform(TEXT("Part03"));
    const FQuat Rotation = bEffects ? Motion.Wobble.Quaternion() * Bone.GetRotation() : Bone.GetRotation();
    Parts[0]->SetWorldLocationAndRotation(Bone.GetLocation() + (bEffects ? Motion.Offset : FVector::ZeroVector), Rotation);
    const FVector Heart = Parts[0]->GetComponentTransform().TransformPosition(FVector(0, 0, 45));
    const FVector Offset = Parts[3]->GetComponentTransform().InverseTransformPosition(Heart) - FVector(0, 0, 245);
    EnergyMaterial->SetVectorParameterValue(TEXT("HeartOffset"), FLinearColor(Offset.X, Offset.Y, Offset.Z, 0.f));
    // Finish the visual blend before either edge of the material-swap hysteresis.
    CrystalMaterial->SetScalarParameterValue(TEXT("InteriorDetail"),
        1.f - AcLifeStone::Smooth(2000.f, 3000.f, DistanceCm));
    // Hysteresis prevents camera jitter swapping the expensive interior repeatedly.
    bFar = DistanceCm > (bFar ? 3000.f : 3500.f);
    Parts[0]->SetMaterial(0, bFar ? FarMaterial.Get() : CrystalMaterial.Get());
    // A surface-weather refresh can wrap these slots and copy their uniforms.
    // Retain the live owner MIDs (the supports carry their own bound weather)
    // so heart tracking and glow do not freeze in that copied snapshot.
    Parts[1]->SetMaterial(0, SupportMaterial);
    Parts[2]->SetMaterial(0, SupportMaterial);
    Parts[3]->SetMaterial(0, EnergyMaterial);
    // EffectsEnabled scales only the emission, so it carries the night glow gain (#2970).
    // Crystal and support glow belong to World Art (#10578); Effects gates only the added extras.
    const float GlowGain = UAcLightingController::GetGlowGain();
    for (UMaterialInstanceDynamic* Material : {CrystalMaterial.Get(), FarMaterial.Get(), SupportMaterial.Get()})
    {
        Material->SetScalarParameterValue(TEXT("EffectsEnabled"), GlowGain);
        Material->SetScalarParameterValue(TEXT("HeartPhase"), Motion.HeartPhase);
    }
    CrystalMaterial->SetScalarParameterValue(TEXT("VioletSurge"), bEffects ? Motion.Surge : 0.f);
    const float Arcs = bEffects ? AcLifeStone::ArcFade(DistanceCm) : 0.f;
    EnergyMaterial->SetScalarParameterValue(TEXT("EffectsEnabled"), Arcs * GlowGain);
    EnergyMaterial->SetScalarParameterValue(TEXT("HeartPhase"), Motion.HeartPhase);
    Parts[3]->SetVisibility(Arcs > 0.f);
    const float Light = AcLifeStone::LightFade(DistanceCm);
    Glow->SetVisibility(Light > 0.f);
    GroundGlow->SetVisibility(Light > 0.f);
    if (Light > 0.f)
    {
        Glow->SetWorldLocation(Heart - FVector(0, 0, 60));
        Glow->SetIntensity(Motion.LightLumens * .045f * Light);
        GroundGlow->SetWorldLocationAndRotation(Heart - FVector(0, 0, 170), FRotator(-90, 0, 0));
        GroundGlow->SetIntensity(Motion.LightLumens * .25f * Light);
    }
}

bool UAcHoltburgLifeStoneComponent::HasSourceGeometry() const
{
	return IsValid(Source) && Source->GetNumMaterials() > 0 && Source->GetBoneIndex(TEXT("Part03")) != INDEX_NONE;
}

void UAcHoltburgLifeStoneComponent::HideSource()
{
    SourceMaterials.SetNum(Source->GetNumMaterials());
    AcRemasterSourceMaterials::Visit(*Source, [this](int32 Index)
    {
        UMaterialInterface* Bound = Source->GetMaterial(Index);
        if (AcRemasterSourceMaterials::MatchesInstalledMaterial(Bound, HiddenMaterial)) { return; }
        // Do not restore a frozen dissolve MID when switching World Art back.
        UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Bound);
        if (!Stable && Bound) { return; }
        if (!AcRemasterSourceMaterials::MatchesInstalledMaterial(Stable, HiddenMaterial)) { SourceMaterials[Index] = Stable; }
        Source->SetMaterial(Index, HiddenMaterial);
    });
}

void UAcHoltburgLifeStoneComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (!IsValid(Source)) { DestroyComponent(); return; }
    if (UAcAssetLibrary* Assets = SurfaceTier.BeginRefresh(*this)) { RefreshSupportTier(*Assets); }
    const UGameInstance* Game = GetWorld()->GetGameInstance();
    const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
    bool bArt = false;
    bool bEffects = false;
    if (Rendition)
    {
        for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
        {
            if (Family.Family == EMattekarRenditionFamily::WorldArt)
            { bArt = Family.Effective == EMattekarRenditionChoiceV1::Remastered; }
            // Built-in fixture effects follow the request even without a catalog provider.
            if (Family.Family == EMattekarRenditionFamily::Effects)
            { bEffects = Family.Requested == EMattekarRenditionChoiceV1::Remastered; }
        }
    }
    bArt &= HasSourceGeometry();
    if (bArt && !bLoadAttempted && PrepareAssets())
    {
        bLoadAttempted = true;
        if (!LoadParts()) { UE_LOG(LogAcWorldStream, Warning, TEXT("Life Stone assets missing; retaining source visuals")); }
    }
    bArt &= Parts.Num() == 4 && !GetOwner()->IsHidden() && Source->IsVisible() && !Source->bHiddenInGame;
    if (!bArt) { Restore(); SetComponentTickInterval(.25f); return; }
    HideSource();
    bApplied = true;
    // The supports stand outdoors on the mirrored life stone: its own MID takes the source's weather.
    if (!bSupportWeather && SupportMaterial)
    {
        const UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
        UAcWorldStreamer* Weather = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
        bSupportWeather = Weather && Weather->BindOwnedExteriorWeather(*SupportMaterial, SourceMaterials[0]);
    }
    SetVisible(true);
    const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
    const float Distance = Camera ? static_cast<float>(FVector::Distance(Camera->GetCameraLocation(), Source->GetComponentLocation())) : FLT_MAX;
    SetComponentTickInterval(Distance < 4000.f ? 0.f : .1f);
    UpdatePresentation(bEffects, Distance);
}

void UAcHoltburgLifeStoneComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
    Restore();
    for (UStaticMeshComponent* Part : Parts) { if (IsValid(Part)) { Part->DestroyComponent(); } }
    Parts.Reset();
    if (IsValid(Glow)) { Glow->DestroyComponent(); }
    if (IsValid(GroundGlow)) { GroundGlow->DestroyComponent(); }
    PresentationLoad.Reset();
    Super::OnComponentDestroyed(bDestroyingHierarchy);
}
