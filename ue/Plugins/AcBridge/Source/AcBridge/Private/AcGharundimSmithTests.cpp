#include "AcGharundimSmith.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimSmithTest,
	"Mattekar.Rendering.GharundimSmith.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimSmithTest::RunTest(const FString& Parameters)
{
	const TArray<uint32> Surfaces = {0x080004BB, 0x0800071D};
	TestTrue(TEXT("Smith tileset matches"), AcGharundimSmith::Matches(0x03B20000, Surfaces));
	TestFalse(TEXT("Other tileset retained"), AcGharundimSmith::Matches(0x03B20000, {0x08000144}));
	TestFalse(TEXT("Terrace keeps its owner"), AcGharundimSmith::Matches(0x03AD0000, Surfaces));
	TestFalse(TEXT("Adjacent unsupported shape retained"), AcGharundimSmith::IsRoom(0x03B2000E));
	TestTrue(TEXT("Every exterior placement preloads smith"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x01000E40)
		.Contains(AcTownDecorationAssets::ESet::GharundimSmith));
	TArray<FSoftObjectPath> Paths = AcGharundimSmith::AssetPaths();
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcGharundimSmith::AssetRoot) + TEXT("SM_Furnace")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcGharundimSmith::AssetRoot) + TEXT("SM_VendorSteps")));
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestTrue(TEXT("Two to four distance LODs"), Render->LODResources.Num() >= 2 && Render->LODResources.Num() <= 4);
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestNotNull(TEXT("Saved finish dependency"), Slot.MaterialInterface.Get());
				TestFalse(TEXT("No transient audition dependency"), Slot.MaterialInterface &&
					Slot.MaterialInterface->GetPathName().Contains(TEXT("_LocalArtAuditions")));
			}
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FStaticMeshVertexBuffer& Vertices = Level.VertexBuffers.StaticMeshVertexBuffer;
				int32 InvalidFrames = 0;
				for (uint32 Index = 0; Index < Vertices.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Vertices.VertexTangentX(Index);
					const FVector3f Normal = Vertices.VertexTangentZ(Index);
					InvalidFrames += Tangent.ContainsNaN() || Normal.ContainsNaN() ||
						Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f ? 1 : 0;
				}
				TestEqual(*FString::Printf(TEXT("%s valid tangent frames"), *Mesh->GetName()), InvalidFrames, 0);
			}
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = NewObject<UStaticMesh>(GetTransientPackage());
	UMaterialInterface* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))->GetMaterial(0);
	Native->GetStaticMaterials().Add(FStaticMaterial(Original, TEXT("wall")));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 90, 0), FVector(7350, -6100, 1200));
	Source->SetWorldTransform(Pose);
	AcGharundimSmith::AttachRoom(*Source, 0x03AD0000, {{TEXT("wall"), 0}}, Surfaces);
	TestNull(TEXT("Unrelated room has no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimSmith::AttachRoom(*Source, 0x03B20000, {{TEXT("wall"), 0}}, Surfaces);
	AcGharundimSmith::AttachRoom(*Source, 0x03B20000, {{TEXT("wall"), 0}}, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One overlay for repeated binding"), Owner->Additions.Num(), 1);
		if (Owner->Additions.IsEmpty()) { World->DestroyWorld(false); return false; }
		Owner->Present(true);
		TestTrue(TEXT("Native frame retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestEqual(TEXT("Overlay ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestTrue(TEXT("Remastered physical wall binding"), Source->GetMaterial(0) != Original);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores wall binding"), Source->GetMaterial(0) == Original);
		TestTrue(TEXT("Native mesh and visibility retained"), Source->GetStaticMesh() == Native && Source->IsVisible());
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("Smith room failed to bind")); }
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimSmithFurnaceTest,
	"Mattekar.Rendering.GharundimSmith.FurnaceEffectsAndCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimSmithFurnaceTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Setup and mesh select the same furnace"), AcAuthoredProp::Role(0x0200033C) ==
		AcAuthoredProp::Role(0x01000E41) && AcAuthoredProp::Role(0x0200033C) != AcAuthoredProp::ERole::None);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	World->AddController(Controller);
	Controller->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
	Controller->PlayerCameraManager->InitializeFor(Controller);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UAcAuthoredPropComponent::Attach(*Source, 0x0200033C);
	UAcAuthoredPropComponent::Attach(*Source, 0x0200033C);
	TInlineComponentArray<UAcAuthoredPropComponent*> Owners(Actor);
	TestEqual(TEXT("Single furnace owner"), Owners.Num(), 1);
	if (!Owners.IsEmpty())
	{
		UAcAuthoredPropComponent* Owner = Owners[0];
		Owner->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved furnace resolves"), Owner->PrepareAssets() && Owner->LoadParts());
		TestEqual(TEXT("Only charcoal receives heat control"), Owner->HeatMaterials.Num(), 1);
		TestEqual(TEXT("One mesh with four sections"), Owner->Parts.Num(), 1);
		if (!Owner->Parts.IsEmpty())
		{
			TestEqual(TEXT("Four furnace finishes"), Owner->Parts[0]->GetNumMaterials(), 4);
			TestEqual(TEXT("No authored gameplay collision"), Owner->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		for (bool bEnabled : {false, true, false})
		{
			Owner->UpdateHeat(bEnabled);
			for (UMaterialInstanceDynamic* Material : Owner->HeatMaterials)
			{
				float Heat = -1.f;
				Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HeatEnabled")), Heat);
				TestEqual(TEXT("Charcoal follows Effects"), Heat, bEnabled ? 1.f : 0.f);
			}
			TestEqual(TEXT("One bounded coal light when enabled"), Owner->Lights.Num(), bEnabled ? 1 : 0);
		}
		Owner->UpdateHeat(true);
		Actor->SetActorHiddenInGame(true);
		Owner->UpdateHeat(true);
		TestTrue(TEXT("Hidden furnace releases its light"), Owner->Lights.IsEmpty());
		Actor->SetActorHiddenInGame(false);
		Owner->bApplied = true;
		Source->SetVisibility(false);
		Owner->Restore();
		TestTrue(TEXT("Classic restores furnace"), Source->IsVisible());
		TestEqual(TEXT("Native sphere authority retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Owner->DestroyComponent();
	}
	World->DestroyWorld(false);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimSmithStepsTest,
	"Mattekar.Rendering.GharundimSmith.VendorStepsAndCollision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimSmithStepsTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Vendor setup selects steps"), AcAuthoredProp::Role(0x0200033D) ==
		AcAuthoredProp::ERole::GharundimSmithSteps);
	TestTrue(TEXT("The deckless steps take the treads cut"), AcAuthoredProp::Role(0x0200033E) ==
		AcAuthoredProp::ERole::GharundimSmithTreads);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->RegisterComponent();
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	const FTransform Pose(FRotator(0, 135, 0), FVector(7350, -6100, 1200));
	Source->SetWorldTransform(Pose);
	UAcAuthoredPropComponent::Attach(*Source, 0x0200033D);
	UAcAuthoredPropComponent::Attach(*Source, 0x0200033D);
	TInlineComponentArray<UAcAuthoredPropComponent*> Owners(Actor);
	TestEqual(TEXT("Single steps owner"), Owners.Num(), 1);
	if (!Owners.IsEmpty())
	{
		UAcAuthoredPropComponent* Owner = Owners[0];
		Owner->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved steps resolve"), Owner->PrepareAssets() && Owner->LoadParts());
		TestEqual(TEXT("One steps mesh"), Owner->Parts.Num(), 1);
		if (!Owner->Parts.IsEmpty())
		{
			TestTrue(TEXT("Placement and rotation retained"), Owner->Parts[0]->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("No authored walking collision"), Owner->Parts[0]->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			TestFalse(TEXT("Steps over open air use ungrounded mesh"),
				Owner->Parts[0]->GetStaticMesh() && Owner->Parts[0]->GetStaticMesh()->GetName().Contains(TEXT("Grounded")));
		}
		Owner->bApplied = true;
		Source->SetVisibility(false);
		Owner->Restore();
		TestTrue(TEXT("Classic restores native steps"), Source->IsVisible() && Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Walking collision remains native"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		Owner->DestroyComponent();
	}

	// Grounded placement: a floor directly below the rear deck corners selects the grounded mesh with posts.
	AActor* FloorActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Floor = NewObject<UStaticMeshComponent>(FloorActor);
	FloorActor->SetRootComponent(Floor);
	Floor->SetStaticMesh(Native);
	Floor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Floor->SetCollisionResponseToAllChannels(ECR_Block);
	Floor->SetWorldTransform(FTransform(FRotator::ZeroRotator,
		Pose.TransformPosition(FVector(82.0, 0.0, -50.0)), FVector(4.0, 4.0, 1.0)));
	Floor->RegisterComponent();

	UAcAuthoredPropComponent::Attach(*Source, 0x0200033D);
	TInlineComponentArray<UAcAuthoredPropComponent*> GroundedOwners(Actor);
	TestEqual(TEXT("Single grounded steps owner"), GroundedOwners.Num(), 1);
	if (!GroundedOwners.IsEmpty())
	{
		UAcAuthoredPropComponent* GroundedOwner = GroundedOwners[0];
		GroundedOwner->PrepareAssets();
		FlushAsyncLoading();
		TestTrue(TEXT("Saved grounded steps resolve"), GroundedOwner->PrepareAssets() && GroundedOwner->LoadParts());
		TestEqual(TEXT("One grounded steps mesh"), GroundedOwner->Parts.Num(), 1);
		if (!GroundedOwner->Parts.IsEmpty() && GroundedOwner->Parts[0]->GetStaticMesh())
		{
			TestTrue(TEXT("Steps over floor use grounded mesh"),
				GroundedOwner->Parts[0]->GetStaticMesh()->GetName().Contains(TEXT("Grounded")));
		}
		GroundedOwner->DestroyComponent();
	}
	World->DestroyWorld(false);
	return true;
}
#endif
