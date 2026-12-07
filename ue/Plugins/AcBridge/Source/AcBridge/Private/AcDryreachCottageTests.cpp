#include "AcDryreachCottage.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDryreachCottageTest, "Mattekar.Rendering.DryreachCottage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDryreachCottageTest::RunTest(const FString&)
{
	using AcTownDecorationAssets::ESet;
	TestTrue(TEXT("Remote exterior admits the cottage"),
		AcTownDecorationAssets::RequiredSets(0x9FA4, AcDryreachCottage::ExteriorId).Contains(ESet::DryreachCottage));
	TestTrue(TEXT("Interior independently admits the cottage"),
		AcTownDecorationAssets::RequiredSets(0xDA76, AcDryreachCottage::LastRoomId).Contains(ESet::DryreachCottage));
	TestFalse(TEXT("Adjacent shape remains native"), AcDryreachCottage::IsSupported(AcDryreachCottage::LastRoomId + 1));
	const TArray<FSoftObjectPath> Paths = AcDryreachCottage::AssetPaths();
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Cottage async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : Paths)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject());
		if (!TestNotNull(TEXT("Prepared saved mesh"), Mesh)) { return false; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
		if (!TestTrue(TEXT("Distance LODs exist"), Render->LODResources.Num() >= 3)) { return false; }
		TestTrue(TEXT("Distant geometry reduces"), Render->LODResources.Last().GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
		if (!TestTrue(TEXT("Materials exist"), !Mesh->GetStaticMaterials().IsEmpty())) { return false; }
		Meshes.Add(Mesh);
	}
	if (!TestEqual(TEXT("Exterior and five rooms"), Meshes.Num(), 6)) { return false; }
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
	UMaterialInterface* Finish = Meshes.Last()->GetStaticMaterials()[0].MaterialInterface;
	Meshes.Last()->GetStaticMaterials()[0].MaterialInterface = nullptr;
	UStaticMeshComponent* Incomplete = Spawn();
	AcDryreachCottage::Attach(*Incomplete, AcDryreachCottage::ExteriorId);
	TestNull(TEXT("Missing room finish leaves exterior native"), Incomplete->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Incomplete kit retains visible source"), Incomplete->IsVisible());
	Meshes.Last()->GetStaticMaterials()[0].MaterialInterface = Finish;
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		const uint32 Identity = Index == 0 ? AcDryreachCottage::ExteriorId : AcDryreachCottage::FirstRoomId + Index - 1;
		UStaticMeshComponent* Source = Spawn();
		const FTransform Pose = Source->GetComponentTransform();
		AcDryreachCottage::Attach(*Source, Identity);
		AcDryreachCottage::Attach(*Source, Identity);
		TInlineComponentArray<UStaticMeshComponent*> Parts(Source->GetOwner());
		TestEqual(TEXT("One addition after repeated attachment"), Parts.Num(), 2);
		for (UStaticMeshComponent* Part : Parts)
		{
			TestTrue(TEXT("Replacement follows native placement"), Part->GetComponentTransform().Equals(Pose));
			if (Part != Source)
			{
				TestTrue(TEXT("Room receives its own shape"), Part->GetStaticMesh() == Meshes[Index]);
				TestEqual(TEXT("No gameplay collision added"), Part->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
				// A room's EnvCell stays its Lumen proxy, so only the exterior adds a field and cards (#4111).
				TestEqual(TEXT("Only the exterior adds its own distance field"), static_cast<bool>(Part->bAffectDistanceFieldLighting), Index == 0);
				TestEqual(TEXT("Only the exterior adds its own Lumen cards"), static_cast<bool>(Part->bAffectDynamicIndirectLighting), Index == 0);
			}
		}
		TestTrue(TEXT("Native simulation mesh retained"), Source->GetStaticMesh() == Original);
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		if (UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			TestTrue(TEXT("Native rendering replaced"), Owner->bReplaceSource);
			Owner->Present(true);
			TestTrue(TEXT("Hidden source stays in Lumen as the GI proxy"), Source->bAffectIndirectLightingWhileHidden);
			ExpectCameraBodies(*this, *Source->GetOwner());
			Source->SetVisibility(false);
			Source->SetCastShadow(false);
			Owner->bApplied = true;
			Owner->Restore();
			TestTrue(TEXT("Classic restores source"), Source->IsVisible() && Source->CastShadow);
			Owner->DestroyComponent();
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part != Source) { TestFalse(TEXT("Stream-out retires addition"), Part->IsRegistered()); }
			}
		}
		else { AddError(TEXT("Missing presentation owner")); }
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
