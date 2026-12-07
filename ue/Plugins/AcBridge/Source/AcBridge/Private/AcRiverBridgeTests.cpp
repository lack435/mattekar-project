#include "AcRiverBridge.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRiverBridgeTest, "Mattekar.Rendering.RiverBridge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static double BridgeSurfaceArea(const FStaticMeshLODResources& Level, int32 MaterialIndex)
{
	double Area = 0.;
	for (const FStaticMeshSection& Section : Level.Sections)
	{
		if (Section.MaterialIndex != MaterialIndex) { continue; }
		for (uint32 Triangle = 0; Triangle < Section.NumTriangles; ++Triangle)
		{
			const uint32 Start = Section.FirstIndex + Triangle * 3;
			const FVector3f First = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start));
			const FVector3f Second = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 1));
			const FVector3f Third = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Level.IndexBuffer.GetIndex(Start + 2));
			Area += FVector3f::CrossProduct(Second - First, Third - First).Size() * .5;
		}
	}
	return Area;
}

bool FAcRiverBridgeTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Exact identity admits bridge away from the review location"),
		AcTownDecorationAssets::RequiredSets(0xE43D, 0x01000D72).Contains(ESet::RiverBridge));
	TestFalse(TEXT("Bridge does not preload unrelated forts"),
		AcTownDecorationAssets::RequiredSets(0xC88C, 0x01000D72).Contains(ESet::SharedFortifications));
	TestFalse(TEXT("Neighbour identity stays native"), AcRiverBridge::IsSupported(0x01000D73));
	const TArray<FSoftObjectPath> Paths = AcRiverBridge::AssetPaths();
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Bridge async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(30.0f);
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : Paths)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!TestNotNull(TEXT("Saved bridge section"), Mesh)) { return false; }
		Meshes.Add(Mesh);
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Bridge render data"), Render)) { return false; }
		if (!TestEqual(TEXT("Four bridge distance levels"), Render->LODResources.Num(), 4)) { return false; }
		TestTrue(TEXT("Distance reduces bridge geometry"),
			Render->LODResources.Last().GetNumTriangles() <= Render->LODResources[0].GetNumTriangles() * .55);
		TestTrue(TEXT("Camera body follows authored openings"), Mesh->GetBodySetup() &&
			Mesh->GetBodySetup()->CollisionTraceFlag == CTF_UseComplexAsSimple);
		for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
		{
			const UMaterialInterface* Material = Mesh->GetStaticMaterials()[Slot].MaterialInterface;
			if (!TestNotNull(TEXT("Saved finish"), Material)) { return false; }
			TestTrue(TEXT("No transient preview finish ships"), Material->GetPackage()->GetName().StartsWith(TEXT("/Game/Mattekar/")));
			const double Area = BridgeSurfaceArea(Render->LODResources[0], Slot);
			for (int32 Level = 1; Level < Render->LODResources.Num(); ++Level)
			{
				const double Retained = BridgeSurfaceArea(Render->LODResources[Level], Slot) / FMath::Max(Area, 1.);
				TestTrue(FString::Printf(TEXT("%s slot %d LOD%d retains coverage %.3f"),
					*Mesh->GetName(), Slot, Level, Retained), Retained > .85);
			}
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Bridge test world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(Original);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->RegisterComponent();
	Source->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector(7200, -3800, 2200)));
	UMaterialInterface* Finish = Meshes.Last()->GetStaticMaterials()[0].MaterialInterface;
	Meshes.Last()->GetStaticMaterials()[0].MaterialInterface = nullptr;
	AcRiverBridge::Attach(*Source, 0x01000D72);
	TestNull(TEXT("Incomplete span retains native presentation"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	Meshes.Last()->GetStaticMaterials()[0].MaterialInterface = Finish;
	AcRiverBridge::Attach(*Source, 0x01000D72);
	AcRiverBridge::Attach(*Source, 0x01000D72);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TestEqual(TEXT("One addition after repeated attach"), Owner->Additions.Num(), 1);
		Owner->UpdateAdditions(true);
		UStaticMeshComponent* Shell = Owner->Additions[0];
		TestTrue(TEXT("Original placement retained"), Shell->GetComponentTransform().Equals(Source->GetComponentTransform()));
		TestEqual(TEXT("Camera query enabled"), Shell->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Authored bridge blocks only camera queries"), Shell->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		TestEqual(TEXT("Player ignores authored geometry"), Shell->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		TestTrue(TEXT("Native collision mesh retained"), Source->GetStaticMesh() == Original);
		Owner->Present(true);
		ExpectCameraBodies(*this, *Actor);
		Owner->UpdateAdditions(false);
		TestFalse(TEXT("Classic hides authored bridge"), Shell->IsVisible());
		TestEqual(TEXT("Classic disables authored collision"), Shell->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		Owner->DestroyComponent();
		TestFalse(TEXT("Stream-out retires authored bridge"), Shell->IsRegistered());
	}
	else { AddError(TEXT("Bridge did not attach")); }
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
