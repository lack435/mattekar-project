#include "AcGharundimCave.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcDungeonAmbientChannels.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimCaveTest,
	"Mattekar.Rendering.GharundimCave.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimCaveTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("Adjacent room remains native"), AcGharundimCave::IsSupported(0x03F20005));
	TestFalse(TEXT("Other boulder remains native"), AcGharundimCave::IsSupported(0x020005CA));
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AcGharundimCave::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			Meshes.Add(Mesh);
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestEqual(TEXT("Three authored LODs"), Render->LODResources.Num(), 3);
			if (Render->LODResources.Num() != 3) { return false; }
			TestTrue(TEXT("Near mesh is below 50k triangles"), Render->LODResources[0].GetNumTriangles() < 50000);
			TestTrue(TEXT("Distance LOD reduces geometry"), Render->LODResources[2].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				TestEqual(TEXT("Single finish draw per LOD"), Level.Sections.Num(), 1);
			}
			TestNotNull(TEXT("Saved finish"), Mesh->GetMaterial(0));
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	for (uint32 Identity : {AcGharundimCave::ExteriorId, AcGharundimCave::BoulderId,
		0x03F20000u, 0x03F20001u, 0x03F20002u, 0x03F20003u, 0x03F20004u})
	{
		TestTrue(TEXT("Every global owner preloads kit"), AcTownDecorationAssets::RequiredSets(0xFFFF, Identity)
			.Contains(AcTownDecorationAssets::ESet::GharundimCave));
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Native);
		if (Identity == AcGharundimCave::BoulderId)
		{
			Source->ComponentTags.Add(AcDungeonAmbientChannels::DungeonCellTag);
		}
		else if (AcGharundimCave::IsRoom(Identity))
		{
			Source->ComponentTags.Add(AcDungeonAmbientChannels::DungeonShellTag);
		}
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const FTransform Pose(FRotator(0, 37, 0), FVector(7350, -6100, 1200));
		Source->SetWorldTransform(Pose);
		UMaterialInterface* Original = Source->GetMaterial(0);
		UMaterialInterface* Finish = Meshes[0]->GetStaticMaterials()[0].MaterialInterface;
		Meshes[0]->GetStaticMaterials()[0].MaterialInterface = nullptr;
		TestFalse(TEXT("Incomplete kit keeps native presentation"), AcGharundimCave::Attach(*Source, Identity));
		TestTrue(TEXT("Failed bind retains native visibility and finish"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		Meshes[0]->GetStaticMaterials()[0].MaterialInterface = Finish;
		TestTrue(TEXT("Complete kit binds"), AcGharundimCave::Attach(*Source, Identity));
		TestFalse(TEXT("Repeated attach is idempotent"), AcGharundimCave::Attach(*Source, Identity));
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			Owner->Present(true);
			TestEqual(TEXT("Room stays visible for native fixtures"), Source->IsVisible(), AcGharundimCave::IsRoom(Identity));
			TArray<UStaticMeshComponent*> Components;
			Actor->GetComponents(Components);
			if (Identity == AcGharundimCave::BoulderId)
			{
				TestEqual(TEXT("One boulder replacement beside its hidden source"), Components.Num(), 2);
			}
			for (UStaticMeshComponent* Visual : Components)
			{
				if (Visual == Source) { continue; }
				TestTrue(TEXT("Remastered draws the cave addition"), Visual->IsVisible());
				const AcDungeonAmbientChannels::EReceiver Expected = Identity == AcGharundimCave::BoulderId
					? AcDungeonAmbientChannels::EReceiver::Prop : AcDungeonAmbientChannels::EReceiver::Architecture;
				TestEqual(TEXT("Only the dungeon boulder takes prop ambient"),
					AcDungeonAmbientChannels::ReceiverFor(GetLightingChannelMaskForStruct(Visual->LightingChannels)), Expected);
				TestTrue(TEXT("Native placement frame retained"), Visual->GetComponentTransform().Equals(Pose));
				TestEqual(TEXT("Authored rock adds no gameplay collision"), Visual->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
				// A replaced exterior or boulder stops the camera itself; a room's dressing leaves it to the shell.
				TestEqual(TEXT("Only replaced rock stops the camera"), Visual->GetCollisionEnabled(),
					AcGharundimCave::IsRoom(Identity) ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
			}
			ExpectCameraBodies(*this, *Actor);
			ExpectCameraBlocker(*this, *Actor);
			Owner->Present(false);
			TestTrue(TEXT("Classic restores native mesh and material"), Source->IsVisible() &&
				Source->GetStaticMesh() == Native && Source->GetMaterial(0) == Original);
			TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
			TestTrue(TEXT("Native transform retained"), Source->GetComponentTransform().Equals(Pose));
		}
		else { AddError(TEXT("Missing presentation owner")); }
	}
	World->DestroyWorld(false);
	return true;
}
#endif
