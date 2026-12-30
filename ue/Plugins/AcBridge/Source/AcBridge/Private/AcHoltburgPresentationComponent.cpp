#include "AcHoltburgPresentationComponent.h"
#include "AcInstancedLod.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcAssetLibrary.h"
#include "AcArchitectureLighting.h"
#include "AcAuthoredPropPolicy.h"
#include "AcLightingController.h"
#include "AcRemasterSourceMaterials.h"
#include "AcTavernPresentation.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWallArtAmbient.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldTeardownHelpers.h"
#include "AcSetupLightService.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MattekarRenditionSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "AcRestingPropSettleComponent.h"
#include "AcWallMountClearanceComponent.h"
#include "Util/AcMeshCollision.h"

// A doorway's open dressing and its closed variant (MarkDoorway).
static const FName DoorwayOpenTag(TEXT("MattekarDoorwayOpen"));
static const FName DoorwayClosedTag(TEXT("MattekarDoorwayClosed"));

// Draw or hide an addition, and let hangings near relief and props resting on a surface that starts
// or stops drawing measure again (#3962, #3966).
static void DrawAddition(UStaticMeshComponent& Mesh, bool bDrawn)
{
	AcUtil::SetDrawnWithCameraBody(Mesh, bDrawn);
	// Socket return faces are streamed children of the wall that owns them.
	static const FName WallReturn(TEXT("MattekarTombWallReturn"));
	for (USceneComponent* Child : Mesh.GetAttachChildren())
	{
		if (Child && Child->ComponentHasTag(WallReturn))
		{
			Child->SetVisibility(bDrawn);
		}
	}
	UAcWallMountClearanceComponent::NotifyReliefChanged(Mesh);
	UAcRestingPropSettleComponent::NotifySurfaceChanged(Mesh);
}

static UAcWorldStreamer* FindStreamer(const UObject& Context)
{
	const UWorld* World = Context.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
}

