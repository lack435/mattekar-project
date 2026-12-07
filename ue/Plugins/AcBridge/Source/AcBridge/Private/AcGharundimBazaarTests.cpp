#include "AcGharundimBazaar.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimBazaarTest,
	"Mattekar.Rendering.GharundimBazaar.SavedBundleAndPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimBazaarTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Adjacent native identity stays unchanged"), AcGharundimBazaar::IsSupported(0x02000372));
	TestTrue(TEXT("Reuse is independent of the Yaraq landblock"),
		AcTownDecorationAssets::RequiredSets(0xFFFF, AcGharundimBazaar::ExteriorId).Contains(AcTownDecorationAssets::ESet::GharundimBazaar));
	for (const FSoftObjectPath& Path : AcGharundimBazaar::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved mesh render data"), Render)) { return false; }
			TestTrue(TEXT("Two or three close LODs and the baked distant LOD"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4);
			TestEqual(TEXT("Distant ornament uses one material section"), Render->LODResources.Last().Sections.Num(), 1);
			TestTrue(TEXT("Distant geometry meaningfully reduces cost"),
				Render->LODResources.Last().GetNumTriangles()*2 < Render->LODResources[0].GetNumTriangles());
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestNotNull(TEXT("Saved finish dependency"), Slot.MaterialInterface.Get());
			}
		}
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
	// A source without the required exterior slots must stay native. Use the
	// transient fixture rather than mutating a saved asset to force the fallback.
	AcGharundimBazaar::Attach(*Source,AcGharundimBazaar::ExteriorId);
	TestNull(TEXT("Incompatible shell does not claim the native source"),Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Fallback source remains visible"),Source->IsVisible());
	AcGharundimBazaar::Attach(*Source,0x0200036F);
	AcGharundimBazaar::Attach(*Source,0x0200036F);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Arcade presentation owner"),Owner))
	{
		TestEqual(TEXT("Repeated attachment creates one bay"),Owner->Additions.Num(),1);
		Owner->Present(true);
		TestFalse(TEXT("Remastered hides the replaced bay"),Source->IsVisible());
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Mirrored side uses the native quarter-turn"),Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestTrue(TEXT("Remastered draws its authored bay"),Owner->Additions[0]->IsVisible());
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the native bay"),Source->IsVisible());
		TestTrue(TEXT("Original native mesh retained"),Source->GetStaticMesh() == Native);
		TestEqual(TEXT("Native gameplay collision retained"),Source->GetCollisionEnabled(),ECollisionEnabled::QueryOnly);
	}
	World->DestroyWorld(false);
	return true;
}
#endif
