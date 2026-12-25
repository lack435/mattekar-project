#include "AcHoltburgCommonPropComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcBridgeLog.h"
#include "AcDungeonAmbientChannels.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWorldStreamer.h"
#include "AcWorldTeardownHelpers.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcWinterCap.h"

UAcHoltburgCommonPropComponent::UAcHoltburgCommonPropComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHoltburgCommonPropComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
    if (SetupId != 0x02000180) { return; }
    if (Actor.FindComponentByClass<UAcHoltburgCommonPropComponent>()) { return; }
    auto* Source = Actor.FindComponentByClass<UStaticMeshComponent>();
    if (!Source) { return; }
    auto* Component = NewObject<UAcHoltburgCommonPropComponent>(&Actor);
    Component->Source = Source;
    Component->bSourceVisible = Source->IsVisible();
    Actor.AddInstanceComponent(Component);
    Component->RegisterComponent();
}

void UAcHoltburgCommonPropComponent::Restore()
{
	if (!bApplied || !IsValid(Source)) { return; }
	Source->SetVisibility(bSourceVisible);
	AcUtil::RestoreSourceCamera(*Source, bSourceBlockedCamera);
	bApplied = false;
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
		PresentationLoad.Request({AcTownDecorationAssets::ObjectPath(Root + TEXT("SM_Well"))});
	}
	return PresentationLoad.IsComplete();
}

void UAcHoltburgCommonPropComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Dt, Type, Tick);
    if (!IsValid(Source)) { return; }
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
            // The drawn well stands where its source placement does, so it shares the winter
            // cap affinity the streamer sampled for that placement (#7914).
            const TArray<float>& SourceData = Source->GetCustomPrimitiveData().Data;
            if (SourceData.IsValidIndex(AcPrimitiveDataSlots::WinterAffinity))
            {
                Well->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity,
                    SourceData[AcPrimitiveDataSlots::WinterAffinity]);
            }
            Well->RegisterComponent();
            UAcWorldStreamer::RegisterWinterFixture(*Well);
            // A placed well takes its source's weather (#2770); a mirrored one gets the mirror's pass.
            UStaticMeshComponent* Part = Well;
            UAcWorldStreamer::BindPlacedPartsWeather(*Source, MakeArrayView(&Part, 1), TEXT("HoltburgWellExterior"));
        }
    }
    bEnabled &= IsValid(Well);
    if (Well)
    {
        Well->SetVisibility(bEnabled);
        Well->SetCollisionEnabled(bEnabled ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    }
    if (!bEnabled) { Restore(); return; }
    Source->SetVisibility(false);
    AcUtil::ReleaseSourceCamera(*Source, bSourceBlockedCamera);
    bApplied = true;
}