UAcHoltburgPresentationComponent::UAcHoltburgPresentationComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHoltburgPresentationComponent::Attach(UStaticMeshComponent& SourceMesh, uint32 ModelOrShapeId, bool bExterior, uint32 FullCellId)
{
	// Saved architecture, dressing and torch transforms are prefab-local. The callers admit a custom
	// world's shell or room Environment identical to retail (#7845).
	if ((bExterior && ModelOrShapeId != 0x01000C17) ||
		(!bExterior && (ModelOrShapeId < 0x034E0000 || ModelOrShapeId > 0x034E0018)))
	{
		return;
	}
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor || !SourceMesh.GetStaticMesh() || Actor->FindComponentByClass<UAcHoltburgPresentationComponent>()) { return; }
	UAcTavernPresentation* Data = AcTownDecorationAssets::Resolve<UAcTavernPresentation>(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/DA_Tavern.DA_Tavern"));
	if (!Data) { return; }
	const FQuat ReferenceRotation(FVector::UpVector, PI / 2.0);
	const FVector Center = ReferenceRotation.RotateVector(SourceMesh.GetStaticMesh()->GetBounds().Origin);
	const FAcTavernPart* Part = Data->FindPart(bExterior, Center);
	if (!Part) { return; }
	FAcTavernPart Combined = *Part;
	if (!bExterior)
	{
		for (const TCHAR* Path : {
			TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/DA_WallDecor.DA_WallDecor"),
			TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/Interior/DA_Interior.DA_Interior")})
		{
			const UAcTavernPresentation* Decor = AcTownDecorationAssets::Resolve<UAcTavernPresentation>(Path);
			if (!Decor) { continue; }
			if (const FAcTavernPart* Extra = Decor->FindPart(false, Center))
			{
				// Optional dressing must never veto the room's accepted architecture.
				const bool bInvalid = Extra->Pieces.ContainsByPredicate([](const FAcTavernPiece& Piece)
				{
					return !Piece.Mesh || Piece.Transforms.IsEmpty();
				});
				if (!bInvalid)
				{
					Combined.Pieces.Append(Extra->Pieces);
					Combined.TorchLocations.Append(Extra->TorchLocations);
				}
			}
		}
	}
	// The wanted board has no retail counterpart. The redoubt picture belongs only to this
	// Holtburg tavern's saved room instance, independent of its current UE origin or transform.
	Combined.Pieces.RemoveAll([FullCellId](const FAcTavernPiece& Piece)
	{
		if (!Piece.Mesh) { return false; }
		const FString Name = Piece.Mesh->GetName();
		return Name.StartsWith(TEXT("SM_noticeboard_")) ||
			(FullCellId != 0xA9B40169 && Name.StartsWith(TEXT("SM_lifestone_")));
	});
	// A room the prefab light slots own (#2927) has its torches placed by them, per copy: drop the
	// saved torch kit and its lights here so the slot table is the room's only torch owner.
	if (!bExterior && FAcPrefabLightTable::Shipped().FindRoom(ModelOrShapeId))
	{
		Combined.Pieces.RemoveAll([](const FAcTavernPiece& Piece)
		{
			return Piece.Mesh && Piece.Mesh->GetName().StartsWith(TEXT("SM_torch_"));
		});
		Combined.TorchLocations.Reset();
	}
	Part = &Combined;
	UStaticMeshComponent* Visual = &SourceMesh;
	if (bExterior)
	{
		TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
		for (UStaticMeshComponent* Candidate : Components)
		{
			if (Candidate->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { Visual = Candidate; break; }
		}
	}
	// Validate the complete part before changing any source material.
	for (const FAcTavernSurface& Surface : Part->Surfaces)
	{
		if (!Surface.Material || Surface.Slot < 0 || Surface.Slot >= Visual->GetNumMaterials()) { return; }
	}
	for (const FAcTavernPiece& Piece : Part->Pieces)
	{
		if (!Piece.Mesh || Piece.Transforms.IsEmpty()) { return; }
	}
	UAcHoltburgPresentationComponent* Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
	Component->Source = Visual;
	Component->Presentation = Data;
	Component->Streamer = FindStreamer(SourceMesh);
	for (const FAcTavernSurface& Surface : Part->Surfaces)
	{
		Component->Slots.Add(Surface.Slot);
		Component->Materials.Add(Surface.Material);
		Component->AuthoredMaterials.Add(Surface.Material);
		Component->OriginalMaterials.Add(Visual->GetMaterial(Surface.Slot));
	}
	for (const FAcTavernPiece& Piece : Part->Pieces)
	{
		{
			UInstancedStaticMeshComponent* Mesh = AcInstancedLod::NewComponent(*Actor);
			Actor->AddInstanceComponent(Mesh);
			Mesh->SetupAttachment(&SourceMesh);
			Mesh->SetMobility(SourceMesh.GetMobility());
			Mesh->SetStaticMesh(Piece.Mesh);
			Mesh->SetCastShadow(Piece.bCastShadow);
			if (!bExterior)
			{
				Mesh->SetReceivesDecals(false);
			}
			Mesh->SetGenerateOverlapEvents(false);
			Mesh->SetCanEverAffectNavigation(false);
			Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
			if (Piece.bCameraCollision) { AcUtil::PrepareCameraBody(*Mesh); }
			else { AcUtil::OptOutOfCameraCollision(*Mesh); }
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetVisibility(false);
			Mesh->ComponentTags.Add(TEXT("MattekarTavernAuthored"));
			// The tavern is a surface building: its saved pieces are Remastered architecture.
			AcDungeonAmbientChannels::SelectArchitecture(*Mesh);
			Mesh->RegisterComponent();
			Mesh->AddInstances(Piece.Transforms, false, false);
			AcInstancedLod::MatchComponentSwaps(*Mesh);
			Component->Additions.Add(Mesh);
			// A saved torch hangs in the room this actor is: the room's own ceiling stops its smoke.
			if (Piece.Mesh->GetName() == TEXT("SM_torch_flame"))
			{
				UAcFireComponent::ReplaceFlame(*Mesh, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
			}
		}
	}
	if (!Part->TorchLocations.IsEmpty())
	{
		for (const FVector& Location : Part->TorchLocations)
		{
			Component->AddFixtureLight(SourceMesh, Location, AcWallTorchFlameColor);
		}
	}
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	// The exterior pieces get wet through the hidden shell's weather wrapper (#2770); the rooms'
	// pieces stay unbound, so finishes they share with the exterior stay dry indoors.
	if (UAcWorldStreamer* Weather = bExterior ? Component->GetWeatherStreamer() : nullptr)
	{
		TArray<UStaticMeshComponent*> Pieces(Component->Additions);
		Weather->BindAuthoredExteriorWeather(Pieces, SourceMesh.GetMaterial(0), TEXT("TavernExterior"));
	}
}

void UAcHoltburgPresentationComponent::AddSurface(UMeshComponent& SourceMesh, int32 Slot, UMaterialInterface* Material)
{
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor || !Material || Slot < 0 || Slot >= SourceMesh.GetNumMaterials()) { return; }
	UAcHoltburgPresentationComponent* Component = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!Component)
	{
		Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
		Component->Source = &SourceMesh;
		Component->Streamer = FindStreamer(SourceMesh);
		// Material-only owners do not need per-frame visibility/CPD synchronization.
		Component->PrimaryComponentTick.TickInterval = 0.25f;
		Component->ActiveTickInterval = 0.25f;
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	if (Component->Source != &SourceMesh) { return; }
	auto AddSlot = [Component, &SourceMesh, Material](int32 Target)
	{
		if (Component->Slots.Contains(Target)) { return; }
		Component->Slots.Add(Target);
		Component->Materials.Add(Material);
		Component->AuthoredMaterials.Add(Material);
		Component->OriginalMaterials.Add(SourceMesh.GetMaterial(Target));
	};
	AddSlot(Slot);
	// A native rig gives each part its own slot of a shared surface (one per door leaf): the
	// surface's finish covers every one of them, not just the slot a name lookup found first.
	const TArray<FName> SlotNames = SourceMesh.GetMaterialSlotNames();
	if (SlotNames.IsValidIndex(Slot) && !SlotNames[Slot].IsNone())
	{
		AcRemasterSourceMaterials::VisitNamed(SourceMesh, SlotNames[Slot], AddSlot);
	}
	Component->SurfaceTier.Invalidate();
	Component->Wake();
}

UStaticMeshComponent* UAcHoltburgPresentationComponent::AddMesh(UMeshComponent& SourceMesh, UMeshComponent& Visual,
	UStaticMesh* Asset, EAcPresentationLighting Lighting, FName Socket, const FTransform& Transform, UMaterialInterface* FirstSlotFinish)
{
	AActor* Actor = SourceMesh.GetOwner();
	const bool bArchitecture = Lighting == EAcPresentationLighting::AuthoredArchitecture;
	if (!Actor || (!Asset && !bArchitecture)) { return nullptr; }
	UAcHoltburgPresentationComponent* Component = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!Component)
	{
		Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
		Component->Source = &Visual;
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	if (Component->Source != &Visual)
	{
		if (bArchitecture)
		{
			Component->bArchitectureLightingValid = false;
			Component->ActiveTickInterval = 0.0f;
			Component->Wake();
			UE_LOG(LogAcBridge, Warning, TEXT("Authored architecture on %s has a mismatched source; keeping native presentation"),
				*GetNameSafe(Actor));
		}
		return nullptr;
	}
	if (bArchitecture)
	{
		Component->bUseAddedMeshOcclusion = true;
		const FString Problem = Asset ? AcArchitectureLighting::Check(*Asset) : TEXT("has no replacement mesh");
		if (!Problem.IsEmpty())
		{
			Component->bArchitectureLightingValid = false;
			UE_LOG(LogAcBridge, Warning, TEXT("Authored architecture %s on %s %s; keeping native presentation"),
				*GetPathNameSafe(Asset), *GetNameSafe(Actor), *Problem);
		}
	}
	Component->ActiveTickInterval = 0.0f;
	Component->Wake();
	if (!Asset) { return nullptr; }
	UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Mesh);
	Mesh->SetupAttachment(&SourceMesh, Socket);
	Mesh->SetMobility(SourceMesh.GetMobility());
	// Streamed room components are static: their pose must precede registration.
	Mesh->SetRelativeTransform(Transform);
	Mesh->SetStaticMesh(Asset);
	if (FirstSlotFinish && FirstSlotFinish != Asset->GetMaterial(0))
	{
		Component->AdditionFinishes.Add(Mesh, FirstSlotFinish);
		Mesh->SetMaterial(0, FirstSlotFinish);
	}
	if (bArchitecture)
	{
		Mesh->SetAffectDistanceFieldLighting(true);
		Mesh->SetAffectDynamicIndirectLighting(true);
		Mesh->SetCastShadow(true);
		Mesh->bCastShadowAsTwoSided = true;
	}
	else if (Lighting == EAcPresentationLighting::SourceProxy)
	{
		// Both flags: a distance field with no cards would turn every Lumen hit on the relief into a gap.
		Mesh->SetAffectDistanceFieldLighting(false);
		Mesh->SetAffectDynamicIndirectLighting(false);
	}
	Mesh->SetGenerateOverlapEvents(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetReceivesDecals(SourceMesh.bReceivesDecals);
	// Drawn Remastered art stops the camera by default (#2804); UpdateAdditions enables the query
	// while it is drawn. A piece that must not block opts out with AcUtil::OptOutOfCameraCollision.
	AcUtil::PrepareCameraBody(*Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetVisibility(false);
	Mesh->ComponentTags.Add(TEXT("MattekarTownSurround"));
	// The presenter can hide the placed static. Give the drawn art the same prop and wall-art
	// policy as SelectStaticAmbient, even when the hidden source is retail geometry.
	const UMeshComponent& Placement = SourceMesh.ComponentHasTag(AcDungeonAmbientChannels::DungeonCellTag)
		? SourceMesh : Visual;
	if (SourceMesh.ComponentHasTag(AcDungeonAmbientChannels::DungeonShellTag) ||
		Visual.ComponentHasTag(AcDungeonAmbientChannels::DungeonShellTag) ||
		!Placement.ComponentHasTag(AcDungeonAmbientChannels::DungeonCellTag))
	{
		AcDungeonAmbientChannels::SelectArchitecture(*Mesh);
	}
	else if (bArchitecture)
	{
		AcDungeonAmbientChannels::SelectArchitecturePiece(*Mesh);
	}
	else if (AcDungeonAmbientChannels::IsAuthoredArt(*Asset))
	{
		AcWallArtAmbient::Select(*Mesh, AcWorldStreamerPrivate::FindSourceModel(Placement));
	}
	Mesh->RegisterComponent();
	Component->Additions.Add(Mesh);
	Component->SurfaceTier.Invalidate();
	// A gate-carrying finish takes the source's weather wrapper, which carries its landblock coverage
	// (#2770): an addition to an outdoor placement gets wet. An env-cell source is not wrapped yet (or
	// carries no response) and a mirrored object's own weather pass wraps the part, so both are left.
	UAcWorldStreamer::BindPlacedPartsWeather(SourceMesh, MakeArrayView(&Mesh, 1), TEXT("PresentationAddition"));
	return Mesh;
}

UPointLightComponent* UAcHoltburgPresentationComponent::AddFixtureLight(UStaticMeshComponent& SourceMesh,
	const FVector& Location, const FLinearColor& Color, float RangeMeters)
{
	AActor* Actor = GetOwner();
	if (!TorchService) { TorchService = NewObject<UAcSetupLightService>(this); }
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Actor);
	Actor->AddInstanceComponent(Light);
	Light->SetupAttachment(&SourceMesh);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetRelativeLocation(Location);
	Light->SetVisibility(false);
	Light->ComponentTags.Add(TEXT("MattekarTavernTorch"));
	// Room dressing: the tavern's torches and one cottage's lantern.
	TorchService->RegisterAuthoredLight(*Light, Color, /*bOutdoor*/ false, RangeMeters);
	Light->RegisterComponent();
	Torches.Add(Light);
	return Light;
}

static bool ResolveWallTorch(TArray<UStaticMesh*>& OutMeshes, bool bStoneMount)
{
	for (const TCHAR* Role : {TEXT("wood"), bStoneMount ? TEXT("rock_iron") : TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(*(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role));
		if (!Mesh) { return false; }
		OutMeshes.Add(Mesh);
	}
	return true;
}

bool UAcHoltburgPresentationComponent::HasWallTorch(bool bStoneMount)
{
	TArray<UStaticMesh*> Meshes;
	return ResolveWallTorch(Meshes, bStoneMount);
}

void UAcHoltburgPresentationComponent::AddWallTorch(UStaticMeshComponent& SourceMesh, const FTransform& Transform,
	bool bStoneMount, float RangeMeters)
{
	if (!SourceMesh.GetOwner()) { return; }
	TArray<UStaticMesh*> Assets;
	if (!ResolveWallTorch(Assets, bStoneMount)) { return; }
	for (UStaticMesh* Asset : Assets)
	{
		// A thin housing on its wall: no distance field or cards of its own, which drew a dark rim
		// on the wall behind it (#4135); the wall stays the Lumen surface.
		UStaticMeshComponent* Mesh = AddMesh(SourceMesh, SourceMesh, Asset, EAcPresentationLighting::SourceProxy, NAME_None, Transform);
		if (!Mesh) { return; }
		// The small housing must not swallow its own flame light, nor catch the camera on a wall.
		Mesh->SetCastShadow(false);
		AcUtil::OptOutOfCameraCollision(*Mesh);
		// The structure it is mounted on is architecture: its own floor above stops the smoke (#3651).
		if (Asset == Assets.Last())
		{
			UAcFireComponent::ReplaceFlame(*Mesh, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
		}
	}
	UAcHoltburgPresentationComponent* Component =
		SourceMesh.GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	Component->AddFixtureLight(SourceMesh, Transform.TransformPosition(AcWallTorchFlameOffset),
		AcWallTorchFlameColor, RangeMeters);
}

void UAcHoltburgPresentationComponent::RemoveWallTorch(UStaticMeshComponent& SourceMesh, const FTransform& Transform)
{
	AActor* Owner = SourceMesh.GetOwner();
	UAcHoltburgPresentationComponent* Component = Owner ? Owner->FindComponentByClass<UAcHoltburgPresentationComponent>() : nullptr;
	if (!Component) { return; }
	for (int32 Index = Component->Additions.Num() - 1; Index >= 0; --Index)
	{
		UStaticMeshComponent* Mesh = Component->Additions[Index];
		if (IsValid(Mesh) && Mesh->GetAttachParent() == &SourceMesh && Mesh->GetStaticMesh() &&
			Mesh->GetStaticMesh()->GetName().StartsWith(TEXT("SM_torch_")) &&
			Mesh->GetRelativeTransform().Equals(Transform, 0.01))
		{
			UAcFireComponent::Retire(*Mesh);
			Mesh->DestroyComponent();
			Component->Additions.RemoveAt(Index);
		}
	}
	const FVector Flame = Transform.TransformPosition(AcWallTorchFlameOffset);
	for (int32 Index = Component->Torches.Num() - 1; Index >= 0; --Index)
	{
		UPointLightComponent* Light = Component->Torches[Index];
		if (IsValid(Light) && Light->GetAttachParent() == &SourceMesh && Light->GetRelativeLocation().Equals(Flame, 0.01))
		{
			Light->DestroyComponent();
			Component->Torches.RemoveAt(Index);
		}
	}
}

void UAcHoltburgPresentationComponent::ForEachDrawnAddition(const UWorld& World, TFunctionRef<void(UStaticMeshComponent&)> Visit)
{
	for (TObjectIterator<UAcHoltburgPresentationComponent> It; It; ++It)
	{
		if (It->GetWorld() != &World)
		{
			continue;
		}
		for (UStaticMeshComponent* Addition : It->Additions)
		{
			if (IsValid(Addition) && Addition->IsVisible())
			{
				Visit(*Addition);
			}
		}
	}
}

void UAcHoltburgPresentationComponent::MarkDoorway(UStaticMeshComponent& Addition, bool bClosedVariant)
{
	Addition.ComponentTags.AddUnique(bClosedVariant ? DoorwayClosedTag : DoorwayOpenTag);
}

bool UAcHoltburgPresentationComponent::IsDoorwayOpening(const UStaticMeshComponent& Addition)
{
	return Addition.ComponentHasTag(DoorwayOpenTag);
}

void UAcHoltburgPresentationComponent::SetDoorwayClaimed(UStaticMeshComponent& Opening, bool bClaimed)
{
	AActor* Actor = Opening.GetOwner();
	UAcHoltburgPresentationComponent* Component = Actor ? Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() : nullptr;
	if (!Component || !Component->Additions.Contains(&Opening) || Component->bDoorwayClaimed == bClaimed)
	{
		return;
	}
	Component->bDoorwayClaimed = bClaimed;
	// Swap now rather than on the owner's next tick, so the two treatments never draw together.
	Component->UpdateAdditions(Component->bAdditionsVisible);
	Component->Wake();
}

void UAcHoltburgPresentationComponent::ReplaceSource(UMeshComponent& SourceMesh, UStaticMesh* Asset,
	EAcPresentationLighting Lighting)
{
	AActor* Actor = SourceMesh.GetOwner();
	if (!Actor) { return; }
	if (Asset && !AddMesh(SourceMesh, SourceMesh, Asset, Lighting)) { return; }
	UAcHoltburgPresentationComponent* Component = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!Component)
	{
		Component = NewObject<UAcHoltburgPresentationComponent>(Actor);
		Component->Source = &SourceMesh;
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	if (Component->Source != &SourceMesh || Component->bReplaceSource) { return; }
	if (Lighting == EAcPresentationLighting::AuthoredArchitecture && !Component->bUseAddedMeshOcclusion)
	{
		// A multi-piece replacement must have admitted at least one architectural mesh.
		Component->bArchitectureLightingValid = false;
		UE_LOG(LogAcBridge, Warning, TEXT("Authored architecture on %s has no admitted replacement mesh; keeping native presentation"),
			*GetNameSafe(Actor));
	}
	if (Lighting == EAcPresentationLighting::ReleaseSource) { Component->bUseAddedMeshOcclusion = true; }
	Component->bReplaceSource = true;
	Component->bSourceWasVisible = SourceMesh.IsVisible();
	Component->bSourceCastShadow = SourceMesh.CastShadow;
	Component->bSourceIndirectWhileHidden = SourceMesh.bAffectIndirectLightingWhileHidden;
	Component->Wake();
}

bool UAcHoltburgPresentationComponent::IsDrawn(const UMeshComponent& Source)
{
	if (Source.IsVisible()) { return true; }
	const AActor* Actor = Source.GetOwner();
	const UAcHoltburgPresentationComponent* Component = Actor ? Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() : nullptr;
	return Component && Component->Source == &Source && Component->bReplaceSource && Component->bAdditionsVisible;
}

bool UAcHoltburgPresentationComponent::IsPresented(const UMeshComponent& Source)
{
	const AActor* Actor = Source.GetOwner();
	const UAcHoltburgPresentationComponent* Component = Actor ? Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() : nullptr;
	return Component && Component->Source == &Source && Component->bApplied && Component->bAdditionsVisible;
}

bool UAcHoltburgPresentationComponent::ReplacesSource(const UMeshComponent& Source)
{
	const AActor* Actor = Source.GetOwner();
	const UAcHoltburgPresentationComponent* Component = Actor ? Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() : nullptr;
	return Component && Component->Source == &Source && Component->bReplaceSource;
}

bool UAcHoltburgPresentationComponent::AreSourceSurfacesReplaced() const
{
	if (!IsValid(Source)) { return false; }
	if (bReplaceSource) { return true; }
	if (Slots.IsEmpty() || Slots.Num() != Source->GetNumMaterials()) { return false; }
	bool bUnchanged = bReplacedCheckValid && ReplacedCheckMaterials.Num() == Slots.Num();
	for (int32 Index = 0; bUnchanged && Index < Slots.Num(); ++Index)
	{
		bUnchanged = ReplacedCheckMaterials[Index].Get() == Source->GetMaterial(Slots[Index]);
	}
	if (bUnchanged) { return bReplacedCheckResult; }
	ReplacedCheckMaterials.SetNum(Slots.Num());
	bReplacedCheckResult = true;
	bReplacedCheckMasked = true;
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		UMaterialInterface* Current = Source->GetMaterial(Slots[Index]);
		ReplacedCheckMaterials[Index] = Current;
		bReplacedCheckMasked &= IsMaskedAway(Current);
		UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Current);
		if (!IsOwnSurface(Index, Current) && !IsOwnWeather(Index, Current) &&
			!IsOwnSurface(Index, Stable) && !IsOwnWeather(Index, Stable)) { bReplacedCheckResult = false; }
	}
	bReplacedCheckValid = true;
	return bReplacedCheckResult;
}

bool UAcHoltburgPresentationComponent::IsMaskedAway(const UMaterialInterface* Material)
{
	const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
	return Base && Base->GetBlendMode() == BLEND_Masked && Base->GetName().Contains(TEXT("hidden"));
}

void UAcHoltburgPresentationComponent::UpdateSourceShadow(bool bEnabled)
{
	if (!IsValid(Source)) { return; }
	// A source wearing only masked-away finishes writes no shadow depth, but each of its sections is still a
	// draw per shadow map (#9386). Only its shadow goes: it stays in the main pass, which is what keeps it in
	// Lumen for the lighting role RetainSource gives it. CastShadow is left to its other owners (the fixture
	// shadow gate, a part that copies it). A distance field shadow (High shadows and up) ignores the opacity
	// mask, so there the source does cast one and keeps its flag; the switch is followed as it is thrown, not
	// on a settled owner's next tick. Only static sources qualify: nothing but this owner and the streamer's
	// weather wrapping writes their slots, while a mirrored object's fade can swap a slot between ticks.
	static const IConsoleVariable* FieldShadows = []
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DistanceFieldShadowing"));
		if (Variable) { Variable->OnChangedDelegate().AddStatic(&UAcHoltburgPresentationComponent::OnFieldShadowsChanged); }
		return Variable;
	}();
	const bool bFieldShadows = !FieldShadows || FieldShadows->GetInt() != 0;
	const bool bSuppress = bEnabled && !bReplaceSource && !bFieldShadows && Source->Mobility == EComponentMobility::Static &&
		AreSourceSurfacesReplaced() && bReplacedCheckMasked;
	if (bSuppress == bSourceShadowSuppressed) { return; }
	if (bSuppress) { bSourceDynamicShadow = Source->bCastDynamicShadow; }
	Source->bCastDynamicShadow = !bSuppress && bSourceDynamicShadow;
	Source->MarkRenderStateDirty();
	bSourceShadowSuppressed = bSuppress;
}

void UAcHoltburgPresentationComponent::OnFieldShadowsChanged(IConsoleVariable*)
{
	for (TObjectIterator<UAcHoltburgPresentationComponent> Owner; Owner; ++Owner) { Owner->UpdateSourceShadow(Owner->bApplied); }
}

void UAcHoltburgPresentationComponent::UpdateDungeonAmbient(bool bEnabled)
{
	if (!IsValid(Source)) { return; }
	// A fully restyled source is Remastered architecture: a dungeon shell, or any source outside a dungeon
	// (a dungeon's statics keep the dungeon's own policy).
	const bool bMarked = bEnabled && (AcidPoolLight || Source->ComponentHasTag(AcDungeonAmbientChannels::DungeonShellTag) ||
		!AcDungeonAmbientChannels::IsInDungeonCell(*Source)) && AreSourceSurfacesReplaced();
	if (bMarked == bSourceDungeonAmbient) { return; }
	if (bMarked)
	{
		bSourceLightingChannel0 = Source->LightingChannels.bChannel0;
		bSourceLightingChannel1 = Source->LightingChannels.bChannel1;
		bSourcePropAmbient = GetLightingChannelMaskForStruct(Source->LightingChannels) == AcDungeonAmbientChannels::PropExact;
	}
	const bool bChannel0 = AcidPoolLight ? !bMarked && bSourceLightingChannel0 : Source->LightingChannels.bChannel0;
	// A prop's channel 2 would make architecture the occupant set (channels 0-2): it leaves while marked.
	const bool bChannel2 = bSourcePropAmbient ? !bMarked : Source->LightingChannels.bChannel2;
	Source->SetLightingChannels(bChannel0, bMarked || bSourceLightingChannel1, bChannel2);
	bSourceDungeonAmbient = bMarked;
}

void UAcHoltburgPresentationComponent::UpdateSourceOcclusion(bool bEnabled)
{
	if (!IsValid(Source))
	{
		bSourceOcclusionSuppressed = false;
		return;
	}
	const bool bFullyCovered = bEnabled && bUseAddedMeshOcclusion && AreSourceSurfacesReplaced();
	if (bFullyCovered == bSourceOcclusionSuppressed) { return; }
	if (bFullyCovered)
	{
		bSourceDistanceFieldLighting = Source->bAffectDistanceFieldLighting;
		bSourceDynamicIndirectLighting = Source->bAffectDynamicIndirectLighting;
		Source->SetAffectDistanceFieldLighting(false);
		Source->SetAffectDynamicIndirectLighting(false);
	}
	else
	{
		Source->SetAffectDistanceFieldLighting(bSourceDistanceFieldLighting);
		Source->SetAffectDynamicIndirectLighting(bSourceDynamicIndirectLighting);
	}
	bSourceOcclusionSuppressed = bFullyCovered;
}

void UAcHoltburgPresentationComponent::Restore()
{
	UpdateDungeonAmbient(false);
	UpdateSourceOcclusion(false);
	UpdateSourceShadow(false);
	if (IsValid(Source) && bApplied)
	{
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			UMaterialInterface* Current = Source->GetMaterial(Slots[Index]);
			UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Current);
			if (IsOwnSurface(Index, Current) || IsOwnWeather(Index, Current) ||
				IsOwnSurface(Index, Stable) || IsOwnWeather(Index, Stable))
			{
				Source->SetMaterial(Slots[Index], OriginalMaterials[Index]);
			}
		}
		if (bReplaceSource)
		{
			Source->SetVisibility(bSourceWasVisible, false);
			Source->SetAffectIndirectLightingWhileHidden(bSourceIndirectWhileHidden);
			AcUtil::RestoreSourceCamera(*Source, bSourceBlockedCamera);
		}
		if (bReplaceSource) { Source->SetCastShadow(bSourceCastShadow); }
	}
	bApplied = false;
}

void UAcHoltburgPresentationComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	FinishGrocerSign();
	FinishAcidPool();
	if (UAcAssetLibrary* Assets = SurfaceTier.BeginRefresh(*this)) { RefreshSurfaceTier(*Assets); }
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	bool bEnabled = false;
	if (Rendition && IsValid(Source))
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bEnabled = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	Present(bEnabled);
	UpdateSettle(DeltaTime);
	// A movable source's slots can be under a fade, whose source the effects owner resolves in its own time.
	const bool bFollowsFades = !Slots.IsEmpty() && IsValid(Source) && Source->Mobility != EComponentMobility::Static;
	SleepWhenIdle(*this, !IsAnimating() && !AcidPoolLight && !bFollowsFades && (bSettled || ActiveTickInterval > 0.0f));
}

bool UAcHoltburgPresentationComponent::IsAnimating() const
{
	return TorchService != nullptr || LanternLight != nullptr || bGrocerSignPending || bAcidPoolPending;
}

uint32 UAcHoltburgPresentationComponent::GetSleepSignature() const
{
	using namespace AcPlacedSleep;
	if (!IsValid(Source)) { return 0u; }
	uint32 Hash = HashSource(*Source);
	for (const int32 Slot : Slots) { Hash = Combine(Hash, Source->GetMaterial(Slot)); }
	Hash = Combine(Hash, static_cast<uint32>(Slots.Num()) << 16 | static_cast<uint32>(Additions.Num()));
	return Combine(Hash, (bReplaceSource ? 1u : 0u) | (bArchitectureLightingValid ? 2u : 0u) | (bUseAddedMeshOcclusion ? 4u : 0u) |
		(bApplied ? 8u : 0u) | (bAdditionsVisible ? 16u : 0u) | (bDoorwayClaimed ? 32u : 0u));
}

