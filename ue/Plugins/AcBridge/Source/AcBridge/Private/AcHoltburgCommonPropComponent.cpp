#include "AcHoltburgCommonPropComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

UAcHoltburgCommonPropComponent::UAcHoltburgCommonPropComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHoltburgCommonPropComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
    // Setup 0x020006EF is the Holtburg town banner and nothing else uses it, so the founding
    // banner applies to every placement of it.
    if (SetupId != 0x02000180 && SetupId != 0x020006EF) { return; }
    if (Actor.FindComponentByClass<UAcHoltburgCommonPropComponent>()) { return; }
    auto* Source = Actor.FindComponentByClass<UStaticMeshComponent>();
    if (!Source) { return; }
    auto* Component = NewObject<UAcHoltburgCommonPropComponent>(&Actor);
    Component->Source = Source;
    Component->bBanner = SetupId == 0x020006EF;
    Component->bSourceVisible = Source->IsVisible();
    Actor.AddInstanceComponent(Component);
    Component->RegisterComponent();
}

UAcWorldStreamer* UAcHoltburgCommonPropComponent::GetWeatherStreamer() const
{
    const UWorld* World = GetWorld();
    UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
    return Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
}

void UAcHoltburgCommonPropComponent::RefreshBannerTier(UAcAssetLibrary& Assets)
{
	// The cloth's set-aside native wrapper misses tier refreshes while the founding painting is shown.
	if (UAcWorldStreamer* Weather = GetWeatherStreamer(); Weather && NativeWeatherSource && NativeCloth)
	{
		if (UMaterialInstanceDynamic* Rebuilt = Weather->RefreshSetAsideSurfaceWeather(*NativeCloth, NativeWeatherKey))
		{
			NativeCloth = Rebuilt;
			Weather->GetSurfaceWeatherKey(Rebuilt, NativeWeatherKey);
			NativeWeatherSource = NativeWeatherKey.Source;
		}
	}
	if (BannerMaterial && BannerAuthored)
	{
		UMaterialInterface* Parent = Assets.ResolveSurfaceShaderMaterial(BannerAuthored);
		if (Parent && BannerMaterial->Parent != Parent)
		{
			UMaterialInstanceDynamic* Current = UMaterialInstanceDynamic::Create(Parent, this);
			Current->CopyMaterialUniformParameters(BannerMaterial);
			if (IsValid(Source) && Source->GetMaterial(ClothSlot) == BannerMaterial)
			{
				Source->SetMaterial(ClothSlot, Current);
			}
			BannerMaterial = Current;
		}
	}
}

void UAcHoltburgCommonPropComponent::Restore()
{
	if (!bApplied || !IsValid(Source)) { return; }
	if (bBanner)
	{
		if (Source->GetMaterial(ClothSlot) == BannerMaterial)
		{
			Source->SetMaterial(ClothSlot, NativeCloth);
		}
	}
	else
	{
		Source->SetVisibility(bSourceVisible);
		AcUtil::RestoreSourceCamera(*Source, bSourceBlockedCamera);
	}
	bApplied = false;
}

void UAcHoltburgCommonPropComponent::ApplyBanner()
{
	UMaterialInterface* Current = Source->GetMaterial(ClothSlot);
	if (Current != BannerMaterial)
	{
		NativeCloth = Current;
		NativeWeatherKey = {};
		if (UAcWorldStreamer* Weather = GetWeatherStreamer())
		{
			Weather->GetSurfaceWeatherKey(Current, NativeWeatherKey);
		}
		NativeWeatherSource = NativeWeatherKey.Source;
	}
	BannerMaterial->SetVectorParameterValue(TEXT("Origin"), FLinearColor(Source->GetComponentLocation()));
	if (!bBannerWeather)
	{
		UAcWorldStreamer* Weather = GetWeatherStreamer();
		bBannerWeather = Weather && Weather->BindOwnedExteriorWeather(*BannerMaterial, NativeCloth);
	}
	if (Current != BannerMaterial)
	{
		Source->SetMaterial(ClothSlot, BannerMaterial);
	}
}

void UAcHoltburgCommonPropComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	PresentationLoad.Reset();
	if (!AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Restore();
		if (Well) { Well->DestroyComponent(); }
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UAcHoltburgCommonPropComponent::PrepareAssets()
{
	if (!PresentationLoad.IsRequested())
	{
		const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/");
		PresentationLoad.Request({AcTownDecorationAssets::ObjectPath(Root + (bBanner ? TEXT("M_Banner2") : TEXT("SM_Well")))});
	}
	return PresentationLoad.IsComplete();
}

void UAcHoltburgCommonPropComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Dt, Type, Tick);
    if (!IsValid(Source)) { return; }
    if (UAcAssetLibrary* Assets = SurfaceTier.BeginRefresh(*this)) { RefreshBannerTier(*Assets); }
    const auto* Game = GetWorld()->GetGameInstance();
    const auto* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
    bool bEnabled = false;
    if (Rendition)
    {
        for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
        {
            if (Family.Family == EMattekarRenditionFamily::WorldArt)
            { bEnabled = Family.Effective == EMattekarRenditionChoiceV1::Remastered; }
        }
    }
    if (bEnabled && !bLoaded && PrepareAssets())
    {
        bLoaded = true;
        const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/");
		if (bBanner)
		{
			ClothSlot = Source->GetMaterialIndex(TEXT("surface_0x08000D13"));
			BannerAuthored = AcTownDecorationAssets::Resolve<UMaterialInterface>(Root + TEXT("M_Banner2"));
			if (ClothSlot != INDEX_NONE && BannerAuthored)
			{
				const UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
				UAcAssetLibrary* Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
				BannerMaterial = UMaterialInstanceDynamic::Create(
					Assets ? Assets->ResolveSurfaceShaderMaterial(BannerAuthored) : BannerAuthored.Get(), this);
			}
		}
        else
        {
            auto* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Root+TEXT("SM_Well.SM_Well"));
            if (Mesh)
            {
                Well = NewObject<UStaticMeshComponent>(GetOwner(), TEXT("HoltburgWell"));
                GetOwner()->AddInstanceComponent(Well);
                Well->SetupAttachment(Source);
                Well->SetMobility(EComponentMobility::Movable);
                Well->SetStaticMesh(Mesh);
                // The hidden native well no longer stops the camera; the drawn one does (#2804).
                AcUtil::PrepareCameraBody(*Well);
                Well->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Well->SetGenerateOverlapEvents(false);
                Well->SetCanEverAffectNavigation(false);
                // Underground it is a prop, not a retail cell shell: the shell's flat fill washes it out.
                if (AcDungeonAmbientChannels::IsInDungeonCell(*Source))
                {
                    AcDungeonAmbientChannels::SelectProp(*Well);
                }
                Well->RegisterComponent();
                // A placed well takes its source's weather (#2770); a mirrored one gets the mirror's pass.
                UAcWorldStreamer* Weather = GetWeatherStreamer();
                UStaticMeshComponent* Part = Well;
                if (Weather && Source->GetNumMaterials() > 0 && Weather->GetSurfaceWeatherSource(Source->GetMaterial(0)))
                {
                    Weather->BindAuthoredExteriorWeather(MakeArrayView(&Part, 1), Source->GetMaterial(0), TEXT("HoltburgWellExterior"));
                }
            }
        }
    }
    bEnabled &= bBanner ? IsValid(BannerMaterial) : IsValid(Well);
    if (Well)
    {
        Well->SetVisibility(bEnabled);
        Well->SetCollisionEnabled(bEnabled ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    }
    if (!bEnabled) { Restore(); return; }
    if (bBanner)
    {
        ApplyBanner();
    }
    else
    {
        Source->SetVisibility(false);
        AcUtil::ReleaseSourceCamera(*Source, bSourceBlockedCamera);
    }
    bApplied = true;
}
