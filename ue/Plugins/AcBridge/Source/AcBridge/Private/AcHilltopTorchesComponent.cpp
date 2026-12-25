#include "AcHilltopTorchesComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHilltopTorchLayout.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

UAcHilltopTorchesComponent::UAcHilltopTorchesComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHilltopTorchesComponent::Attach(UStaticMeshComponent& SourceMesh)
{
	AActor* Owner = SourceMesh.GetOwner();
	if (!Owner || Owner->FindComponentByClass<UAcHilltopTorchesComponent>()) { return; }
	TArray<UStaticMesh*> Assets;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role);
		if (!Mesh) { return; }
		Assets.Add(Mesh);
	}
	UAcHilltopTorchesComponent* Component = NewObject<UAcHilltopTorchesComponent>(Owner);
	Component->Source = &SourceMesh;
	Component->Lights = NewObject<UAcSetupLightService>(Component);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FTransform Mount = AcHilltopTorchLayout::Mount(Index);
		for (UStaticMesh* Asset : Assets)
		{
			UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Owner);
			Owner->AddInstanceComponent(Part);
			Part->SetupAttachment(&SourceMesh);
			Part->SetMobility(EComponentMobility::Movable);
			Part->SetRelativeTransform(Mount);
			Part->SetStaticMesh(Asset);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Part->SetGenerateOverlapEvents(false);
			Part->SetCanEverAffectNavigation(false);
			Part->SetCastShadow(false);
			Part->SetVisibility(false);
			Part->ComponentTags.Add(TEXT("HilltopBasementTorch"));
			AcUtil::OptOutOfCameraCollision(*Part);
			AcDungeonAmbientChannels::SelectProp(*Part);
			Part->RegisterComponent();
			Component->Parts.Add(Part);
			// Mounted in the basement this actor is: its ceiling stops the smoke.
			if (Asset == Assets.Last())
			{
				UAcFireComponent::ReplaceFlame(*Part, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
			}
		}
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner);
		Owner->AddInstanceComponent(Light);
		Light->SetupAttachment(&SourceMesh);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(Mount.TransformPosition(FVector(0, 28, 58)));
		Light->SetVisibility(false);
		Light->ComponentTags.Add(TEXT("HilltopBasementTorch"));
		Component->Lights->RegisterAuthoredLight(*Light, FLinearColor(1, .36f, .075f), /*bOutdoor*/ false);
		Light->RegisterComponent();
		Component->Flames.Add(Light);
	}
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

uint8 UAcHilltopTorchesComponent::Scan() const
{
	if (!IsValid(Source)) { return 0; }
	const FTransform WorldToRoom = Source->GetComponentTransform().Inverse();
	const FBox Room = AcHilltopTorchLayout::RoomBounds().ExpandBy(5);
	const FBox WorldRoom = Room.TransformBy(Source->GetComponentTransform());
	uint8 Clear = 15;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor& Actor = **It;
		if (&Actor == GetOwner()) { continue; }
		// Walking characters and their attached equipment are not room furnishings.
		bool bCharacter = false;
		for (const AActor* Parent = &Actor; Parent; Parent = Parent->GetAttachParentActor())
		{
			bCharacter |= Parent->ActorHasTag(TEXT("AcCharacterMover"));
		}
		if (bCharacter) { continue; }
		// Hidden/meshless DAT helpers still reserve an already lit basement. A spot
		// light derives from point light, so this also covers authored spot fixtures.
		TInlineComponentArray<UPointLightComponent*> ExistingLights(&Actor);
		for (const UPointLightComponent* Light : ExistingLights)
		{
			if (Light->GetFName() != TEXT("AcLightningFlash") &&
				!Light->ComponentHasTag(TEXT("HilltopBasementTorch")) &&
				Room.IsInsideOrOn(WorldToRoom.TransformPosition(Light->GetComponentLocation()))) { return 0; }
		}
		if (Actor.IsHidden() || Actor.ActorHasTag(TEXT("AcTerrainSurface"))) { continue; }
		TInlineComponentArray<UMeshComponent*> Components(&Actor);
		for (const UMeshComponent* Mesh : Components)
		{
			if (!Mesh->IsVisible() || Mesh->bHiddenInGame ||
				(!Cast<UStaticMeshComponent>(Mesh) && !Cast<USkeletalMeshComponent>(Mesh))) { continue; }
			if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
			{
				if (!Instances->GetStaticMesh()) { continue; }
				for (int32 Index : Instances->GetInstancesOverlappingBox(WorldRoom, true))
				{
					FTransform Pose = FTransform::Identity;
					if (!Instances->GetInstanceTransform(Index, Pose, true)) { continue; }
					Pose = Pose * WorldToRoom;
					if (Room.IsInsideOrOn(Pose.GetTranslation()))
					{
						Clear = AcHilltopTorchLayout::Unblocked(Clear,
							Instances->GetStaticMesh()->GetBoundingBox().TransformBy(Pose));
					}
				}
			}
			else if (Room.IsInsideOrOn(WorldToRoom.TransformPosition(Mesh->GetComponentLocation())))
			{
				Clear = AcHilltopTorchLayout::Unblocked(Clear, Mesh->Bounds.GetBox().TransformBy(WorldToRoom));
			}
		}
	}
	return Clear;
}

void UAcHilltopTorchesComponent::Show(uint8 Mask)
{
	VisibleMask = Mask;
	for (int32 Index = 0; Index < Flames.Num(); ++Index)
	{
		const bool bVisible = (Mask & (1 << Index)) != 0;
		Flames[Index]->SetVisibility(bVisible);
		for (int32 Part = Index * 4; Part < Index * 4 + 4; ++Part) { Parts[Part]->SetVisibility(bVisible); }
	}
}

void UAcHilltopTorchesComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	bool bEnabled = false;
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	if (const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bEnabled = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	bEnabled &= IsValid(Source) && !GetOwner()->IsHidden();
	if (!bEnabled)
	{
		if (VisibleMask) { Show(0); }
		PreviousClear = 0;
		SinceScan = 2.0f;
		return;
	}
	if (UAcAssetLibrary* Assets = SurfaceTier.BeginRefresh(*this))
	{
		for (UStaticMeshComponent* Part : Parts)
		{
			SurfaceTier.RefreshMesh(*Part, *Assets);
		}
	}
	SinceScan += DeltaTime;
	if (SinceScan >= 2.0f)
	{
		SinceScan = 0;
		bool bRoomRecentlyRendered = false;
		for (const USceneComponent* Child : Source->GetAttachChildren())
		{
			if (const UPrimitiveComponent* Visual = Cast<UPrimitiveComponent>(Child))
			{
				bRoomRecentlyRendered |= Visual->ComponentHasTag(TEXT("CragstoneAuthored")) && Visual->WasRecentlyRendered(3.0f);
			}
		}
		if (bRoomRecentlyRendered) { Show(AcHilltopTorchLayout::StableMask(Scan(), PreviousClear)); }
	}
	const TArray<float>& Data = Source->GetCustomPrimitiveData().Data;
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) ? Data[AcPrimitiveDataSlots::InteriorAmbient] : 0);
	}
	if (VisibleMask) { Lights->UpdateSpawnedLights(); }
}

void UAcHilltopTorchesComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Flames) { if (IsValid(Light)) { Light->DestroyComponent(); } }
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	if (Lights) { Lights->Reset(); }
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
