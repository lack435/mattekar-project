#include "AcAuthoredPropPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAuthoredPropComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstance.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRoadArrowSignTest,
	"Mattekar.Rendering.AuthoredProps.RoadArrowSign", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRoadArrowSignTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Road-arrow setup is routed"), AcAuthoredProp::Role(0x02000610) == AcAuthoredProp::ERole::RoadArrowSign);
	TestTrue(TEXT("Help marker remains separate"), AcAuthoredProp::Role(0x0200062E) != AcAuthoredProp::ERole::RoadArrowSign);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Original);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Source->SetWorldTransform(FTransform(FRotator(0, 78, 0), FVector(4000, -18000, 600)));
	Source->RegisterComponent();
	UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 4409);
	UAcAuthoredPropComponent* Owner = Actor->FindComponentByClass<UAcAuthoredPropComponent>();
	if (TestNotNull(TEXT("Authored owner"), Owner))
	{
		Owner->PrepareAssets();
		FlushAsyncLoading();
		if (TestTrue(TEXT("Holtburg bundle loads"), Owner->PrepareAssets() && Owner->LoadParts()))
		{
			TestEqual(TEXT("One shared mesh"), Owner->Parts.Num(), 1);
			UStaticMeshComponent* Part = Owner->Parts[0];
			UStaticMesh* SharedMesh = Part->GetStaticMesh();
			TestTrue(TEXT("Native placement retained"), Part->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Shipping LODs"), SharedMesh->GetNumLODs(), 4);
			if (const FStaticMeshRenderData* Data = SharedMesh->GetRenderData())
			{
				for (const FStaticMeshLODResources& Level : Data->LODResources)
				{
					TestTrue(TEXT("Every rendered LOD retains atlas and ink UVs"), Level.VertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() == 2);
					TestTrue(TEXT("Every rendered LOD retains its ink receiver"), Level.VertexBuffers.ColorVertexBuffer.GetNumVertices() == Level.GetNumVertices());
				}
			}
			else { AddError(TEXT("Saved sign has no render data")); }
			TestEqual(TEXT("No added collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			FLinearColor HoltburgTile = FLinearColor::Black;
			TestTrue(TEXT("Holtburg ink tile"), Part->GetMaterial(0)->GetVectorParameterValue(
				FMaterialParameterInfo(TEXT("DestinationInkTile")), HoltburgTile));
			Owner->bApplied = true;
			Source->SetVisibility(false);
			// The same native actor changes identity: retire the stale lettering and reload.
			UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 459);
			TestTrue(TEXT("Class change restores native during load"), Source->IsVisible());
			TestTrue(TEXT("Class change clears stale parts"), Owner->Parts.IsEmpty());
			Owner->PrepareAssets();
			FlushAsyncLoading();
			if (TestTrue(TEXT("Arwic bundle loads"), Owner->PrepareAssets() && Owner->LoadParts()))
			{
				FLinearColor ArwicTile = FLinearColor::Black;
				Owner->Parts[0]->GetMaterial(0)->GetVectorParameterValue(FMaterialParameterInfo(TEXT("DestinationInkTile")), ArwicTile);
				TestTrue(TEXT("Different type selects different lettering"), ArwicTile != HoltburgTile);
				TestTrue(TEXT("Type variants share the geometry"), Owner->Parts[0]->GetStaticMesh() == SharedMesh);
			}
			UAcAuthoredPropComponent::Attach(*Source, 0x02000610, true, false, 0);
			TestFalse(TEXT("Missing server identity cannot replace a sign"), Owner->PrepareAssets());
			TestFalse(TEXT("Unknown sign cannot use the previous label"), Owner->LoadParts());
			TestTrue(TEXT("Missing identity leaves native visible"), Source->IsVisible());
			Owner->SignWeenieClassId = 999999;
			TestFalse(TEXT("Custom type without artwork retains native"), Owner->LoadParts());
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryAndPhysics);
			TestTrue(TEXT("Native geometry retained"), Source->GetStaticMesh() == Original);
		}
		Owner->DestroyComponent();
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
