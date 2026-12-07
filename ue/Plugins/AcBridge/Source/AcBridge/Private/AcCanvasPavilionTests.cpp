#include "AcCanvasPavilion.h"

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
#include "Misc/AutomationTest.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCanvasPavilionTest, "Mattekar.Rendering.CanvasPavilion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCanvasPavilionTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Remote exterior admits the shared kit"),
		AcTownDecorationAssets::RequiredSets(0xE43D, AcCanvasPavilion::ExteriorId).Contains(ESet::CanvasPavilion));
	TestTrue(TEXT("Room independently admits the shared kit"),
		AcTownDecorationAssets::RequiredSets(0xC88C, AcCanvasPavilion::RoomId).Contains(ESet::CanvasPavilion));
	TestFalse(TEXT("Adjacent room identity stays native"),
		AcTownDecorationAssets::RequiredSets(0xC88C, AcCanvasPavilion::RoomId + 1).Contains(ESet::CanvasPavilion));
	TestTrue(TEXT("Wedding room admits its own complete kit"),
		AcTownDecorationAssets::RequiredSets(0x49B8, AcCanvasPavilion::WeddingLeftId).Contains(ESet::WeddingPavilion));
	TestFalse(TEXT("Wedding room does not load the merchant kit"),
		AcTownDecorationAssets::RequiredSets(0x49B8, AcCanvasPavilion::WeddingLeftId).Contains(ESet::CanvasPavilion));
	TestFalse(TEXT("Adjacent wedding shape stays native"), AcCanvasPavilion::IsSupported(AcCanvasPavilion::WeddingEntryId + 1));
	TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(ESet::CanvasPavilion);
	Paths.Append(AcTownDecorationAssets::Paths(ESet::WeddingPavilion));
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Pavilion async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	UStaticMesh* Interior = nullptr;
	UStaticMesh* WeddingLeft = nullptr;
	for (const FSoftObjectPath& Path : Paths)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!TestNotNull(TEXT("Prepared mesh"), Mesh)) { return false; }
		if (Mesh->GetName() == TEXT("SM_interior")) { Interior = Mesh; }
		if (Mesh->GetName() == TEXT("SM_left")) { WeddingLeft = Mesh; }
		TestEqual(TEXT("One material per part"), Mesh->GetStaticMaterials().Num(), 1);
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
		if (!TestEqual(TEXT("Three distance LODs"), Render->LODResources.Num(), 3)) { return false; }
		TestTrue(TEXT("Distant geometry reduces"), Render->LODResources[2].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
	}
	if (!TestNotNull(TEXT("Interior dependency"), Interior)) { return false; }
	if (!TestNotNull(TEXT("Wedding room dependency"), WeddingLeft)) { return false; }
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	UStaticMesh* Original = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const auto Spawn = [&]()
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
		Actor->SetRootComponent(Source);
		Source->SetStaticMesh(Original);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->RegisterComponent();
		Source->SetWorldTransform(FTransform(FRotator(0, 90, 0), FVector(7200, -3800, 2200), FVector(1.2)));
		return Source;
	};
	UMaterialInterface* Finish = Interior->GetStaticMaterials()[0].MaterialInterface;
	Interior->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* Incomplete = Spawn();
	AcCanvasPavilion::Attach(*Incomplete, AcCanvasPavilion::ExteriorId);
	TestNull(TEXT("Missing interior finish leaves exterior native"), Incomplete->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Incomplete kit retains visible source"), Incomplete->IsVisible());
	Interior->GetStaticMaterials()[0].MaterialInterface = Finish;
	UMaterialInterface* WeddingFinish = WeddingLeft->GetStaticMaterials()[0].MaterialInterface;
	WeddingLeft->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* IncompleteWedding = Spawn();
	AcCanvasPavilion::Attach(*IncompleteWedding, AcCanvasPavilion::WeddingExteriorId);
	TestNull(TEXT("Incomplete wedding kit stays native"), IncompleteWedding->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Incomplete wedding source remains visible"), IncompleteWedding->IsVisible());
	WeddingLeft->GetStaticMaterials()[0].MaterialInterface = WeddingFinish;
	for (uint32 Identity : {AcCanvasPavilion::ExteriorId, AcCanvasPavilion::EntryId, AcCanvasPavilion::RoomId,
		AcCanvasPavilion::WeddingExteriorId, AcCanvasPavilion::WeddingLeftId,
		AcCanvasPavilion::WeddingRightId, AcCanvasPavilion::WeddingEntryId})
	{
		UStaticMeshComponent* Source = Spawn();
		const FTransform Pose = Source->GetComponentTransform();
		TestNotNull(TEXT("First attachment returns the authored part"), AcCanvasPavilion::Attach(*Source, Identity));
		TestNull(TEXT("Repeated attachment adds nothing"), AcCanvasPavilion::Attach(*Source, Identity));
		TInlineComponentArray<UStaticMeshComponent*> Parts(Source->GetOwner());
		TestEqual(TEXT("Repeated attachment preserves part ownership"), Parts.Num(), 2);
		for (UStaticMeshComponent* Part : Parts)
		{
			TestTrue(TEXT("Authored parts follow native placement"), Part->GetComponentTransform().Equals(Pose));
			if (Part != Source)
			{
				TestEqual(TEXT("No gameplay collision added"), Part->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
				if (AcCanvasPavilion::IsWedding(Identity))
				{
					// The streamer binds the exterior's rain (AuthoredSurfaceTiers test); the kit ships dry.
					float Exterior = -1.0f;
					Part->GetMaterial(0)->GetScalarParameterValue(TEXT("CanvasExterior"), Exterior);
					TestEqual(TEXT("Attached wedding parts stay dry until bound"), Exterior, 0.0f);
				}
			}
		}
		TestTrue(TEXT("Native simulation mesh retained"), Source->GetStaticMesh() == Original);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (TestNotNull(TEXT("Replacement owner"), Owner))
		{
			TestTrue(TEXT("Native rendering replaced"), Owner->bReplaceSource);
			Owner->Present(true);
			ExpectCameraBodies(*this, *Source->GetOwner());
			Source->SetVisibility(false);
			Source->SetCastShadow(false);
			Owner->bApplied = true;
			Owner->Restore();
			TestTrue(TEXT("Classic restores native source"), Source->IsVisible() && Source->CastShadow);
			Owner->DestroyComponent();
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part != Source) { TestFalse(TEXT("Stream-out retires additions"), Part->IsRegistered()); }
			}
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
