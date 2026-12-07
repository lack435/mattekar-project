#include "AcFurnishedChamberDoorComponent.h"

#include "AcFurnishedChamber.h"
#include "AcArchitectureLighting.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcOlthoiMembraneMotion.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"

// How far outside a doorway addition's own bounds a door origin may sit and still stand in it.
static constexpr double DoorwayToleranceCm = 10.0;

UAcFurnishedChamberDoorComponent::UAcFurnishedChamberDoorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcFurnishedChamberDoorComponent::Supports(uint32 SetupId)
{
	return SetupId == AcFurnishedChamber::DoorSetupId || SetupId == AcFurnishedChamber::MetalDoorSetupId ||
		SetupId == AcFurnishedChamber::MembraneDoorSetupId;
}

void UAcFurnishedChamberDoorComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	if (!Supports(SetupId) || Actor.FindComponentByClass<UAcFurnishedChamberDoorComponent>())
	{
		return;
	}
	UAcFurnishedChamberDoorComponent* Component = NewObject<UAcFurnishedChamberDoorComponent>(&Actor);
	Actor.AddInstanceComponent(Component);
	Component->NativeSetupId = SetupId;
	Component->Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	Component->RegisterComponent();
	if (Component->Source)
	{
		Component->AddTickPrerequisiteComponent(Component->Source);
	}
}

bool UAcFurnishedChamberDoorComponent::CreatePieces()
{
	TArray<TPair<UStaticMesh*, FName>> Shapes;
	for (const TPair<FSoftObjectPath, FName>& Piece : AcFurnishedChamber::DoorPieces(NativeSetupId))
	{
		UStaticMesh* Shape = Cast<UStaticMesh>(Piece.Key.ResolveObject());
		if (!Shape || !Source->DoesSocketExist(Piece.Value) || Shape->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return false; // an incomplete door keeps the native one
		}
		Shapes.Emplace(Shape, Piece.Value);
	}
	if (Shapes.IsEmpty())
	{
		return false;
	}
	if (NativeSetupId == AcFurnishedChamber::MembraneDoorSetupId)
	{
		// The opaque surround supplies saved lighting geometry; translucent leaves have no cards.
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (!AcArchitectureLighting::Check(*Shapes[Index].Key).IsEmpty())
			{
				return false;
			}
		}
	}
	for (const TPair<UStaticMesh*, FName>& Shape : Shapes)
	{
		UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Piece);
		Piece->SetupAttachment(Source, Shape.Value);
		Piece->SetMobility(EComponentMobility::Movable);
		Piece->SetStaticMesh(Shape.Key);
		// The drawn door stops the camera (#2804); its leaves swing with the native parts.
		AcUtil::PrepareCameraBody(*Piece);
		Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetGenerateOverlapEvents(false);
		Piece->SetCanEverAffectNavigation(false);
		Piece->ComponentTags.Add(TEXT("FurnishedChamberAuthored"));
		Piece->SetVisibility(false);
		Piece->bCastShadowAsTwoSided = true;
		if (NativeSetupId == AcFurnishedChamber::MembraneDoorSetupId)
		{
			AcDungeonAmbientChannels::SelectProp(*Piece);
		}
		Piece->RegisterComponent();
		Pieces.Add(Piece);
	}
	if (NativeSetupId == AcFurnishedChamber::MembraneDoorSetupId)
	{
		MembraneMotion = NewObject<UAcOlthoiMembraneMotion>(this);
		if (!MembraneMotion->Initialize(*Source, Pieces))
		{
			for (UStaticMeshComponent* Piece : Pieces)
			{
				Piece->DestroyComponent();
			}
			Pieces.Reset();
			MembraneMotion = nullptr;
			return false;
		}
	}
	return true;
}

