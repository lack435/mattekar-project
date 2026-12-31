#include "AcShoSmith.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmithPropComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "AcSavedMeshSlotTestHelpers.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoSmithTest,
	"Mattekar.Rendering.ShoSmith.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoSmithTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Exterior preloads independent of town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, AcShoSmith::ExteriorId).Contains(AcTownDecorationAssets::ESet::ShoSmith));
	TestFalse(TEXT("Interior has a separate load set"), AcTownDecorationAssets::RequiredSets(
		0xDA55, 0x03620000).Contains(AcTownDecorationAssets::ESet::ShoSmith));
	TestTrue(TEXT("Shared rooms preload independent of town"), AcTownDecorationAssets::RequiredSets(
		0xFFFF, 0x03620000).Contains(AcTownDecorationAssets::ESet::ShoSmithInterior));
	TestFalse(TEXT("Adjacent room family stays native"), AcShoSmith::IsRoom(0x03620019));
	TestTrue(TEXT("Sliding leaf has independent asset routing"), AcShoSmith::IsDoor(0x02000310) &&
		AcShoSmith::DoorAsset(0x02000310) != AcShoSmith::DoorAsset(0x02000312));
	TestTrue(TEXT("Both native hinges use the fitted leaf"), AcShoSmith::IsDoor(0x02000312) && AcShoSmith::IsDoor(0x02000313));
	TestFalse(TEXT("Adjacent setup stays native"), AcShoSmith::IsDoor(0x02000314));
	UStaticMesh* Exterior = nullptr;
	for (const FSoftObjectPath& Path : AcShoSmith::AssetPaths())
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) || !TestTrue(TEXT("Three or four authored LODs"), Render->LODResources.Num() >= 3 && Render->LODResources.Num() <= 4))
			{
				return false;
			}
			TestTrue(TEXT("Distant mesh reduces triangles"), Render->LODResources.Last().GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
			for (const FStaticMeshLODResources& Level : Render->LODResources)
			{
				int32 InvalidFrames = 0;
				const FStaticMeshVertexBuffer& Frames = Level.VertexBuffers.StaticMeshVertexBuffer;
				for (uint32 Index = 0; Index < Frames.GetNumVertices(); ++Index)
				{
					const FVector3f Tangent = Frames.VertexTangentX(Index);
					const FVector3f Normal = Frames.VertexTangentZ(Index);
					if (Tangent.ContainsNaN() || Normal.ContainsNaN() || Tangent.SizeSquared() < .5f || Normal.SizeSquared() < .5f)
					{
						if (InvalidFrames < 3)
						{
							AddInfo(FString::Printf(TEXT("%s invalid frame at %s: tangent %s, normal %s"), *Mesh->GetName(),
								*Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Index).ToString(), *Tangent.ToString(), *Normal.ToString()));
						}
						++InvalidFrames;
					}
				}
				TestEqual(TEXT("Saved tangent frames are valid"), InvalidFrames, 0);
			}
			for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
			{
				TestTrue(TEXT("All finishes saved in public content"), Slot.MaterialInterface && Slot.MaterialInterface->GetPathName().StartsWith(TEXT("/Game/Mattekar/")));
			}
			if (Mesh->GetName() == TEXT("SM_exterior"))
			{
				Exterior = Mesh;
				TestTrue(TEXT("Close exterior below 300k triangles"), Render->LODResources[0].GetNumTriangles() < 300000);
				TestTrue(TEXT("Far exterior below one third of near"), Render->LODResources.Last().GetNumTriangles() * 3 < Render->LODResources[0].GetNumTriangles());
				TestEqual(TEXT("Exterior has seven finish sections"), Render->LODResources[0].Sections.Num(), 7);
			}
			else
			{
				TestTrue(TEXT("Door leaf below 6k triangles"), Render->LODResources[0].GetNumTriangles() < 6000);
				for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
				{
					float Fade = -1.0f;
					TestTrue(TEXT("Door follows native dissolve"), Slot.MaterialInterface->GetScalarParameterValue(TEXT("AcDissolve"), Fade));
					TestEqual(TEXT("Door begins solid"), Fade, 0.0f);
				}
			}
		}
	}
	if (!TestNotNull(TEXT("Saved exterior"), Exterior))
	{
		return false;
	}
	FAcScenePlacement Placement{};
	Placement.ModelId = AcShoSmith::ExteriorId;
	Placement.AcPos = FVector(36.12, 108, 20);
	Placement.AcRot = FQuat(FVector::UpVector, .7);
	Placement.Scale = 1.2f;
	FAcScenePlacement Corner{};
	Corner.ModelId = AcShoSmith::CornerId;
	Corner.AcPos = Placement.AcPos + Placement.AcRot.RotateVector(FVector(-11.5, 11.5, 5.4) * Placement.Scale);
	TestTrue(TEXT("Corner selector follows rotated and scaled copy"), AcShoSmith::IsSmithCorner(Corner, {Placement}));
	Corner.AcPos.Z += .1;
	TestFalse(TEXT("Nearby corner is not claimed"), AcShoSmith::IsSmithCorner(Corner, {Placement}));
	Placement.ModelId++;
	TestFalse(TEXT("Another Sho building is not claimed"), AcShoSmith::IsSmithCorner(Corner, {Placement}));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
	UMaterialInterface* Original = Cube->GetMaterial(0);
	Native->GetStaticMaterials().Reset();
	for (const uint32 Surface : {0x080001C5u, 0x080001C7u, 0x08000762u, 0x08000767u, 0x0800083Fu,
		0x08000841u, 0x08000842u, 0x08000843u, 0x08000849u, 0x08000B6Eu})
	{
		Native->GetStaticMaterials().Add(FStaticMaterial(Original, FName(*FString::Printf(TEXT("surface_0x%08X"), Surface))));
	}
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 37, 0), FVector(7100, -6500, 1500), FVector(1.2));
	Source->SetWorldTransform(Pose);
	UMaterialInterface* Saved = Exterior->GetMaterial(0);
	SetSavedMeshSlot(*Exterior, 0, nullptr);
	AcShoSmith::AttachExterior(*Source, AcShoSmith::ExteriorId);
	TestNull(TEXT("Incomplete bundle retains native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	SetSavedMeshSlot(*Exterior, 0, Saved);
	AcShoSmith::AttachExterior(*Source, AcShoSmith::ExteriorId);
	AcShoSmith::AttachExterior(*Source, AcShoSmith::ExteriorId);
	UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (TestNotNull(TEXT("Saved exterior owner"), Owner))
	{
		TestEqual(TEXT("Repeated attachment adds one mesh"), Owner->Additions.Num(), 1);
		Owner->Present(true);
		TestTrue(TEXT("Saved mesh follows native transform"), Owner->Additions[0]->GetComponentTransform().Equals(Pose));
		TestTrue(TEXT("Shared terrace slots retained"), Source->GetMaterial(0) == Original && Source->GetMaterial(1) == Original);
		TestTrue(TEXT("Authored wall replaces native paint"), Source->GetMaterial(5) != Original);
		TestEqual(TEXT("Added mesh ignores pawn collision"), Owner->Additions[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		Owner->Present(false);
		for (int32 Index = 0; Index < Source->GetNumMaterials(); ++Index)
		{
			TestTrue(TEXT("Classic restores every original slot"), Source->GetMaterial(Index) == Original);
		}
		TestFalse(TEXT("Classic hides authored exterior"), Owner->Additions[0]->IsVisible());
		TestTrue(TEXT("Native geometry and collision retained"), Source->GetStaticMesh() == Native && Source->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
	}
	// Exercise the complete native-slot replacement on a saved interior room.
	UStaticMesh* Room = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/SmithInterior/SM_room_03620007.SM_room_03620007"));
	if (TestNotNull(TEXT("Saved decorated basement room"), Room))
	{
		AActor* RoomActor = World->SpawnActor<AActor>();
		UStaticMeshComponent* RoomSource = NewObject<UStaticMeshComponent>(RoomActor);
		RoomActor->AddInstanceComponent(RoomSource);
		RoomActor->SetRootComponent(RoomSource);
		RoomSource->SetStaticMesh(Native);
		RoomSource->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		RoomSource->RegisterComponent();
		RoomSource->SetWorldTransform(Pose);
		UMaterialInterface* Finish = Room->GetMaterial(0);
		SetSavedMeshSlot(*Room, 0, nullptr);
		AcShoSmith::AttachRoom(*RoomSource, 0x03620007);
		TestNull(TEXT("Incomplete room keeps all native slots"), RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>());
		SetSavedMeshSlot(*Room, 0, Finish);
		AcShoSmith::AttachRoom(*RoomSource, 0x03620007);
		AcShoSmith::AttachRoom(*RoomSource, 0x03620007);
		UAcHoltburgPresentationComponent* RoomOwner = RoomActor->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("One room presentation owner"), RoomOwner))
		{
			TestEqual(TEXT("One consolidated room addition"), RoomOwner->Additions.Num(), 1);
			RoomOwner->Present(true);
			TestTrue(TEXT("Room inherits native placement"), RoomOwner->Additions[0]->GetComponentTransform().Equals(Pose));
			for (int32 Slot = 0; Slot < RoomSource->GetNumMaterials(); ++Slot)
			{
				TestTrue(TEXT("All native paint is suppressed"), RoomSource->GetMaterial(Slot) != Original);
			}
			RoomOwner->Present(false);
			for (int32 Slot = 0; Slot < RoomSource->GetNumMaterials(); ++Slot)
			{
				TestTrue(TEXT("Classic restores each room surface"), RoomSource->GetMaterial(Slot) == Original);
			}
			TestFalse(TEXT("Classic hides the consolidated room"), RoomOwner->Additions[0]->IsVisible());
			TestEqual(TEXT("Native room collision is retained"), RoomSource->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
