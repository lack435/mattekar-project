#include "AcGharundimTowerHouse.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimTowerHouseTest,
	"Mattekar.Rendering.GharundimTowerHouse.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimTowerHouseTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads at every placement"),
		AcTownDecorationAssets::RequiredSets(0xFFFF, AcGharundimTowerHouse::ExteriorId)
		.Contains(AcTownDecorationAssets::ESet::GharundimTowerHouse));
	TestTrue(TEXT("Cellar preloads its saved finishes"),
		AcTownDecorationAssets::RequiredSets(0xFFFF, 0x04F90005)
		.Contains(AcTownDecorationAssets::ESet::GharundimTowerHouse));
	TestFalse(TEXT("Adjacent room family stays untouched"), AcGharundimTowerHouse::IsRoom(0x04F90007));
	UStaticMesh* Exterior = nullptr;
	for (const FSoftObjectPath& Path : AcGharundimTowerHouse::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestTrue(TEXT("Saved finish uses public content"), Slot.MaterialInterface &&
					Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
			}
			if (Mesh->GetPathName().StartsWith(AcGharundimTowerHouse::AssetRoot))
			{
				Exterior = Mesh;
			}
		}
	}
	if (!TestNotNull(TEXT("Permanent exterior mesh"), Exterior))
	{
		return false;
	}
	const FStaticMeshRenderData* Render = Exterior->GetRenderData();
	if (!TestNotNull(TEXT("Saved render data"), Render) ||
		!TestTrue(TEXT("Three or four authored exterior LODs"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4))
	{
		return false;
	}
	const int32 NearTriangles = Render->LODResources[0].GetNumTriangles();
	TestTrue(TEXT("Near exterior stays below 250k triangles"), NearTriangles > 0 && NearTriangles < 250000);
	// The far level is LOD2 where LOD3 kept most of it (#4995): about 32% of near.
	TestTrue(TEXT("Far exterior is below one third of near"), Render->LODResources.Last().GetNumTriangles() < NearTriangles / 3);
	for (const FStaticMeshLODResources& Level : Render->LODResources)
	{
		int32 InvalidFrames = 0;
		const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
		for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
		{
			const FVector3f Tangent = Frames.VertexTangentX(Index);
			const FVector3f Normal = Frames.VertexTangentZ(Index);
			InvalidFrames += Tangent.ContainsNaN() || Normal.ContainsNaN() ||
				Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f ? 1 : 0;
		}
		TestEqual(TEXT("All saved tangent frames are valid"), InvalidFrames, 0);
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, -90, 0), FVector(7350, -6100, 1200));
	Source->SetWorldTransform(Pose);
	UMaterialInterface* Original = Source->GetMaterial(0);
	const TMap<FName, int32> Slots{{Source->GetMaterialSlotNames()[0], 0}};
	const TArray<uint32> Surfaces{0x0800037F};
	AcGharundimTowerHouse::AttachRoom(*Source, 0x04F80002, Slots, Surfaces);
	TestNull(TEXT("Other Arcanum rooms stay untouched"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UMaterialInterface* Saved = Exterior->GetMaterial(0);
	SetSavedMeshSlot(*Exterior, 0, nullptr);
	AcGharundimTowerHouse::AttachRoom(*Source, 0x04F90002, Slots, Surfaces);
	TestNull(TEXT("Incomplete saved bundle retains all native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	SetSavedMeshSlot(*Exterior, 0, Saved);
	AcGharundimTowerHouse::AttachRoom(*Source, 0x04F90002, Slots, Surfaces);
	AcGharundimTowerHouse::AttachRoom(*Source, 0x04F90002, Slots, Surfaces);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("Repeated room binding adds one reused frame"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Remastered selects the corrected ceiling"), Source->GetMaterial(0) != Original);
		if (!Owner->Additions.IsEmpty())
		{
			TestTrue(TEXT("Frame follows native room transform"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
			TestEqual(TEXT("Frame ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native visibility and material"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		TestEqual(TEXT("Native collision stays authoritative"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	else
	{
		AddError(TEXT("Saved tower-house room did not bind"));
	}
	World->DestroyWorld(false);
	return true;
}
#endif