uint32 UAcHoltburgPresentationComponent::SettleSignature() const
{
	// Everything a tick reconciles: a change in any of these is work this owner must follow promptly.
	uint32 Hash = HashCombineFast(GetTypeHash(bApplied), GetTypeHash(bAdditionsVisible));
	Hash = HashCombineFast(Hash, GetTypeHash(bDoorwayClaimed));
	if (const AActor* Owner = GetOwner()) { Hash = HashCombineFast(Hash, GetTypeHash(Owner->IsHidden())); }
	if (IsValid(Source))
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Source->GetVisibleFlag()));
		for (const int32 Slot : Slots) { Hash = HashCombineFast(Hash, GetTypeHash(Source->GetMaterial(Slot))); }
		const TArray<float>& Data = Source->GetCustomPrimitiveData().Data;
		for (int32 Index = 0; Index < Data.Num(); ++Index)
		{
			// The room glow moves every frame through dawn and dusk (#9691), and its writers give it to every
			// mesh of the actor, this component's included.
			if (Index != AcPrimitiveDataSlots::InteriorAmbient) { Hash = HashCombineFast(Hash, GetTypeHash(Data[Index])); }
		}
	}
	for (const UStaticMeshComponent* Mesh : Additions)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(IsValid(Mesh) && Mesh->GetVisibleFlag()));
	}
	return Hash;
}

