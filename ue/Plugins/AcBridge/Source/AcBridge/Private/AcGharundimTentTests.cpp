#include "AcGharundimTent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimTentTest,
	"Mattekar.Rendering.GharundimTent.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimTentTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Other small tent remains native"), AcGharundimTent::IsSupported(0x01000F02));
	TestFalse(TEXT("Adjacent room remains native"), AcGharundimTent::IsSupported(0x03C30003));
	TestFalse(TEXT("Adjacent A room remains native"), AcGharundimTent::IsSupported(0x03BF0002));
	TestFalse(TEXT("Room is not an exterior"), AcGharundimTent::IsExterior(0x03BF0000));
	for (AcGharundimTent::EVariant Variant : {AcGharundimTent::EVariant::B, AcGharundimTent::EVariant::A})
	{
		TArray<UStaticMesh*> Meshes;
		for (const FSoftObjectPath& Path : AcGharundimTent::AssetPaths(Variant))
		{
			UStaticMesh* Mesh = Cast<UStaticMesh>(Path.TryLoad());
			if (!TestNotNull(*Path.ToString(), Mesh)) { return false; }
			Meshes.Add(Mesh);
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestEqual(TEXT("Three authored LODs"), Render->LODResources.Num(), 3);
			if (Render->LODResources.Num() != 3) { return false; }
			TestTrue(TEXT("Far LOD reduces geometry"), Render->LODResources[2].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
			TestTrue(TEXT("Billow fits saved bounds"), Mesh->GetPositiveBoundsExtension().GetMin() >= 25);
			TestNotNull(TEXT("Saved canvas material"), Mesh->GetMaterial(0));
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				const FColorVertexBuffer& Colors = Level.VertexBuffers.ColorVertexBuffer;
				bool bPinned = false;
				bool bMoving = false;
				for (uint32 Index = 0; Index < Colors.GetNumVertices(); ++Index)
				{
					const FColor Color = Colors.VertexColor(Index);
					if (FMath::Abs(static_cast<int32>(Color.A) - 26) <= 1)
					{
						bPinned |= Color.R == 0;
						bMoving |= Color.R > 0;
					}
				}
				if (Mesh == Meshes[0] || Mesh->GetName() == TEXT("SM_interior"))
				{
					TestTrue(TEXT("Cloth retains fixed edges and moving centers"), bPinned && bMoving);
				}
			}
		}
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
		UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		const TArray<uint32> Identities = Variant == AcGharundimTent::EVariant::A
			? TArray<uint32>{AcGharundimTent::VariantAExteriorId, 0x03BF0000u, 0x03BF0001u}
			: TArray<uint32>{AcGharundimTent::ExteriorId, 0x03C30000u, 0x03C30001u, 0x03C30002u};
		const AcTownDecorationAssets::ESet Set = Variant == AcGharundimTent::EVariant::A
			? AcTownDecorationAssets::ESet::GharundimTentA : AcTownDecorationAssets::ESet::GharundimTent;
		for (uint32 Identity : Identities)
		{
			TestTrue(TEXT("Every owner preloads the full kit"), AcTownDecorationAssets::RequiredSets(0xFFFF, Identity)
				.Contains(Set));
			TestEqual(TEXT("Identity stays in its own variant"), AcGharundimTent::VariantFor(Identity), Variant);
			AActor* Actor = World->SpawnActor<AActor>();
			UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
			Actor->SetRootComponent(Source);
			Source->SetStaticMesh(Native);
			Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			Source->RegisterComponent();
			const FTransform Pose(FRotator(0, 37, 0), FVector(7350, -6100, 1200));
			Source->SetWorldTransform(Pose);
			const bool bWasDirty = Meshes[0]->GetOutermost()->IsDirty();
			UMaterialInterface* Finish = Meshes[0]->GetStaticMaterials()[0].MaterialInterface;
			Meshes[0]->GetStaticMaterials()[0].MaterialInterface = nullptr;
			TestNull(TEXT("Incomplete kit leaves native owner alone"), AcGharundimTent::Attach(*Source, Identity));
			TestTrue(TEXT("Incomplete kit retains visibility"), Source->IsVisible());
			Meshes[0]->GetStaticMaterials()[0].MaterialInterface = Finish;
			TestEqual(TEXT("Incomplete-kit check does not dirty saved mesh"), Meshes[0]->GetOutermost()->IsDirty(), bWasDirty);
			UStaticMeshComponent* Visual = AcGharundimTent::Attach(*Source, Identity);
			if (!TestNotNull(TEXT("Complete kit binds"), Visual)) { continue; }
			TestNull(TEXT("Repeated attach is idempotent"), AcGharundimTent::Attach(*Source, Identity));
			TestTrue(TEXT("Native placement preserved"), Visual->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Canvas adds no gameplay collision"), Visual->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			TestEqual(TEXT("Canvas stops the camera"), Visual->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
			if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
			{
				Owner->Present(true);
				TestFalse(TEXT("Remastered hides native shell"), Source->IsVisible());
				ExpectCameraBodies(*this, *Actor);
				ExpectCameraBlocker(*this, *Actor);
				Owner->Present(false);
				TestTrue(TEXT("Classic restores native shell"), Source->IsVisible() && Source->GetStaticMesh() == Native);
				TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			}
			else { AddError(TEXT("Missing presentation owner")); }
		}
		World->DestroyWorld(false);
	}
	return true;
}
#endif
