#include "AcBronzeDoorComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgBronze.h"
#include "AcTownDecorationAssets.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

UAcBronzeDoorComponent::UAcBronzeDoorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcBronzeDoorComponent::Supports(uint32 SetupId)
{
	return SetupId == AcHoltburgBronze::DoorSetupId;
}

void UAcBronzeDoorComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	if (!Supports(SetupId) || Actor.FindComponentByClass<UAcBronzeDoorComponent>()) { return; }
	UAcBronzeDoorComponent* Component = NewObject<UAcBronzeDoorComponent>(&Actor);
	Actor.AddInstanceComponent(Component);
	Component->Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	Component->RegisterComponent();
	if (Component->Source) { Component->AddTickPrerequisiteComponent(Component->Source); }
}

void UAcBronzeDoorComponent::SetPresentationVisible(bool bEnabled)
{
	if (Leaf) { AcUtil::SetDrawnWithCameraBody(*Leaf, bEnabled && Source && Source->IsVisible()); }
	if (!Source || bEnabled == bApplied) { return; }
	if (bEnabled)
	{
		bSourceMainPass = Source->bRenderInMainPass;
		bSourceDepthPass = Source->bRenderInDepthPass;
		bSourceShadow = Source->CastShadow;
	}
	// Keep the skeletal source, its materials and collision alive for native
	// animation, interaction and dissolve. Hide only its rendering.
	Source->SetRenderInMainPass(bEnabled ? false : bSourceMainPass);
	Source->SetRenderInDepthPass(bEnabled ? false : bSourceDepthPass);
	Source->SetCastShadow(bEnabled ? false : bSourceShadow);
	bApplied = bEnabled;
}

void UAcBronzeDoorComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bEnabled = false;
	if (Rendition)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bEnabled = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	bEnabled = bEnabled && Source && Source->DoesSocketExist(TEXT("Part00"));
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		PresentationLoad.Request(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::BronzeMonument));
	}
	if (bEnabled && !Leaf && PresentationLoad.IsComplete())
	{
		UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_bronze_door"));
		if (Shape && Shape->GetNumSections(0) > 0 && Shape->GetMaterial(0)) { CreateLeaf(*Shape); }
	}
	SetPresentationVisible(bEnabled && Leaf);
}

void UAcBronzeDoorComponent::CreateLeaf(UStaticMesh& Shape)
{
	Leaf = NewObject<UStaticMeshComponent>(GetOwner(), TEXT("BronzeDoorLeaf"));
	GetOwner()->AddInstanceComponent(Leaf);
	Leaf->SetupAttachment(Source, TEXT("Part00"));
	Leaf->SetMobility(EComponentMobility::Movable);
	Leaf->SetStaticMesh(&Shape);
	// The drawn leaf stops the camera (#2804); it swings with the door, so the camera's view
	// through an open doorway matches what is drawn.
	AcUtil::PrepareCameraBody(*Leaf);
	Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Leaf->SetGenerateOverlapEvents(false);
	Leaf->SetCanEverAffectNavigation(false);
	AcDungeonAmbientChannels::SelectProp(*Leaf);
	Leaf->RegisterComponent();
}

void UAcBronzeDoorComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	SetPresentationVisible(false);
	if (IsValid(Leaf)) { Leaf->DestroyComponent(); }
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
