#include "AcShoWallScrolls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRuntimeContentCacheDomain.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoWallScrollPaintingTest,
	"Mattekar.Rendering.ShoWallScrolls.NativePainting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoWallScrollPaintingTest::RunTest(const FString& Parameters)
{
	UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/WallScrolls/M_WallScroll.M_WallScroll"));
	if (!TestNotNull(TEXT("Saved scroll master"), Master))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	UStaticMesh* Mesh = NewObject<UStaticMesh>();
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Master, TEXT("unrelated")));
	Mesh->GetStaticMaterials().Add(FStaticMaterial(Master, TEXT("native_painting_0x08000228")));
	Source->SetStaticMesh(Mesh);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	UTexture2D* Painting = UTexture2D::CreateTransient(4, 4);
	for (uint32 Identity : {0x01000EB9u, 0x01000EB8u, 0x02000E88u})
	{
		TestTrue(TEXT("Willow aliases bind the retained painting"), AcShoWallScrolls::Bind(*Source, Identity, *Painting));
	}
	UMaterialInterface* Bound = Source->GetMaterial(1);
	if (!TestNotNull(TEXT("Bound painting material"), Bound))
	{
		World->DestroyWorld(false);
		return false;
	}
	UTexture* Actual = nullptr;
	Bound->GetTextureParameterValue(TEXT("Painting"), Actual);
	TestTrue(TEXT("Exact native texture object"), Actual == Painting);
	TestTrue(TEXT("Unrelated slot unchanged"), Source->GetMaterial(0) == Master);
	AcShoWallScrolls::Bind(*Source, 0x01000EB9u, *Painting);
	TestTrue(TEXT("Repeated attach reuses the MID"), Source->GetMaterial(1) == Bound);
	TestTrue(TEXT("Wrong painting identity cannot overwrite it"), !AcShoWallScrolls::Bind(*Source, 0x01000E9Fu, *Painting));
	TestEqual(TEXT("Collision untouched"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	Mesh->GetStaticMaterials()[1].MaterialSlotName = TEXT("surface_0x08000228");
	Source->EmptyOverrideMaterials();
	TestFalse(TEXT("Classic source keeps its own surface"), AcShoWallScrolls::Bind(*Source, 0x01000EB9u, *Painting));
	TestTrue(TEXT("Classic material remains intact"), Source->GetMaterial(1) == Master);
	UAcRuntimeContentCacheDomain* Empty = NewObject<UAcRuntimeContentCacheDomain>();
	TestNull(TEXT("Missing native corpus cannot supply a substitute painting"), AcShoWallScrolls::FindPainting(0x01000EB9u, *Empty));
	TestEqual(TEXT("Falling Leaves alias identity"), AcShoWallScrolls::PaintingSurface(0x02000E87u), 0x08000223u);
	TestEqual(TEXT("Unknown identity remains native"), AcShoWallScrolls::PaintingSurface(0x02000293u), 0u);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
