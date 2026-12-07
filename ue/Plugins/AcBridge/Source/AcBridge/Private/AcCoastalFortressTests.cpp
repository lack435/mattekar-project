#include "AcCragstoneStructures.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoastalFortressTest, "Mattekar.Cragstone.CoastalFortress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoastalFortressTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Unrelated room excluded"), AcCragstoneStructures::FamilyFor(0x059D001A), EFamily::None);
	TestEqual(TEXT("Last fortress bay included"), AcCragstoneStructures::FamilyFor(0x059D0019), EFamily::Coastal);
	TestTrue(TEXT("Approach receives weather"), AcCragstoneStructures::HasWeather(0x0100336D));
	TestFalse(TEXT("Platform remains dry"), AcCragstoneStructures::HasWeather(0x01004127));
	int32 Totals[4] = {0, 0, 0, 0};
	int32 MeshCount = 0;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::Coastal))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			++MeshCount;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored LODs"), Render->LODResources.Num(), 4)) { return false; }
			for (int32 Level = 0; Level < 4; ++Level)
			{
				Totals[Level] += Render->LODResources[Level].GetNumTriangles();
				TestEqual(TEXT("One material section per saved mesh"), Render->LODResources[Level].Sections.Num(), 1);
				if (Level > 0)
				{
					TestTrue(TEXT("Automatic LOD thresholds decrease"),
						Render->ScreenSize[Level].Default < Render->ScreenSize[Level - 1].Default);
				}
			}
		}
	}
	TestEqual(TEXT("Ten saved meshes replace preview batches"), MeshCount, 10);
	TestTrue(TEXT("Close geometry stays within the fortress budget"), Totals[0] > 0 && Totals[0] < 265000);
	TestTrue(TEXT("Far geometry removes over ninety percent"), Totals[3] > 0 && Totals[3] < Totals[0] / 10);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Cube)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated fortress world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	// Named surface slots exercise the real routing and preserve unmodified native geometry.
	UStaticMesh* Native = DuplicateObject<UStaticMesh>(Cube, World);
	UMaterialInterface* Original = Cube->GetMaterial(0);
	const uint32 Surfaces[] = {0x080001F7, 0x080006DE, 0x08000389, 0x08000837, 0x08000838, 0x08000ACB, 0x08000ACC};
	Native->GetStaticMaterials().Reset();
	for (uint32 Surface : Surfaces)
	{
		Native->GetStaticMaterials().Add(FStaticMaterial(Original, FName(*FString::Printf(TEXT("surface_0x%08X"), Surface))));
	}
	for (uint32 Identity : {0x01003369u, 0x0100336Du, 0x059D0000u, 0x059D000Au, 0x059D0019u, 0x020009A1u, 0x01004127u})
	{
		TestTrue(TEXT("Any landblock preloads the fortress bundle"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::CoastalFortress));
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Saved presentation owner"), Presentation)) { return false; }
		const int32 Expected = Identity == 0x01003369 ? 3 : Identity == 0x020009A1 ? 1 :
			Identity == 0x01004127 || Identity == 0x059D0019 ? 0 : 2;
		TestEqual(TEXT("Only the owning cell or structure attaches its detail"), Pieces.Num(), Expected);
		Presentation->Present(true);
		TestTrue(TEXT("Native backing stays visible"), Source->IsVisible());
		TestTrue(TEXT("Native mesh and pawn collision stay authoritative"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Saved geometry follows the rotated native pivot"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestTrue(TEXT("Remastered detail visible"), Piece->IsVisible());
			TestEqual(TEXT("Added detail cannot block the pawn"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			TestEqual(TEXT("LOD selection remains automatic"), Piece->ForcedLodModel, 0);
		}
		if (Identity == 0x0100336D)
		{
			TestTrue(TEXT("Only the approach uses the hidden rail finish"), Source->GetMaterial(1)->GetName().Contains(TEXT("HiddenRail")));
		}
		if (Identity == 0x01004127)
		{
			TestTrue(TEXT("Marble is separate from the fitted rim"), Source->GetMaterial(2)->GetName().Contains(TEXT("Marble")));
			TestTrue(TEXT("Rim uses its fitted green finish"), Source->GetMaterial(4)->GetName().Contains(TEXT("Green")));
		}
		TestTrue(TEXT("Repeated attachment adds nothing"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		for (int32 Slot = 0; Slot < Source->GetNumMaterials(); ++Slot)
		{
			TestTrue(TEXT("Classic restores native materials"), Source->GetMaterial(Slot) == Original);
		}
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestFalse(TEXT("Classic hides authored additions"), Piece->IsVisible());
		}
	}
	return true;
}

#endif
