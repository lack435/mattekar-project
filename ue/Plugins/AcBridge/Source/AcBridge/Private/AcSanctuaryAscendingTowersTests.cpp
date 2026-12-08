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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAscendingTowersTest, "Mattekar.Cragstone.AscendingTowers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAscendingTowersTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Neighbour remains native"), AcCragstoneStructures::FamilyFor(0x01002D3A), EFamily::None);
	TestFalse(TEXT("Room stays sheltered"), AcCragstoneStructures::HasWeather(0x05570000));
	int32 MeshCount = 0;
	int32 NearTriangles = 0;
	int32 FarTriangles = 0;
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::AscendingTowers))
	{
		UObject* Asset = Path.TryLoad();
		if (!TestNotNull(*Path.ToString(), Asset))
		{
			return false;
		}
		if (UStaticMesh* Mesh = Cast<UStaticMesh>(Asset))
		{
			++MeshCount;
			const FStaticMeshRenderData* Render = Mesh->GetRenderData();
			if (!TestNotNull(TEXT("Saved render data"), Render) ||
				!TestEqual(TEXT("Four authored levels"), Render->LODResources.Num(), 4))
			{
				return false;
			}
			NearTriangles += Render->LODResources[0].GetNumTriangles();
			FarTriangles += Render->LODResources[3].GetNumTriangles();
		}
	}
	TestEqual(TEXT("Nine shared mesh parts"), MeshCount, 9);
	TestTrue(TEXT("Useful distant reduction"), FarTriangles < NearTriangles/4);
	UStaticMesh* Native = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Native stand-in"), Native))
	{
		return false;
	}
	UWorld::InitializationValues Initialization;
	Initialization.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("Isolated source world"), World))
	{
		return false;
	}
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
	TArray<uint32> Palette = {0x08000232, 0x0800022F, 0x080006FC};
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x05570000;
	Cell.Surfaces = Palette;
	FAcEnvCellPatch Floor;
	Floor.Slot = 1;
	Floor.Normal = FVector::UpVector;
	Cell.Patches.Add(Floor);
	TestEqual(TEXT("Matched room has one surface owner"), AcSanctuaryDungeon::StyledSlots(Cell), 0u);
	Cell.Surfaces[1] = 0x08000671;
	TestEqual(TEXT("Another palette keeps its shared floor"), AcSanctuaryDungeon::StyledSlots(Cell), 1u << 1);
	UStaticMeshComponent* Room = MakeSource();
	TestTrue(TEXT("Another palette keeps native room"), AcCragstoneStructures::Attach(*Room, 0x05570000, &Cell.Surfaces).IsEmpty());
	TestFalse(TEXT("Rejected room remains unclaimed"), Room->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	UStaticMesh* Dependency = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AscendingTowers/SM_05570000_paving.SM_05570000_paving"));
	if (!TestNotNull(TEXT("Cross-owner bundle dependency"), Dependency))
	{
		return false;
	}
	UMaterialInterface* OriginalFinish = Dependency->GetMaterial(0);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Dependency, 0, OriginalFinish); };
	SetSavedMeshSlot(*Dependency, 0, nullptr);
	UStaticMeshComponent* Rejected = MakeSource();
	TestTrue(TEXT("Incomplete room retains native exterior"), AcCragstoneStructures::Attach(*Rejected, 0x01002D37).IsEmpty());
	TestTrue(TEXT("Rejected source stays visible and unclaimed"), Rejected->IsVisible() &&
		!Rejected->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	SetSavedMeshSlot(*Dependency, 0, OriginalFinish);
	const uint32 Identities[] = {0x01002D37, 0x01002D38, 0x01002D39, 0x02000EA7, 0x05570000};
	int32 AttachedCount = 0;
	for (uint32 Identity : Identities)
	{
		TestTrue(TEXT("Every placement preloads the bundle"), AcTownDecorationAssets::RequiredSets(0x444F, Identity)
			.Contains(AcTownDecorationAssets::ESet::SanctuaryAscendingTowers));
		TestEqual(TEXT("Only exterior parts get weather"), AcCragstoneStructures::HasWeather(Identity), Identity != 0x05570000);
		UStaticMeshComponent* Source = MakeSource();
		const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, Identity, &Palette);
		TestEqual(TEXT("Each identity receives its complete part set"), Pieces.Num(), Identity == 0x02000EA7 ? 1 : 2);
		AttachedCount += Pieces.Num();
		UAcHoltburgPresentationComponent* Presentation = Source->GetOwner()->FindComponentByClass<UAcHoltburgPresentationComponent>();
		if (!TestNotNull(TEXT("Presentation owner"), Presentation))
		{
			return false;
		}
		Presentation->Present(true);
		TestTrue(TEXT("Native drawing and GI hand over"), !Source->IsVisible() && !Source->bAffectDynamicIndirectLighting);
		TestTrue(TEXT("Native mesh and collision remain"), Source->GetStaticMesh() == Native &&
			Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestTrue(TEXT("Part follows rotated native frame"), Piece->GetComponentTransform().Equals(Source->GetComponentTransform()));
			TestEqual(TEXT("Automatic LOD"), Piece->ForcedLodModel, 0);
			TestEqual(TEXT("Authored part ignores gameplay collision"), Piece->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
		}
		TestTrue(TEXT("Attachment is idempotent"), AcCragstoneStructures::Attach(*Source, Identity, &Palette).IsEmpty());
		Presentation->Present(false);
		TestTrue(TEXT("Classic restores native drawing and GI"), Source->IsVisible() && Source->bAffectDynamicIndirectLighting);
		for (const UStaticMeshComponent* Piece : Pieces)
		{
			TestFalse(TEXT("Classic hides authored geometry"), Piece->IsVisible());
		}
	}
	TestEqual(TEXT("All unique parts attach"), AttachedCount, 9);
	return true;
}
#endif
