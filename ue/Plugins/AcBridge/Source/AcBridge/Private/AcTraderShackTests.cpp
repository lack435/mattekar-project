#include "AcTraderShack.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTraderShackTest, "Mattekar.Rendering.TraderShack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTraderShackTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Remote exterior admits the shared kit"),
		AcTownDecorationAssets::RequiredSets(0xE43D, AcTraderShack::ExteriorId).Contains(ESet::TraderShack));
	TestTrue(TEXT("Room independently admits the shared kit"),
		AcTownDecorationAssets::RequiredSets(0xC88C, AcTraderShack::RoomId).Contains(ESet::TraderShack));
	TestFalse(TEXT("Adjacent room identity stays native"),
		AcTownDecorationAssets::RequiredSets(0xC88C, AcTraderShack::RoomId + 1).Contains(ESet::TraderShack));
	const TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(ESet::TraderShack);
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Shack async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	UStaticMesh* Interior = nullptr;
	for (const FSoftObjectPath& Path : Paths)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!TestNotNull(TEXT("Prepared mesh"), Mesh)) { return false; }
		if (Mesh->GetName() == TEXT("SM_interior")) { Interior = Mesh; }
		TestEqual(TEXT("One material per part"), Mesh->GetStaticMaterials().Num(), 1);
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
		if (!TestEqual(TEXT("Three distance LODs"), Render->LODResources.Num(), 3)) { return false; }
		TestTrue(TEXT("Distant geometry reduces"), Render->LODResources[2].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
	}
	if (!TestNotNull(TEXT("Interior dependency"), Interior)) { return false; }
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
	AcTraderShack::Attach(*Incomplete, AcTraderShack::ExteriorId);
	TestNull(TEXT("Missing interior finish leaves exterior native"), Incomplete->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Incomplete kit retains visible source"), Incomplete->IsVisible());
	Interior->GetStaticMaterials()[0].MaterialInterface = Finish;
	for (uint32 Identity : {AcTraderShack::ExteriorId, AcTraderShack::RoomId})
	{
		UStaticMeshComponent* Source = Spawn();
		const FTransform Pose = Source->GetComponentTransform();
		AcTraderShack::Attach(*Source, Identity);
		AcTraderShack::Attach(*Source, Identity);
		TInlineComponentArray<UStaticMeshComponent*> Parts(Source->GetOwner());
		TestEqual(TEXT("Repeated attachment preserves part ownership"), Parts.Num(), Identity == AcTraderShack::ExteriorId ? 4 : 2);
		for (UStaticMeshComponent* Part : Parts)
		{
			TestTrue(TEXT("Authored parts follow native placement"), Part->GetComponentTransform().Equals(Pose));
			if (Part != Source) { TestEqual(TEXT("No gameplay collision added"), Part->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore); }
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
