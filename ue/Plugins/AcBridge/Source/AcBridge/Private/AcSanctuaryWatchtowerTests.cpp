#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSanctuaryWatchtowerTest, "Mattekar.Cragstone.SanctuaryWatchtower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSanctuaryWatchtowerTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Adjacent shape stays native"), AcCragstoneStructures::FamilyFor(0x03E30002), AcCragstoneStructures::EFamily::None);
	TestTrue(TEXT("Exterior carries weather"), AcCragstoneStructures::HasWeather(0x01001106));
	TestFalse(TEXT("Room stays dry"), AcCragstoneStructures::HasWeather(0x03E30000));
	TestFalse(TEXT("Interior timber stays dry"), AcCragstoneStructures::HasWeather(0x020003EC));
	int32 CloseTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : AcTownDecorationAssets::Paths(AcTownDecorationAssets::ESet::SanctuaryWatchtower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestTrue(TEXT("One to four saved LODs (#9871)"), Render->LODResources.Num() >= 1 && Render->LODResources.Num() <= 4)) { return false; }
			int32 PreviousTriangles = MAX_int32;
			for (const FStaticMeshLODResources& Lod : Render->LODResources)
			{
				const int32 Count = Lod.GetNumTriangles();
				TestTrue(TEXT("LOD triangles are positive and non-increasing"), Count > 0 && Count <= PreviousTriangles);
				PreviousTriangles = Count;
			}
			CloseTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources.Last().GetNumTriangles();
		}
	}
	TestTrue(TEXT("Close geometry is bounded"), CloseTriangles > 0 && CloseTriangles < 155000);
	TestTrue(TEXT("Far bundle removes over ninety percent"), FarTriangles > 0 && FarTriangles < CloseTriangles / 10);
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated tower world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native)) { return false; }
	for (uint32 Identity : {0x01001106u, 0x020003ECu, 0x03E30000u, 0x03E30001u, 0x020003B4u, 0x020003B5u})
	{
		TestTrue(TEXT("Every placement preloads the bundle"), AcTownDecorationAssets::RequiredSets(0x1234, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryWatchtower));
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		UMaterialInterface* Original = Source->GetMaterial(0);
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		const bool bRoom = Identity == 0x03E30000 || Identity == 0x03E30001;
		const int32 Expected = bRoom ? 0 : Identity == 0x01001106 ? 2 : Identity == 0x020003EC ? 7 : Identity == 0x020003B4 ? 3 : 6;
		TestEqual(TEXT("Complete saved bundle attaches"), Pieces.Num(), Expected);
		TestEqual(TEXT("Only room geometry remains visible"), Source->IsVisible(), bRoom);
		if (bRoom) { TestTrue(TEXT("Moss finish reaches room backing"), Source->GetMaterial(0) != Original); }
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Replacement is visible"), Piece->IsVisible());
			TestEqual(TEXT("Native owns pawn collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
			if (Identity == 0x01001106 || Identity == 0x020003EC)
			{
				TestTrue(TEXT("Visual follows rotated source pivot"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			}
			else if (!bRoom)
			{
				TestEqual(TEXT("Railing retains wrapper mount height"), Piece->GetRelativeLocation().Z, 50.0);
			}
		}
		TestTrue(TEXT("Native mesh and collision stay authoritative"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		TestTrue(TEXT("Repeat attachment adds nothing"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native appearance"), Source->IsVisible() && Source->GetMaterial(0) == Original);
		for (const UStaticMeshComponent* Piece : Pieces) { TestFalse(TEXT("Classic hides replacement"), Piece->IsVisible()); }
	}
	return true;
}

#endif
