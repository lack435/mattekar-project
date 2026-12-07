#include "AcFortGateComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcAssetLibrary.h"
#include "AcSharedFortifications.h"
#include "AcTownDecorationAssets.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

UAcFortGateComponent::UAcFortGateComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcFortGateComponent::Supports(uint32 SetupId)
{
	return SetupId == AcSharedFortifications::MovingGateSetupId;
}

void UAcFortGateComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	if (!Supports(SetupId) || Actor.FindComponentByClass<UAcFortGateComponent>()) { return; }
	USkeletalMeshComponent* Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	if (!Source) { return; }
	UAcFortGateComponent* Component = NewObject<UAcFortGateComponent>(&Actor);
	Actor.AddInstanceComponent(Component);
	Component->Source = Source;
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(Source);
}

bool UAcFortGateComponent::CreateParts(UStaticMesh* Leaf, UStaticMesh* Header)
{
	if (!Parts.IsEmpty()) { return Parts.Num() == 3; }
	// Never suppress any native part until the complete bundle is resident.
	for (const UStaticMesh* Shape : {Leaf, Header})
	{
		if (!Shape || Shape->GetNumSections(0) == 0 || Shape->GetStaticMaterials().IsEmpty()) { return false; }
		for (int32 Index = 0; Index < Shape->GetStaticMaterials().Num(); ++Index)
		{
			if (!Shape->GetMaterial(Index)) { return false; }
		}
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FName Socket(*FString::Printf(TEXT("Part%02d"), Index));
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(Source, Socket);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Index == 2 ? Header : Leaf);
		// The drawn gate stops the camera (#2804).
		AcUtil::PrepareCameraBody(*Part);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetVisibility(false);
		// The gate is part of the fort's walls: it takes the remastered architecture's ambient.
		AcDungeonAmbientChannels::SelectArchitecture(*Part);
		Part->RegisterComponent();
		Parts.Add(Part);
	}
	SurfaceTier.Invalidate();
	return true;
}

void UAcFortGateComponent::SetPresentationVisible(bool bEnabled)
{
	for (UStaticMeshComponent* Part : Parts)
	{
		AcUtil::SetDrawnWithCameraBody(*Part, bEnabled && Source && Source->IsVisible() && !Source->bHiddenInGame);
	}
	if (!Source || bEnabled == bApplied) { return; }
	if (bEnabled)
	{
		bSourceMainPass = Source->bRenderInMainPass;
		bSourceDepthPass = Source->bRenderInDepthPass;
		bSourceShadow = Source->CastShadow;
	}
	// Native animation, interaction, materials and collision stay on the source.
	Source->SetRenderInMainPass(bEnabled ? false : bSourceMainPass);
	Source->SetRenderInDepthPass(bEnabled ? false : bSourceDepthPass);
	Source->SetCastShadow(bEnabled ? false : bSourceShadow);
	bApplied = bEnabled;
}

void UAcFortGateComponent::TickComponent(float DeltaTime, ELevelTick TickType,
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
	for (const TCHAR* Socket : {TEXT("Part00"), TEXT("Part01"), TEXT("Part02")})
	{
		bEnabled &= Source && Source->DoesSocketExist(Socket);
	}
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		PresentationLoad.Request(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::FortGate));
	}
	if (bEnabled && Parts.IsEmpty() && PresentationLoad.IsComplete())
	{
		const FString Root = FString(AcSharedFortifications::AssetRoot) + TEXT("MovingGate/SM_");
		CreateParts(AcTownDecorationAssets::Resolve<UStaticMesh>(Root + TEXT("leaf")),
			AcTownDecorationAssets::Resolve<UStaticMesh>(Root + TEXT("header")));
	}
	if (UAcAssetLibrary* Assets = Parts.IsEmpty() ? nullptr : SurfaceTier.BeginRefresh(*this))
	{
		for (UStaticMeshComponent* Part : Parts)
		{
			if (IsValid(Part)) { SurfaceTier.RefreshMesh(*Part, *Assets); }
		}
	}
	SetPresentationVisible(bEnabled && Parts.Num() == 3);
}

void UAcFortGateComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	SetPresentationVisible(false);
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part)) { Part->DestroyComponent(); }
	}
	Parts.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
