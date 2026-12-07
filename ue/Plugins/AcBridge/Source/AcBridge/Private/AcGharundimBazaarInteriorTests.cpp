#include "AcGharundimBazaarInterior.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcContainedWaterComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimBazaarInteriorTest,
	"Mattekar.Rendering.GharundimBazaar.InteriorSavedBundleAndContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimBazaarInteriorTest::RunTest(const FString& Parameters)
{
	const TArray<uint32> Surfaces = {0x0800071D, 0x08000720, 0x08000719, 0x080004BB};
	TestTrue(TEXT("Matching bazaar room is accepted"), AcGharundimBazaarInterior::Matches(0x03B10019, Surfaces));
	TestFalse(TEXT("Different tileset stays native"), AcGharundimBazaarInterior::Matches(0x03B10019, {0x08000144}));
	TestFalse(TEXT("Other building sharing a fountain stays native"), AcGharundimBazaarInterior::Matches(0x03480000, Surfaces));
	TestFalse(TEXT("Adjacent unsupported room stays native"), AcGharundimBazaarInterior::IsRoom(0x03B1001F));
	TestTrue(TEXT("Family preloads in any town"), AcTownDecorationAssets::RequiredSets(0xFFFF, 0x03B10019)
		.Contains(AcTownDecorationAssets::ESet::GharundimBazaarInterior));
	int32 TotalTriangles = 0;
	for (const FSoftObjectPath& Path : AcGharundimBazaarInterior::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestEqual(TEXT("Four distance LODs"), Render->LODResources.Num(), 4);
			TotalTriangles += Render->LODResources[0].GetNumTriangles();
			TestTrue(TEXT("Last LOD reduces substantial meshes"),
				Render->LODResources[0].GetNumTriangles() < 128 ||
				Render->LODResources.Last().GetNumTriangles()*3 < Render->LODResources[0].GetNumTriangles());
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestNotNull(TEXT("Saved material dependency"), Slot.MaterialInterface.Get());
			}
		}
	}
	TestTrue(TEXT("Reduced complete kit stays under one million triangles"), TotalTriangles < 1000000);
	for (const FSoftObjectPath& Path : UAcContainedWaterComponent::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0,90,0),FVector(7350,-6100,1200));
	Source->SetWorldTransform(Pose);
	AcGharundimBazaarInterior::AttachProp(*Source,0x03480000,0x0200027B,Surfaces);
	TestNull(TEXT("Unrelated fountain has no replacement owner"),Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimBazaarInterior::AttachProp(*Source,0x03B10019,0x0200027B,Surfaces);
	AcGharundimBazaarInterior::AttachProp(*Source,0x03B10019,0x0200027B,Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("Repeated binding adds one fountain"),Owner->Additions.Num(),1);
		// The basin's water is the contained-water kit's (#4180), attached to the drawn fountain.
		TInlineComponentArray<UAcContainedWaterComponent*> Waters(Actor);
		TestEqual(TEXT("The fountain holds one surface of the kit's water"),Waters.Num(),1);
		if (!Owner->Additions.IsEmpty() && !Waters.IsEmpty())
		{
			TestTrue(TEXT("The water stands in the drawn fountain"),Waters[0]->GetAttachParent()==Owner->Additions[0]);
		}
		Owner->Present(true);
		TestFalse(TEXT("Remastered replaces native visual"),Source->IsVisible());
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Native rotated placement retained"),Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Authored mesh ignores player collision"),Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn),ECR_Ignore);
			// The hidden native fountain stays the Lumen proxy; the drawn one adds nothing to Lumen (#4127).
			TestTrue(TEXT("Authored mesh adds no distance field or Lumen cards"),
				!Owner->Additions[0]->bAffectDistanceFieldLighting && !Owner->Additions[0]->bAffectDynamicIndirectLighting);
			TestTrue(TEXT("Hidden native fountain stays in Lumen"),Source->bAffectIndirectLightingWhileHidden);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native visual"),Source->IsVisible());
		TestTrue(TEXT("Native mesh retained"),Source->GetStaticMesh()==Native);
		TestEqual(TEXT("Native collision retained"),Source->GetCollisionEnabled(),ECollisionEnabled::QueryOnly);
	}
	else { AddError(TEXT("Matching fountain did not bind")); }
	World->DestroyWorld(false);
	return true;
}
#endif
