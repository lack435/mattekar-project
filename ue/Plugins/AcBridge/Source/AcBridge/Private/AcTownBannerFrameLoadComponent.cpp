#include "AcTownBannerFrameLoadComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownBanners.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static const FName FrameBoundTag(TEXT("AluvianTownBannerFrame"));
static const FName MastSlot(TEXT("surface_0x080001C8"));
static const FName RailsSlot(TEXT("surface_0x080001C9"));
static const FSoftObjectPath FieldFramePath(TEXT("/Game/Mattekar/Rendition/WorldArt/Signs/AluvianFrame/SM_FieldFrame.SM_FieldFrame"));
static const FSoftObjectPath FrameMaskPath(TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden.M_Hidden"));

UAcTownBannerFrameLoadComponent::UAcTownBannerFrameLoadComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .25f;
}

void UAcTownBannerFrameLoadComponent::Attach(UMeshComponent& Source, uint32 SetupId)
{
	AActor* Actor = Source.GetOwner();
	if (!Actor || SetupId < 0x020006EA || SetupId > AcTownBanners::LastSetupId ||
		Source.ComponentHasTag(FrameBoundTag) || Source.GetMaterialIndex(MastSlot) == INDEX_NONE ||
		Source.GetMaterialIndex(RailsSlot) == INDEX_NONE || Actor->FindComponentByClass<UAcTownBannerFrameLoadComponent>())
	{
		return;
	}
	UAcTownBannerFrameLoadComponent* Component = NewObject<UAcTownBannerFrameLoadComponent>(Actor);
	Component->Source = &Source;
	Component->Load.Request({FieldFramePath, FrameMaskPath});
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcTownBannerFrameLoadComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Load.IsComplete())
	{
		return;
	}
	UStaticMesh* Frame = Cast<UStaticMesh>(FieldFramePath.ResolveObject());
	UMaterialInterface* Mask = Cast<UMaterialInterface>(FrameMaskPath.ResolveObject());
	if (IsValid(Source) && Frame && Mask)
	{
		const int32 Mast = Source->GetMaterialIndex(MastSlot);
		const int32 Rails = Source->GetMaterialIndex(RailsSlot);
		if (Mast != INDEX_NONE && Rails != INDEX_NONE)
		{
			if (UStaticMeshComponent* Timber = UAcHoltburgPresentationComponent::AddMesh(
				*Source, *Source, Frame, EAcPresentationLighting::RetainSource))
			{
				AcUtil::OptOutOfCameraCollision(*Timber);
				UAcHoltburgPresentationComponent::AddSurface(*Source, Mast, Mask);
				UAcHoltburgPresentationComponent::AddSurface(*Source, Rails, Mask);
				Source->ComponentTags.Add(FrameBoundTag);
			}
		}
	}
	Load.Reset();
	DestroyComponent();
}
