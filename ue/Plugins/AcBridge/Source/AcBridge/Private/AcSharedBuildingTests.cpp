#include "AcHoltburgSurrounds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgInteriors.h"
#include "AcHoltburgDoorComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcTownDecorationLoadTestHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSharedBuildingTest,
	"Mattekar.Rendering.SharedBuildings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSharedBuildingTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("South Holtburg tailor requests the same bundle as other towns"),
		AcTownDecorationAssets::RequiredSets(0xA9B3, 0x01000827).Contains(ESet::SharedBuildings));
	TestTrue(TEXT("Tailor room independently prepares its framing"),
		AcTownDecorationAssets::RequiredSets(0xAEAD, 0x02F90007).Contains(ESet::SharedBuildings));
	TestFalse(TEXT("Unrelated room does not acquire town assets"),
		AcTownDecorationAssets::RequiredSets(0xAEAD, 0x02FC0007).Contains(ESet::SharedBuildings));
	TestFalse(TEXT("Unknown shape in a known family is excluded"), AcHoltburgInteriors::IsSharedRoom(0x02F90011));
	TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(ESet::SharedBuildings);
	Paths.Append(AcTownDecorationAssets::Paths(ESet::Mage));
	const TSharedPtr<FStreamableHandle> Prepared = LoadTownDecorationForTest(*this,
		Paths, TEXT("Shared building assets"));
	if (!Prepared) { return false; }
	for (const FSoftObjectPath& Path : Paths)
	{
		TestNotNull(*Path.ToString(), Path.ResolveObject());
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	for (uint32 Model : {0x01000827u, 0x01000C1Eu, 0x01000830u, 0x0100082Eu, 0x01000828u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Original = NewObject<UStaticMesh>(Source);
		for (int32 Slot = 0; Slot < 20; ++Slot)
		{
			Original->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface)));
		}
		Source->SetStaticMesh(Original);
		Source->SetWorldTransform(FTransform(FRotator(0, 121, 0), FVector(3000, -6000, 900)));
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		const FTransform Transform = Source->GetComponentTransform();
		for (int32 Repeat = 0; Repeat < 2; ++Repeat) { UAcHoltburgSurrounds::Attach(*Source, Model); }
		TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
		const bool bSupported = Model != 0x01000828;
		TestEqual(TEXT("Only the exact prefab receives a native owner"),
			Actor->FindComponentByClass<UAcHoltburgPresentationComponent>() != nullptr, bSupported);
		TSet<UStaticMesh*> Seen;
		bool bFittedFrame = false;
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			UStaticMesh* Mesh = Part->GetStaticMesh();
			TestFalse(TEXT("Repeated attachment does not duplicate a mesh"), Seen.Contains(Mesh));
			Seen.Add(Mesh);
			const TCHAR* FrameName = Model == 0x0100082E ? TEXT("SM_Surround_east") : Model == 0x01000830 ? TEXT("SM_Surround_cottage") :
				Model == 0x01000827 ? TEXT("SM_TailorExterior") : TEXT("SM_SmithExterior");
			bFittedFrame |= Mesh->GetFName() == FName(FrameName);
			TestTrue(TEXT("Every addition uses this placement's pose"), Part->GetComponentTransform().Equals(Transform));
			TestEqual(TEXT("Source owns gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (TestNotNull(TEXT("Saved rendering data"), Render))
			{
				TestTrue(TEXT("Saved LODs retained"), Render->LODResources.Num() >= 1 && Render->LODResources.Num() <= 4);
				if (Render->LODResources.Num() > 1)
				{
					TestTrue(TEXT("Distance geometry reduces"), Render->LODResources.Last().GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
				}
			}
		}
		TestEqual(TEXT("Complete fitted frame follows the prefab"), bFittedFrame, bSupported);
		TestTrue(TEXT("Native source mesh and transform retained"), Source->GetStaticMesh() == Original && Source->GetComponentTransform().Equals(Transform));
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			Owner->Present(true);
			ExpectCameraBodies(*this, *Actor);
		}
	}
	AActor* Door = World->SpawnActor<AActor>();
	for (uint32 Shape : {0x02FB0002u, 0x02FB0005u, 0x02FB0006u, 0x02FA0000u, 0x02FA0002u, 0x02FA0003u})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Original = NewObject<UStaticMesh>(Source);
		const FName StoneSlot(TEXT("surface_0x08000371"));
		Original->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), StoneSlot));
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		const TMap<FName, int32> Slots{{StoneSlot, 0}};
		const TArray<uint32> Surfaces{0x08000371u};
		AcHoltburgInteriors::AttachCell(*Source, Shape, Slots, Surfaces);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Doorway stone uses its presentation owner"), Owner))
		{
			Owner->Present(true);
			UMaterialInterface* Bound = Source->GetMaterial(0);
			const TCHAR* Expected = Shape == 0x02FB0002 || Shape == 0x02FA0000 ? TEXT("M_Surface_1") :
				(Shape >> 16) == 0x02FA ? TEXT("M_MageDoorStone") : TEXT("M_FletcherDoorStone");
			TestTrue(TEXT("Only doorway cells bind the bounded head finish"), Bound && Bound->GetMaterial()->GetFName() == FName(Expected));
		}
		TestTrue(TEXT("Doorway finish retains original geometry"), Source->GetStaticMesh() == Original);
		TestEqual(TEXT("Doorway finish retains native collision"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	// The mage building's front braces, at Holtburg's yaw: only the one by the door is the door brace (#7845).
	FAcScenePlacement Mage;
	Mage.ModelId = 0x0100082E;
	Mage.AcPos = FVector(154.057, 132.7, 66.0);
	Mage.AcRot = FQuat(0, 0, 0.381878, -0.924213);
	const TArray<FAcScenePlacement> Placements{Mage};
	for (const FVector& Along : {FVector(-2.0, -4.93, 1.99), FVector(1.99, -4.93, 1.99)})
	{
		FAcScenePlacement Brace;
		Brace.ModelId = 0x01000AEF;
		Brace.AcPos = Mage.AcPos + Mage.AcRot.RotateVector(Along);
		TestEqual(TEXT("The door brace is found by its place at the mage building"),
			AcHoltburgInteriors::IsMageDoorBrace(Brace, Placements), Along.X == -2.0);
		Brace.AcPos += FVector(500, 0, 0);
		TestFalse(TEXT("A brace away from any mage building is not the door brace"),
			AcHoltburgInteriors::IsMageDoorBrace(Brace, Placements));
	}
	for (const bool bDoorBrace : {true, false})
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		UStaticMesh* Original = NewObject<UStaticMesh>(Source);
		Original->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), TEXT("surface_0x080002D2")));
		Source->SetStaticMesh(Original);
		if (bDoorBrace) { Source->ComponentTags.Add(AcHoltburgInteriors::MageDoorBraceTag); }
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		AcHoltburgInteriors::AttachStructure(*Source, 0x01000AEF);
		UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Brace has its native presentation owner"), Owner))
		{
			Owner->Present(true);
			const FName Expected(bDoorBrace ? TEXT("M_MageDoorBrace") : TEXT("M_KneeBrace"));
			TestEqual(TEXT("Only the front-door placement is shaved"), Source->GetMaterial(0)->GetMaterial()->GetFName(), Expected);
		}
		TestTrue(TEXT("Brace retains the native mesh"), Source->GetStaticMesh() == Original);
		TestEqual(TEXT("Brace retains native collision"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
	}
	UAcHoltburgDoorComponent::AttachIfSupported(*Door, 0x020019FE);
	TestNull(TEXT("Other door designs retain their own presentation"), Door->FindComponentByClass<UAcHoltburgDoorComponent>());
	for (int32 Repeat = 0; Repeat < 2; ++Repeat) { UAcHoltburgDoorComponent::AttachIfSupported(*Door, 0x020019FF); }
	TInlineComponentArray<UAcHoltburgDoorComponent*> DoorOwners(Door);
	TestEqual(TEXT("Shared animated door attaches once outside the pilot"), DoorOwners.Num(), 1);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
