#include "AcHoltburgBronze.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraBodyTestHelpers.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldSet.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBronzeMonumentTest,
	"Mattekar.Rendering.BronzeMonument",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBronzeMonumentTest::RunTest(const FString&)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	using AcTownDecorationAssets::ESet;
	const TArray<uint32> Supported = {AcHoltburgBronze::ExteriorId, 0x052A0000, 0x052A0001, 0x052A0002};
	for (uint32 Identity : Supported)
	{
		for (uint32 Landblock : {0x64D5u, 0xCE95u, 0xA9B4u})
		{
			TestTrue(TEXT("Monument and each room independently admit their assets"),
				AcTownDecorationAssets::RequiredSets(Landblock, Identity).Contains(ESet::BronzeMonument));
		}
	}
	TestFalse(TEXT("Remote monument does not load local town dressing"),
		AcTownDecorationAssets::RequiredSets(0xCE95, AcHoltburgBronze::ExteriorId).Contains(ESet::Holtburg));
	const TArray<FSoftObjectPath> Paths = AcTownDecorationAssets::Paths(ESet::BronzeMonument);
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths);
	if (!TestTrue(TEXT("Monument async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	UStaticMesh* Pedestal = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_pedestal"));
	UStaticMesh* Basement = AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/SM_basement"));
	if (!TestNotNull(TEXT("Pedestal prepared"), Pedestal) || !TestNotNull(TEXT("Basement prepared"), Basement)) { return false; }
	for (UStaticMesh* Mesh : {Pedestal, Basement})
	{
		if (!TestEqual(TEXT("Existing single-material budget retained"), Mesh->GetStaticMaterials().Num(), 1)) { return false; }
		const FStaticMeshRenderData* Render = Mesh->GetRenderData();
		if (!TestNotNull(TEXT("Saved render data"), Render)) { return false; }
		if (!TestEqual(TEXT("Three saved distance LODs retained"), Render->LODResources.Num(), 3)) { return false; }
		TestTrue(TEXT("Reviewed near triangle budget retained"), Render->LODResources[0].GetNumTriangles() <= 10000);
		TestTrue(TEXT("Distance geometry reduces"), Render->LODResources[2].GetNumTriangles() < Render->LODResources[1].GetNumTriangles() &&
			Render->LODResources[1].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
		AddInfo(FString::Printf(TEXT("%s: %u / %u / %u triangles, one material"), *Mesh->GetName(),
			Render->LODResources[0].GetNumTriangles(), Render->LODResources[1].GetNumTriangles(), Render->LODResources[2].GetNumTriangles()));
	}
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
		Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Source->RegisterComponent();
		Source->SetWorldTransform(FTransform(FRotator(0, 83, 0), FVector(7000, -5000, 1200), FVector(1.2)));
		return Source;
	};
	{
		const AcWorldSet::FScopedRetailWorldForTest CustomWorld(false);
		UStaticMeshComponent* Source = Spawn();
		AcHoltburgBronze::Attach(*Source, AcHoltburgBronze::ExteriorId);
		TestNull(TEXT("A custom world with the same model ID keeps its native monument"),
			Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TestTrue(TEXT("The custom world's monument remains visible"), Source->IsVisible());
	}
	// A missing hard dependency must leave every source visible, including the
	// ramp and roof that otherwise surrender rendering to the combined basement.
	UMaterialInterface* BasementMaterial = Basement->GetStaticMaterials()[0].MaterialInterface;
	Basement->GetStaticMaterials()[0].MaterialInterface = nullptr;
	for (uint32 Identity : Supported)
	{
		UStaticMeshComponent* Source = Spawn();
		AcHoltburgBronze::Attach(*Source, Identity);
		TestNull(TEXT("Incomplete bundle creates no replacement owner"), Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
		TestTrue(TEXT("Incomplete bundle leaves native source visible"), Source->IsVisible());
	}
	Basement->GetStaticMaterials()[0].MaterialInterface = BasementMaterial;
	for (uint32 Identity : {0x01002A1Cu, 0x0529FFFFu, 0x052A0003u})
	{
		TestFalse(TEXT("Unrelated models and room boundaries do not request bronze assets"),
			AcTownDecorationAssets::RequiredSets(0xCE95, Identity).Contains(ESet::BronzeMonument));
		UStaticMeshComponent* Source = Spawn();
		AcHoltburgBronze::Attach(*Source, Identity);
		TestNull(TEXT("Unrelated geometry stays native"), Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>());
	}
	for (uint32 Identity : Supported)
	{
		UStaticMeshComponent* Source = Spawn();
		const FTransform Transform = Source->GetComponentTransform();
		for (int32 Repeat = 0; Repeat < 2; ++Repeat) { AcHoltburgBronze::Attach(*Source, Identity); }
		TInlineComponentArray<UAcHoltburgPresentationComponent*> Owners(Source->GetOwner());
		TestEqual(TEXT("Repeated attachment keeps one owner"), Owners.Num(), 1);
		TInlineComponentArray<UStaticMeshComponent*> Parts(Source->GetOwner());
		const bool bOwnsMesh = Identity == AcHoltburgBronze::ExteriorId || Identity == 0x052A0000;
		TestEqual(TEXT("Combined basement is emitted only by its main room"), Parts.Num(), bOwnsMesh ? 2 : 1);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			TestTrue(TEXT("Saved mesh follows rotation, elevation and scale"), Part->GetComponentTransform().Equals(Transform));
			TestTrue(TEXT("Correct saved mesh selected"), Part->GetStaticMesh() == (Identity == AcHoltburgBronze::ExteriorId ? Pedestal : Basement));
			TestEqual(TEXT("Addition has no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		TestTrue(TEXT("Native mesh and pose retained"), Source->GetStaticMesh() == Original && Source->GetComponentTransform().Equals(Transform));
		TestEqual(TEXT("Native collision retained"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Native camera response retained"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
		if (UAcHoltburgPresentationComponent* Owner = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>())
		{
			TestTrue(TEXT("All four native sources are replaced in Remastered"), Owner->bReplaceSource);
			if (bOwnsMesh)
			{
				// The ramp and roof draw nothing of their own: the combined basement replaces them.
				Owner->Present(true);
				ExpectCameraBodies(*this, *Source->GetOwner());
			}
			Source->SetVisibility(false);
			Source->SetCastShadow(false);
			Owner->bApplied = true;
			Owner->Restore();
			TestTrue(TEXT("World Art restoration restores native visibility and shadow"), Source->IsVisible() && Source->CastShadow);
			Owner->DestroyComponent();
			for (UStaticMeshComponent* Part : Parts)
			{
				if (Part != Source) { TestFalse(TEXT("Streaming owner retires saved additions"), Part->IsRegistered()); }
			}
		}
	}
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAdvocateMemorialTest,
	"Mattekar.Rendering.AdvocateMemorial.SavedBundleAndRestoration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAdvocateMemorialTest::RunTest(const FString&)
{
	const AcWorldSet::FScopedRetailWorldForTest RetailWorld;
	using AcTownDecorationAssets::ESet;
	for (uint32 Landblock : {0x8191u, 0xFFFFu})
	{
		const TArray<ESet> Required = AcTownDecorationAssets::RequiredSets(Landblock, AcHoltburgBronze::MemorialId);
		TestTrue(TEXT("Memorial prepares globally"), Required.Contains(ESet::AdvocateMemorial));
		TestFalse(TEXT("Memorial does not need the doorway and basement"), Required.Contains(ESet::BronzeMonument));
	}
	TestFalse(TEXT("Neighbouring model stays native"), AcHoltburgBronze::IsSupported(0x0100213E));
	TestFalse(TEXT("Statue setup stays native"), AcHoltburgBronze::IsSupported(0x02000A1B));
	const TSharedPtr<FStreamableHandle> Prepared = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		AcTownDecorationAssets::Paths(ESet::AdvocateMemorial));
	if (!TestTrue(TEXT("Memorial async load starts"), Prepared.IsValid())) { return false; }
	Prepared->WaitUntilComplete(10.0f);
	UStaticMesh* Memorial = AcTownDecorationAssets::Resolve<UStaticMesh>(AcHoltburgBronze::MemorialMeshPath);
	if (!TestNotNull(TEXT("Saved memorial prepared"), Memorial)) { return false; }
	const FStaticMeshRenderData* Render = Memorial->GetRenderData();
	if (!TestNotNull(TEXT("Saved memorial render data"), Render) ||
		!TestEqual(TEXT("Three distance LODs"), Render->LODResources.Num(), 3)) { return false; }
	TestTrue(TEXT("Near mesh is below 10k triangles"), Render->LODResources[0].GetNumTriangles() <= 10000);
	TestTrue(TEXT("Far mesh is below 2k triangles"), Render->LODResources[2].GetNumTriangles() <= 2000);
	TestTrue(TEXT("Each distance level reduces geometry"),
		Render->LODResources[2].GetNumTriangles() < Render->LODResources[1].GetNumTriangles() &&
		Render->LODResources[1].GetNumTriangles() < Render->LODResources[0].GetNumTriangles());
	for (const FStaticMeshLODResources& Level : Render->LODResources)
	{
		TestEqual(TEXT("One draw section per LOD"), Level.Sections.Num(), 1);
	}
	if (!TestEqual(TEXT("One shared finish"), Memorial->GetStaticMaterials().Num(), 1)) { return false; }
	UMaterialInterface* Finish = Memorial->GetMaterial(0);
	if (!TestNotNull(TEXT("Saved bronze finish"), Finish)) { return false; }
	TestEqual(TEXT("Existing Holtburg material reused"), Finish->GetPathName(),
		FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/M_pedestal.M_pedestal")));
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Source);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
	Source->RegisterComponent();
	const FTransform Pose(FRotator(0, 37, 0), FVector(7350, -6100, 1200), FVector(1.2));
	Source->SetWorldTransform(Pose);
	Memorial->GetStaticMaterials()[0].MaterialInterface = nullptr;
	AcHoltburgBronze::Attach(*Source, AcHoltburgBronze::MemorialId);
	TestNull(TEXT("Incomplete finish creates no owner"), Actor->FindComponentByClass<UAcHoltburgPresentationComponent>());
	TestTrue(TEXT("Incomplete finish retains native visibility"), Source->IsVisible());
	Memorial->GetStaticMaterials()[0].MaterialInterface = Finish;
	AcHoltburgBronze::Attach(*Source, AcHoltburgBronze::MemorialId);
	AcHoltburgBronze::Attach(*Source, AcHoltburgBronze::MemorialId);
	TInlineComponentArray<UAcHoltburgPresentationComponent*> Owners(Actor);
	TestEqual(TEXT("Repeated attach keeps one owner"), Owners.Num(), 1);
	if (UAcHoltburgPresentationComponent* Owner = Actor->FindComponentByClass<UAcHoltburgPresentationComponent>())
	{
		TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
		TestEqual(TEXT("Memorial emits one saved mesh"), Parts.Num(), 2);
		for (UStaticMeshComponent* Part : Parts)
		{
			if (Part == Source) { continue; }
			TestTrue(TEXT("Saved memorial follows native pose"), Part->GetComponentTransform().Equals(Pose));
			TestTrue(TEXT("Saved memorial selected"), Part->GetStaticMesh() == Memorial);
			TestEqual(TEXT("Presentation adds no gameplay collision"), Part->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
		}
		Owner->Present(true);
		TestFalse(TEXT("Remastered hides the native shell"), Source->IsVisible());
		ExpectCameraBodies(*this, *Actor);
		Owner->Present(false);
		TestTrue(TEXT("Classic restores native mesh and visibility"), Source->IsVisible() && Source->GetStaticMesh() == Native);
		TestTrue(TEXT("Native transform unchanged"), Source->GetComponentTransform().Equals(Pose));
		TestEqual(TEXT("Native collision unchanged"), Source->GetCollisionEnabled(), ECollisionEnabled::QueryOnly);
		TestEqual(TEXT("Native camera response unchanged"), Source->GetCollisionResponseToChannel(ECC_Camera), ECR_Block);
	}
	else { AddError(TEXT("Missing memorial presentation owner")); }
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
