#include "AcCragstoneStructures.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcSanctuaryDungeon.h"
#include "AcSanctuaryInlandFortress.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "AcSavedMeshSlotTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInlandFortressTest, "Mattekar.Cragstone.InlandFortress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInlandFortressTest::RunTest(const FString& Parameters)
{
	using AcCragstoneStructures::EFamily;
	TestEqual(TEXT("Canopy uses permanent family"), AcCragstoneStructures::FamilyFor(0x010041F2), EFamily::InlandFortress);
	TestEqual(TEXT("Existing lower wall keeps its family"), AcCragstoneStructures::FamilyFor(0x010034D9), EFamily::SteppedFortress);
	TestTrue(TEXT("Every placement preloads the saved bundle"), AcTownDecorationAssets::RequiredSets(0x3A11, 0x010041F2)
		.Contains(AcTownDecorationAssets::ESet::SanctuaryInlandFortress));
	TestTrue(TEXT("Canopy receives outdoor weather"), AcCragstoneStructures::HasWeather(0x010041F2));
	TestFalse(TEXT("Shaft stays sheltered"), AcCragstoneStructures::HasWeather(0x062F0001));
	TArray<uint32> Palette = {0x08000232, 0x080000DF, 0x080006FE, 0x08000230,
		0x08000427, 0x080006FB, 0x080001F7, 0x080004DA, 0x08000671};
	TestTrue(TEXT("Expected palette admitted"), AcSanctuaryInlandFortress::IsRoomPalette(0x062F0001, Palette));
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x062F0001;
	Cell.Surfaces = Palette;
	FAcEnvCellPatch Floor;
	Floor.Slot = 2;
	Floor.Normal = FVector::UpVector;
	Cell.Patches.Add(Floor);
	TestEqual(TEXT("Matched room has one surface owner"), AcSanctuaryDungeon::StyledSlots(Cell), 0u);
	Cell.Surfaces[2] = 0x08000671;
	TestEqual(TEXT("Another finish keeps generic floor"), AcSanctuaryDungeon::StyledSlots(Cell), 1u << 2);
	TestFalse(TEXT("Another palette rejected"), AcSanctuaryInlandFortress::IsRoomPalette(Cell.ShapeKey, Cell.Surfaces));
	Palette.Swap(0, 2);
	TestFalse(TEXT("Palette order matters"), AcSanctuaryInlandFortress::IsRoomPalette(Cell.ShapeKey, Palette));
	for (const FSoftObjectPath& Path : AcCragstoneStructures::AssetPaths(EFamily::InlandFortress))
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad())) { return false; }
	}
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
	AActor* Owner = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Owner);
	Owner->SetRootComponent(Source);
	Source->SetMobility(EComponentMobility::Movable);
	Source->SetStaticMesh(Native);
	Source->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Source->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
	Source->RegisterComponent();
	Owner->SetActorTransform(FTransform(FRotator(0, 137, 0), FVector(3000000, -2300000, 2600)));
	TestTrue(TEXT("Wrong palette leaves native room untouched"), AcCragstoneStructures::Attach(*Source, Cell.ShapeKey, &Cell.Surfaces).IsEmpty());
	TestFalse(TEXT("Rejected room stays unclaimed"), Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	UStaticMesh* Dependency = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/InlandFortress/SM_shaft_062F0001.SM_shaft_062F0001"));
	if (!TestNotNull(TEXT("Cross-owner dependency"), Dependency)) { return false; }
	UMaterialInterface* OriginalFinish = Dependency->GetMaterial(0);
	ON_SCOPE_EXIT { SetSavedMeshSlot(*Dependency, 0, OriginalFinish); };
	SetSavedMeshSlot(*Dependency, 0, nullptr);
	TestTrue(TEXT("Incomplete bundle refuses canopy"), AcCragstoneStructures::Attach(*Source, 0x010041F2).IsEmpty());
	TestTrue(TEXT("Rejected source visible and unclaimed"), Source->IsVisible() && !Source->ComponentHasTag(TEXT("CragstoneAuthoredBound")));
	SetSavedMeshSlot(*Dependency, 0, OriginalFinish);
	const TArray<UStaticMeshComponent*> Pieces = AcCragstoneStructures::Attach(*Source, 0x010041F2);
	if (!TestEqual(TEXT("Complete canopy attaches"), Pieces.Num(), 1)) { return false; }
	UAcHoltburgPresentationComponent* Presentation = Owner->FindComponentByClass<UAcHoltburgPresentationComponent>();
	if (!TestNotNull(TEXT("Presentation owner"), Presentation)) { return false; }
	Presentation->Present(true);
	TestFalse(TEXT("Remastered hides native drawing"), Source->IsVisible());
	TestTrue(TEXT("Native mesh and pawn collision retained"), Source->GetStaticMesh() == Native &&
		Source->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block);
	TestTrue(TEXT("Part follows native rotated frame"), Pieces[0]->GetComponentTransform().Equals(Source->GetComponentTransform()));
	TestEqual(TEXT("Automatic LOD"), Pieces[0]->ForcedLodModel, 0);
	TestEqual(TEXT("Authored piece ignores pawn"), Pieces[0]->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	TestTrue(TEXT("Attachment idempotent"), AcCragstoneStructures::Attach(*Source, 0x010041F2).IsEmpty());
	Presentation->Present(false);
	TestTrue(TEXT("Classic restores native drawing"), Source->IsVisible());
	TestFalse(TEXT("Classic hides authored canopy"), Pieces[0]->IsVisible());
	AActor* LandingOwner = World->SpawnActor<AActor>();
	UStaticMeshComponent* Landing = NewObject<UStaticMeshComponent>(LandingOwner);
	LandingOwner->SetRootComponent(Landing);
	UStaticMesh* LandingNative = DuplicateObject<UStaticMesh>(Native, LandingOwner);
	LandingNative->GetStaticMaterials()[0].MaterialSlotName = TEXT("surface_0x08000230");
	Landing->SetStaticMesh(LandingNative);
	Landing->RegisterComponent();
	const TArray<UStaticMeshComponent*> Dressing = AcCragstoneStructures::Attach(*Landing, 0x010041E6);
	if (!TestEqual(TEXT("Landing dressing attaches"), Dressing.Num(), 1)) { return false; }
	TestTrue(TEXT("Native shell retains GI ownership"), Landing->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("Dressing adds no second GI capture"), Dressing[0]->bAffectDynamicIndirectLighting);
	TestFalse(TEXT("Dressing adds no second distance field"), Dressing[0]->bAffectDistanceFieldLighting);
	return true;
}
#endif
