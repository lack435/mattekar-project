#include "AcShoSmithPropComponent.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoInn.h"
#include "AcShoJeweler.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectIterator.h"

UAcShoSmithPropComponent::UAcShoSmithPropComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcShoSmithPropComponent::Attach(UMeshComponent& Native, uint32 Identity)
{
	AActor* Actor = Native.GetOwner();
	if (!Actor || (Identity != AcShoSmith::CornerId && Identity != AcShoTrader::CornerId && !AcShoSmith::IsDoor(Identity)) ||
		Actor->FindComponentByClass<UAcShoSmithPropComponent>())
	{
		return;
	}
	UAcShoSmithPropComponent* Component = NewObject<UAcShoSmithPropComponent>(Actor);
	Component->Source = &Native;
	Component->SourceIdentity = Identity;
	Component->bDoor = AcShoSmith::IsDoor(Identity);
	if (!Component->bDoor)
	{
		Native.ComponentTags.Add(Identity == AcShoTrader::CornerId ? TEXT("ShoTraderCorner") : TEXT("ShoSmithCorner"));
	}
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Native);
}

void UAcShoSmithPropComponent::AttachDoor(AActor& Actor, uint32 Identity)
{
	if (AcShoSmith::IsDoor(Identity))
	{
		if (USkeletalMeshComponent* Native = Actor.FindComponentByClass<USkeletalMeshComponent>())
		{
			Attach(*Native, Identity);
		}
	}
}

UMeshComponent* UAcShoSmithPropComponent::FindBuilding() const
{
	for (TObjectIterator<UAcHoltburgPresentationComponent> Owner; Owner; ++Owner)
	{
		if (!IsValid(*Owner) || !Owner->IsRegistered() || Owner->GetWorld() != GetWorld() ||
			!IsValid(Owner->GetOwner()) || Owner->GetOwner()->IsActorBeingDestroyed())
		{
			continue;
		}
		TInlineComponentArray<UMeshComponent*> Meshes(Owner->GetOwner());
		for (UMeshComponent* Candidate : Meshes)
		{
			if (!IsValid(Candidate) || !Candidate->IsRegistered())
			{
				continue;
			}
			const FVector Local = Candidate->GetComponentTransform().InverseTransformPosition(Source->GetComponentLocation());
			if (bDoor)
			{
				FTransform Mount = FTransform::Identity;
				if (SourceIdentity == 0x02000310 && Candidate->ComponentHasTag(TEXT("ShoArchmageBound")) &&
					AcShoArchmage::FindDoorMount(Local, Mount))
				{
					return Candidate;
				}
				continue;
			}
			if (SourceIdentity == AcShoArchmage::CornerId && Candidate->ComponentHasTag(TEXT("ShoArchmageBound")) &&
				AcShoArchmage::MatchesCorner(Local))
			{
				return Candidate;
			}
			if (SourceIdentity == AcShoSmith::CornerId && Candidate->ComponentHasTag(TEXT("ShoJewelerBound")) &&
				AcShoJeweler::MatchesCorner(Local))
			{
				return Candidate;
			}
			if (SourceIdentity == AcShoInn::CornerId && Candidate->ComponentHasTag(TEXT("ShoInnBound")) &&
				AcShoInn::MatchesCorner(Local))
			{
				return Candidate;
			}
			if (SourceIdentity == AcShoTrader::CornerId
				? Candidate->ComponentHasTag(TEXT("ShoTraderBound")) && AcShoTrader::MatchesCorner(Local)
				: Candidate->ComponentHasTag(TEXT("ShoSmithBound")) && AcShoSmith::MatchesCorner(Local))
			{
				return Candidate;
			}
		}
	}
	return nullptr;
}

