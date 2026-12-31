#include "AcGharundimTerrace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcGharundimTerracePropComponent.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGharundimTerraceTest,
	"Mattekar.Rendering.GharundimTerrace.SavedBundleAndPresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGharundimTerraceTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Terrace routing is independent of town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcGharundimTerrace::ExteriorId).Contains(AcTownDecorationAssets::ESet::GharundimTerrace));
	for (const FSoftObjectPath& Path : AcGharundimTerrace::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
			TestTrue(TEXT("Two to four saved LODs"), Render->LODResources.Num() >= 2 && Render->LODResources.Num() <= 4);
			TestTrue(TEXT("Distant geometry reduces triangles"),
				Render->LODResources.Last().GetNumTriangles() * 2 <= Render->LODResources[0].GetNumTriangles());
			if (Mesh->GetName() == TEXT("SM_TerraceExterior"))
			{
				TestTrue(TEXT("Close exterior stays below 500k triangles"), Render->LODResources[0].GetNumTriangles() < 500000);
				TestEqual(TEXT("Distant exterior uses one section"), Render->LODResources.Last().Sections.Num(), 1);
			}
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				if (!TestNotNull(TEXT("Saved material dependency"), Slot.MaterialInterface.Get())) { return false; }
				TestTrue(TEXT("Material is a saved product asset"), Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
				if (Mesh->GetName().StartsWith(TEXT("SM_Door")))
				{
					float Fade = -1.0f;
					TestEqual(TEXT("Door preserves authored material during native fade"), Slot.MaterialInterface->GetBlendMode(), BLEND_Masked);
					TestTrue(TEXT("Door exposes the native dissolve parameter"), Slot.MaterialInterface->GetScalarParameterValue(TEXT("AcDissolve"), Fade));
					TestEqual(TEXT("Closed door starts solid"), Fade, 0.0f);
				}
			}
		}
	}
	TestTrue(TEXT("Complete family ready"), AcGharundimTerrace::IsReady());
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	AcGharundimTerrace::Attach(*Source, AcGharundimTerrace::ExteriorId);
	TestNull(TEXT("Incompatible shell stays native"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	UMaterialInterface* Original = Cube->GetMaterial(0);
	Native->GetStaticMaterials().Reset();
	for (uint32 Surface : {0x080001C9U, 0x08000372U, 0x080004BBU, 0x08000604U, 0x0800071EU,
		0x08000727U, 0x08000728U, 0x08000729U, 0x0800072AU, 0x0800072BU, 0x0800072CU, 0x0800072DU, 0x0800072FU})
	{
		Native->GetStaticMaterials().Add(FStaticMaterial(Original, FName(*FString::Printf(TEXT("surface_0x%08X"), Surface))));
	}
	const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
	Source->SetWorldTransform(Pose);
	AcGharundimTerrace::Attach(*Source, AcGharundimTerrace::ExteriorId + 1);
	TestNull(TEXT("Other identity is untouched"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	AcGharundimTerrace::Attach(*Source, AcGharundimTerrace::ExteriorId);
	AcGharundimTerrace::Attach(*Source, AcGharundimTerrace::ExteriorId);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Exterior owner"), Owner))
	{
		TestEqual(TEXT("One exterior after repeat attachment"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Saved shell follows translated, rotated and scaled native owner"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Native shell still owns geometry and collision"), Source->GetStaticMesh() == Native && Source->IsVisible());
		Owner->Present(false);
		for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot)
		{
			TestTrue(TEXT("Classic restores every native surface"), Source->GetMaterial(Slot) == Original);
		}
		TestFalse(TEXT("Classic hides added geometry"), Owner->Additions[0]->IsVisible());
		TestEqual(TEXT("Gameplay collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	AActor* BeamActor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Beam = NewObject<UStaticMeshComponent>(BeamActor);
	BeamActor->AddInstanceComponent(Beam);
	BeamActor->SetRootComponent(Beam);
	Beam->SetStaticMesh(Cube);
	Beam->RegisterComponent();
	Beam->SetWorldLocation(Pose.TransformPosition(FVector(-146.899, -589.33, 330.0)));
	UAcGharundimTerracePropComponent::Attach(*Beam, AcGharundimTerrace::VigaId);
	UAcGharundimTerracePropComponent* Prop = BeamActor->FindComponentByClass<UAcGharundimTerracePropComponent>();
	if (TestNotNull(TEXT("Scoped beam owner"), Prop))
	{
		TestEqual(TEXT("Beam matches the rotated and scaled building"), Prop->FindAnchor(), 1);
		Beam->AddWorldOffset(FVector(20, 0, 0));
		TestEqual(TEXT("Nearby unrelated beam is not claimed"), Prop->FindAnchor(), INDEX_NONE);
		Prop->bDoor = true;
		TestEqual(TEXT("Door identity binds away from the exterior anchors"), Prop->FindAnchor(), 0);
		Prop->SetDoorRendering(true);
		TestTrue(TEXT("Door source stays visible to animation"), Beam->IsVisible());
		TestFalse(TEXT("Replaced door source does not render"), Beam->bRenderInMainPass || Beam->bRenderInDepthPass);
		Prop->SetDoorRendering(false);
		TestTrue(TEXT("Classic restores door rendering"), Beam->bRenderInMainPass && Beam->bRenderInDepthPass);
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