void UAcHoltburgPresentationComponent::UpdateSettle(float DeltaTime)
{
	// Settle to SettledInterval after this long with nothing to follow; a quarter second wakes it again
	// at worst, and a change it then finds keeps it per frame until it is quiet once more.
	constexpr float SettleAfterSeconds = 1.0f;
	constexpr float SettledInterval = 0.25f;
	const uint32 Signature = SettleSignature();
	if (IsAnimating() || Signature != LastSettleSignature)
	{
		LastSettleSignature = Signature;
		if (bSettled) { Wake(); }
		QuietSeconds = 0.0f;
		return;
	}
	QuietSeconds += DeltaTime;
	if (!bSettled && QuietSeconds >= SettleAfterSeconds && ActiveTickInterval < SettledInterval)
	{
		bSettled = true;
		SetComponentTickInterval(SettledInterval);
	}
}

void UAcHoltburgPresentationComponent::Wake()
{
	QuietSeconds = 0.0f;
	SetComponentTickEnabled(true);
	if (bSettled || GetComponentTickInterval() != ActiveTickInterval)
	{
		bSettled = false;
		SetComponentTickInterval(ActiveTickInterval);
	}
}

void UAcHoltburgPresentationComponent::Present(bool bEnabled)
{
	bEnabled = bEnabled && IsValid(Source) && bArchitectureLightingValid;
	if (bEnabled)
	{
		if (bReplaceSource && !bApplied)
		{
			Source->SetVisibility(false, false);
			Source->SetCastShadow(false);
			Source->SetAffectIndirectLightingWhileHidden(!bUseAddedMeshOcclusion);
		}
		if (bReplaceSource) { AcUtil::ReleaseSourceCamera(*Source, bSourceBlockedCamera); }
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			UMaterialInterface* Current = Source->GetMaterial(Slots[Index]);
			if (Current == Materials[Index]) { continue; }
			UMaterialInterface* Stable = UAcEffectsDomain::ResolveStableMaterial(this, Current);
			if (Current && !Stable) { continue; }
			// A weather wrapper around our material is still our installed surface. Keep its original
			// baseline; the streamer rebuilds the wrapper for each tier and the effects owner keeps fades.
			if (Stable == Materials[Index] || IsOwnWeather(Index, Stable))
			{
				// The streamer rebuilds its wrappers on a tier change, but not one a fade hid at the
				// time; once the fade lets go, reinstall that superseded wrapper at the current tier.
				// A current wrapper is kept, including the streamer's own rebuild, so a later fade cannot
				// strand it.
				const UAcWorldStreamer* Weather = Stable != Materials[Index] ? GetWeatherStreamer() : nullptr;
				if (Current == Stable && Weather)
				{
					if (!Weather->IsCurrentSurfaceWeather(Current)) { InstallSurface(Index); }
					else { KeepWeather(Index, Current); }
				}
				continue;
			}
			// Our own surface at a superseded tier is never the native original.
			if (IsOwnSurface(Index, Stable))
			{
				if (Current == Stable) { InstallSurface(Index); }
				continue;
			}
			OriginalMaterials[Index] = Stable;
			InstallSurface(Index);
		}
		UpdateSourceOcclusion(true);
		UpdateSourceShadow(true);
		UpdateDungeonAmbient(true);
		bApplied = true;
	}
	else { Restore(); }
	const bool bVisible = bEnabled && IsValid(Source) &&
		(bReplaceSource ? bSourceWasVisible : Source->IsVisible()) && !GetOwner()->IsHidden();
	UpdateAdditions(bVisible);
}