void UAcFurnishedChamberDoorComponent::SetPresentationVisible(bool bEnabled)
{
	if (MembraneMotion)
	{
		if (bEnabled)
		{
			MembraneMotion->Update();
		}
		else
		{
			MembraneMotion->Reset();
		}
	}
	const TArray<float> PrimitiveData = Source ? Source->GetCustomPrimitiveData().Data : TArray<float>();
	const bool bPiecesDrawn = bEnabled && Source && Source->IsVisible();
	UpdateDoorwayClaim(bPiecesDrawn && !Pieces.IsEmpty());
	for (UStaticMeshComponent* Piece : Pieces)
	{
		AcUtil::SetDrawnWithCameraBody(*Piece, bPiecesDrawn);
		for (int32 Index = 0; Index < FMath::Max(PrimitiveData.Num(), LastPrimitiveData.Num()); ++Index)
		{
			Piece->SetCustomPrimitiveDataFloat(Index, PrimitiveData.IsValidIndex(Index) ? PrimitiveData[Index] : 0.0f);
		}
	}
	LastPrimitiveData = PrimitiveData;
	const bool bHideSource = bEnabled;
	if (!Source || bHideSource == bApplied)
	{
		return;
	}
	if (bHideSource)
	{
		bSourceMainPass = Source->bRenderInMainPass;
		bSourceDepthPass = Source->bRenderInDepthPass;
		bSourceShadow = Source->CastShadow;
	}
	// The skeletal source keeps animating, colliding and dissolving; only its drawing is handed over.
	Source->SetRenderInMainPass(bHideSource ? false : bSourceMainPass);
	Source->SetRenderInDepthPass(bHideSource ? false : bSourceDepthPass);
	Source->SetCastShadow(bHideSource ? false : bSourceShadow);
	bApplied = bHideSource;
}

bool UAcFurnishedChamberDoorComponent::StandsIn(const UStaticMeshComponent& Opening) const
{
	const UStaticMesh* Mesh = Opening.GetStaticMesh();
	if (!Source || !Mesh || Opening.GetWorld() != GetWorld())
	{
		return false;
	}
	const FVector Local = Opening.GetComponentTransform().InverseTransformPosition(Source->GetComponentLocation());
	return Mesh->GetBoundingBox().ExpandBy(DoorwayToleranceCm).IsInsideOrOn(Local);
}

void UAcFurnishedChamberDoorComponent::ClaimDoorway(UStaticMeshComponent& Opening)
{
	ClaimedDoorway = &Opening;
	UAcHoltburgPresentationComponent::SetDoorwayClaimed(Opening, true);
}

void UAcFurnishedChamberDoorComponent::UpdateDoorwayClaim(bool bPiecesDrawn)
{
	if (!bPiecesDrawn)
	{
		if (UStaticMeshComponent* Opening = ClaimedDoorway.Get())
		{
			UAcHoltburgPresentationComponent::SetDoorwayClaimed(*Opening, false);
		}
		ClaimedDoorway.Reset();
		bDoorwayWanted = false;
		return;
	}
	if (bDoorwayWanted)
	{
		return; // already held, or searched when the pieces began drawing; later doorways come to us
	}
	bDoorwayWanted = true;
	// Once per show, not per frame: a doorway that streams in later calls GiveWayToDoor.
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		if (UAcHoltburgPresentationComponent::IsDoorwayOpening(**It) && StandsIn(**It))
		{
			ClaimDoorway(**It);
			return;
		}
	}
}

void UAcFurnishedChamberDoorComponent::GiveWayToDoor(UStaticMeshComponent& Opening)
{
	for (TObjectIterator<UAcFurnishedChamberDoorComponent> It; It; ++It)
	{
		if (It->bDoorwayWanted && !It->ClaimedDoorway.IsValid() && It->StandsIn(Opening))
		{
			It->ClaimDoorway(Opening);
			return;
		}
	}
}

void UAcFurnishedChamberDoorComponent::TickComponent(float DeltaTime, ELevelTick TickType,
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
	bEnabled = bEnabled && Source;
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths;
		for (const TPair<FSoftObjectPath, FName>& Piece : AcFurnishedChamber::DoorPieces(NativeSetupId))
		{
			Paths.Add(Piece.Key);
		}
		PresentationLoad.Request(Paths);
	}
	if (bEnabled && Pieces.IsEmpty() && PresentationLoad.IsComplete())
	{
		CreatePieces();
	}
	SetPresentationVisible(bEnabled && !Pieces.IsEmpty());
}

void UAcFurnishedChamberDoorComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	SetPresentationVisible(false);
	for (UStaticMeshComponent* Piece : Pieces)
	{
		if (IsValid(Piece))
		{
			Piece->DestroyComponent();
		}
	}
	Pieces.Reset();
	MembraneMotion = nullptr;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
