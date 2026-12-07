#include "AcFurnishedChamberHearthComponent.h"

#include "AcAssetLibrary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcFireplaceFireComponent.h"
#include "AcFurnishedChamber.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "UObject/UObjectIterator.h"
#include "Util/AcMeshCollision.h"

UAcFurnishedChamberHearthComponent::UAcFurnishedChamberHearthComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

void UAcFurnishedChamberHearthComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	AActor* Actor = Program.GetOwner();
	if (SetupId != AcFurnishedChamber::HearthId || !Actor ||
		Actor->FindComponentByClass<UAcFurnishedChamberHearthComponent>())
	{
		return;
	}
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh)
	{
		return;
	}
	UAcFurnishedChamberHearthComponent* Component = NewObject<UAcFurnishedChamberHearthComponent>(Actor);
	Component->Source = &Program;
	Component->SourceMesh = Mesh;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
	// The game's fires set in it may have streamed in first and found another host.
	UAcFireplaceFireComponent::GiveWayToHearth(*Component);
}

UAcFurnishedChamberHearthComponent* UAcFurnishedChamberHearthComponent::FindHolding(const USceneComponent& Fire)
{
	// Within the native fixture's own bounds, in its frame: the two dungeon 0163 hearths hold the
	// game's fire (0x02000485) about 40 cm under their origin, one of them sunk into the floor (#4088).
	for (TObjectIterator<UAcFurnishedChamberHearthComponent> It; It; ++It)
	{
		const UStaticMeshComponent* Mesh = It->SourceMesh.Get();
		if (!Mesh || It->GetWorld() != Fire.GetWorld() || !Mesh->GetStaticMesh())
		{
			continue;
		}
		const FVector Local = Mesh->GetComponentTransform().InverseTransformPosition(Fire.GetComponentLocation());
		if (Mesh->GetStaticMesh()->GetBoundingBox().ExpandBy(10.).IsInsideOrOn(Local))
		{
			return *It;
		}
	}
	return nullptr;
}

bool UAcFurnishedChamberHearthComponent::LoadPresentation()
{
	if (!SourceMesh.IsValid())
	{
		return false;
	}
	TArray<UStaticMesh*> Shapes;
	for (const FSoftObjectPath& Path : AcFurnishedChamber::HearthAssetPaths())
	{
		UStaticMesh* Shape = Cast<UStaticMesh>(Path.ResolveObject());
		if (!Shape || Shape->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return false; // an incomplete hearth keeps the native fixture
		}
		Shapes.Add(Shape);
	}
	for (int32 Index = 0; Index < Shapes.Num(); ++Index)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(SourceMesh.Get());
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Shapes[Index]);
		// The masonry stops the camera (#2804); the flame is light, not a surface.
		AcUtil::PrepareCameraBody(*Part);
		const bool bFlame = Index == Shapes.Num() - 1;
		if (bFlame)
		{
			AcUtil::OptOutOfCameraCollision(*Part);
			Part->SetCastShadow(false);
		}
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->ComponentTags.Add(TEXT("FurnishedChamberAuthored"));
		// Underground it is a prop, not a retail cell shell: the shell's flat fill washes it out.
		if (AcDungeonAmbientChannels::IsInDungeonCell(*SourceMesh))
		{
			AcDungeonAmbientChannels::SelectProp(*Part);
		}
		Part->SetVisibility(false);
		Part->RegisterComponent();
		Parts.Add(Part);
	}
	// The kit's fire burns in place of the flame mesh while UpdatePresentation shows it; without
	// the kit's assets that mesh stays.
	UAcFireComponent::ReplaceFlame(*Parts.Last(), AcFire::FurnishedHearth());
	return true;
}

void UAcFurnishedChamberHearthComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(Source) || !SourceMesh.IsValid())
	{
		DestroyComponent();
		return;
	}
	const UAcAssetLibrary* Assets = Source->Assets.Get();
	const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	if (bWorld && !PresentationLoad.IsRequested())
	{
		TArray<FSoftObjectPath> Paths = AcFurnishedChamber::HearthAssetPaths();
		Paths.Append(UAcFireComponent::AssetPaths());
		PresentationLoad.Request(Paths);
	}
	if (bWorld && !bLoadAttempted && PresentationLoad.IsComplete())
	{
		bLoadAttempted = true;
		bReady = LoadPresentation();
	}
	UpdatePresentation(bWorld && bReady, bEffects);
}

void UAcFurnishedChamberHearthComponent::UpdatePresentation(bool bEnabled, bool bEffects)
{
	UStaticMeshComponent* Mesh = SourceMesh.Get();
	if (!Mesh)
	{
		return;
	}
	if (bEnabled && !bApplied)
	{
		bOriginalHidden = Mesh->bHiddenInGame;
		Mesh->SetHiddenInGame(true);
		bApplied = true;
	}
	else if (!bEnabled && bApplied)
	{
		Mesh->SetHiddenInGame(bOriginalHidden);
		bApplied = false;
	}
	// One fire at a time: the kit's flame under Remastered effects, the native particles otherwise.
	const bool bKitFire = bEnabled && bEffects;
	for (const auto& Pair : Source->Emitters)
	{
		if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
		{
			Emitter->SetPresentationReplaced(bKitFire);
		}
	}
	const bool bDraw = bEnabled && !bOriginalHidden && Mesh->GetVisibleFlag() && !GetOwner()->IsHidden() &&
		Source->IsCellEligible();
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const bool bFlame = Index == Parts.Num() - 1;
		AcUtil::SetDrawnWithCameraBody(*Parts[Index], bDraw && (!bFlame || bKitFire));
	}
	bKitFireDrawn = bDraw && bKitFire && !Parts.IsEmpty();
}

void UAcFurnishedChamberHearthComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	if (SourceMesh.IsValid() && bApplied)
	{
		SourceMesh->SetHiddenInGame(bOriginalHidden);
	}
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component))
			{
				Pair.Value.Component->SetPresentationReplaced(false);
			}
		}
	}
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	Parts.Reset();
	bKitFireDrawn = false;
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