void UAcHoltburgPresentationComponent::RefreshSurfaceTier(UAcAssetLibrary& Assets)
{
	bReplacedCheckValid = false;
	for (const UStaticMeshComponent* Mesh : Additions)
	{
		if (IsValid(Mesh)) { SurfaceTier.RememberAuthored(*Mesh); }
	}
	for (UStaticMeshComponent* Mesh : Additions)
	{
		if (IsValid(Mesh)) { SurfaceTier.RefreshMesh(*Mesh, Assets, AdditionFinishes.FindRef(Mesh)); }
	}
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		UMaterialInterface* Previous = Materials[Index];
		Materials[Index] = Assets.ResolveSurfaceShaderMaterial(AuthoredMaterials[Index]);
		SurfaceTier.Remember(Materials[Index], AuthoredMaterials[Index]);
		// An applied surface follows at once; one under a fade follows when the fade lets go.
		if (bApplied && IsValid(Source) && Previous != Materials[Index] && Source->GetMaterial(Slots[Index]) == Previous)
		{
			Source->SetMaterial(Slots[Index], Materials[Index]);
		}
	}
}

bool UAcHoltburgPresentationComponent::IsOwnSurface(int32 Index, const UMaterialInterface* Material) const
{
	return Material == Materials[Index] || SurfaceTier.IsOwn(Material, AuthoredMaterials[Index]);
}

