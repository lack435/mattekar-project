#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshResources.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTornTowerTest, "Mattekar.Cragstone.TornTower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTornTowerTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Neighbouring identity is untouched"), AcCragstoneStructures::FamilyFor(0x01003934), EFamily::None);
	int32 MeshCount = 0;
	int32 NearTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::TornTower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			++MeshCount;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored levels"), Render->LODResources.Num(), 4)) { return false; }
			const int32 NearCount = Render->LODResources[0].GetNumTriangles();
			const int32 FarCount = Render->LODResources[3].GetNumTriangles();
			TestTrue(TEXT("Every part reduces at distance"), FarCount < NearCount);
			NearTriangles += NearCount;
			FarTriangles += FarCount;
		}
	}
	TestEqual(TEXT("Twelve saved tower meshes"), MeshCount, 12);
	TestTrue(TEXT("Useful assembly far reduction"), FarTriangles < NearTriangles/4);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native)) { return false; }
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated source world"), World)) { return false; }
	GEngine->CreateNewWorldContext(World->WorldType).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const auto MakeSource = [World, Native]()
	{
		AActor* Owner = World->SpawnActor<AActor>();
		UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
		Owner->SetRootComponent(Source);
		Source->SetMobility(EComponentMobility::Movable);
		Source->SetStaticMesh(Native);
		Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Source->RegisterComponent();
		Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
		return Source;
	};
	UStaticMesh* Dependency = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/TornTower/SM_0100361D_fracture.SM_0100361D_fracture"));
	if (!TestNotNull(TEXT("Cross-owner dependency"), Dependency)) { return false; }
	UMaterialInterface* OriginalFinish = Dependency->GetMaterial(0);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Dependency, 0, OriginalFinish); };
	SetSavedMeshSlot(*Dependency, 0, nullptr);
	UStaticMeshComponent* Rejected = MakeSource();
	TestTrue(TEXT("Incomplete floating fragment keeps core native"), AcCragstoneStructures::Attach(*Rejected, 0x01003933).IsEmpty());
	TestTrue(TEXT("Rejected core stays visible and unclaimed"), Rejected->IsVisible() &&
		!Rejected->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	SetSavedMeshSlot(*Dependency, 0, OriginalFinish);
	const uint32 Identities[] = {0x01003933, 0x01003931, 0x01003932, 0x0100361B, 0x0100361C, 0x0100361D};
	int32 AttachedCount = 0;
	for (uint32 Identity : Identities)
	{
		TestTrue(TEXT("Every placement preloads the complete bundle"), AcTownDecorationAssets::RequiredSets(0x444F, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryTornTower));
		TestTrue(TEXT("Every owner has exterior weather"), AcCragstoneStructures::HasWeather(Identity));
		UStaticMeshComponent* Source = MakeSource();
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity);
		TestFalse(TEXT("Saved source receives its own parts"), Pieces.IsEmpty());
		AttachedCount += Pieces.Num();
		UAcHoltburgPresentationComponent* Presentation = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
		Presentation->Present(true);
		TestTrue(TEXT("Native drawing and GI hand over"), !Source->IsVisible() && !Source->bAffectDynamicIndirectLighting);
		TestTrue(TEXT("Native mesh and pawn collision remain"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Part follows rotated native frame"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Automatic LOD"), Piece->ForcedLodModel, 0);
			TestEqual(TEXT("Authored part ignores gameplay collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		TestTrue(TEXT("Repeated attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native drawing and GI"), Source->IsVisible() && Source->bAffectDynamicIndirectLighting);
		for (const UStaticMeshComponent* Piece : Pieces) { TestFalse(TEXT("Classic hides authored part"), Piece->IsVisible()); }
	}
	TestEqual(TEXT("Complete six-owner assembly"), AttachedCount, 12);
	return true;
}
#endif
