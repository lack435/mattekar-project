#include "AcHoltburgPresentationComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcRemasterSourceMaterials.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationSurfaceSlotTest,
	"Mattekar.Rendering.PresentationSurfaceCoversEveryPartSlot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A native rig gives each part its own slot of a shared textured surface (#5752), so a double door's
// two leaves carry two slots of one name. A finish or mask chosen by that name must cover both (#7405).
bool FAcPresentationSurfaceSlotTest::RunTest(const FString& Parameters)
{
	UMaterialInterface* Mask = Cast<UMaterialInterface>(
		FSoftObjectPath(TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden.M_Hidden")).TryLoad());
	if (!TestNotNull(TEXT("saved mask material"), Mask))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Original = NewObject<UStaticMesh>(Source);
	UMaterialInterface* Native = UMaterial::GetDefaultMaterial(MD_Surface);
	const FName Leaf(TEXT("surface_0x0800010B"));
	const FName Arch(TEXT("surface_0x08000CEF"));
	for (const FName Name : {Leaf, Arch, Leaf})
	{
		Original->GetStaticMaterials().Add(FStaticMaterial(Native, Name));
	}
	Source->SetStaticMesh(Original);
	Source->RegisterComponent();

	TArray<int32> Visited;
	AcRemasterSourceMaterials::VisitNamed(*Source, Leaf, [&Visited](int32 Slot) { Visited.Add(Slot); });
	TestEqual(TEXT("every part's slot of the surface is visited"), Visited, TArray<int32>({0, 2}));

	UAcHoltburgPresentationComponent::AddSurface(*Source, Source->GetMaterialIndex(Leaf), Mask);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("surface owner"), Owner))
	{
		Owner->Present(true);
		for (const int32 Slot : {0, 2})
		{
			UMaterialInterface* Bound = Source->GetMaterial(Slot);
			TestTrue(*FString::Printf(TEXT("leaf slot %d takes the finish"), Slot),
				Bound && Bound->GetBaseMaterial() == Mask->GetBaseMaterial());
		}
		TestTrue(TEXT("another surface keeps its native material"), Source->GetMaterial(1) == Native);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores the second leaf too"), Source->GetMaterial(2) == Native);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
