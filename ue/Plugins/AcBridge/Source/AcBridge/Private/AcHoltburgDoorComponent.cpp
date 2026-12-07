#include "AcHoltburgDoorComponent.h"

#include "AcDrudgeDoorHeader.h"
#include "AcDungeonAmbientChannels.h"
#include "AcLightingController.h"
#include "AcRemasterSourceMaterials.h"
#include "AcTownDecorationAssets.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static const FName DoorSockets[] = {TEXT("Part00"), TEXT("Part01"), TEXT("Part02")};
static const FName DoubleLeafSlots[] = {TEXT("surface_0x0800010B"), TEXT("surface_0x080002D1")};

UAcHoltburgDoorComponent::UAcHoltburgDoorComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

bool UAcHoltburgDoorComponent::Supports(uint32 SetupId)
{
	return SetupId == 0x020019FF || SetupId == AcDrudgeDoorHeader::DoubleDoorSetup;
}

void UAcHoltburgDoorComponent::AttachIfSupported(AActor& Actor, uint32 SetupId)
{
	if (!Supports(SetupId) || Actor.FindComponentByClass<UAcHoltburgDoorComponent>())
	{
		return;
	}
	UAcHoltburgDoorComponent* Component = NewObject<UAcHoltburgDoorComponent>(&Actor);
	Actor.AddInstanceComponent(Component);
	Component->bDoubleDoor = SetupId == AcDrudgeDoorHeader::DoubleDoorSetup;
	Component->Source = Actor.FindComponentByClass<USkeletalMeshComponent>();
	Component->RegisterComponent();
	if (Component->Source)
	{
		Component->AddTickPrerequisiteComponent(Component->Source);
	}
}

void UAcHoltburgDoorComponent::RequestPieces()
{
	const TCHAR* Single[] = {TEXT("SM_OakLeaf"), TEXT("SM_OakFrontPull"), TEXT("SM_OakBackPull")};
	const TCHAR* Paired[] = {TEXT("SM_ArchedLeaf"), TEXT("SM_ArchedLeaf"), TEXT("SM_ArchStop")};
	const FString Root(TEXT("/Game/Mattekar/Rendition/WorldArt/OakDoors/"));
	TArray<FSoftObjectPath> Unique;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(DoorSockets); ++Index)
	{
		const FSoftObjectPath Path = AcTownDecorationAssets::ObjectPath(Root + (bDoubleDoor ? Paired[Index] : Single[Index]));
		MeshPaths.Add(Path);
		Unique.AddUnique(Path);
	}
	PresentationLoad.Request(Unique);
}

void UAcHoltburgDoorComponent::CreatePieces()
{
	TArray<UStaticMesh*, TInlineAllocator<3>> Shapes;
	for (const FSoftObjectPath& Path : MeshPaths)
	{
		UStaticMesh* Shape = Cast<UStaticMesh>(Path.ResolveObject());
		if (!Shape || !Shape->GetMaterial(0))
		{
			return;
		}
		Shapes.Add(Shape);
	}
	for (int32 Index = 0; Index < Shapes.Num(); ++Index)
	{
		UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Piece);
		Piece->SetupAttachment(Source, DoorSockets[Index]);
		Piece->SetMobility(EComponentMobility::Movable);
		Piece->SetStaticMesh(Shapes[Index]);
		AcDungeonAmbientChannels::SelectProp(*Piece);
		Piece->SetAffectDistanceFieldLighting(false);
		Piece->SetAffectDynamicIndirectLighting(false);
		Piece->SetGenerateOverlapEvents(false);
		Piece->SetCanEverAffectNavigation(false);
		AcUtil::PrepareCameraBody(*Piece);
		AcUtil::SetDrawnWithCameraBody(*Piece, false);
		Piece->RegisterComponent();
		Pieces.Add(Piece);
	}
}

void UAcHoltburgDoorComponent::RestoreSections()
{
	if (!HiddenSlots.IsEmpty() && IsValid(Source) && !Source->GetSkeletalMeshAsset())
	{
		return; // Wait for the replacement clip rig before restoring component-owned flags.
	}
	if (IsValid(Source))
	{
		for (const int32 Slot : HiddenSlots)
		{
			if (Slot < Source->GetNumMaterials())
			{
				Source->ShowMaterialSection(Slot, INDEX_NONE, true, 0);
			}
		}
	}
	HiddenSlots.Reset();
	AppliedRig.Reset();
}

bool UAcHoltburgDoorComponent::HideLeafSections()
{
	USkeletalMesh* Rig = Source->GetSkeletalMeshAsset();
	if (!Rig)
	{
		return false;
	}
	if (AppliedRig.Get() == Rig)
	{
		return true;
	}
	for (const FName Socket : DoorSockets)
	{
		if (!Source->DoesSocketExist(Socket))
		{
			return false;
		}
	}
	TArray<int32, TInlineAllocator<4>> Slots;
	if (bDoubleDoor)
	{
		// The stationary native arch can have its own room-specific replacement. Each leaf carries
		// its own copy of the leaf surfaces, so hide every slot of that name, not just the first.
		for (const FName Name : DoubleLeafSlots)
		{
			const int32 Found = Slots.Num();
			AcRemasterSourceMaterials::VisitNamed(*Source, Name, [&Slots](int32 Slot) { Slots.Add(Slot); });
			if (Slots.Num() == Found)
			{
				return false;
			}
		}
	}
	else
	{
		for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot)
		{
			Slots.Add(Slot);
		}
	}
	if (Slots.IsEmpty())
	{
		return false;
	}
	for (const int32 Slot : Slots)
	{
		if (Source->IsMaterialSectionShown(Slot, 0))
		{
			HiddenSlots.Add(Slot);
			Source->ShowMaterialSection(Slot, INDEX_NONE, false, 0);
		}
	}
	AppliedRig = Rig;
	return true;
}

void UAcHoltburgDoorComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	const bool bEnabled = Source && UAcLightingController::IsWorldArtRemastered(*GetWorld());
	if (bEnabled && !PresentationLoad.IsRequested())
	{
		RequestPieces();
	}
	if (bEnabled && !bLoadConsumed && PresentationLoad.IsComplete())
	{
		bLoadConsumed = true;
		CreatePieces();
	}
	if (!bEnabled || (Source && AppliedRig.Get() != Source->GetSkeletalMeshAsset()))
	{
		RestoreSections();
	}
	const bool bDraw = bEnabled && !Pieces.IsEmpty() && HideLeafSections() &&
		Source->IsVisible() && !Source->bHiddenInGame;
	for (UStaticMeshComponent* Piece : Pieces)
	{
		AcUtil::SetDrawnWithCameraBody(*Piece, bDraw);
	}
}

void UAcHoltburgDoorComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RestoreSections();
	for (UStaticMeshComponent* Piece : Pieces)
	{
		if (IsValid(Piece))
		{
			Piece->DestroyComponent();
		}
	}
	Pieces.Reset();
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
