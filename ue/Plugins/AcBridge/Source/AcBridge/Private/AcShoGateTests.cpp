#include "AcShoGate.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGateTest,
	"Mattekar.Rendering.ShoGate.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGateTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Gate preloads outside the review town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoGate::Identity).Contains(AcTownDecorationAssets::ESet::ShoGate));
	TestFalse(TEXT("Separate fence variant stays native"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, 0x01000E62).Contains(AcTownDecorationAssets::ESet::ShoGate));
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcShoGate::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			Meshes.Add(Mesh);
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestTrue(TEXT("Three or four authored LODs"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4))
			{
				return false;
			}
			TestTrue(TEXT("Distance geometry does not grow"), Render->LODResources.Last().GetNumTriangles() <= Render->LODResources[0].GetNumTriangles());
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestTrue(TEXT("All finishes saved"), Slot.MaterialInterface && Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
			}
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				int32 Invalid = 0;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						++Invalid;
					}
				}
				TestEqual(TEXT("Valid imported tangent frames"), Invalid, 0);
			}
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
	Source->SetWorldTransform(Pose);
	UMaterialInterface* Original = Source->GetMaterial(0);
	UMaterialInterface* BellFinish = Meshes.Last()->GetMaterial(0);
	Meshes.Last()->SetMaterial(0, nullptr);
	AcShoGate::Attach(*Source, AcShoGate::Identity);
	TestNull(TEXT("Missing decoration keeps the entire native gate"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	Meshes.Last()->SetMaterial(0, BellFinish);
	AcShoGate::Attach(*Source, 0x01000E62);
	TestNull(TEXT("An adjacent fence identity is not replaced"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcShoGate::Attach(*Source, AcShoGate::Identity);
	AcShoGate::Attach(*Source, AcShoGate::Identity);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One fixed assembly, cloth and two bells"), Owner->Additions.Num(), 4);
		Owner->Present(true);
		for (int32 Index = 0; Index < Owner->Additions.Num(); ++Index)
		{
			const UStaticMeshComponent* Detail = Owner->Additions[Index];
			TestTrue(TEXT("Native transform retained"), Detail->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Authored mesh ignores pawn collision"), Detail->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			if (Index > 0)
			{
				const FVector Extent = Detail->GetStaticMesh()->GetBounds().BoxExtent * Detail->GetComponentScale().GetAbs();
				const double Padding = Index == 1 ? 52.0 : 36.0;
				TestTrue(TEXT("Motion bounds cover full storm displacement"), Extent.GetMin() * (Detail->BoundsScale - 1.0) >= Padding - .001);
				TestEqual(TEXT("Moving decoration has no camera collision"), Detail->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			}
		}
		TestTrue(TEXT("Remastered suppresses native paint"), Source->GetMaterial(0) != Original);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native paint"), Source->GetMaterial(0) == Original);
		for (const UStaticMeshComponent* Detail : Owner->Additions)
		{
			TestFalse(TEXT("Classic hides authored geometry"), Detail->IsVisible());
		}
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestTrue(TEXT("Native mesh retained"), Source->GetStaticMesh() == Native);
	}
	else
	{
		AddError(TEXT("Saved gate attachment was not created"));
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
