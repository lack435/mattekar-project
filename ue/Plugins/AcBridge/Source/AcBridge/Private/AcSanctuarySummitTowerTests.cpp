#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSanctuaryDungeon.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSummitTowerTest, "Mattekar.Cragstone.SummitTower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSummitTowerTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Neighbouring shape is untouched"), AcCragstoneStructures::FamilyFor(0x05EA0002), EFamily::None);
	TestTrue(TEXT("Exterior has weather"), AcCragstoneStructures::HasWeather(0x01003700));
	TestFalse(TEXT("Chamber stays sheltered"), AcCragstoneStructures::HasWeather(0x05EA0000));
	TestTrue(TEXT("Every placement preloads its bundle"), AcTownDecorationAssets::RequiredSets(0x444F, 0x01003700)
		.Contains(AcTownDecorationAssets::ESet::SanctuarySummitTower));
	int32 MeshCount = 0;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::SummitTower))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset)) { return false; }
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			++MeshCount;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored levels"), Render->LODResources.Num(), 4)) { return false; }
			TestTrue(TEXT("Useful far reduction"), Render->LODResources[3].GetNumTriangles() < Render->LODResources[0].GetNumTriangles()/4);
			TestEqual(TEXT("Camera body uses far level"), Mesh->LODForCollision, 3);
		}
	}
	TestEqual(TEXT("Preview batches become five saved meshes"), MeshCount, 5);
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
	TArray<uint32> Palette = {0x080001F6, 0x08000427, 0x08000426, 0x08000232, 0x080004DA, 0x080007A6, 0x080007A7};
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x05EA0000;
	Cell.Surfaces = Palette;
	FAcEnvCellPatch Floor;
	Floor.Slot = 4;
	Floor.Normal = FVector::UpVector;
	Cell.Patches.Add(Floor);
	TestEqual(TEXT("Matched room has one surface owner"), AcSanctuaryDungeon::StyledSlots(Cell), 0u);
	Cell.Surfaces[0] = 0x08000233;
	TestEqual(TEXT("Other room palette retains its existing floor treatment"), AcSanctuaryDungeon::StyledSlots(Cell), 1u << 4);
	UStaticMeshComponent* Room = MakeSource();
	Palette[0] = 0x08000233;
	TestTrue(TEXT("Different palette keeps native presentation"), AcCragstoneStructures::Attach(*Room, 0x05EA0000, &Palette).IsEmpty());
	TestFalse(TEXT("Rejected room remains unclaimed"), Room->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	Palette[0] = 0x080001F6;
	const TArray<UStaticMeshComponent*> Chamber = AcCragstoneStructures::Attach(*Room, 0x05EA0000, &Palette);
	TestEqual(TEXT("Chamber receives one coherent mesh"), Chamber.Num(), 1);
	UAcHoltburgPresentationComponent* RoomOwner = Room->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Chamber presentation owner"), RoomOwner)) { return false; }
	RoomOwner->Present(true);
	TestTrue(TEXT("Complete replacement hides native drawing and GI"), !Room->IsVisible() && !Room->bAffectDynamicIndirectLighting);
	TestTrue(TEXT("Native geometry and pawn collision retained"), Room->GetStaticMesh() == Native &&
		Room->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	RoomOwner->Present(false);
	TestTrue(TEXT("Classic restores native visibility and GI"), Room->IsVisible() && Room->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("Classic hides chamber"), Chamber.IsEmpty() || Chamber[0]->IsVisible());
	TestTrue(TEXT("Idempotent room attachment"), AcCragstoneStructures::Attach(*Room, 0x05EA0000, &Palette).IsEmpty());
	UStaticMesh* Dependency = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SummitTower/SM_threshold.SM_threshold"));
	if (!TestNotNull(TEXT("Bundle dependency"), Dependency)) { return false; }
	UMaterialInterface* OriginalFinish = Dependency->GetMaterial(0);
	SetSavedMeshSlot(*Dependency, 0, nullptr);
	UStaticMeshComponent* Exterior = MakeSource();
	TestTrue(TEXT("Incomplete cross-owner bundle retains native exterior"), AcCragstoneStructures::Attach(*Exterior, 0x01003700).IsEmpty());
	TestFalse(TEXT("Incomplete exterior stays unclaimed"), Exterior->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	SetSavedMeshSlot(*Dependency, 0, OriginalFinish);
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Exterior, 0x01003700);
	TestEqual(TEXT("Complete retry attaches three exterior meshes"), Pieces.Num(), 3);
	UAcHoltburgPresentationComponent* Presentation = Exterior->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Exterior presentation owner"), Presentation)) { return false; }
	Presentation->Present(true);
	for (const UStaticMeshComponent* Piece : Pieces)
	{
		TestTrue(TEXT("Piece follows rotated native frame"), Piece->GetComponentTransform().Equals(Exterior->GetComponentTransform()));
		TestTrue(TEXT("Admitted architecture draws"), Piece->IsVisible());
		TestEqual(TEXT("Automatic LOD"), Piece->ForcedLodModel, 0);
		TestEqual(TEXT("Dressing cannot block gameplay"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	}
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores exterior"), Exterior->IsVisible() && Exterior->GetStaticMesh() == Native);
	return true;
}
#endif