UAcWorldStreamer* UAcHoltburgPresentationComponent::GetWeatherStreamer() const
{
	return Streamer.IsValid() ? Streamer.Get() : FindStreamer(*this);
}

bool UAcHoltburgPresentationComponent::IsOwnWeather(int32 Index, const UMaterialInterface* Material) const
{
	if (!Material) { return false; }
	if (InstalledWeather.IsValidIndex(Index) && InstalledWeather[Index] == Material) { return true; }
	const UAcWorldStreamer* Weather = GetWeatherStreamer();
	const UMaterialInterface* Wrapped = Weather ? Weather->GetSurfaceWeatherSource(Material) : nullptr;
	return Wrapped && IsOwnSurface(Index, Wrapped);
}

void UAcHoltburgPresentationComponent::InstallSurface(int32 Index)
{
	Source->SetMaterial(Slots[Index], Materials[Index]);
	if (UAcWorldStreamer* Weather = GetWeatherStreamer())
	{
		KeepWeather(Index, Weather->BindPresentationSurfaceWeather(*Source, Slots[Index], OriginalMaterials[Index]));
	}
}

void UAcHoltburgPresentationComponent::KeepWeather(int32 Index, UMaterialInterface* Wrapper)
{
	if (InstalledWeather.Num() < Slots.Num()) { InstalledWeather.SetNum(Slots.Num()); }
	if (InstalledWeather[Index] != Wrapper)
	{
		InstalledWeather[Index] = Wrapper;
		bReplacedCheckValid = false;
	}
}

