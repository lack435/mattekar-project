#include "AcShoFences.h"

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
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoFencesTest,
	"Mattekar.Rendering.ShoFences.SavedVariantsAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoFencesTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Other fence remains native"), AcShoFences::IsSupported(0x01000E63));
	TestFalse(TEXT("Permanent E77 is a separate kit"), AcShoFences::IsSupported(0x01000E77));
	TestTrue(TEXT("Unsupported identity has no asset request"), AcShoFences::AssetPaths(0x01000E63).IsEmpty());
	for (const uint32 Identity : {AcShoFences::Straight, AcShoFences::Diagonal, AcShoFences::Panel, AcShoFences::Gateway})
	{
		const TArray<AcTownDecorationAssets::ESet> Sets = AcTownDecorationAssets::RequiredSets(0xFFFF, Identity);
		TestEqual(TEXT("Identity preloads independently outside the review town"), Sets.Num(), 1);
		if (Sets.Num() != 1)
		{
			return false;
		}
		TestTrue(TEXT("Preload is exactly this identity's bundle"), AcTownDecorationAssets::Paths(Sets[0]) == AcShoFences::AssetPaths(Identity));
		TestEqual(TEXT("Walls do not depend on gateway decorations"), AcShoFences::AssetPaths(Identity).Num(), Identity == AcShoFences::Gateway ? 5 : 2);
	}
	TArray<FSoftObjectPath> Paths;
	for (const uint32 Identity : {AcShoFences::Straight, AcShoFences::Diagonal, AcShoFences::Panel, AcShoFences::Gateway})
	{
		for (const FSoftObjectPath& Path : AcShoFences::AssetPaths(Identity))
		{
			Paths.AddUnique(Path);
		}
	}
	UStaticMesh* BellMesh = nullptr;
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			if (Mesh->GetName() == TEXT("SM_bell_1"))
			{
				BellMesh = Mesh;
			}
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
	if (!TestNotNull(TEXT("Saved bell available for missing-finish test"), BellMesh))
	{
		return false;
	}
	for (const uint32 Identity : {AcShoFences::Straight, AcShoFences::Diagonal, AcShoFences::Panel, AcShoFences::Gateway})
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->AddInstanceComponent(Source);
		Actor->SetRootComponent(Source);
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2, .8, 1.1));
		Source->SetWorldTransform(Pose);
		UMaterialInterface* Original = Source->GetMaterial(0);
		if (Identity == AcShoFences::Straight)
		{
			UMaterialInterface* BellFinish = BellMesh->GetMaterial(0);
			SetSavedMeshSlot(*BellMesh, 0, nullptr);
			AcShoFences::Attach(*Source, AcShoFences::Gateway);
			TestNull(TEXT("Missing decoration keeps the whole gateway native"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
			AcShoFences::Attach(*Source, AcShoFences::Straight);
			TestNotNull(TEXT("Missing gateway decoration does not prevent an independent wall"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
			SetSavedMeshSlot(*BellMesh, 0, BellFinish);
		}
		AcShoFences::Attach(*Source, Identity);
		AcShoFences::Attach(*Source, Identity);
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			TestEqual(TEXT("Identity creates only its own fixed assembly and decorations"), Owner->Additions.Num(), Identity == AcShoFences::Gateway ? 4 : 1);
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
			AddError(TEXT("Saved fence attachment was not created"));
		}
		World->DestroyWorld(false);
	}
	return !HasAnyErrors();
}
#endif
