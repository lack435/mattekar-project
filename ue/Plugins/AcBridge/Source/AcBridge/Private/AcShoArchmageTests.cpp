#include "AcShoArchmage.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcAuthoredPropPolicy.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmithPropComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoArchmageTest,
	"Mattekar.Rendering.ShoArchmage.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoArchmageTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads in every town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoArchmage::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoArchmage));
	TestTrue(TEXT("Room family preloads independently"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, 0x03330004).Contains(AcTownDecorationAssets::ESet::ShoArchmageInterior));
	TestFalse(TEXT("Adjacent room stays native"), AcShoArchmage::IsRoom(0x0333000A));
	TArray<FSoftObjectPath> Paths = AcShoArchmage::AssetPaths();
	Paths.Append(AcShoArchmage::InteriorAssetPaths());
	FTransform Mount = FTransform::Identity;
	TestTrue(TEXT("Front door uses outward mount"), AcShoArchmage::FindDoorMount(FVector(-249.8, 867.5, 2.5), Mount));
	TestTrue(TEXT("Front offset"), Mount.GetLocation().Equals(FVector(0, 26, 0)));
	TestTrue(TEXT("Opposite door uses inward mount"), AcShoArchmage::FindDoorMount(FVector(502.5, -502.5, 2.5), Mount));
	TestTrue(TEXT("Opposite offset"), Mount.GetLocation().Equals(FVector(0, -26, 0)));
	TestFalse(TEXT("Unrelated door remains unchanged"), AcShoArchmage::FindDoorMount(FVector(501, -500, 2.5), Mount));
	TestTrue(TEXT("Unmatched mount retained"), Mount.GetLocation().Equals(FVector(0, -26, 0)));
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) || !TestTrue(TEXT("Three or four authored LODs, a room two or more (#5005)"), Render->LODResources.Num() >= (Mesh->GetName().StartsWith(TEXT("SM_room_")) ? 2 : 3) && Render->LODResources.Num() <= 4))
			{
				return false;
			}
			TestTrue(TEXT("Far LOD is no larger than near"), Render->LODResources.Last().GetNumTriangles() <= Render->LODResources[0].GetNumTriangles());
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestTrue(TEXT("All materials saved"), Slot.MaterialInterface && Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
			}
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				int32 InvalidFrames = 0;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						++InvalidFrames;
					}
				}
				TestEqual(TEXT("Valid imported tangent frames"), InvalidFrames, 0);
			}
		}
	}
	FAcScenePlacement Placement{};
	Placement.ModelId = AcShoArchmage::ExteriorId;
	Placement.AcPos = FVector(84, 60, 20.04);
	Placement.AcRot = FQuat(FVector::UpVector, .7);
	Placement.Scale = 1.2f;
	FAcScenePlacement Corner{};
	Corner.ModelId = AcShoArchmage::CornerId;
	Corner.AcPos = Placement.AcPos + Placement.AcRot.RotateVector(FVector(-5.75, 5.75, 5.4) * Placement.Scale);
	TestTrue(TEXT("Corner follows rotated scaled building"), AcShoArchmage::IsArchmageCorner(Corner, {Placement}));
	Corner.AcPos.Z += .1;
	TestFalse(TEXT("Nearby unrelated corner retained"), AcShoArchmage::IsArchmageCorner(Corner, {Placement}));
	Corner.AcPos.Z -= .1;
	Placement.ModelId++;
	TestFalse(TEXT("Other building keeps its corner"), AcShoArchmage::IsArchmageCorner(Corner, {Placement}));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Original = Native->GetMaterial(0);
	for (const uint32 Shape : {AcShoArchmage::ExteriorId, 0x03330004u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
		Source->SetWorldTransform(Pose);
		const FString Name = Shape == AcShoArchmage::ExteriorId ? TEXT("SM_exterior") : TEXT("SM_room_03330004");
		UStaticMesh* Saved = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoArchmage::AssetRoot) + Name);
		UMaterialInterface* Finish = Saved->GetMaterial(0);
		SetSavedMeshSlot(*Saved, 0, nullptr);
		if (Shape == AcShoArchmage::ExteriorId) { AcShoArchmage::AttachExterior(*Source, Shape); }
		else { AcShoArchmage::AttachRoom(*Source, Shape); }
		TestNull(TEXT("Incomplete mesh keeps native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Saved, 0, Finish);
		for (int32 Attempt = 0; Attempt < 2; ++Attempt)
		{
			if (Shape == AcShoArchmage::ExteriorId) { AcShoArchmage::AttachExterior(*Source, Shape); }
			else { AcShoArchmage::AttachRoom(*Source, Shape); }
		}
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			TestEqual(TEXT("Repeated attachment adds one mesh"), Owner->Additions.Num(), 1);
			Owner->Present(true);
			TestTrue(TEXT("Native transform retained"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestTrue(TEXT("Native paint suppressed"), Source->GetMaterial(0) != Original);
			TestEqual(TEXT("Authored mesh ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			Owner->Present(false);
			TestTrue(TEXT("Classic restores native paint"), Source->GetMaterial(0) == Original);
			TestFalse(TEXT("Classic hides authored geometry"), Owner->Additions[0]->IsVisible());
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
		}
		else { AddError(TEXT("Saved archmage attachment was not created")); }
	}
	// A door may stream before its exterior. Retry only when a new exterior
	// binds, and revert the fit if that exterior later streams out.
	AActor* DoorActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* DoorSource = NewObject<UStaticMeshComponent>(DoorActor);
	DoorActor->AddInstanceComponent(DoorSource);
	DoorActor->SetRootComponent(DoorSource);
	DoorSource->SetStaticMesh(Native);
	DoorSource->RegisterComponent();
	const FTransform BuildingPose(FRotator(0, 123, 0), FVector(15000, 16000, 2000), FVector(1.2));
	DoorSource->SetWorldLocation(BuildingPose.TransformPosition(FVector(502.5, 4, 2.5)));
	UAcShoSmithPropComponent* Door = NewObject<UAcShoSmithPropComponent>(DoorActor);
	DoorActor->AddInstanceComponent(Door);
	Door->Source = DoorSource;
	Door->SourceIdentity = 0x02000310;
	Door->bDoor = Door->bBound = true;
	Door->ArchmageSearchGeneration = AcShoArchmage::GetExteriorGeneration();
	Door->Leaf = UAcHoltburgPresentationComponent::AddMesh(*DoorSource, *DoorSource, Native, EAcPresentationLighting::RetainSource);
	if (!TestNotNull(TEXT("Test door leaf"), Door->Leaf.Get()))
	{
		World->DestroyWorld(false);
		return false;
	}
	Door->RegisterComponent();
	Door->TickComponent(.6f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("Unmatched door retains shared mount"), Door->Leaf->GetRelativeLocation().Equals(FVector(0, -18, 0)));
	for (int32 Attempt = 0; Attempt < 2; ++Attempt)
	{
		AActor* BuildingActor = World->SpawnActor<AActor>();
		UStaticMeshComponent* BuildingSource = NewObject<UStaticMeshComponent>(BuildingActor);
		BuildingActor->AddInstanceComponent(BuildingSource);
		BuildingActor->SetRootComponent(BuildingSource);
		BuildingSource->SetStaticMesh(Native);
		BuildingSource->RegisterComponent();
		BuildingSource->SetWorldTransform(BuildingPose);
		const uint32 Before = AcShoArchmage::GetExteriorGeneration();
		AcShoArchmage::AttachExterior(*BuildingSource, AcShoArchmage::ExteriorId);
		TestEqual(TEXT("New exterior advances search generation"), AcShoArchmage::GetExteriorGeneration(), Before + 1);
		AcShoArchmage::AttachExterior(*BuildingSource, AcShoArchmage::ExteriorId);
		TestEqual(TEXT("Duplicate attach does not advance generation"), AcShoArchmage::GetExteriorGeneration(), Before + 1);
		Door->TickComponent(.6f, LEVELTICK_All, nullptr);
		TestTrue(TEXT("Only the live exterior is selected"), Door->Building.Get() == BuildingSource);
		TestTrue(TEXT("Late or reloaded exterior fits door"), Door->Leaf->GetRelativeLocation().Equals(FVector(0, 26, 0)));
		TestEqual(TEXT("Search consumed current generation"), Door->ArchmageSearchGeneration, AcShoArchmage::GetExteriorGeneration());
		BuildingActor->Destroy();
		Door->TickComponent(.6f, LEVELTICK_All, nullptr);
		TestTrue(TEXT("Unloaded exterior restores shared mount"), Door->Leaf->GetRelativeLocation().Equals(FVector(0, -18, 0)));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