void UAcShoSmithPropComponent::Bind()
{
	if (!bDoor && !(SourceIdentity == AcShoTrader::CornerId
		? AcShoTrader::IsReady() || AcShoInn::IsReady()
		: AcShoSmith::IsReady() || AcShoArchmage::IsReady() || AcShoJeweler::IsReady()))
	{
		return;
	}
	if (bDoor)
	{
		if (!Source->DoesSocketExist(TEXT("Part00")))
		{
			return;
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(AcShoSmith::DoorAsset(SourceIdentity));
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return;
		}
		FTransform Mount = SourceIdentity == 0x02000310
			? FTransform(FQuat::Identity, FVector(0, -18, 0)) : FTransform::Identity;
		Building = FindBuilding();
		ArchmageSearchGeneration = AcShoArchmage::GetExteriorGeneration();
		if (Building.IsValid())
		{
			AcShoArchmage::FindDoorMount(Building->GetComponentTransform().InverseTransformPosition(Source->GetComponentLocation()), Mount);
		}
		Leaf = UAcHoltburgPresentationComponent::AddMesh(*Source, *Source, Mesh, EAcPresentationLighting::RetainSource, TEXT("Part00"), Mount);
		if (!Leaf)
		{
			return;
		}
		Leaf->ComponentTags.Add(TEXT("ShoSmithDoorAuthored"));
	}
	else
	{
		Building = FindBuilding();
		if (!Building.IsValid())
		{
			return;
		}
		const bool bFullCornerReplacement = Building->ComponentHasTag(TEXT("ShoArchmageBound")) || Building->ComponentHasTag(TEXT("ShoJewelerBound"));
		if (SourceIdentity != AcShoTrader::CornerId && !bFullCornerReplacement &&
			(Source->GetMaterialIndex(TEXT("surface_0x08000849")) == INDEX_NONE ||
			 Source->GetMaterialIndex(TEXT("surface_0x0800084A")) == INDEX_NONE))
		{
			return;
		}
		UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
		for (int32 Index = 0; Index < Source->GetNumMaterials(); ++Index)
		{
			if (SourceIdentity == AcShoTrader::CornerId || bFullCornerReplacement || Index == Source->GetMaterialIndex(TEXT("surface_0x08000849")) ||
				Index == Source->GetMaterialIndex(TEXT("surface_0x0800084A")))
			{
				UAcHoltburgPresentationComponent::AddSurface(*Source, Index, Hidden);
			}
		}
	}
	Presentation = GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (Presentation.IsValid())
	{
		AddTickPrerequisiteComponent(Presentation.Get());
		bBound = true;
	}
}

void UAcShoSmithPropComponent::SetDoorRendering(bool bReplaced)
{
	if (!IsValid(Source) || bReplaced == bApplied)
	{
		return;
	}
	if (bReplaced)
	{
		bSourceMainPass = Source->bRenderInMainPass;
		bSourceDepthPass = Source->bRenderInDepthPass;
		bSourceShadow = Source->CastShadow;
	}
	// Pose evaluation and native interaction remain active while only rendering changes.
	Source->SetRenderInMainPass(bReplaced ? false : bSourceMainPass);
	Source->SetRenderInDepthPass(bReplaced ? false : bSourceDepthPass);
	Source->SetCastShadow(bReplaced ? false : bSourceShadow);
	bApplied = bReplaced;
}

void UAcShoSmithPropComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source))
	{
		return;
	}
	if (!AssetLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths = bDoor ? TArray<FSoftObjectPath>{AcTownDecorationAssets::ObjectPath(AcShoSmith::DoorAsset(SourceIdentity))}
			: TArray<FSoftObjectPath>{AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
		AssetLoad.Request(Paths);
	}
	if (bBound && !bDoor && !Building.IsValid())
	{
		if (Presentation.IsValid())
		{
			Presentation->DestroyComponent();
		}
		Presentation.Reset();
		bBound = false;
	}
	if (!bBound)
	{
		SearchDelay -= DeltaTime;
		if (SearchDelay <= 0.0f)
		{
			SearchDelay = .5f;
			Bind();
		}
	}
	if (bDoor)
	{
		if (bBound && IsValid(Leaf) && SourceIdentity == 0x02000310)
		{
			SearchDelay -= DeltaTime;
			if (SearchDelay <= 0.0f)
			{
				SearchDelay = .5f;
				// Unrelated doors search once per newly bound exterior, rather than
				// scanning every presentation component twice a second forever.
				const uint32 Generation = AcShoArchmage::GetExteriorGeneration();
				if (!Building.IsValid() && ArchmageSearchGeneration != Generation)
				{
					Building = FindBuilding();
					ArchmageSearchGeneration = Generation;
				}
				FTransform Mount(FQuat::Identity, FVector(0, -18, 0));
				if (Building.IsValid())
				{
					AcShoArchmage::FindDoorMount(Building->GetComponentTransform().InverseTransformPosition(Source->GetComponentLocation()), Mount);
				}
				if (!Leaf->GetRelativeTransform().Equals(Mount))
				{
					Leaf->SetRelativeTransform(Mount);
				}
			}
		}
		SetDoorRendering(bBound && IsValid(Leaf) && Leaf->IsVisible());
	}
}

void UAcShoSmithPropComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	SetDoorRendering(false);
	AssetLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
