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

static const FString PalisadeRoot(TEXT("/Game/Mattekar/Rendition/WorldArt/LogPalisades/"));
static const TCHAR* const PalisadeLeaves[] = {
	TEXT("palisade-leaf-a/StaticMeshes/palisade-leaf-a"),
	TEXT("palisade-leaf-b/StaticMeshes/palisade-leaf-b")
};

UAcFortGateComponent::UAcFortGateComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcFortGateComponent::Supports(uint32 SetupId)
{
	// All three gates wear 010021DA on both bones. Their resting angles differ.
	return SetupId == AcSharedFortifications::MovingGateSetupId ||
		SetupId == 0x02000A7E || SetupId == 0x02000C7E || SetupId == 0x020010AD;
}

void UAcFortGateComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	if (!Supports(SetupId) || Actor.FindComponentByClass<UAcFortGateComponent>()) { return; }
	USkeletalMeshComponent* Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	if (!Source) { return; }
	UAcFortGateComponent* Component = NewObject<UAcFortGateComponent>(&Actor);
	Actor.AddInstanceComponent(Component);
	Component->Source = Source;
	Component->bPalisade = SetupId != AcSharedFortifications::MovingGateSetupId;
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(Source);
}

bool UAcFortGateComponent::CreateParts(UStaticMesh* FirstLeaf, UStaticMesh* SecondLeaf, UStaticMesh* Header)
{
	const int32 Count = bPalisade ? 2 : 3;
	if (!Parts.IsEmpty()) { return Parts.Num() == Count; }
	UStaticMesh* Shapes[] = {FirstLeaf, SecondLeaf, Header};
	// Never suppress any native part until the complete bundle is resident.
	for (int32 PartIndex = 0; PartIndex < Count; ++PartIndex)
	{
		const UStaticMesh* Shape = Shapes[PartIndex];
		if (!Shape || Shape->GetNumSections(0) == 0 || Shape->GetStaticMaterials().IsEmpty()) { return false; }
		for (int32 Index = 0; Index < Shape->GetStaticMaterials().Num(); ++Index)
		{
			if (!Shape->GetMaterial(Index)) { return false; }
		}
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FName Socket(*FString::Printf(TEXT("Part%02d"), Index));
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(Source, Socket);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Shapes[Index]);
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
	bEnabled = bEnabled && Source && Source->DoesSocketExist(TEXT("Part00")) &&
		Source->DoesSocketExist(TEXT("Part01")) && (bPalisade || Source->DoesSocketExist(TEXT("Part02")));
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		if (bPalisade)
		{
			TArray<FSoftObjectPath> Paths;
			for (const TCHAR* Leaf : PalisadeLeaves)
			{
				Paths.Add(AcTownDecorationAssets::ObjectPath(PalisadeRoot + Leaf));
			}
			PresentationLoad.Request(Paths);
		}
		else
		{
			PresentationLoad.Request(AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::FortGate));
		}
	}
	if (bEnabled && Parts.IsEmpty() && PresentationLoad.IsComplete())
	{
		if (bPalisade)
		{
			CreateParts(AcTownDecorationAssets::Resolve<UStaticMesh>(PalisadeRoot + PalisadeLeaves[0]),
				AcTownDecorationAssets::Resolve<UStaticMesh>(PalisadeRoot + PalisadeLeaves[1]), nullptr);
		}
		else
		{
			const FString Root = FString(AcSharedFortifications::AssetRoot) + TEXT("MovingGate/SM_");
			UStaticMesh* Leaf = AcTownDecorationAssets::Resolve<UStaticMesh>(Root + TEXT("leaf"));
			CreateParts(Leaf, Leaf, AcTownDecorationAssets::Resolve<UStaticMesh>(Root + TEXT("header")));
		}
	}
	if (UAcAssetLibrary* Assets = Parts.IsEmpty() ? nullptr : SurfaceTier.BeginRefresh(*this))
	{
		for (UStaticMeshComponent* Part : Parts)
		{
			if (IsValid(Part)) { SurfaceTier.RefreshMesh(*Part, *Assets); }
		}
	}
	SetPresentationVisible(bEnabled && !Parts.IsEmpty());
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