void UAcHoltburgPresentationComponent::UpdateAdditions(bool bVisible)
{
	// Read in place: copying the source's data every tick allocated on each owner each frame (#4568).
	static const TArray<float> NoPrimitiveData;
	const TArray<float>& PrimitiveData = IsValid(Source) ? Source->GetCustomPrimitiveData().Data : NoPrimitiveData;
	const bool bDataChanged = PrimitiveData != LastPrimitiveData;
	for (UStaticMeshComponent* Mesh : Additions)
	{
		if (!IsValid(Mesh)) { continue; }
		const bool bDoorwayDrawn = Mesh->ComponentHasTag(DoorwayOpenTag) ? !bDoorwayClaimed
			: Mesh->ComponentHasTag(DoorwayClosedTag) ? bDoorwayClaimed : true;
		const bool bDrawn = bVisible && bDoorwayDrawn;
		// Worker-built dressing can arrive after this owner is already presenting. Its
		// initial hidden state still needs synchronization without a rendition change.
		const bool bMeshVisibilityChanged = Mesh->IsVisible() != bDrawn;
		if (bVisible != bAdditionsVisible || bMeshVisibilityChanged)
		{
			DrawAddition(*Mesh, bDrawn);
			// An owner that cleared the default camera body without opting out leaves a drawn hole.
			if (AcUtil::LacksCameraBody(*Mesh))
			{
				UE_LOG(LogAcBridge, Warning, TEXT("Remastered mesh %s on %s has no camera body and no opt-out (#2804)"),
					*GetNameSafe(Mesh->GetStaticMesh()), *GetNameSafe(GetOwner()));
			}
		}
		if (bDataChanged || bMeshVisibilityChanged)
		{
			for (int32 Index = 0; Index < FMath::Max(PrimitiveData.Num(), LastPrimitiveData.Num()); ++Index)
			{
				Mesh->SetCustomPrimitiveDataFloat(Index, PrimitiveData.IsValidIndex(Index) ? PrimitiveData[Index] : 0.0f);
			}
		}
	}
	for (UPointLightComponent* Light : Torches)
	{
		if (IsValid(Light) && (bVisible != bAdditionsVisible || Light->IsVisible() != bVisible))
		{
			Light->SetVisibility(bVisible);
		}
	}
	if (TorchService) { TorchService->UpdateSpawnedLights(); }
	if (AcidPoolLight)
	{
		const bool bShowLight = bVisible && bSourceDungeonAmbient;
		if (AcidPoolLight->IsVisible() != bShowLight)
		{
			AcidPoolLight->SetVisibility(bShowLight);
		}
	}
	if (LanternLight)
	{
		// Match the shared wall lantern's glass/flame emission after native flicker updates.
		const float Glow = bVisible
			? AcAuthoredProp::LampGlow(LanternLight->Intensity, UAcLightingController::GetGlowGain()) : 0.0f;
		for (UStaticMeshComponent* Mesh : Additions)
		{
			if (IsValid(Mesh) && Mesh->ComponentHasTag(TEXT("CottageInstanceLantern")))
			{
				Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::LampGlow, Glow);
			}
		}
	}
	bAdditionsVisible = bVisible;
	if (bDataChanged) { LastPrimitiveData = PrimitiveData; }
}

void UAcHoltburgPresentationComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	FixtureLoad.Reset();
	if (AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		if (TorchService) { TorchService->Reset(); }
		Super::OnComponentDestroyed(bDestroyingHierarchy);
		return;
	}
	if (AcidSurface)
	{
		UnregisterAcidBanks();
	}
	Restore();
	if (IsValid(AcidPoolLight))
	{
		AcidPoolLight->DestroyComponent();
	}
	for (UPointLightComponent* Light : Torches)
	{
		if (IsValid(Light)) { Light->DestroyComponent(); }
	}
	if (TorchService) { TorchService->Reset(); }
	for (UStaticMeshComponent* Mesh : Additions)
	{
		if (IsValid(Mesh))
		{
			UAcFireComponent::Retire(*Mesh);
			Mesh->DestroyComponent();
		}
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
